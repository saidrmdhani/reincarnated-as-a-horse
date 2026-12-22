#!/usr/bin/env bash
# Rebuild only the Stream material (Tools/PineValley/stream.py), editor closed. The old asset waits in
# build/stream-previous and comes back if the rebuild fails.
set -euo pipefail
cd "$(dirname "$0")/../.."
engine="${UE_ROOT:-$HOME/.local/opt/UnrealEngine-5.9.0}/Engine"
file=Content/Features/PineValley/Stream.uasset
mkdir -p build/stream-previous && mv "$file" build/stream-previous/
"$engine/Binaries/Linux/UnrealEditor-Cmd" "$PWD/ReincarnatedAsAHorse.uproject" -run=pythonscript \
  -script="$PWD/Tools/PineValley/stream.py" -nullrhi -unattended -nosound > build/stream.log 2>&1 || true
if ! grep -aq "Python script executed successfully" build/stream.log || grep -aq "LogPython: Error" build/stream.log || [ ! -f "$file" ]; then
  cp build/stream-previous/Stream.uasset "$file"; echo "stream material failed: build/stream.log"; exit 1
fi
echo "rebuilt Stream"
