#!/usr/bin/env bash
# Usage:
#   ./Tools/verify.sh [--cold] [--no-build] [--perf|--no-perf] [--extra-probe "Feat Probe"]...
#       Default and publish gate: Tools/check, build, every unit test, the gate probes and perf.
#   ./Tools/verify.sh --affected [--base origin/main] [--cold] [--no-build] [--no-perf]
#       Iteration only: Tools/check, then the Unreal checks this change can affect (Tools/fast/plan.py).
#   ./Tools/verify.sh --slice <UnitPrefix> [--probe "Feat Probe"]... [--cold] [--no-build] [--perf]
#
# Builds incrementally with non-unity ccache (skipping UBT if Source/ is unchanged), runs unit tests
# and multiplayer probes in parallel on distinct ports (deduplicating RailJumpProbe when perf-check
# runs it), and enforces the 80+ FPS rendered gameplay check when runtime/visual files changed.
# Runs Tools/check (native rules, ~1 s) first. --affected runs only the Unreal checks this change can
# affect (Tools/fast/plan.py); it is for iteration and never a publish gate. Keeps full logs under build/verify-*.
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
if [ -n "${VERIFY_JOBS:-}" ]; then
  max_parallel="$VERIFY_JOBS"
else
  # Auto-cap concurrency by available RAM (~4 GB per 3-process probe) to prevent OOM segfaults on large PR batches.
  avail_kb=$(awk '/^MemAvailable:/ {print $2; exit}' /proc/meminfo 2>/dev/null || echo 16777216)
  avail_gb=$((avail_kb / 1048576))
  max_parallel=$((avail_gb / 4))
  [ "$max_parallel" -lt 2 ] && max_parallel=2
  [ "$max_parallel" -gt 4 ] && max_parallel=4
fi
mode="all"
base="${HORSE_BASE:-origin/main}"

while [ "$#" -gt 0 ]; do
  case "$1" in
    --cold) build_mode="build-cold" ;;
    --all) mode="all" ;;
    --affected) mode="affected" ;;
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

./Tools/check || { echo "VERIFY FAILED in the native tier ($(( $(date +%s) - t_start ))s)."; exit 1; }
if [ "$mode" = "affected" ]; then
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

# Compute sound source fingerprint so docs/tools/content-only changes skip dotnet UBT startup.
compute_build_hash() {
  python3 - <<'PY'
import hashlib, pathlib
h = hashlib.sha256()
root = pathlib.Path(".")
files = sorted(
    [p for p in (root / "Source").rglob("*") if p.is_file()]
    + [p for p in [root / "ReincarnatedAsAHorse.uproject", root / "Config/DefaultEngine.ini"] if p.is_file()]
)
for p in files:
    h.update(str(p).encode())
    h.update(b"\0")
    h.update(p.read_bytes())
    h.update(b"\0")
print(h.hexdigest())
PY
}

so_path="Binaries/Linux/libUnrealEditor-HorseGame.so"
hash_file="build/.last-build-hash"

if [ "$skip_build" -eq 0 ]; then
  tb0=$(date +%s)
  cur_hash=$(compute_build_hash)
  if [ "$build_mode" != "build-cold" ] && [ -f "$so_path" ] && [ -f "$hash_file" ] && [ "$(cat "$hash_file")" = "$cur_hash" ]; then
    tb1=$(date +%s)
    echo "PASS  build (cached .so, $((tb1 - tb0))s)"
  else
    if ! ./Tools/server.sh "$build_mode" >"$run_dir/build.log" 2>&1; then
      tb1=$(date +%s)
      echo "FAIL  build ($build_mode) ($((tb1 - tb0))s) -> $run_dir/build.log"
      tail -n 40 "$run_dir/build.log"
      exit 1
    fi
    printf '%s\n' "$cur_hash" >"$hash_file"
    tb1=$(date +%s)
    echo "PASS  build ($build_mode) ($((tb1 - tb0))s)"
  fi
fi

# Decide upfront whether perf-check will run (so we can deduplicate RailFixture RailJumpProbe).
need_perf=0
if [ "$perf_mode" = "force" ]; then
  need_perf=1
elif [ "$perf_mode" = "auto" ]; then
  changed=$(git diff --name-only origin/main...HEAD 2>/dev/null || true)
  dirty=$(git status --porcelain | awk '{print $2}')
  all_changed=$(printf '%s\n%s\n' "$changed" "$dirty" | grep -v '^$' | sort -u || true)
  runtime_changed=$(printf '%s\n' "$all_changed" | grep -vE '^(docs/|Tools/|README\.md$|AGENTS\.md$|\.agents/)' | grep -vE '(Tests\.cpp$|Probe\.(h|cpp)$)' || true)
  if printf '%s\n' "$runtime_changed" | grep -qE '^(Content/|Art/|Config/|Source/HorseGame/)'; then
    need_perf=1
  fi
fi

unit_prefix="HorseGame"
if [ "$slice_mode" -eq 1 ]; then
  unit_prefix="$slice_unit"
fi

# Build parallel job list: unit tests + multiplayer probes.
# All jobs pass -NoAssetRegistryCacheWrite so unit tests and probes safely run in parallel
# once Intermediate/CachedAssetRegistry is warm.
declare -a job_names=()
declare -a job_cmds=()

