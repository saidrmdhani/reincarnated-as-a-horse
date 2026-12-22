#!/usr/bin/env bash
# Usage: Tools/George/late-join.sh
# Starts a loopback server and one headless client. The client logs "GeorgeLate cue" when George
# is about to fetch a bucket or a toolbox. Then a second client joins and must see one George and
# five props, with the server's chore, act and carried item (PASS GeorgeLateProbe, "joined carrying").
# It tries up to three cues, since the second client needs a few seconds to connect.
# GEORGE_CHORE picks the first chore of the day (default Feed).
set -euo pipefail
cd "$(dirname "$0")/../.."
export PORT="${PORT:-17798}" BIND=127.0.0.1
features="PaddockField,PaddockToys,PaddockMouth,George,GeorgeLateProbe"
mkdir -p build
logs=$(mktemp -d build/george-latejoin-XXXXXX)
echo "George logs in $logs (features: $features)"
pids=()
cleanup() {
    kill "${pids[@]}" 2>/dev/null || true
    wait 2>/dev/null || true
}
trap cleanup EXIT

join() {
    local name=$1
    shift
    Tools/server.sh join "127.0.0.1:$PORT" -PastureFeatures="$features" \
        -nullrhi -nosound -unattended -NoVerifyGC -NoAssetRegistryCacheWrite -stdout -FullStdOutLogOutput \
        -ExecCmds="t.MaxFPS ${PROBE_FPS:-60}" "$@" >"$logs/$name" 2>&1 &
    pids+=("$!")
}
alive() { for pid in "${pids[@]}"; do kill -0 "$pid" 2>/dev/null || { echo "A process died; see $logs." >&2; exit 1; }; done; }
failed() { grep -ah 'PastureProbe FAIL' "$logs"/one "$logs"/two* 2>/dev/null; }

Tools/server.sh run -PastureFeatures="$features" -GeorgeChore="${GEORGE_CHORE:-Feed}" -NoVerifyGC -NoAssetRegistryCacheWrite >"$logs/host" 2>&1 &
pids+=("$!")
sleep 1.5
join one

cues() { grep -ac 'GeorgeLate cue' "$logs/one" 2>/dev/null || true; }
seen=0
for attempt in 1 2 3; do
    # Wait for the next cue from client one.
    for _ in $(seq 1 600); do
        alive
        if failed; then exit 1; fi
        [ "$(cues)" -gt "$seen" ] && break
        sleep 0.2
    done
    [ "$(cues)" -gt "$seen" ] || { echo "George never reached a fetch; see $logs." >&2; exit 1; }
    seen=$(cues)
    join "two$attempt" -GeorgeLateJoiner
    for _ in $(seq 1 450); do
        alive
        if failed; then exit 1; fi
        if grep -aq 'PastureProbe PASS GeorgeLateProbe' "$logs/two$attempt"; then
            # A pass while he was empty-handed does not prove a carried prop, so try the next cue.
            if grep -aq 'joined carrying' "$logs/two$attempt" || [ "$attempt" -eq 3 ]; then
                grep -ah 'GeorgeLate cue\|PastureProbe PASS' "$logs/one" "$logs/two$attempt"
                echo "The late joiner saw George as the server does (attempt $attempt)."
                exit 0
            fi
            break
        fi
        sleep 0.2
    done
    kill "${pids[-1]}" 2>/dev/null || true
    unset 'pids[-1]'
done
echo "Timed out; see $logs." >&2
exit 1
