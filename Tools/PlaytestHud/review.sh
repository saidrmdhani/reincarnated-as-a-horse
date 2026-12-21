#!/usr/bin/env bash
# Captures the Playtest HUD on a rendered client at 1920 x 1080 in the arena, with a headless second
# player: both overlays, the open debug menu, then everything hidden.
# Usage: ./Tools/PlaytestHud/review.sh [extra game flags]
set -euo pipefail
cd "$(dirname "$0")/../.."
export PORT="${PORT:-17991}" BIND=127.0.0.1
features="${FEATURES:-PlaytestHudReview}"
mkdir -p build
logs=$(mktemp -d build/playtestreview-XXXXXX)
echo "Review logs in $logs"
touch "$logs/start"
pids=()
cleanup() {
    kill "${pids[@]}" 2>/dev/null || true
    wait 2>/dev/null || true
}
trap cleanup EXIT

./Tools/server.sh run -PastureFeatures="$features" -NoVerifyGC -NoAssetRegistryCacheWrite >"$logs/host" 2>&1 &
pids+=("$!")
sleep 1.5
./Tools/server.sh join "127.0.0.1:$PORT" -PastureFeatures="$features" -PlaytestHudShots \
    -RenderOffscreen -windowed -ForceRes -ResX=1920 -ResY=1080 -unattended -nosound \
    -NoAssetRegistryCacheWrite -stdout -FullStdOutLogOutput "$@" >"$logs/rendered" 2>&1 &
rendered=$!
pids+=("$rendered")
for _ in $(seq 1 250); do
    grep -aq "Welcomed by server" "$logs/rendered" 2>/dev/null && break
    kill -0 "$rendered" 2>/dev/null || { echo "The rendered client exited early; see $logs/rendered" >&2; exit 1; }
    sleep 0.2
done
./Tools/server.sh join "127.0.0.1:$PORT?Name=NOOR" -PastureFeatures="$features" -nullrhi -nosound -unattended \
    -NoVerifyGC -NoAssetRegistryCacheWrite -stdout -FullStdOutLogOutput -ExecCmds="t.MaxFPS 30" >"$logs/peer" 2>&1 &
pids+=("$!")
wait "$rendered" || true
grep -aq "PlaytestHud review done" "$logs/rendered" || { echo "The review did not finish; see $logs/rendered" >&2; exit 1; }
# F6 must have opened the menu, and X then Escape must have hidden both overlays and closed it.
grep -aq "PlaytestHud menu opened" "$logs/rendered" || { echo "F6 never opened the menu; see $logs/rendered" >&2; exit 1; }
grep -aq "PlaytestHud review done: menu closed, overlays fps=0 ping=0" "$logs/rendered" ||
    { echo "X and Escape did not hide the overlays and close the menu; see $logs/rendered" >&2; exit 1; }
echo "Screenshots:"
find "$PWD/Saved/Screenshots" -name 'Playtest*.png' -newer "$logs/start" | sort
