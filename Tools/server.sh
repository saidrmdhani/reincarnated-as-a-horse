#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
engine="${UE_ROOT:-$HOME/.local/opt/UnrealEngine-5.9.0}/Engine"
project="$PWD/ReincarnatedAsAHorse.uproject"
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
    if [ -z "${LINUX_MULTIARCH_ROOT:-}" ] && [ -x "$HOME/.local/share/ue59-ccache-sdk/x86_64-unknown-linux-gnu/bin/clang++" ]; then
      export LINUX_MULTIARCH_ROOT="$HOME/.local/share/ue59-ccache-sdk"
      flags+=(-NoUBA)
    fi
    # UBT allows one instance per machine and fails the others with ConflictingInstance. Every
    # checkout and agent queues on the same lock instead (Tools/fast/slot.sh documents the slots).
    lock="${HORSE_LOCK_DIR:-${XDG_RUNTIME_DIR:-/tmp}/horse-locks}/ubt"
    mkdir -p "$(dirname "$lock")"
    # Checkouts without this queue can still hold UBT's own mutex, so wait those out too.
    out=$(mktemp)
    for attempt in $(seq 1 90); do
      status=0
      flock "$lock" "$engine/Build/BatchFiles/Linux/Build.sh" ReincarnatedAsAHorseEditor Linux Development -Project="$project" -MaxParallelActions="$jobs" "${flags[@]}" 2>&1 | tee "$out" || status=$?
      grep -q "ConflictingInstance" "$out" || break
      echo "Another Unreal build holds UBT; waiting (attempt $attempt)..." >&2
      sleep 10
    done
    rm -f "$out"
    exit "$status" ;;
  run) exec "$engine/Binaries/Linux/UnrealEditor" "$project" "${MAP:-/Engine/Maps/Entry}" -server -FullStdOutLogOutput -ini:EditorPerProjectUserSettings:[/Script/ModelContextProtocol.ModelContextProtocolSettings]:bAutoStartServer=False -nullrhi -nosound -unattended -stdout -NoSteam -port="${PORT:-7777}" -multihome="${BIND:-127.0.0.1}" "${@:2}" ;;
  join) exec "$engine/Binaries/Linux/UnrealEditor" "$project" "${2:-127.0.0.1:${PORT:-7777}}" -game -ini:EditorPerProjectUserSettings:[/Script/ModelContextProtocol.ModelContextProtocolSettings]:bAutoStartServer=False -NoSteam "${@:3}" ;;
  *) echo "Usage: $0 build | reload | build-cold | run [flags] | join [host:port] [flags]" >&2; exit 2 ;;
esac
