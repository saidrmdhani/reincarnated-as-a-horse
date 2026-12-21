#!/usr/bin/env bash
# Usage:
#   ./Tools/verify.sh [--base origin/main] [--cold] [--no-build] [--no-perf]
#       Default. Tools/check (native, ~1 s), then only the Unreal checks this change can affect
#       (Tools/fast/plan.py), reusing every check whose inputs already passed anywhere.
#   ./Tools/verify.sh --all [--cold] [--no-build] [--perf|--no-perf] [--extra-probe "Feat Probe"]...
#       The previous fixed set: build, every unit test and the four gate probes.
#   ./Tools/verify.sh --slice <UnitPrefix> [--probe "Feat Probe"]... [--cold] [--no-build] [--perf]
#
# Keeps full logs under build/verify-*.
set -euo pipefail
cd "$(dirname "$0")/.."

build_mode="build"
skip_build=0
perf_mode="auto"
slice_unit=""
slice_mode=0
declare -a custom_probes=()
declare -a extra_probes=()
port_base="${PORT_BASE:-18100}"
max_parallel="${VERIFY_JOBS:-4}"
mode="affected"
base="${HORSE_BASE:-origin/main}"

while [ "$#" -gt 0 ]; do
  case "$1" in
    --cold) build_mode="build-cold" ;;
    --all) mode="all" ;;
    --base)
      base="${2:?--base requires a git revision}"
      shift ;;
    --no-build) skip_build=1 ;;
    --perf) perf_mode="force" ;;
    --no-perf) perf_mode="skip" ;;
    --slice)
      mode="all"
      slice_mode=1
      slice_unit="${2:?--slice requires a unit test prefix, e.g. HorseGame.RideNaqeeb}"
      shift ;;
    --probe)
      custom_probes+=("${2:?--probe requires feature arguments, e.g. \"RailFixture RailJumpProbe\"}")
      shift ;;
    --extra-probe)
      mode="all"
      extra_probes+=("${2:?--extra-probe requires feature arguments}")
      shift ;;
    --port-base)
      port_base="${2:?--port-base requires a port number}"
      shift ;;
    --jobs)
      max_parallel="${2:?--jobs requires a concurrency limit}"
      shift ;;
    -h|--help)
      sed -n '2,11p' "$0"
      exit 0 ;;
    *)
      echo "Unknown option: $1" >&2
      exit 2 ;;
  esac
  shift
done

mkdir -p build
run_dir=$(mktemp -d build/verify-XXXXXX)
t_start=$(date +%s)

echo "Verify logs: $run_dir"

if [ "$mode" = "affected" ]; then
  ./Tools/check || { echo "VERIFY FAILED in the native tier ($(( $(date +%s) - t_start ))s)."; exit 1; }
  python3 Tools/fast/plan.py --base "$base" --json "$run_dir/plan.json" --explain
  ue_args=(--logs "$run_dir")
  if [ "$build_mode" = "build-cold" ] && [ "$skip_build" -eq 0 ]; then
    ./Tools/server.sh build-cold >"$run_dir/build.log" 2>&1 || { tail -n 40 "$run_dir/build.log"; exit 1; }
    skip_build=1
  fi
  [ "$skip_build" -eq 1 ] && ue_args+=(--no-build)
  [ "$perf_mode" = "skip" ] && ue_args+=(--no-perf)
  if python3 Tools/fast/ue_checks.py "$run_dir/plan.json" "${ue_args[@]}"; then
    echo "VERIFY PASSED in $(( $(date +%s) - t_start ))s ($run_dir)."
    exit 0
  fi
  echo "VERIFY FAILED in $(( $(date +%s) - t_start ))s ($run_dir)."
  exit 1
fi

if [ "$skip_build" -eq 0 ]; then
  tb0=$(date +%s)
  if ! ./Tools/server.sh "$build_mode" >"$run_dir/build.log" 2>&1; then
    tb1=$(date +%s)
    echo "FAIL  build ($build_mode) ($((tb1 - tb0))s) -> $run_dir/build.log"
    tail -n 40 "$run_dir/build.log"
    exit 1
  fi
  tb1=$(date +%s)
  echo "PASS  build ($build_mode) ($((tb1 - tb0))s)"
fi

# Run unit tests first (fast, also warms Intermediate/CachedAssetRegistry so parallel probes never race).
unit_prefix="HorseGame"
if [ "$slice_mode" -eq 1 ]; then
  unit_prefix="$slice_unit"
fi
tu0=$(date +%s)
if ./Tools/test-unit.sh "$unit_prefix" >"$run_dir/unit.log" 2>&1; then
  tu1=$(date +%s)
  unit_summary=$(grep -E "passed, [0-9]+ failed" "$run_dir/unit.log" | tail -n 1 || true)
  echo "PASS  unit:$unit_prefix ($((tu1 - tu0))s)${unit_summary:+ — $unit_summary}"
