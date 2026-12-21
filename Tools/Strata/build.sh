#!/bin/bash
# Builds and runs the offline strata tests and the readout tool. No engine needed.
set -euo pipefail
cd "$(dirname "$0")/../.."
mkdir -p build
flags=(-std=c++20 -O2 -ffp-contract=off -Wall -Wextra -Wshadow -ISource/HorseGame -ISource/HorseGame/Features/Planet)
"${CXX:-c++}" "${flags[@]}" Tools/Strata/tests.cpp -o build/strata-tests
"${CXX:-c++}" "${flags[@]}" Tools/Strata/main.cpp -o build/strata
build/strata-tests
# Separate processes must agree, which a same-process rerun cannot show.
a=$(build/strata digest --seed 75) b=$(build/strata digest --seed 75)
test "$a" = "$b" && echo "two processes agree: $a"
