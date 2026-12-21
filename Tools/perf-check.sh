#!/usr/bin/env bash
# Usage: [PORT=18778] [FEATURES=RailFixture,RailJumpProbe] [CSV_FRAMES=5300] [MAP=/Game/...] [RIDERS=2] [SERVER_ARGS="-Weather=Storm"] [CLIENT_ARGS="..."] ./Tools/perf-check.sh
# Runs a reproducible rendered multiplayer gameplay capture and enforces the 80+ FPS floor
# (every rolling window of 80 consecutive frames <= 1000 ms) over >= 20 seconds of gameplay.
set -euo pipefail
cd "$(dirname "$0")/.."

export PORT="${PORT:-18778}"
export BIND=127.0.0.1
features="${FEATURES:-RailFixture,RailJumpProbe}"
csv_frames="${CSV_FRAMES:-5300}"
max_fps="${MAX_FPS:-240}"
min_seconds="${MIN_GAMEPLAY_SECONDS:-20}"

# Acquire exclusive GPU/perf lock so concurrent perf runs and headless probes queue cleanly
# instead of distorting GPU frame times or starving for hours.
gpu_lock="${HORSE_GPU_LOCK:-/tmp/horse-gpu.lock}"
exec 8>"$gpu_lock"
if ! flock -n 8; then
  echo "Waiting for exclusive GPU/perf lock ($gpu_lock)..." >&2
  flock 8
fi
export HORSE_GPU_LOCK_HELD=1

# Wait briefly for any transient offscreen rendered client (e.g. a non-locked capture script) to finish,
# but fail fast if an interactive human rendered client is open.
# Match the process name, not any command line that merely mentions it (a shell running this check did).
if pgrep -a -x UnrealEditor | grep -- ' -game' | grep -v -- '-nullrhi' | grep -v -- '-RenderOffscreen' >/dev/null 2>&1; then
  echo "ERROR: An interactive rendered UnrealEditor client is running and will distort GPU frame times." >&2
  echo "Close or pause the active rendered client before running perf-check.sh (headless servers are fine)." >&2
  exit 2
fi
for _ in $(seq 1 60); do
  if ! pgrep -af 'UnrealEditor.*-game' | grep -v -- '-nullrhi' >/dev/null 2>&1; then
    break
  fi
  sleep 1
done
if pgrep -af 'UnrealEditor.*-game' | grep -v -- '-nullrhi' >/dev/null 2>&1; then
  echo "ERROR: Another rendered UnrealEditor client is still running after 60s and will distort GPU frame times." >&2
  exit 2
fi

mkdir -p build
logs=$(mktemp -d build/perf-XXXXXX)
pids=()
cleanup() {
  kill "${pids[@]}" 2>/dev/null || true
  wait 2>/dev/null || true
}
trap cleanup EXIT

# shellcheck disable=SC2086 # extra flags are word-split on purpose
./Tools/server.sh run -PastureFeatures="$features" -DisablePython -NoVerifyGC -NoAssetRegistryCacheWrite -trace=none ${SERVER_ARGS:-} >"$logs/host" 2>&1 &
host_pid=$!
pids+=("$host_pid")

# Overlap rendered client boot with server boot (~1.5s stagger); peer still starts only after
# the rendered client is welcomed by the server.
sleep "${PERF_CLIENT_STAGGER:-1.5}"
kill -0 "$host_pid"

./Tools/server.sh join "127.0.0.1:$PORT" \
  -PastureFeatures="$features" \
  -RenderOffscreen -windowed -ResX=1920 -ResY=1080 -NoVSync \
  -unattended -nosound -DisablePython -NoAssetRegistryCacheWrite -trace=none -stdout -FullStdOutLogOutput \
  -ExecCmds="t.MaxFPS $max_fps" \
  -csvCaptureFrames="$csv_frames" -ExitAfterCsvProfiling ${CLIENT_ARGS:-} >"$logs/rendered" 2>&1 &
rendered_pid=$!
pids+=("$rendered_pid")

# Wait until the rendered client enters the arena before starting the headless peer.
for _ in $(seq 1 250); do
  kill -0 "$host_pid"
  kill -0 "$rendered_pid"
  if grep -aq "Welcomed by server" "$logs/rendered" 2>/dev/null; then break; fi
  sleep 0.2
done
grep -aq "Welcomed by server" "$logs/rendered"

./Tools/server.sh join "127.0.0.1:$PORT" \
  -PastureFeatures="$features" \
  -nullrhi -nosound -unattended -DisablePython -NoVerifyGC -NoAssetRegistryCacheWrite -trace=none -stdout -FullStdOutLogOutput \
  -ExecCmds="t.MaxFPS 60" ${CLIENT_ARGS:-} >"$logs/peer" 2>&1 &
