#!/bin/bash
# Late joiners for Shallows. Needs the engine.
#   The server starts a cold coast (-ShallowsWarmth=0.3) with a barren patch and holds the tide at low
#   water. Once it has planned, two clients join late WITHOUT those flags. (Probes start only with two
#   players connected.) Each must plan the server's colonies from the replicated request alone: the
#   same digest, every trunk collider, the barren patch empty, and its kit showing each patch's plan.
set -eu
cd "$(dirname "$0")/../.."
mkdir -p build
export PORT="${PORT:-18899}" BIND=127.0.0.1
features=GenerationField,TidalCoast,Shallows,ShallowsProbe
dir=$(mktemp -d build/shallows-session-XXXXXX)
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
join(){
    local name=$1
    ./Tools/server.sh join 127.0.0.1:$PORT -PastureFeatures=$features -FieldPatches=4x4 -nullrhi -unattended -nosound -DisablePython -stdout \
        -FullStdOutLogOutput -NoAssetRegistryCacheWrite -ExecCmds='t.MaxFPS 60' -ShallowsProbeLate >"$dir/$name" 2>&1 &
    pids+=($!)
}
./Tools/server.sh run -PastureFeatures=$features -FieldPatches=4x4 -TidalCoastAt=Low -TidalCoastRate=0 -ShallowsWarmth=0.3 -ShallowsBarren=2,3 \
    -DisablePython -NoAssetRegistryCacheWrite >"$dir/host" 2>&1 &
pids+=($!)
waitlog host "listening on port $PORT"
waitlog host 'Shallows built on server'
server=$(grep -a 'Shallows built on server' "$dir/host" | tail -1 | sed 's/.*digest \([0-9a-f]*\).*/\1/')
sleep 5
join late1
join late2
for c in late1 late2; do
    waitlog $c 'PastureProbe PASS ShallowsProbe:'
    if grep -a 'PastureProbe FAIL\|Shallows desync' "$dir/$c"; then exit 1; fi
    grep -a 'PastureProbe PASS' "$dir/$c"
    # Catches a late joiner that planned from its own (empty) command line instead of the request.
    grep -aq "Shallows built on client: .*warmth 0.30 requested, inhabited, 1 barren patches), digest $server" "$dir/$c" ||
        fail "$c did not plan the server's cold, barred coast (server digest $server)"
done
echo "shallows session passed"
