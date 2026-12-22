#!/usr/bin/env bash
# Regenerate Content/Features/GroundStir from source, editor closed.
set -euo pipefail
cd "$(dirname "$0")/../.."
engine="${UE_ROOT:-$HOME/.local/opt/UnrealEngine-5.9.0}/Engine"
mkdir -p build && touch build/ground-stir-started
blender -b --python-exit-code 1 -P Tools/GroundStir/model.py > build/ground-stir-model.log 2>&1
"$engine/Binaries/Linux/UnrealEditor-Cmd" "$PWD/ReincarnatedAsAHorse.uproject" -run=pythonscript \
  -script="$PWD/Tools/GroundStir/import_assets.py" -nullrhi -unattended -nosound \
  -ini:Engine:[ConsoleVariables]:Interchange.FeatureFlags.Import.FBX=False > build/ground-stir-import.log 2>&1 || true
# The commandlet can crash on exit after a clean run, so judge it by its assets and its own log.
fresh=$(find Content/Features/GroundStir -name '*.uasset' -newer build/ground-stir-started | wc -l)
if [ "$fresh" -ne 8 ] || grep -aq "LogPython: Error" build/ground-stir-import.log; then
  echo "import failed ($fresh of 8 assets): build/ground-stir-import.log"; exit 1
fi
echo "rebuilt GroundStir assets"
