#!/bin/bash
# Late joiners for TidalCoast. Needs the engine.
#   The server starts on the flood at step 60, with the shortcut open, and moves the tide on one step
#   a second. Once the rising tide closes the shortcut, two clients join late; once the ebb opens it
#   again, two more join. (Probes start only with two players connected.) Each must rebuild the
#   server's current tide from the replicated clock alone: the same ground and tide digests as the
#   server at its current step, and the closure walls on exactly while the shortcut is closed.
set -eu
cd "$(dirname "$0")/../.."
mkdir -p build
export PORT="${PORT:-18898}" BIND=127.0.0.1
features=GenerationField,TidalCoast,TidalCoastProbe
args=(-FieldPatches=4x4 -TidalCoastStep=60 -TidalCoastRate=1)
dir=$(mktemp -d build/tidal-coast-session-XXXXXX)
echo "$dir"
pids=()
stop(){ kill "${pids[@]}" 2>/dev/null || true; wait || true; pids=(); }
trap stop EXIT
fail(){ echo "$*" >&2; exit 1; }
waitlog(){
    for _ in {1..240}; do
        grep -aq "$2" "$dir/$1" && return
        if grep -a 'PastureProbe FAIL' "$dir/$1"; then exit 1; fi
        sleep 1
    done
    echo "no '$2' in $dir/$1" >&2; tail -20 "$dir/$1" >&2; exit 1
}
# Waits for the server to log the shortcut $1 after it has logged it $2.
waitturn(){
    for _ in {1..240}; do
        grep -a 'TidalCoast step [0-9]*: ' "$dir/host" | sed -n "/shortcut $2/,\$p" | grep -q "shortcut $1" && return
        sleep 1
    done
    fail "the server never logged the shortcut $1 after $2"
}
join(){
    local name=$1; shift
    ./Tools/server.sh join 127.0.0.1:$PORT -PastureFeatures=$features "${args[@]}" -nullrhi -unattended -nosound -DisablePython -stdout \
        -FullStdOutLogOutput -NoAssetRegistryCacheWrite -ExecCmds='t.MaxFPS 60' -TidalCoastProbeLate "$@" >"$dir/$name" 2>&1 &
    pids+=($!)
}
# The probe passes only once this client's ground and tide digests equal the server's at the
# server's current step, with every planned wall and the closure collision matching the tide.
passed(){
    waitlog "$1" 'PastureProbe PASS TidalCoastProbe:'
    if grep -a 'PastureProbe FAIL\|TidalCoast.*desync' "$dir/$1"; then exit 1; fi
    grep -a 'PastureProbe PASS' "$dir/$1"
    # Catches a late joiner that starts from step 0 or the start step instead of the server's.
    grep -aq "late joiner rebuilt step [0-9]* (level [0-9.]*, shortcut $2" "$dir/$1" || fail "$1 did not see the shortcut $2"
}

./Tools/server.sh run -PastureFeatures=$features "${args[@]}" -DisablePython -NoAssetRegistryCacheWrite >"$dir/host" 2>&1 &
pids+=($!)
waitlog host "listening on port $PORT"
waitturn closed open
join closed1
join closed2
passed closed1 closed
passed closed2 closed
grep -aq 'late joiner rebuilt .* with [1-9][0-9]* of \([1-9][0-9]*\) closure walls on' "$dir/closed1" || fail "closed1 saw no closure walls on"
waitturn open closed
join open1
join open2
passed open1 open
passed open2 open
grep -aq 'late joiner rebuilt .* with 0 of [1-9][0-9]* closure walls on' "$dir/open1" || fail "open1 left closure walls on"
if grep -a 'TidalCoast.*desync' "$dir"/*; then exit 1; fi
echo "tidal coast session passed"