pids+=("$!")
# RIDERS=4 adds headless riders for scenes whose probe stages more than two horses.
for extra in $(seq 3 "${RIDERS:-2}"); do
  ./Tools/server.sh join "127.0.0.1:$PORT" -PastureFeatures="$features" -nullrhi -nosound -unattended -stdout \
    -FullStdOutLogOutput -ExecCmds="t.MaxFPS 60" >"$logs/peer$extra" 2>&1 &
  pids+=("$!")
done

# Wait for rendered client to finish its CSV capture (timeout 180s). A rendered client from another
# checkout that starts meanwhile (one without this script's GPU queue) spoils the measurement.
contended=""
for _ in $(seq 1 900); do
  if ! kill -0 "$rendered_pid" 2>/dev/null; then break; fi
  others=$(pgrep -a -x UnrealEditor | grep -- ' -game' | grep -v -- '-nullrhi' | awk -v me="$rendered_pid" '$1 != me {print $1}' || true)
  [ -n "$others" ] && contended="$others"
  sleep 0.2
done
if [ -n "$contended" ]; then
  echo "ERROR: rendered client(s) $contended shared the GPU during the capture; not measured." >&2
  exit 2
fi
if kill -0 "$rendered_pid" 2>/dev/null; then
  echo "ERROR: Rendered client did not finish CSV capture within 180s. Logs: $logs" >&2
  exit 1
fi

# Confirm both clients passed the probe if a probe feature was enabled.
if echo "$features" | grep -q "Probe"; then
  grep -aq "PastureProbe PASS" "$logs/rendered" || { echo "FAIL: rendered client did not log PastureProbe PASS ($logs/rendered)" >&2; exit 1; }
  grep -aq "PastureProbe PASS" "$logs/peer" || { echo "FAIL: peer client did not log PastureProbe PASS ($logs/peer)" >&2; exit 1; }
fi

engine="${UE_ROOT:-$HOME/.local/opt/UnrealEngine-5.9.0}/Engine"
raw_csv=$(sed -n 's/.*Writing CSV to file : *//p' "$logs/rendered" | tail -n 1 | tr -d '\r' || true)
csv_path=""
if [ -n "$raw_csv" ]; then
  if [ -f "$raw_csv" ]; then
    csv_path="$raw_csv"
  elif [ -f "$engine/Binaries/Linux/$raw_csv" ]; then
    csv_path=$(realpath "$engine/Binaries/Linux/$raw_csv")
  fi
fi
if [ -z "$csv_path" ] || [ ! -f "$csv_path" ]; then
  csv_path=$(ls -t Saved/Profiling/CSV/*.csv "$HOME"/.config/Epic/UnrealEngine/*/Saved/Profiling/CSV/*.csv 2>/dev/null | head -n 1 || true)
fi
if [ -z "$csv_path" ] || [ ! -f "$csv_path" ]; then
  echo "ERROR: Could not locate CSV profile output. Logs: $logs" >&2
  exit 1
fi

python3 - "$csv_path" "$min_seconds" <<'PY'
import csv, sys
csv.field_size_limit(sys.maxsize)

csv_path, min_sec = sys.argv[1], float(sys.argv[2])
frames = []
with open(csv_path, newline='', errors='replace') as f:
    reader = csv.DictReader(f)
    col = next((c for c in (reader.fieldnames or []) if c.strip() == 'FrameTime'), None)
    if not col:
        print(f"ERROR: FrameTime column not found in {csv_path}", file=sys.stderr)
        sys.exit(1)
    for row in reader:
        ev = (row.get('EVENTS') or '').strip()
        if ev in ('EVENTS', '[HasHeaderRowAtEnd]'):
            break
        try:
            v = float(row[col])
            if v > 0:
                frames.append(v)
        except (ValueError, TypeError):
            pass

# Skip initial 60 warmup/load frames if enough frames exist.
if len(frames) > 200:
    frames = frames[60:]

total_ms = sum(frames)
total_s = total_ms / 1000.0
if len(frames) < 80 or total_s < min_sec:
    print(f"FAIL: insufficient gameplay sample ({len(frames)} frames, {total_s:.1f}s < {min_sec:.0f}s) in {csv_path}", file=sys.stderr)
    sys.exit(1)

# Rolling sum of 80 consecutive frame times (<= 1000 ms => >= 80 FPS sustained).
win = sum(frames[:80])
worst_win = win
for i in range(80, len(frames)):
    win += frames[i] - frames[i - 80]
    if win > worst_win:
        worst_win = win

sorted_f = sorted(frames)
p99 = sorted_f[int(0.99 * (len(sorted_f) - 1))]
max_f = sorted_f[-1]
avg_fps = len(frames) / total_s
worst_fps = 80000.0 / worst_win
status = "PASS" if worst_win <= 1000.0 else "FAIL"

print(f"CSV: {csv_path}")
print(f"{status}: {len(frames)} frames ({total_s:.1f}s), avg {avg_fps:.1f} FPS | slowest 80-frame window {worst_win:.1f} ms ({worst_fps:.1f} FPS) | p99 {p99:.2f} ms | max {max_f:.2f} ms")
sys.exit(0 if status == "PASS" else 1)
PY
