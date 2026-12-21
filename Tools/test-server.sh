#!/usr/bin/env bash
# Usage: Tools/test-server.sh [--listen] [Feature...]
# Starts a loopback dedicated server and two headless clients with -PastureFeatures set to the
# given features (default: GallopProbe). Passes when each client logs "PastureProbe PASS".
# --listen starts a headless listen server (Tools/server.sh host) and one client instead. Both
# the host and the client must pass, because the host also rides.
# EXTRA_ARGS adds the same options to the server and both clients, for example
# EXTRA_ARGS="-FieldPatches=2x2" Tools/test-server.sh GenerationField WoodlandCover WoodlandCoverProbe
set -euo pipefail
cd "$(dirname "$0")/.."
export PORT="${PORT:-17777}" BIND=127.0.0.1
listen=0
if [ "${1:-}" = "--listen" ]; then
    listen=1
    shift
fi
features=$(IFS=,; echo "${*:-GallopProbe}")
extra=()
if [ -n "${EXTRA_ARGS:-}" ]; then
    read -r -a extra <<<"$EXTRA_ARGS"
fi
# Auto-discovery supplies the feature and probe. Include each probe's documented field fixture.
case ",$features," in
    *,ShallowsProbe,*) extra+=(-FieldPatches=4x4 -TidalCoastAt=Low -TidalCoastRate=0 -ShallowsBarren=2,3) ;;
    *,StormScarsProbe,*)
        extra+=(-StormScarsNoSave -StormScarsTestEvents -StormScarsHourSeconds=0)
        if [[ ",$features," == *,Succession,* ]]; then
            extra+=(-FieldPatches=6x1 -SuccessionNoSave -StormScarsSeasonHours=1 -StormScarsProbeGrowth)
        else
            extra+=(-FieldPatches=3x2 -BridgeSpanNoSave)
        fi ;;
    *,SuccessionProbe,*) extra+=(-FieldPatches=6x1 -SuccessionNoSave) ;;
    *,WatercourseProbe,*) extra+=(-FieldPatches=4x4) ;;
    *,StrataFaultProbe,*) extra+=(-FieldPatches=3x2 -FieldPreset=Flat -StrataFault) ;;
    *,StreamFordProbe,*)
        if [[ ",$features," == *,GlobeEntry,* ]]; then
            extra+=(-GlobeFord -GroundNoSave)
        else
            extra+=(-FieldPatches=3x2)
        fi ;;
esac
case "$features" in
    WarmRegions,WarmRegionsProbe) features="GenerationField,Succession,$features"; extra+=(-FieldPatches=4x1 -SuccessionNoSave) ;;
    Upheaval,UpheavalProbe) features="GenerationField,$features" ;;
    TidalCoast,TidalCoastProbe) features="GenerationField,$features"; extra+=(-FieldPatches=4x4 -TidalCoastAt=High -TidalCoastRate=0) ;;
    Succession,SuccessionProbe|Watercourse,WatercourseProbe) features="GenerationField,$features" ;;
esac
# The bridge probe breaks and rebuilds a fresh span. Keep it off the persistent ledger.
if [[ ",$features," == *,BridgeSpanProbe,* ]]; then
    extra+=(-FieldPatches=3x2 -BridgeSpanNoSave -BridgeSpanTestEvents)
fi
mkdir -p build
# Coordinate with perf-check.sh via shared reader lock so headless probes never distort an active GPU capture.
if [ "${HORSE_GPU_LOCK_HELD:-0}" != "1" ]; then
    gpu_lock="${HORSE_GPU_LOCK:-/tmp/horse-gpu.lock}"
    exec 8>"$gpu_lock"
    flock -s 8
    export HORSE_GPU_LOCK_HELD=1
fi
logs=$(mktemp -d build/network-XXXXXX)
echo "Network logs in $logs (features: $features)"
pids=()
cleanup() {
    kill "${pids[@]}" 2>/dev/null || true
    wait 2>/dev/null || true
}
trap cleanup EXIT

# Launch host and overlap client boot (~1.5s stagger) so host opens its socket just before
# clients finish engine startup, saving ~10s of serial boot time per probe.
if [ "$listen" -eq 1 ]; then
    MAP="${MAP:-/Engine/Maps/Entry}" Tools/server.sh host -PastureFeatures="$features" "${extra[@]}" \
        -nullrhi -nosound -unattended -stdout -FullStdOutLogOutput -DisablePython -NoVerifyGC -NoAssetRegistryCacheWrite -trace=none \
        -ExecCmds="t.MaxFPS ${PROBE_FPS:-60}" >"$logs/host" 2>&1 &
else
    Tools/server.sh run -PastureFeatures="$features" -DisablePython -NoVerifyGC -NoAssetRegistryCacheWrite -trace=none "${extra[@]}" >"$logs/host" 2>&1 &
fi
host_pid=$!
pids+=("$host_pid")

stagger="${PROBE_CLIENT_STAGGER:-1.5}"
sleep "$stagger"
kill -0 "$host_pid"

clients=(one two)
peers=(one two)
if [ "$listen" -eq 1 ]; then
    clients=(one)
    peers=(host one)
fi
for client in "${clients[@]}"; do
    Tools/server.sh join "127.0.0.1:$PORT" -PastureFeatures="$features" "${extra[@]}" \
        -nullrhi -nosound -unattended -DisablePython -NoVerifyGC -NoAssetRegistryCacheWrite -trace=none -stdout -FullStdOutLogOutput \
        -ExecCmds="t.MaxFPS ${PROBE_FPS:-60}" >"$logs/$client" 2>&1 &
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
            SpinJumpProbe|HorseLookRefusalProbe|DateGroveProbe|PasserbyProbe|HorseGazeProbe|HorseGazeRefusalProbe|HorseGazeMouseProbe|NeighProbe) required=2 ;;
            *Probe) required=${passes[$feature]:-1} ;;
            *) continue ;;
        esac
        [[ $(grep -aFc "PastureProbe PASS $feature:" "$log" 2>/dev/null || true) -ge $required ]] || return 1
    done
    grep -aq 'PastureProbe PASS' "$log" 2>/dev/null
}

# Poll every 0.2s for up to 90s (450 ticks).
for _ in $(seq 1 450); do
    for pid in "${pids[@]}"; do kill -0 "$pid"; done
    if grep -ah 'PastureProbe FAIL' "${peers[@]/#/$logs/}" 2>/dev/null; then exit 1; fi
    if passed "$logs/${peers[0]}" "$@" && passed "$logs/${peers[1]}" "$@"; then
        grep -ah 'PastureProbe PASS' "${peers[@]/#/$logs/}"
        if [ "$listen" -eq 1 ]; then
            echo "Both clients passed $features (listen host and client)."
        else
            echo "Both clients passed $features."
        fi
        exit 0
    fi
    sleep 0.2
done

for client in "${peers[@]}"; do
    passed "$logs/$client" "$@" && continue
    if grep -aq 'Welcomed by server' "$logs/$client" 2>/dev/null; then
        echo "Client $client joined but never passed $features." >&2
    else
        echo "Client $client never joined the server. Rerun; see $logs/$client." >&2
    fi
done
exit 1
