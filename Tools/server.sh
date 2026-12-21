#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
source Tools/engine.sh
project="$PWD/ReincarnatedAsAHorse.uproject"
mcp=-ini:EditorPerProjectUserSettings:[/Script/ModelContextProtocol.ModelContextProtocolSettings]:bAutoStartServer=False
# Epic Online Services credentials for host and join, from the gitignored .env.eos.
if [[ ${1:-run} == host || ${1:-run} == join ]]; then source Tools/eos-env.sh; fi
case "${1:-run}" in
  build|reload|build-cold)
    flags=()
    case "$1" in
      reload) flags=(-ForceHotReload) ;;
      build-cold) flags=(-NoHotReload) ;;
    esac
    default_jobs=$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)
    if [ "$default_jobs" -gt 2 ]; then default_jobs=$((default_jobs - 2)); fi
    jobs="${BUILD_JOBS:-$default_jobs}"
    if [ "$platform" = Linux ] && [ -z "${LINUX_MULTIARCH_ROOT:-}" ] && [ -x "$HOME/.local/share/ue59-ccache-sdk/x86_64-unknown-linux-gnu/bin/clang++" ]; then
      export LINUX_MULTIARCH_ROOT="$HOME/.local/share/ue59-ccache-sdk"
      export CCACHE_BASEDIR="${CCACHE_BASEDIR:-$HOME}"
      flags+=(-NoUBA)
    fi
    exec "$engine/Build/BatchFiles/$platform/Build.sh" ReincarnatedAsAHorseEditor "$platform" Development -Project="$project" -MaxParallelActions="$jobs" "${flags[@]}" ;;
  run) exec "$editor" "$project" "${MAP:-/Engine/Maps/Entry}" -server -FullStdOutLogOutput "$mcp" -nullrhi -nosound -unattended -stdout -NoSteam -port="${PORT:-7777}" -multihome="${BIND:-127.0.0.1}" "${@:2}" ;;
  # A rendered listen server: the host rides while friends join by IP. bUseIPSockets keeps it on
  # IP even when EOS is signed in. BIND limits it to one interface (default: all of them).
  host)
    bind=()
    [ -n "${BIND:-}" ] && bind=(-multihome="$BIND")
    exec "$editor" "$project" "${MAP:-/Game/Features/PineValley/PineTrail}?listen?bUseIPSockets" -game "$mcp" -NoSteam -port="${PORT:-7777}" "${bind[@]}" "${eos[@]}" "${@:2}" ;;
  join) exec "$editor" "$project" "${2:-127.0.0.1:${PORT:-7777}}" -game "$mcp" -NoSteam "${eos[@]}" "${@:3}" ;;
  *) echo "Usage: $0 build | reload | build-cold | run [flags] | host [flags] | join [host:port] [flags]" >&2; exit 2 ;;
esac
