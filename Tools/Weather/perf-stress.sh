#!/usr/bin/env bash
# Four horses riding Pine Valley in the worst weather: one rendered client (measured) and three
# headless peers, all on the PineRide loop across the bridge. Enforces the 80-frame <= 1000 ms rule.
# Usage: [WEATHER=Storm] [PORT=19940] [CSV_FRAMES=6000] Tools/Weather/perf-stress.sh
set -euo pipefail
cd "$(dirname "$0")/../.."
port="${PORT:-19940}"; weather="${WEATHER:-Storm}"; frames="${CSV_FRAMES:-6000}"
if pgrep -af 'UnrealEditor.*-game' | grep -v -- '-nullrhi' >/dev/null; then
  echo "ERROR: another rendered client is running" >&2; exit 2; fi
logs=$(mktemp -d build/stress-XXXXXX); pids=()
trap 'kill "${pids[@]}" 2>/dev/null || true; wait 2>/dev/null || true' EXIT
MAP=/Game/Features/PineValley/PineTrail PORT=$port BIND=127.0.0.1 ./Tools/server.sh run -Weather="$weather" -NoVerifyGC >"$logs/host" 2>&1 &
host=$!; pids+=($host)
until grep -aq "LoadMap Load map complete" "$logs/host" 2>/dev/null; do kill -0 $host; sleep 0.5; done
# Three riders first, so the measured client sees four horses from its first frame.
for i in 1 2 3; do
  ./Tools/server.sh join "127.0.0.1:$port" -PastureFeatures=PinePostcard -PineRide -nullrhi -nosound -unattended -stdout -FullStdOutLogOutput -NoVerifyGC -ExecCmds="t.MaxFPS 60" >"$logs/peer$i" 2>&1 &
  pids+=($!)
done
for _ in $(seq 1 600); do
  n=$(cat "$logs"/peer* 2>/dev/null | grep -ac "Welcomed by server" || true)
  [ "$n" -ge 3 ] && break
  sleep 0.5
done
./Tools/server.sh join "127.0.0.1:$port" -PastureFeatures=PinePostcard -PineRide -RenderOffscreen -windowed -ResX=1920 -ResY=1080 \
  -NoVSync -unattended -nosound -stdout -FullStdOutLogOutput -ExecCmds="t.MaxFPS 240" -csvCaptureFrames="$frames" -ExitAfterCsvProfiling >"$logs/rendered" 2>&1 &
rendered=$!; pids+=($rendered)
wait $rendered || true
csv=$(ls -t "$HOME"/.config/Epic/UnrealEngine/*/Saved/Profiling/CSV/*.csv | head -1)
horses=$(( $(cat "$logs"/peer* | grep -ac "Welcomed by server" || true) + $(grep -ac "Welcomed by server" "$logs/rendered" || true) ))
echo "weather=$weather horses=$horses csv=$csv logs=$logs"
python3 - "$csv" <<'PY'
import csv, sys
csv.field_size_limit(sys.maxsize)
rows = []
with open(sys.argv[1], newline='', errors='replace') as f:
    r = csv.DictReader(f); col = next(c for c in r.fieldnames if c.strip() == 'FrameTime')
    gpu = next((c for c in r.fieldnames if c.strip() == 'GPUTime'), None)
    for row in r:
        if (row.get('EVENTS') or '').strip() in ('EVENTS', '[HasHeaderRowAtEnd]'): break
        try: rows.append((float(row[col]), float(row[gpu]) if gpu else 0))
        except ValueError: pass
rows = rows[60:]  # same warm-up skip as Tools/perf-check.sh
ft = [a for a, _ in rows]; w = sum(ft[:80]); worst = w
for i in range(80, len(ft)): w += ft[i] - ft[i-80]; worst = max(worst, w)
s = sum(ft) / 1000; g = sorted(b for _, b in rows)
print(f"{'PASS' if worst <= 1000 and s >= 20 else 'FAIL'}: {len(ft)} frames ({s:.1f}s) avg {len(ft)/s:.1f} FPS | worst 80-frame window {worst:.1f} ms ({80000/worst:.1f} FPS) | GPU median {g[len(g)//2]:.2f} ms p99 {g[int(.99*len(g))]:.2f} ms")
PY
