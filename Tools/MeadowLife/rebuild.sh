#!/usr/bin/env bash
# Regenerate Content/Features/MeadowLife from source, editor closed.
set -euo pipefail
cd "$(dirname "$0")/../.."
engine="${UE_ROOT:-$HOME/.local/opt/UnrealEngine-5.9.0}/Engine"
mkdir -p build && rm -rf build/MeadowLife && touch build/meadow-life-started
blender -b --python-exit-code 1 -P Tools/MeadowLife/model.py > build/meadow-life-model.log 2>&1
blender -b --python-exit-code 1 -P Tools/MeadowLife/sounds.py > build/meadow-life-sounds.log 2>&1
"$engine/Binaries/Linux/UnrealEditor-Cmd" "$PWD/ReincarnatedAsAHorse.uproject" -run=pythonscript \
  -script="$PWD/Tools/MeadowLife/import_assets.py" -nullrhi -unattended -nosound \
  -ini:Engine:[ConsoleVariables]:Interchange.FeatureFlags.Import.FBX=False > build/meadow-life-import.log 2>&1 || true
# The commandlet can crash on exit after a clean run, so judge it by its assets and its own log.
fresh=$(find Content/Features/MeadowLife -name '*.uasset' -newer build/meadow-life-started | wc -l)
if [ "$fresh" -ne 20 ] || grep -aq "LogPython: Error" build/meadow-life-import.log; then
  echo "import failed ($fresh of 20 assets): build/meadow-life-import.log"; exit 1
fi
echo "rebuilt MeadowLife assets"
