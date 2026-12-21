#!/usr/bin/env bash
# Exercise verify.sh with fake unit/probe runners: no Unreal build or server needed.
set -euo pipefail
source_root=$(cd "$(dirname "$0")/.." && pwd)
test_root=$(mktemp -d)
trap 'rm -rf "$test_root"' EXIT
mkdir -p "$test_root/Tools" "$test_root/Intermediate/CachedAssetRegistry"
cp "$source_root/Tools/verify.sh" "$test_root/Tools/verify.sh"
touch "$test_root/Intermediate/CachedAssetRegistry/CachedAssetRegistry_test.bin"
cat >"$test_root/Tools/test-unit.sh" <<'UNIT'
#!/usr/bin/env bash
printf '1 passed, 0 failed\n'
UNIT
cat >"$test_root/Tools/test-server.sh" <<'PROBE'
#!/usr/bin/env bash
printf 'port=%s result=%s args=%s\n' "$PORT" "$PROBE_RESULT" "$*"
if [ "$PROBE_RESULT" = fail ]; then
  exit 1
fi
printf 'Both clients passed\n'
PROBE
chmod +x "$test_root/Tools/"*.sh
cd "$test_root"

# Three jobs have exactly the same feature slug, including an identical spec.
# The first failure must remain a failure regardless of parallel completion order.
if ./Tools/verify.sh --no-build --no-perf --slice HorseGame.Dummy --jobs 4 --port-base 24100 \
  --probe 'PROBE_RESULT=fail Fixture Probe' \
  --probe 'PROBE_RESULT=pass Fixture Probe' \
  --probe 'PROBE_RESULT=pass Fixture Probe' >mixed.out 2>&1; then
  cat mixed.out >&2
  echo 'expected one failed probe' >&2
  exit 1
fi
grep -q 'VERIFY FAILED: 1 check(s) failed' mixed.out
grep -q 'FAIL  probe:Fixture_Probe \[job 1\]' mixed.out
grep -q 'PASS  probe:Fixture_Probe \[job 2\]' mixed.out
grep -q 'PASS  probe:Fixture_Probe \[job 3\]' mixed.out
run_dir=$(sed -n 's/^Verify logs: //p' mixed.out)
[ "$(find "$run_dir" -name '*.status' | wc -l)" -eq 4 ]
[ "$(find "$run_dir" -name '*.log' | wc -l)" -eq 4 ]
grep -q 'port=24100 result=fail' "$run_dir/001_probe_Fixture_Probe.log"
grep -q 'port=24101 result=pass' "$run_dir/002_probe_Fixture_Probe.log"
grep -q 'port=24102 result=pass' "$run_dir/003_probe_Fixture_Probe.log"

# Also exercise sequential duplicate jobs, including the non-slice --extra-probe path.
# Default probes have no prefix, so supply a global default for the fake runner.
PROBE_RESULT=pass ./Tools/verify.sh --no-build --no-perf --jobs 1 --port-base 24200 \
  --extra-probe 'PROBE_RESULT=pass Fixture Probe' \
  --extra-probe 'PROBE_RESULT=pass Fixture Probe' >passed.out 2>&1
grep -q 'VERIFY PASSED' passed.out
run_dir=$(sed -n 's/^Verify logs: //p' passed.out)
[ "$(find "$run_dir" -name '*.status' | wc -l)" -eq 7 ]
grep -q 'port=24204 result=pass' "$run_dir/005_probe_Fixture_Probe.log"
grep -q 'port=24205 result=pass' "$run_dir/006_probe_Fixture_Probe.log"
printf 'PASS  verify isolates repeated and environment-prefixed probe results\n'
