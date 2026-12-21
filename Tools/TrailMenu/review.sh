#!/usr/bin/env bash
# Captures every Trail Menu page at 1600 x 900: the title and its join pages, then a hosted field
# that two headless guests (SAMI and NOOR) join, including a real send-home and closing the field.
# Usage: ./Tools/TrailMenu/review.sh [extra game flags]
set -euo pipefail
cd "$(dirname "$0")/../.."
port="${PORT:-17990}"
mkdir -p build
logs=$(mktemp -d build/trailreview-XXXXXX)
echo "Review logs in $logs"
touch "$logs/start"
pids=()
cleanup() {
    kill "${pids[@]}" 2>/dev/null || true
    wait 2>/dev/null || true
}
trap cleanup EXIT

./Tools/TrailMenu/play.sh -TrailMenuReview -port="$port" -RenderOffscreen -ForceRes -ResX=1600 -ResY=900 -stdout -FullStdOutLogOutput \
    "$@" >"$logs/host" 2>&1 &
host=$!
pids+=("$host")

# The guests ride over once the review has opened its field.
for _ in $(seq 1 900); do
    grep -aq "TrailMenu hosting" "$logs/host" && break
    kill -0 "$host" 2>/dev/null || { echo "The review exited before opening a field; see $logs/host" >&2; exit 1; }
    sleep 0.2
done
for name in SAMI NOOR; do
    Tools/server.sh join "127.0.0.1:$port?Name=$name" -nullrhi -nosound -unattended -NoVerifyGC \
        -NoAssetRegistryCacheWrite -stdout -FullStdOutLogOutput -ExecCmds="t.MaxFPS 30" >"$logs/$name" 2>&1 &
    pids+=("$!")
done
wait "$host"
grep -ahE "TrailMenu (notice|exit)" "$logs/host" "$logs/SAMI" "$logs/NOOR" || true
echo "Screenshots:"
find "$PWD/ValidationCaptures/Local/TrailMenu" -name '*.png' -newer "$logs/start" | sort
