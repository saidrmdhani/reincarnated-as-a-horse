#!/bin/bash
# Upheaval's showcase, a late joiner and a reload. Needs the engine.
#   The server plays the showcase over the watercourse (-FieldPatches=4x4), four steps a second, and
#   keeps its journal. Two probe riders must build what the server built and see events land. Once
#   every event has landed, a third client joins late: it must rebuild them all with no active
#   effect replayed, and find the new island and the closed reach. The server then restarts from its
#   journal; it must rebuild the same affected tiles and field, and two fresh clients must match it.
#   Offline: Tools/Upheaval/build.sh (coldJoin, reload).
set -eu
cd "$(dirname "$0")/../.."
mkdir -p build
export PORT="${PORT:-18997}" BIND=127.0.0.1
features=GenerationField,Watercourse,Upheaval,UpheavalProbe
args=(-FieldPatches=4x4 -UpheavalScript=Showcase -UpheavalRate=0.25 -UpheavalPersist)
dir=$(mktemp -d build/upheaval-session-XXXXXX)
echo "$dir"
# Keep the restart fixture separate from player journals and other test runs.
user="$PWD/$dir/user"
mkdir -p "$user/Saved"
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
host(){
    ./Tools/server.sh run -UserDir="$user/" -PastureFeatures=$features "${args[@]}" -DisablePython -NoAssetRegistryCacheWrite >"$dir/$1" 2>&1 &
    pids+=($!)
    waitlog "$1" "listening on port $PORT"
}
join(){
    local name=$1; shift
    ./Tools/server.sh join 127.0.0.1:$PORT -PastureFeatures=$features "${args[@]}" -nullrhi -unattended -nosound -DisablePython -stdout \
        -FullStdOutLogOutput -NoAssetRegistryCacheWrite -ExecCmds='t.MaxFPS 60' "$@" >"$dir/$name" 2>&1 &
    pids+=($!)
}
passed(){ waitlog "$1" 'PastureProbe PASS UpheavalProbe:'; ! grep -a 'PastureProbe FAIL\|Upheaval desync' "$dir/$1"; }
# The last "built on server" line with every event applied: its field checksum, props and tiles digests.
built(){ grep -a 'Upheaval built on server: 6 events applied' "$dir/$1" | tail -1 | grep -o 'field [0-9a-f]*, props [0-9a-f]*, tiles [0-9a-f]* over [0-9]* patches'; }

host host
join one
join two
passed one
passed two
waitlog host 'Upheaval step [4-9]0:'
join late -UpheavalProbeLate
passed late
grep -a 'PastureProbe PASS' "$dir/one" "$dir/two" "$dir/late"
before=$(built host)
echo "before reload: $before"
ls "$user"/Saved/Upheaval/Upheaval-v*-Showcase-*-4x4.txt
stop

# Reload: the server restarts from its journal with no live peers.
host reloaded
waitlog reloaded 'Upheaval journal .*: 6 events'
# Probes drive once two riders are in, so two fresh clients join the reloaded server.
join fresh -UpheavalProbeLate
join fresh2 -UpheavalProbeLate
passed fresh
passed fresh2
grep -a 'PastureProbe PASS' "$dir/fresh" "$dir/fresh2"
waitlog reloaded 'Upheaval built on server: 6 events applied'
after=$(built reloaded)
echo "after reload:  $after"
# Catches a reload that rebuilds different land, or replays the history in another order.
[ -n "$before" ] && [ "$before" = "$after" ] || { echo "the reloaded server built '$after', before it was '$before'" >&2; exit 1; }
if grep -a "Upheaval desync" "$dir"/{host,one,two,late,reloaded,fresh,fresh2}; then exit 1; fi
echo "upheaval session passed"
