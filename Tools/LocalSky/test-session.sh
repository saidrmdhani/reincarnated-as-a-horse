#!/bin/bash
# A host and two clients start the local sky in rain, then a third client joins late. Every process
# must simulate the same world, reach the same sky and weather state at the shared clock, and show
# rain. START=storm|snow|eclipse or a step number tries another moment.
set -eu
cd "$(dirname "$0")/../.."
mkdir -p build
export PORT="${PORT:-18799}" BIND=127.0.0.1
features=LocalSky
dir=$(mktemp -d build/local-sky-session-XXXXXX)
echo "$dir"
pids=()
stop(){ kill "${pids[@]}" 2>/dev/null || true; wait || true; pids=(); }
trap stop EXIT
waitlog(){
    for i in {1..120}; do grep -q "$2" "$dir/$1" && return; sleep 1; done
    echo "no '$2' in $dir/$1" >&2; tail "$dir/$1" >&2; exit 1
}
join(){
    ./Tools/server.sh join 127.0.0.1:$PORT -PastureFeatures=$features -nullrhi -unattended -nosound -stdout -FullStdOutLogOutput -ExecCmds='t.MaxFPS 60' >"$dir/$1" 2>&1 &
    pids+=($!)
}
./Tools/server.sh run -PastureFeatures=$features -PlanetSeed="${SEED:-73}" -PlanetStep="${STEP:-240}" ${ANCHOR:+-PlanetAnchor=$ANCHOR} \
    -LocalSkyStart="${START:-rain}" -LocalSkyStepSeconds=0 >"$dir/host" 2>&1 &
pids+=($!)
waitlog host "listening on port $PORT"
waitlog host 'LocalSky state serial'
join one; join two
for p in one two; do waitlog $p 'LocalSky state serial'; done
join late
waitlog late 'LocalSky state serial'
all=("$dir"/{host,one,two,late})
if grep -h 'LocalSky desync\|LocalSky found no' "${all[@]}"; then exit 1; fi
test "$(grep -l 'LocalSky snapshot' "${all[@]}" | wc -l)" = 4
test "$(grep -ho 'LocalSky snapshot.* world [0-9a-f]*' "${all[@]}" | sed 's/.* world //' | sort -u | wc -l)" = 1
states=$(grep -ho 'LocalSky state serial .* preset [A-Za-z]*' "${all[@]}" | sort -u)
echo "$states"
test "$(echo "$states" | wc -l)" = 1
if [ -z "${START:-}" ] || [ "${START:-}" = rain ]; then echo "$states" | grep -q 'preset \(Rain\|Storm\)'; fi
grep -h 'LocalSky state serial' "$dir/late" | head -1
echo "four processes agree on the local sky, the late joiner included"
