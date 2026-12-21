#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
mkdir -p ValidationCaptures/Local build
export EXTRA_ARGS=-PaddockPair PORT_BASE="${PORT_BASE:-19410}" VERIFY_JOBS="${VERIFY_JOBS:-3}"
./Tools/verify.sh --cold \
    --extra-probe 'PaddockField MeadowLight MeadowBackdrop PaddockRideProbe' \
    --extra-probe 'PaddockExpression PaddockExpressionProbe' \
    --extra-probe 'PaddockField PaddockMouth PaddockFlop PaddockFlopProbe'
unset EXTRA_ARGS
runner=Tools/PaddockField/ride.py
python3 "$runner" --bare
python3 "$runner"
negative=$(mktemp build/paddock-rejection-XXXXXX)
if python3 "$runner" --fail-rider 3 >"$negative" 2>&1 || ! grep -q 'injected rider rejection' "$negative"; then
    cat "$negative"
    exit 1
fi
echo 'PASS  deliberate rider rejection propagated'
python3 "$runner" --views
python3 "$runner" --stress
python3 "$runner" --rejoin-stress --lag 80 --loss 1
