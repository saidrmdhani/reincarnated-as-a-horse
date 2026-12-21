#!/bin/bash
# Two probe riders hold the NeighProbe conversation. The lead keeps calling afterwards, and a third
# client joins in the middle of it. The late joiner must never voice a call released before it
# arrived, and must voice the calls released after.
#   ./Tools/Neigh/test-session.sh
set -eu
cd "$(dirname "$0")/../.."
mkdir -p build
export PORT="${PORT:-18828}" BIND=127.0.0.1
features=NeighProbe
dir=$(mktemp -d build/neigh-session-XXXXXX)
echo "$dir"
pids=()
stop(){ kill "${pids[@]}" 2>/dev/null || true; wait || true; pids=(); }
trap stop EXIT
waitlog(){
    for _ in {1..120}; do
        [ "$(grep -ac "$2" "$dir/$1" 2>/dev/null || true)" -ge "${3:-1}" ] && return
        if grep -aq 'PastureProbe FAIL' "$dir/$1" 2>/dev/null; then grep -a 'PastureProbe FAIL' "$dir/$1" >&2; exit 1; fi
        sleep 1
    done
    echo "no '$2' in $dir/$1" >&2; tail "$dir/$1" >&2; exit 1
}
join(){
    ./Tools/server.sh join 127.0.0.1:$PORT -PastureFeatures=$features "${@:2}" -nullrhi -unattended -nosound -stdout -FullStdOutLogOutput -ExecCmds='t.MaxFPS 60' >"$dir/$1" 2>&1 &
    pids+=($!)
}
./Tools/server.sh run -PastureFeatures=$features -NoVerifyGC -NoAssetRegistryCacheWrite >"$dir/host" 2>&1 &
pids+=($!)
waitlog host "listening on port $PORT"
join one -NeighEncore; join two -NeighEncore
waitlog one 'PastureProbe PASS' 2
waitlog two 'PastureProbe PASS' 2
join late -NeighLate
# The lead calls about every three seconds. Give the late joiner several of them.
waitlog late 'Neigh heard call' 3
python3 - "$dir/late" <<'PY'
import re, sys
joined, heard = {}, []
for line in open(sys.argv[1], errors="replace"):
    m = re.search(r"Neigh joined after call (\d+) of (\S+?):", line)
    if m:
        joined[m.group(2)] = int(m.group(1))
    m = re.search(r"Neigh heard call (\d+) of (\S+?):", line)
    if m:
        heard.append((m.group(2), int(m.group(1))))
assert any(n > 0 for n in joined.values()), f"the late joiner saw no earlier call: {joined}"
for horse, n in heard:
    assert horse in joined, f"heard {horse} call {n} without seeing its earlier calls first"
    assert n > joined[horse], f"voiced call {n} of {horse}, released before it joined after call {joined[horse]}"
print(f"late joiner skipped earlier calls {joined} and voiced only later ones {heard}")
PY
