#!/usr/bin/env bash
# macOS counterpart of Tools/server.sh and Tools/windows.ps1 for the Epic Games Launcher install.
# Usage: Tools/mac.sh build | build-cold | play | host | join [host:port] | run | progress
set -euo pipefail
cd "$(dirname "$0")/.."
engine="${UE_ROOT:-/Users/Shared/Epic Games/UE_5.9}/Engine"
editor="$engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor"
project="$PWD/ReincarnatedAsAHorse.uproject"
mcp=-ini:EditorPerProjectUserSettings:[/Script/ModelContextProtocol.ModelContextProtocolSettings]:bAutoStartServer=False
cmd="${1:-play}"

die() { echo "$*" >&2; exit 1; }
[ -x "$editor" ] || die "Unreal Engine 5.9 not found at ${engine%/Engine}. Install it from the Epic Games Launcher or set UE_ROOT."
# Rendered sessions compile Metal shaders; without the toolchain Unreal stops with a modal error.
if [[ $cmd == play || $cmd == host || $cmd == join ]] && ! xcrun -sdk macosx metal --version >/dev/null 2>&1; then
  die "Xcode's Metal Toolchain is missing. Run: xcodebuild -downloadComponent MetalToolchain"
fi

eos=()
# eos-env.sh needs bash 4+ (macOS ships 3.2); without it, play falls back to IP.
if [[ $cmd == host || $cmd == join ]] && [[ -f .env.eos ]]; then
  if (( BASH_VERSINFO[0] >= 4 )); then source Tools/eos-env.sh
  else echo "EOS settings need bash 4+ (brew install bash). Using IP play." >&2; fi
fi
first_run_hint() { echo "First launch can stay black for several minutes while macOS scans the engine and Unreal compiles shaders. Watch it with: $0 progress" >&2; }

case "$cmd" in
  build|build-cold)
    flags=()
    [ "$cmd" = build-cold ] && flags=(-NoHotReload)
    exec "$engine/Build/BatchFiles/Mac/Build.sh" ReincarnatedAsAHorseEditor Mac Development -Project="$project" \
      -MaxParallelActions="${BUILD_JOBS:-$(sysctl -n hw.ncpu)}" ${flags[@]+"${flags[@]}"} ;;
  play) first_run_hint; exec "$editor" "$project" -game "$mcp" -NoSteam "${@:2}" ;;
  run) exec "$editor" "$project" "${MAP:-/Engine/Maps/Entry}" -server -FullStdOutLogOutput "$mcp" -nullrhi -nosound -unattended -stdout -NoSteam -port="${PORT:-7777}" -multihome="${BIND:-127.0.0.1}" "${@:2}" ;;
  host)
    bind=()
    [ -n "${BIND:-}" ] && bind=(-multihome="$BIND")
    first_run_hint
    exec "$editor" "$project" "${MAP:-/Game/Features/PineValley/PineTrail}?listen?bUseIPSockets" -game "$mcp" -NoSteam -port="${PORT:-7777}" ${bind[@]+"${bind[@]}"} ${eos[@]+"${eos[@]}"} "${@:2}" ;;
  join) first_run_hint; exec "$editor" "$project" "${2:-127.0.0.1:${PORT:-7777}}" -game "$mcp" -NoSteam ${eos[@]+"${eos[@]}"} "${@:3}" ;;
  progress) exec "$(dirname "$0")/mac-progress.sh" ;;
  *) die "Usage: $0 build | build-cold | play [flags] | host [flags] | join [host:port] [flags] | run [flags] | progress" ;;
esac
