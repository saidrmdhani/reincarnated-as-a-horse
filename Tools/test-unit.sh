#!/usr/bin/env bash
# Usage: Tools/test-unit.sh [TestPrefix]
# Runs Unreal automation tests headlessly (default prefix: HorseGame). Logs stay under build/unit-*.
set -euo pipefail
cd "$(dirname "$0")/.."
engine="${UE_ROOT:-$HOME/.local/opt/UnrealEngine-5.9.0}/Engine"
filter="${1:-HorseGame}"

# Coordinate with perf-check.sh via shared reader lock so headless runs never overlap an active GPU capture.
if [ "${HORSE_GPU_LOCK_HELD:-0}" != "1" ]; then
  gpu_lock="${HORSE_GPU_LOCK:-/tmp/horse-gpu.lock}"
  exec 8>"$gpu_lock"
  flock -s 8
  export HORSE_GPU_LOCK_HELD=1
fi

mkdir -p build
log=$(mktemp build/unit-XXXXXX)
echo "Automation log in $log"
ar_flag=()
if [ "${ALLOW_ASSET_REGISTRY_WRITE:-0}" != "1" ]; then
  ar_flag=(-NoAssetRegistryCacheWrite)
fi
"$engine/Binaries/Linux/UnrealEditor" "$PWD/ReincarnatedAsAHorse.uproject" \
    -ExecCmds="Automation Now; RunTests $filter; Quit" -TestExit="Automation Test Queue Empty" \
    -ini:EditorPerProjectUserSettings:[/Script/ModelContextProtocol.ModelContextProtocolSettings]:bAutoStartServer=False \
    -nullrhi -nosound -unattended -nosplash -NoSteam -NoVerifyGC -nosourcecontrol -DisablePython -trace=none "${ar_flag[@]}" -stdout -FullStdOutLogOutput >"$log" 2>&1 || true
grep -E "Test Completed\. Result=|Error: .*(Expected|failed)" "$log" || true
passed=$(grep -c "Result={Success}" "$log" || true)
failed=$(grep -c "Result={Fail" "$log" || true)
echo "$passed passed, $failed failed"
[ "$passed" -gt 0 ] && [ "$failed" -eq 0 ]
