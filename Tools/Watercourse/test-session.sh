#!/bin/bash
# A late joiner for Watercourse. Needs the engine.
#   The server runs a drought (-WatercourseSeason=Dry), four steps a second. Two probe riders check
#   their ground and water state against the server's and the bog's firm edge while the channels
#   empty. Once every channel is dry (by step 60), a third client joins late. It must rebuild the
#   server's current step from the replicated clock alone, with the same walls, and draw and play
#   no water at all. Drying and rewetting are replayed offline in Tools/Watercourse/build.sh.
set -eu
cd "$(dirname "$0")/../.."
mkdir -p build
export PORT="${PORT:-18897}" BIND=127.0.0.1
features=GenerationField,Watercourse,WatercourseProbe
args=(-FieldPatches=4x4 -WatercourseSeason=Dry -WatercourseRate=0.25)
dir=$(mktemp -d build/watercourse-session-XXXXXX)
echo "$dir"
pids=()
stop(){ kill "${pids[@]}" 2>/dev/null || true; wait || true; pids=(); }
trap stop EXIT
waitlog(){
    for _ in {1..240}; do
        grep -aq "$2" "$dir/$1" && return
        if grep -a 'PastureProbe FAIL' "$dir/$1"; then exit 1; fi
        sleep 1
    done
    echo "no '$2' in $dir/$1" >&2; tail -20 "$dir/$1" >&2; exit 1
}
join(){
    local name=$1; shift
    ./Tools/server.sh join 127.0.0.1:$PORT -PastureFeatures=$features "${args[@]}" -nullrhi -unattended -nosound -DisablePython -stdout \
        -FullStdOutLogOutput -NoAssetRegistryCacheWrite -ExecCmds='t.MaxFPS 60' "$@" >"$dir/$name" 2>&1 &
    pids+=($!)
}
passed(){ waitlog "$1" 'PastureProbe PASS WatercourseProbe:'; ! grep -a 'PastureProbe FAIL\|Watercourse.*desync' "$dir/$1"; }

./Tools/server.sh run -PastureFeatures=$features "${args[@]}" -DisablePython -NoAssetRegistryCacheWrite >"$dir/host" 2>&1 &
pids+=($!)
waitlog host "listening on port $PORT"
join one
join two
passed one
passed two
waitlog host 'Watercourse step [6-9][0-9]:\|Watercourse step [1-9][0-9][0-9]:'
join late -WatercourseProbeLate
passed late
grep -a 'PastureProbe PASS' "$dir/late"
# Catches a late joiner that starts from the wet initial state instead of the server's dry step.
grep -aq 'WatercourseProbe: step [0-9]*, 0 wet reaches, 0 effects, 0 voices' "$dir/late" || { echo "the late joiner did not rebuild the dry channels" >&2; grep -a 'WatercourseProbe: step' "$dir/late" >&2; exit 1; }
! grep -a 'Watercourse.*desync' "$dir/host" "$dir/one" "$dir/two" "$dir/late"
echo "watercourse session passed"
