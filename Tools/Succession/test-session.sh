#!/bin/bash
# The living surface across late joins and a server restart.
#   1. A host and two probe riders: one grazes a flower drift (accepted, then refused on repeat), the
#      other is refused off the field and watches. Both must grow the server's life digest.
#   2. A third client joins late and must grow the same digest from the replicated ledger.
#   3. The host restarts from its saved ledger with no riders, and must load the bite and grow the
#      same digest again: the eaten flower stays gone across the reload.
set -eu
cd "$(dirname "$0")/../.."
mkdir -p build
export PORT="${PORT:-18818}" BIND=127.0.0.1
features=GenerationField,Succession,SuccessionProbe
dir=$(mktemp -d build/succession-session-XXXXXX)
ledger="$PWD/$dir/ledger.txt"
echo "$dir"
pids=()
stop(){ kill "${pids[@]}" 2>/dev/null || true; wait || true; pids=(); }
trap stop EXIT
waitlog(){
    for i in {1..150}; do grep -q "$2" "$dir/$1" && return; sleep 1; done
    echo "no '$2' in $dir/$1" >&2; tail "$dir/$1" >&2; exit 1
}
join(){
    ./Tools/server.sh join 127.0.0.1:$PORT -PastureFeatures=$features -nullrhi -unattended -nosound -stdout -FullStdOutLogOutput -ExecCmds='t.MaxFPS 60' >"$dir/$1" 2>&1 &
    pids+=($!)
}
digest(){ grep -ho 'Succession built: .*digest [0-9a-f]*' "$dir/$1" | tail -1 | grep -o 'digest [0-9a-f]*$'; }
./Tools/server.sh run -PastureFeatures=$features -FieldPatches=6x1 -SuccessionFile="$ledger" >"$dir/host" 2>&1 &
pids+=($!)
waitlog host "listening on port $PORT"
join one; join two
waitlog one 'PastureProbe PASS'
waitlog two 'PastureProbe PASS'
if grep -h 'PastureProbe FAIL' "$dir"/one "$dir"/two; then exit 1; fi
waitlog host 'Succession ledger: saved season [0-9]*, 1 disturbances, 1 removed'
join late
waitlog late 'Succession built'
sleep 5
after=$(digest host)
for p in one two late; do
    test "$(digest $p)" = "$after" || { echo "$p grew $(digest $p), host $after" >&2; exit 1; }
done
echo "host, both riders and the late joiner grew the grazed meadow: $after"
stop
./Tools/server.sh run -PastureFeatures=GenerationField,Succession -FieldPatches=6x1 -SuccessionFile="$ledger" >"$dir/restart" 2>&1 &
pids+=($!)
waitlog restart 'Succession ledger: loaded season [0-9]*, 1 disturbances, 1 removed'
waitlog restart 'Succession built'
test "$(digest restart)" = "$after" || { echo "the restarted host grew $(digest restart), before $after" >&2; exit 1; }
echo "the restarted host loaded the bite and grew the same meadow: $after"