cold_ar=0
if ! ls Intermediate/CachedAssetRegistry/CachedAssetRegistry_*.bin >/dev/null 2>&1; then
  cold_ar=1
fi

if [ "$cold_ar" -eq 1 ]; then
  # Cold checkout: run unit tests first to populate CachedAssetRegistry cleanly.
  tu0=$(date +%s)
  if ALLOW_ASSET_REGISTRY_WRITE=1 ./Tools/test-unit.sh "$unit_prefix" >"$run_dir/unit.log" 2>&1; then
    tu1=$(date +%s)
    unit_summary=$(grep -E "passed, [0-9]+ failed" "$run_dir/unit.log" | tail -n 1 || true)
    echo "PASS  unit:$unit_prefix ($((tu1 - tu0))s)${unit_summary:+ — $unit_summary}"
  else
    tu1=$(date +%s)
    echo "FAIL  unit:$unit_prefix ($((tu1 - tu0))s) -> $run_dir/unit.log"
    tail -n 25 "$run_dir/unit.log" | sed 's/^/      /'
    exit 1
  fi
else
  job_names+=("unit:$unit_prefix")
  job_cmds+=("./Tools/test-unit.sh '$unit_prefix'")
fi

add_probe_job() {
  local spec="$1"
  local port="$2"
  local env_prefix=""
  local feat_args="$spec"
  # Support env-prefixed specs like: EXTRA_ARGS="-FieldPatches=2x2" GenerationField WoodlandCoverProbe
  while [[ "$feat_args" =~ ^([A-Za-z_][A-Za-z0-9_]*=(\"[^\"]*\"|\'[^\']*\'|[^[:space:]]+))[[:space:]]+(.*)$ ]]; do
    env_prefix+="${BASH_REMATCH[1]} "
    feat_args="${BASH_REMATCH[3]}"
  done
  local slug
  slug=$(echo "$feat_args" | tr -c 'A-Za-z0-9_-' '_' | sed 's/_$//')
  job_names+=("probe:$slug")
  job_cmds+=("${env_prefix}PORT=$port ./Tools/test-server.sh $feat_args")
}

if [ "$slice_mode" -eq 1 ]; then
  idx=0
  for p in "${custom_probes[@]}" "${extra_probes[@]}"; do
    port=$((port_base + idx))
    idx=$((idx + 1))
    add_probe_job "$p" "$port"
  done
else
  # When perf-check runs with default FEATURES (RailFixture,RailJumpProbe), perf-check already
  # proves both clients pass RailJumpProbe; avoid launching 3 redundant UE processes.
  perf_covers_rail_jump=0
  if [ "$need_perf" -eq 1 ] && [ "${FEATURES:-RailFixture,RailJumpProbe}" = "RailFixture,RailJumpProbe" ]; then
    perf_covers_rail_jump=1
  fi
  default_probes=("GallopProbe" "RailFixture RailBlockProbe" "RideNaqeebProbe")
  if [ "$perf_covers_rail_jump" -eq 0 ]; then
    default_probes=("GallopProbe" "RailFixture RailJumpProbe" "RailFixture RailBlockProbe" "RideNaqeebProbe")
  fi
  idx=0
  for p in "${default_probes[@]}" "${extra_probes[@]}"; do
    port=$((port_base + idx))
    idx=$((idx + 1))
    add_probe_job "$p" "$port"
  done
fi

declare -a pids=()
run_one() {
  local idx=$1
  local name="${job_names[$idx]}"
  local cmd="${job_cmds[$idx]}"
  local safe
  safe=$(echo "$name" | tr ':/ ' '___')
  # The job index distinguishes repeated specs and environment variants with the same feature slug.
  printf -v safe '%03d_%s' "$idx" "$safe"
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
if [ "${#pids[@]}" -gt 0 ]; then
  wait "${pids[@]}" || true
fi

failures=0
for i in "${!job_names[@]}"; do
  name="${job_names[$i]}"
  safe=$(echo "$name" | tr ':/ ' '___')
  printf -v safe '%03d_%s' "$i" "$safe"
  read -r rc dur _ log <"$run_dir/$safe.status"
  if [ "$rc" -eq 0 ]; then
    summary=$(grep -E "passed, [0-9]+ failed|Both clients passed" "$log" | tail -n 1 || true)
    echo "PASS  $name [job $i] (${dur}s)${summary:+ — $summary}"
  else
    failures=$((failures + 1))
    echo "FAIL  $name [job $i] (${dur}s) -> $log"
    tail -n 20 "$log" | sed 's/^/      /'
  fi
done

if [ "$failures" -gt 0 ]; then
  t_end=$(date +%s)
  echo "VERIFY FAILED: $failures check(s) failed in $((t_end - t_start))s."
  exit 1
fi

# Run rendered gameplay check strictly isolated (no competing probes or builds).
if [ "$need_perf" -eq 1 ]; then
  tp0=$(date +%s)
  if PORT=$((port_base + 50)) ./Tools/perf-check.sh >"$run_dir/perf.log" 2>&1; then
    tp1=$(date +%s)
    verdict=$(tail -n 2 "$run_dir/perf.log" | tr '\n' ' ')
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
