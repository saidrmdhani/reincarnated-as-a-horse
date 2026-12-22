#!/usr/bin/env bash
# Photographs one day of George's from the riding camera, in the scene Tools/Paddock/play.sh opens.
# Usage: ./Tools/George/review.sh [output folder]    GEORGE_CHORE picks the first chore (default Wake).
set -euo pipefail
cd "$(dirname "$0")/../.."
export PORT="${PORT:-17993}" BIND=127.0.0.1
out="${1:-ValidationCaptures/Local/George}"
features="PaddockField,MeadowLight,MeadowBackdrop,RideNaqeeb,PaddockMouth,PaddockExpression,PaddockToys,PaddockFlop,ActNatural,George,GeorgeRideProbe"
scene=(-PastureFeatures="$features" -MeadowHour=16 -FieldSeed="${FIELD_SEED:-70}" -NoAssetRegistryCacheWrite -DisablePython)
mkdir -p build "$out"
logs=$(mktemp -d build/georgereview-XXXXXX)
echo "Review logs in $logs"
touch "$logs/start"
# Queue behind any performance capture.
exec 8>"${HORSE_GPU_LOCK:-/tmp/horse-gpu.lock}"
flock 8
pids=()
cleanup() {
    kill "${pids[@]}" 2>/dev/null || true
    wait 2>/dev/null || true
}
trap cleanup EXIT

./Tools/server.sh run "${scene[@]}" -GeorgeChore="${GEORGE_CHORE:-Wake}" -NoVerifyGC >"$logs/host" 2>&1 &
pids+=("$!")
sleep 1.5
./Tools/server.sh join "127.0.0.1:$PORT" "${scene[@]}" -GeorgeShots -RenderOffscreen -windowed -ForceRes -ResX=1920 -ResY=1080 \
    -unattended -nosound -stdout -FullStdOutLogOutput >"$logs/rendered" 2>&1 &
rendered=$!
pids+=("$rendered")
wait "$rendered" || true
grep -aq "George review done" "$logs/rendered" || echo "The review stopped early; see $logs/rendered" >&2
find "$PWD/Saved/Screenshots" -name 'George-*.png' -newer "$logs/start" -exec cp {} "$out/" \;
ls "$out"
