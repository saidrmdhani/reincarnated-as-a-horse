#!/usr/bin/env bash
# A fresh, unscored Paddock. Never enable the scripted probes on a social ride.
set -euo pipefail
cd "$(dirname "$0")/../.."
export MAP=/Engine/Maps/Entry PORT="${PORT:-18880}"
scene=PaddockField,MeadowLight,MeadowBackdrop,RideNaqeeb,PaddockMouth,PaddockExpression,PaddockToys,PaddockFlop,ActNatural
[ "${GEORGE:-1}" = 0 ] || scene+=,George # GEORGE=0 keeps the original field
args=(-PastureFeatures="$scene" -MeadowHour=16 -FieldSeed="${FIELD_SEED:-70}" -NoAssetRegistryCacheWrite)
case "${1:-host}" in
  host|run) exec ./Tools/server.sh "${1:-host}" "${args[@]}" "${@:2}" ;;
  join) exec ./Tools/server.sh join "${2:-127.0.0.1:$PORT}" "${args[@]}" "${@:3}" ;;
  *) echo "Usage: $0 host | run | join [address:port]" >&2; exit 2 ;;
esac
