#!/bin/bash
# Restarts and late joiners for BridgeSpan, on one saved file. Needs the engine.
#   1. Two probe riders build (one of four requests accepted), cross, destroy and rebuild the span.
#      A third client then joins late and must see one rebuilt deck.
#   2. Restart after the repair: the server loads the rebuilt span, then a server test event destroys
#      it. Two late clients must see it missing, with debris and no deck collision.
#   3. Restart after the destruction: the server loads the missing span; two late clients agree.
#   4. A truncated file is refused whole and moved aside; the site starts unbuilt.
set -eu
cd "$(dirname "$0")/../.."
mkdir -p build
export PORT="${PORT:-18797}" BIND=127.0.0.1
features=GenerationField,StreamFord,BridgeSpan,BridgeSpanProbe
dir=$(mktemp -d build/bridge-span-session-XXXXXX)
save="$PWD/$dir/bridge.txt"
echo "$dir"
pids=()
stop(){ kill "${pids[@]}" 2>/dev/null || true; wait || true; pids=(); }
trap stop EXIT
waitlog(){
    for _ in {1..180}; do
        grep -aq "$2" "$dir/$1" && return
        if grep -a 'PastureProbe FAIL' "$dir/$1"; then exit 1; fi
        sleep 1
    done
    echo "no '$2' in $dir/$1" >&2; tail -20 "$dir/$1" >&2; exit 1
}
storage=(-BridgeSpanFile="$save")
host(){
    local name=$1; shift
    ./Tools/server.sh run -PastureFeatures=$features -FieldPatches=3x2 "${storage[@]}" "$@" >"$dir/$name" 2>&1 &
    pids+=($!)
    waitlog "$name" "listening on port $PORT"
}
join(){
    local name=$1; shift
    ./Tools/server.sh join 127.0.0.1:$PORT -PastureFeatures=$features -FieldPatches=3x2 -nullrhi -unattended -nosound -stdout \
        -FullStdOutLogOutput -ExecCmds='t.MaxFPS 60' "$@" >"$dir/$name" 2>&1 &
    pids+=($!)
}
passed(){ waitlog "$1" 'PastureProbe PASS BridgeSpanProbe:'; ! grep -a 'PastureProbe FAIL' "$dir/$1"; }

# 1. Build, cross, destroy, rebuild; then a late joiner.
host run1 -BridgeSpanTestEvents
join one
join two
passed one
passed two
join late -BridgeSpanProbeLate -BridgeSpanExpect=Rebuilt
passed late
stop
test "$(grep -c '^event' "$save")" = 3 || { echo "expected 3 saved events" >&2; cat "$save" >&2; exit 1; }

# 2. Restart after the repair, then a server test event takes the span.
host run2 -BridgeSpanTestEvents -BridgeSpanDamageAfter=5
waitlog run2 'BridgeSpan loaded 3 events'
waitlog run2 'BridgeSpan site [0-9a-f]*: phase Rebuilt, generation 2'
waitlog run2 'BridgeSpan saved 4 events'
join a2 -BridgeSpanProbeLate -BridgeSpanExpect=Missing
join b2 -BridgeSpanProbeLate -BridgeSpanExpect=Missing
passed a2
passed b2
stop

# 3. Restart after the destruction.
host run3
waitlog run3 'BridgeSpan loaded 4 events'
waitlog run3 'BridgeSpan site [0-9a-f]*: phase Missing, generation 2'
join a3 -BridgeSpanProbeLate -BridgeSpanExpect=Missing
join b3 -BridgeSpanProbeLate -BridgeSpanExpect=Missing
passed a3
passed b3
stop

# Exercise default filenames in a disposable user directory, away from player saves.
user="$PWD/$dir/user"
mkdir -p "$user/Saved"
legacy="$user/Saved/BridgeSpan-73.txt"
cp "$save" "$legacy"
storage=(-UserDir="$user/")
host other -BridgeSpanDownstream=340
waitlog other 'BridgeSpan site [0-9a-f]*: phase Unbuilt, generation 0'
stop
cmp "$save" "$legacy"
host migrate
waitlog migrate 'BridgeSpan loaded 4 events'
stop
cmp "$save" "$legacy"
cmp "$save" "$user"/Saved/BridgeSpan-73-*.txt
storage=(-BridgeSpanFile="$save")

# 4. A truncated file is refused whole.
head -c 60 "$save" >"$save.cut" && mv "$save.cut" "$save"
host run4
waitlog run4 'BridgeSpan file .* refused'
waitlog run4 'BridgeSpan site [0-9a-f]*: phase Unbuilt, generation 0'
test -f "$save.refused"
stop

# Every process placed the same bridge for the same history.
grep -aho 'BridgeSpan placed on [a-z]*: phase [A-Za-z]*, generation [0-9]*, .* digest [0-9a-f]*' "$dir"/* | sed 's/placed on [a-z]*/placed/' | sort | uniq -c
echo "restart after repair and after destruction, late joiners and a refused file all checked"
