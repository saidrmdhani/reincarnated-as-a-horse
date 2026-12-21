#!/usr/bin/env bash
# Usage: Tools/HorseMeters/late-join.sh
# Starts a loopback server and one headless client, waits LATE_JOIN seconds (default 12) after the
# first client is welcomed, then joins a second client. The first horse's Health is changed before
# anyone else arrives. Passes when the first client keeps it and the late joiner sees its own
# starting levels (both log "PastureProbe PASS HorseMetersLateJoinProbe: own meters held").
set -euo pipefail
cd "$(dirname "$0")/../.."
export PORT="${PORT:-17797}" BIND=127.0.0.1
features="HorseMetersLateJoinProbe"
mkdir -p build
logs=$(mktemp -d build/network-latejoin-XXXXXX)
echo "Network logs in $logs (features: $features)"
pids=()
cleanup() {
    kill "${pids[@]}" 2>/dev/null || true
    wait 2>/dev/null || true
}
trap cleanup EXIT

join() {
    Tools/server.sh join "127.0.0.1:$PORT" -PastureFeatures="$features" \
        -nullrhi -nosound -unattended -NoVerifyGC -NoAssetRegistryCacheWrite -stdout -FullStdOutLogOutput \
        -ExecCmds="t.MaxFPS ${PROBE_FPS:-60}" >"$logs/$1" 2>&1 &
    pids+=("$!")
}

Tools/server.sh run -PastureFeatures="$features" -NoVerifyGC -NoAssetRegistryCacheWrite >"$logs/host" 2>&1 &
pids+=("$!")
sleep 1.5
join one

held() { grep -aq 'PastureProbe PASS HorseMetersLateJoinProbe: own meters held' "$logs/$1" 2>/dev/null; }
# Client one joined first, so it holds the changed Health; the late joiner holds the start.
holds() { grep -aq "PastureProbe PASS HorseMetersLateJoinProbe: own meters held at $2 " "$logs/$1"; }
failed() { grep -ah 'PastureProbe FAIL' "$logs/one" "$logs/two" 2>/dev/null; }

# The first rider must be in the field, with its test data applied, before the second arrives.
for _ in $(seq 1 300); do
    for pid in "${pids[@]}"; do kill -0 "$pid"; done
    grep -aq 'Welcomed by server' "$logs/one" 2>/dev/null && grep -aq 'test data for slot 0' "$logs/host" && break
    sleep 0.2
done
grep -aq 'test data for slot 0' "$logs/host" || { echo "Client one never joined; see $logs." >&2; exit 1; }
sleep "${LATE_JOIN:-12}"
join two

for _ in $(seq 1 450); do
    for pid in "${pids[@]}"; do kill -0 "$pid"; done
    if failed; then exit 1; fi
    if held one && held two; then
        holds one "Health 35 Happiness 75" && holds two "Health 100 Happiness 75" ||
            { echo "The riders passed with unexpected values; see $logs." >&2; exit 1; }
        grep -ah 'PastureProbe PASS\|test data for slot' "$logs/host" "$logs/one" "$logs/two"
        echo "The late joiner saw its own starting levels and the first rider kept its Health."
        exit 0
    fi
    sleep 0.2
done
echo "Timed out; see $logs." >&2
exit 1
