#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
engine="${UE_ROOT:-$HOME/.local/opt/UnrealEngine-5.9.0}/Engine"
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
    default_jobs=$(nproc 2>/dev/null || echo 4)
    if [ "$default_jobs" -gt 2 ]; then default_jobs=$((default_jobs - 2)); fi
    jobs="${BUILD_JOBS:-$default_jobs}"

    # Serialize UBT builds across worktrees via flock so concurrent agents queue cleanly
    # instead of colliding on UnrealBuildTool's lock or racing on shared PCH/canonical root.
    ubt_lock="${HORSE_UBT_LOCK:-/tmp/horse-ubt.lock}"
    exec 9>"$ubt_lock"
    if ! flock -n 9; then
      echo "Waiting for UBT build lock ($ubt_lock)..." >&2
      flock 9
    fi

    build_project="$project"
    if [ -z "${LINUX_MULTIARCH_ROOT:-}" ] && [ -x "$HOME/.local/share/ue59-ccache-sdk/x86_64-unknown-linux-gnu/bin/clang++" ]; then
      export LINUX_MULTIARCH_ROOT="$HOME/.local/share/ue59-ccache-sdk"
      export CCACHE_BASEDIR="${CCACHE_BASEDIR:-$HOME}"
      export HORSE_WORKTREE_ROOT="$PWD"
      export HORSE_CANONICAL_ROOT="${HORSE_CANONICAL_ROOT:-/tmp/horse-build-root}"
      ln -sfn "$PWD" "$HORSE_CANONICAL_ROOT"
      build_project="$HORSE_CANONICAL_ROOT/ReincarnatedAsAHorse.uproject"

      # Share one engine-only UnrealEd SharedPCH across all worktrees so ccache gets ~100% direct hits
      # and new worktrees skip compiling the 386 MB PCH from scratch.
      pch_cache="${HORSE_PCH_CACHE:-$HOME/.cache/horse-ue59-pch/UnrealEd}"
      pch_parent="$PWD/Intermediate/Build/Linux/x64/ReincarnatedAsAHorseEditor/Development"
      pch_link="$pch_parent/UnrealEd"
      mkdir -p "$pch_cache" "$pch_parent"
      if [ -d "$pch_link" ] && [ ! -L "$pch_link" ]; then
        if [ -z "$(ls -A "$pch_cache" 2>/dev/null)" ]; then
          mv "$pch_link"/* "$pch_cache"/ 2>/dev/null || true
        fi
        rm -rf "$pch_link"
      fi
      ln -sfn "$pch_cache" "$pch_link"

      flags+=(-NoUBA)
    fi

    "$engine/Build/BatchFiles/Linux/Build.sh" ReincarnatedAsAHorseEditor Linux Development -Project="$build_project" -MaxParallelActions="$jobs" -WaitMutex "${flags[@]}" ;;
  run) exec "$engine/Binaries/Linux/UnrealEditor" "$project" "${MAP:-/Engine/Maps/Entry}" -server -FullStdOutLogOutput "$mcp" -nullrhi -nosound -unattended -stdout -NoSteam -port="${PORT:-7777}" -multihome="${BIND:-127.0.0.1}" "${@:2}" ;;
  # A rendered listen server: the host rides while friends join by IP. bUseIPSockets keeps it on
  # IP even when EOS is signed in. BIND limits it to one interface (default: all of them).
  host)
    bind=()
    [ -n "${BIND:-}" ] && bind=(-multihome="$BIND")
    exec "$engine/Binaries/Linux/UnrealEditor" "$project" "${MAP:-/Game/Features/PineValley/PineTrail}?listen?bUseIPSockets" -game "$mcp" -NoSteam -port="${PORT:-7777}" "${bind[@]}" "${eos[@]}" "${@:2}" ;;
  join) exec "$engine/Binaries/Linux/UnrealEditor" "$project" "${2:-127.0.0.1:${PORT:-7777}}" -game "$mcp" -NoSteam "${eos[@]}" "${@:3}" ;;
  *) echo "Usage: $0 build | reload | build-cold | run [flags] | host [flags] | join [host:port] [flags]" >&2; exit 2 ;;
esac
