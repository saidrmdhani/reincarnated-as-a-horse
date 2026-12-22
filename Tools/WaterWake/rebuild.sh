#!/usr/bin/env bash
# Regenerate Content/Features/WaterWake from source, editor closed.
set -euo pipefail
cd "$(dirname "$0")/../.."
engine="${UE_ROOT:-$HOME/.local/opt/UnrealEngine-5.9.0}/Engine"
mkdir -p build && touch build/water-wake-started
blender -b --python-exit-code 1 -P Tools/WaterWake/model.py > build/water-wake-model.log 2>&1
"$engine/Binaries/Linux/UnrealEditor-Cmd" "$PWD/ReincarnatedAsAHorse.uproject" -run=pythonscript \
  -script="$PWD/Tools/WaterWake/import_assets.py" -nullrhi -unattended -nosound \
  -ini:Engine:[ConsoleVariables]:Interchange.FeatureFlags.Import.FBX=False > build/water-wake-import.log 2>&1 || true
# The commandlet can crash on exit after a clean run, so judge it by its assets and its own log.
fresh=$(find Content/Features/WaterWake -name '*.uasset' -newer build/water-wake-started | wc -l)
if [ "$fresh" -ne 2 ] || grep -aq "LogPython: Error" build/water-wake-import.log; then
  echo "import failed ($fresh of 2 assets): build/water-wake-import.log"; exit 1
fi
echo "rebuilt WaterWake assets"
