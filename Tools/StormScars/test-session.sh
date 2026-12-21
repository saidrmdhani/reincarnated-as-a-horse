#!/bin/bash
# Restarts and late joiners for StormScars, on one saved StormScars file and one BridgeSpan file.
# Needs the engine.
#   1. Two probe riders build the bridge, then stage every hazard (the flood and later the fire take
#      the span; the second rider repairs it between). A third client joins late and must see the
#      lost span's kit, every scar, and no replayed flash.
#   2. Restart: the server loads both files. Two late clients see the same damage, and a rider's
#      hazard is refused because the server has no -StormScarsTestEvents.
#   3. Restart, and one late rider repairs the span (F at bank A). Both late clients see the new deck
#      with no broken ends, snapped posts or charred timber, and the deck's collision mid-span.
#   4. Restart after the repair: two late clients still see the repaired span, with no stale scar.
#   5. A world-driven flood (-StormScarsScenario=BridgeFlood, one hour a second) takes the repaired
#      span on the server; two late clients see it lost.
#   6. A truncated file is refused whole and moved aside; the ledger starts empty.
set -eu
cd "$(dirname "$0")/../.."
mkdir -p build
export PORT="${PORT:-18843}" BIND=127.0.0.1
water=GenerationField,StreamFord,BridgeSpan,Weather,StormScars,StormScarsProbe
dir=$(mktemp -d build/storm-scars-session-XXXXXX)
scars="$PWD/$dir/scars.txt"
bridge="$PWD/$dir/bridge.txt"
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
host(){
    local name=$1; shift
    : >"$dir/$name"
    ./Tools/server.sh run -PastureFeatures=$water -FieldPatches=3x2 -StormScarsFile="$scars" -BridgeSpanFile="$bridge" -DisablePython "$@" >"$dir/$name" 2>&1 &
    pids+=($!)
    waitlog "$name" "listening on port $PORT"
}
join(){
    local name=$1; shift
    ./Tools/server.sh join 127.0.0.1:$PORT -PastureFeatures=$water -FieldPatches=3x2 -nullrhi -unattended -nosound -stdout -DisablePython \
        -FullStdOutLogOutput -ExecCmds='t.MaxFPS 60' "$@" >"$dir/$name" 2>&1 &
    pids+=($!)
}
passed(){ waitlog "$1" 'PastureProbe PASS StormScarsProbe:'; ! grep -a 'PastureProbe FAIL' "$dir/$1"; }
late=(-StormScarsProbeLate)

# 1. The full probe, then a late joiner.
host run1 -StormScarsTestEvents -StormScarsHourSeconds=0
join one
join two
passed one
passed two
join late "${late[@]}" -StormScarsExpect=Lost
passed late
stop
events=$(grep -c '^event' "$scars")
test "$events" = 8 || { echo "expected 8 saved hazards, found $events" >&2; cat "$scars" >&2; exit 1; }

# 2. Restart with the span lost; riders cannot stage hazards.
host run2
waitlog run2 'StormScars loaded 8 hazards'
join a2 "${late[@]}" -StormScarsExpect=Lost -StormScarsExpectRefusal
join b2 "${late[@]}" -StormScarsExpect=Lost
passed a2
passed b2
stop

# 3. Restart, and a late rider repairs the span.
host run3
waitlog run3 'StormScars loaded 8 hazards'
join a3 "${late[@]}" -StormScarsExpect=Rebuilt -StormScarsProbeRebuild
join b3 "${late[@]}" -StormScarsExpect=Rebuilt
passed a3
passed b3
stop

# 4. Restart after the repair.
host run4
waitlog run4 'BridgeSpan site [0-9a-f]*: phase Rebuilt'
join a4 "${late[@]}" -StormScarsExpect=Rebuilt -StormScarsExpectRefusal
join b4 "${late[@]}" -StormScarsExpect=Rebuilt
passed a4
passed b4
stop

# 5. The world's own flood takes the repaired span.
host run5 -StormScarsScenario=BridgeFlood -StormScarsHourSeconds=1
waitlog run5 'StormScars scenario flood .*: accepted'
waitlog run5 'StormScars flood [0-9]* reaches the bridge: accepted'
join a5 "${late[@]}" -StormScarsExpect=Lost -StormScarsExpectRefusal
join b5 "${late[@]}" -StormScarsExpect=Lost
passed a5
passed b5
stop

# 6. A truncated file is refused whole.
head -c 80 "$scars" >"$scars.cut" && mv "$scars.cut" "$scars"
host run6
waitlog run6 'StormScars file .* refused'
test -f "$scars.refused"
stop

# 7. A second refusal must preserve both the first backup and the current file.
cp "$scars.refused" "$dir/first-refusal"
printf 'second damaged history\n' >"$scars"
cp "$scars" "$dir/second-refusal"
host run7
waitlog run7 'StormScars file .* refused .*saving disabled'
stop
cmp "$dir/first-refusal" "$scars.refused"
cmp "$dir/second-refusal" "$scars"

# Every process placed the same scars for the same ledger and bridge.
grep -aho 'StormScars placed on [a-z]*: .* digest [0-9a-f]*' "$dir"/* | sed 's/placed on [a-z]*/placed/' | sort | uniq -c | sort -rn | head -12
echo "late joiners, restarts, a repair after reload, a world-driven flood and a refused file all checked"
