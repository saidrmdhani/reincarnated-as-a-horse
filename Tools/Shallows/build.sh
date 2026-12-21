#!/bin/bash
# Builds and runs the offline Shallows checks. No engine needed.
#   ./Tools/Shallows/build.sh            every check
#   ./Tools/Shallows/build.sh --map      the authored coast's colonies as text
set -euo pipefail
cd "$(dirname "$0")/../.."
mkdir -p build
flags=(-std=c++20 -O2 -ffp-contract=off -Wall -Wextra -Wshadow -Wno-sign-conversion -ISource/HorseGame -ISource/HorseGame/Features/Planet)
"${CXX:-c++}" "${flags[@]}" Tools/Shallows/tests.cpp -o build/shallows-tests
build/shallows-tests "$@"
