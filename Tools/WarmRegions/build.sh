#!/bin/bash
# Builds and runs the offline warm region tests and the ride readout. No engine needed.
set -euo pipefail
cd "$(dirname "$0")/../.."
mkdir -p build
flags=(-std=c++20 -O2 -ffp-contract=off -Wall -Wextra -Wshadow -ISource/HorseGame -ISource/HorseGame/Features/Planet)
"${CXX:-c++}" "${flags[@]}" Tools/WarmRegions/tests.cpp -o build/warm-regions-tests
"${CXX:-c++}" "${flags[@]}" Tools/WarmRegions/main.cpp -o build/warm-regions
build/warm-regions-tests
build/warm-regions ride 73 240 6x1 8
