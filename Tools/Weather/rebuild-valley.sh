#!/usr/bin/env bash
# Regenerate Pine Valley and the Weather assets from source, editor closed. Keeps the previous
# generated content in build/PineValley-previous until the import succeeds.
set -euo pipefail
cd "$(dirname "$0")/../.."
engine="${UE_ROOT:-$HOME/.local/opt/UnrealEngine-5.9.0}/Engine"
run() { "$engine/Binaries/Linux/UnrealEditor-Cmd" "$PWD/ReincarnatedAsAHorse.uproject" -run=pythonscript -script="$PWD/$1" \
  -nullrhi -unattended -nosound -ini:Engine:[ConsoleVariables]:Interchange.FeatureFlags.Import.FBX=False || true; }
# Retry a commandlet that dies before it reaches the script (a rare start-up crash on this host).
cmd() { local log; for _ in 1 2 3; do log=$(run "$1" 2>&1); grep -aq "Running Python script" <<<"$log" && break; sleep 2; done; printf '%s\n' "$log"; }
# The commandlet can crash on exit after a clean run; judge each step by its own log.
ok() { grep -aq "Python script executed successfully" "$1" && ! grep -aq "LogPython: Error" "$1"; }
mkdir -p build
[ "${SKIP_BLENDER:-0}" = 1 ] || {
  blender -b --python-exit-code 1 -P Tools/Weather/model.py > build/weather-model.log 2>&1
  uv run --with scipy python Tools/Weather/sounds.py > build/weather-sounds.log
  blender -b --python-exit-code 1 -P Tools/PineValley/model.py > build/model.log 2>&1
}
cmd Tools/Weather/build_assets.py > build/weather-assets.log 2>&1
ok build/weather-assets.log || { echo "weather assets failed: build/weather-assets.log"; exit 1; }
cmd Tools/Weather/coats.py > build/weather-coats.log 2>&1
ok build/weather-coats.log || { echo "coat materials failed: build/weather-coats.log"; exit 1; }
rm -rf build/PineValley-previous
mv Content/Features/PineValley build/PineValley-previous
cmd Tools/PineValley/import_scene.py > build/valley-import.log 2>&1
if ! ok build/valley-import.log; then
  echo "valley import failed: build/valley-import.log"; rm -rf Content/Features/PineValley; mv build/PineValley-previous Content/Features/PineValley; exit 1
fi
echo "rebuilt Pine Valley and Weather assets"
