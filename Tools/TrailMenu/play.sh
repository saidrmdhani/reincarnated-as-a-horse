#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
source Tools/eos-env.sh
source Tools/engine.sh
exec "$editor" "$PWD/ReincarnatedAsAHorse.uproject" -game -NoSteam -ini:EditorPerProjectUserSettings:[/Script/ModelContextProtocol.ModelContextProtocolSettings]:bAutoStartServer=False "${eos[@]}" "$@"
