#!/usr/bin/env bash
# Rebuild only the Breeze and CloudShade materials (Tools/Weather/motion.py), editor closed. The old
# assets wait in build/motion-previous and come back if the rebuild fails.
set -euo pipefail
cd "$(dirname "$0")/../.."
engine="${UE_ROOT:-$HOME/.local/opt/UnrealEngine-5.9.0}/Engine"
files=(Content/Features/PineValley/Breeze.uasset Content/Features/Weather/CloudShade.uasset)
rm -rf build/motion-previous && mkdir -p build/motion-previous
for f in "${files[@]}"; do mkdir -p "build/motion-previous/$(dirname "$f")"; mv "$f" "build/motion-previous/$f"; done
restore() { for f in "${files[@]}"; do cp "build/motion-previous/$f" "$f"; done; }
for _ in 1 2 3; do
  "$engine/Binaries/Linux/UnrealEditor-Cmd" "$PWD/ReincarnatedAsAHorse.uproject" -run=pythonscript \
    -script="$PWD/Tools/Weather/motion.py" -nullrhi -unattended -nosound > build/weather-motion.log 2>&1 || true
  grep -aq "Running Python script" build/weather-motion.log && break
  sleep 2
done
if ! grep -aq "Python script executed successfully" build/weather-motion.log || grep -aq "LogPython: Error" build/weather-motion.log \
  || ! ls "${files[@]}" > /dev/null 2>&1; then
  restore; echo "motion materials failed: build/weather-motion.log"; exit 1
fi
echo "rebuilt Breeze and CloudShade"
