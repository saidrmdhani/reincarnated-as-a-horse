#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
# Command-line overrides never write to the player's saved bindings.
overrides='-PaddockRemap -ini:GameUserSettings:[PaddockKeys]:LookLeft=Five,[PaddockKeys]:LookRight=Six,[PaddockKeys]:Call=Seven,[PaddockKeys]:Bite=Eight,[PaddockKeys]:Release=Z,[PaddockKeys]:Kick=Nine,[PaddockKeys]:Flop=Zero,[PaddockKeys]:Tail=F2,[PaddockKeys]:Brace=F3,[PaddockKeys]:SelfRescue=F4,[PaddockKeys]:ToyRescue=F7,[PaddockKeys]:Reset=F8,[PaddockKeys]:Veto=F9,[PaddockKeys]:Guide=F10'
if [[ ${1:-} == --views ]]; then
    python3 Tools/PaddockField/ride.py --views --flags="$overrides -PaddockGuideOn"
    exit
fi
EXTRA_ARGS="$overrides" ./Tools/verify.sh --slice HorseGame.Paddock.Controls \
    --probe 'PaddockExpression PaddockExpressionProbe' \
    --probe 'PaddockField PaddockMouth PaddockFlop PaddockFlopProbe' \
    --probe '--listen PaddockField PaddockMouth PaddockFlop PaddockFlopProbe' \
    --probe 'NeighProbe' \
    --no-perf
python3 Tools/PaddockField/ride.py --stress --flags="$overrides -PaddockGuideOn"
