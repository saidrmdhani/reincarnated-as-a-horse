#!/usr/bin/env bash
# Usage: Tools/test-server.sh [Feature...]
# Starts a loopback dedicated server and two headless clients with -PastureFeatures set to the
# given features (default: GallopProbe). Passes when each client logs "PastureProbe PASS".
set -euo pipefail
cd "$(dirname "$0")/.."
export PORT="${PORT:-17777}" BIND=127.0.0.1
features=$(IFS=,; echo "${*:-GallopProbe}")
mkdir -p build
logs=$(mktemp -d build/network-XXXXXX)
echo "Network logs in $logs (features: $features)"
pids=()
cleanup() {
    kill "${pids[@]}" 2>/dev/null || true
    wait || true
}
trap cleanup EXIT
Tools/server.sh run -PastureFeatures="$features" >"$logs/host" 2>&1 &
pids+=("$!")
for attempt in {1..90}; do
    kill -0 "${pids[0]}"
    if grep -qi "listening on port $PORT" "$logs/host"; then break; fi
    sleep 1
done
grep -i "listening on port $PORT" "$logs/host"
for client in one two; do
    Tools/server.sh join "127.0.0.1:$PORT" -PastureFeatures="$features" -nullrhi -nosound -unattended -stdout -FullStdOutLogOutput -ExecCmds="t.MaxFPS ${PROBE_FPS:-60}" >"$logs/$client" 2>&1 &
    pids+=("$!")
done
# These probes report independent outcomes on the driven and observed horses.
# A peer can pass before the local server-refusal check even starts.
# How many PASS lines each probe owes comes from its slice's manifest ("passes" in Tools/<Slice>/slice.json),
# so a new slice never edits this script.
declare -A passes=()
while read -r name count; do passes[$name]=$count; done < <(python3 - <<'PY'
import glob, json
for path in glob.glob("Tools/*/slice.json"):
    for probe in json.load(open(path)).get("probes", []):
        for feature in probe.get("features", []):
            if feature.endswith("Probe"):
                print(feature, probe.get("passes", 1))
PY
)
passed() {
    local log=$1 feature required
    shift
    for feature in "$@"; do
        case "$feature" in
            *Probe) required=${passes[$feature]:-1} ;;
            *) continue ;;
        esac
        [[ $(grep -aFc "PastureProbe PASS $feature:" "$log") -ge $required ]] || return 1
    done
    grep -aq 'PastureProbe PASS' "$log"
}
for attempt in {1..90}; do
    for pid in "${pids[@]}"; do kill -0 "$pid"; done
    if grep -ah 'PastureProbe FAIL' "$logs/one" "$logs/two"; then exit 1; fi
    if passed "$logs/one" "$@" && passed "$logs/two" "$@"; then
        grep -ah 'PastureProbe PASS' "$logs/one" "$logs/two"
        echo "Both clients passed $features."
        exit 0
    fi
    sleep 1
done
for client in one two; do
    passed "$logs/$client" "$@" && continue
    if grep -q 'Welcomed by server' "$logs/$client"; then
        echo "Client $client joined but never passed $features." >&2
    else
        echo "Client $client never joined the server. Rerun; see $logs/$client." >&2
    fi
done
exit 1