else
  tu1=$(date +%s)
  echo "FAIL  unit:$unit_prefix ($((tu1 - tu0))s) -> $run_dir/unit.log"
  tail -n 25 "$run_dir/unit.log" | sed 's/^/      /'
  exit 1
fi

# Build parallel multiplayer probe list.
declare -a job_names=()
declare -a job_cmds=()

if [ "$slice_mode" -eq 1 ]; then
  idx=0
  for p in "${custom_probes[@]}" "${extra_probes[@]}"; do
    port=$((port_base + idx))
    idx=$((idx + 1))
    slug=$(echo "$p" | tr ' ' '_')
    job_names+=("probe:$slug")
    job_cmds+=("PORT=$port ./Tools/test-server.sh $p")
  done
else
  default_probes=(
    "GallopProbe"
    "RailFixture RailJumpProbe"
    "RailFixture RailBlockProbe"
    "RideNaqeebProbe"
  )
  idx=0
  for p in "${default_probes[@]}" "${extra_probes[@]}"; do
    port=$((port_base + idx))
    idx=$((idx + 1))
    slug=$(echo "$p" | tr ' ' '_')
    job_names+=("probe:$slug")
    job_cmds+=("PORT=$port ./Tools/test-server.sh $p")
  done
fi

# Run checks in parallel with bounded concurrency (VERIFY_JOBS, default 3).
declare -a pids=()
declare -a active_idx=()

run_one() {
  local idx=$1
  local name="${job_names[$idx]}"
  local cmd="${job_cmds[$idx]}"
  local safe
  safe=$(echo "$name" | tr ':/ ' '___')
  local log="$run_dir/$safe.log"
  local t0 t1 rc
  t0=$(date +%s)
  if bash -c "$cmd" >"$log" 2>&1; then
    rc=0
  else
    rc=$?
  fi
  t1=$(date +%s)
  printf '%d %d %s %s\n' "$rc" "$((t1 - t0))" "$name" "$log" >"$run_dir/$safe.status"
}

running=0
for i in "${!job_names[@]}"; do
  while [ "$running" -ge "$max_parallel" ]; do
    wait -n 2>/dev/null || true
    running=$((running - 1))
  done
  run_one "$i" &
  pids+=("$!")
  running=$((running + 1))
done
wait "${pids[@]}" || true

failures=0
for i in "${!job_names[@]}"; do
  name="${job_names[$i]}"
  safe=$(echo "$name" | tr ':/ ' '___')
  read -r rc dur _ log <"$run_dir/$safe.status"
  if [ "$rc" -eq 0 ]; then
    summary=$(grep -E "passed, [0-9]+ failed|Both clients passed" "$log" | tail -n 1 || true)
    echo "PASS  $name (${dur}s)${summary:+ — $summary}"
  else
    failures=$((failures + 1))
    echo "FAIL  $name (${dur}s) -> $log"
    tail -n 20 "$log" | sed 's/^/      /'
  fi
done

if [ "$failures" -gt 0 ]; then
  t_end=$(date +%s)
  echo "VERIFY FAILED: $failures check(s) failed in $((t_end - t_start))s."
  exit 1
fi

# Optional / auto-gated rendered gameplay check (80+ FPS floor).
need_perf=0
if [ "$perf_mode" = "force" ]; then
  need_perf=1
elif [ "$perf_mode" = "auto" ]; then
  changed=$(git diff --name-only origin/main...HEAD 2>/dev/null || true)
  dirty=$(git status --porcelain | awk '{print $2}')
  all_changed=$(printf '%s\n%s\n' "$changed" "$dirty" | grep -v '^$' | sort -u || true)
  runtime_changed=$(printf '%s\n' "$all_changed" | grep -vE '^(docs/|Tools/|README\.md$|AGENTS\.md$)' | grep -vE '(Tests\.cpp$|Probe\.(h|cpp)$)' || true)
  if printf '%s\n' "$runtime_changed" | grep -qE '^(Content/|Art/|Config/|Source/HorseGame/)'; then
    need_perf=1
  fi
fi

if [ "$need_perf" -eq 1 ]; then
  tp0=$(date +%s)
  if PORT=$((port_base + 50)) ./Tools/perf-check.sh >"$run_dir/perf.log" 2>&1; then
    tp1=$(date +%s)
    verdict=$(tail -n 3 "$run_dir/perf.log" | tr '\n' ' ')
    echo "PASS  perf-check ($((tp1 - tp0))s) — $verdict"
  else
    tp1=$(date +%s)
    echo "FAIL  perf-check ($((tp1 - tp0))s) -> $run_dir/perf.log"
    tail -n 20 "$run_dir/perf.log" | sed 's/^/      /'
    exit 1
  fi
else
  echo "SKIP  perf-check (no runtime/visual changes or --no-perf)"
fi

t_end=$(date +%s)
echo "VERIFY PASSED in $((t_end - t_start))s ($run_dir)."
