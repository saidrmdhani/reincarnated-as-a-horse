#!/bin/bash
# Builds and runs the offline local sky tests and the readout tool. No engine needed.
set -euo pipefail
cd "$(dirname "$0")/../.."
mkdir -p build
flags=(-std=c++20 -O2 -ffp-contract=off -Wall -Wextra -Wshadow -ISource/HorseGame -ISource/HorseGame/Features/Planet)
"${CXX:-c++}" "${flags[@]}" Tools/LocalSky/tests.cpp -o build/local-sky-tests
"${CXX:-c++}" "${flags[@]}" Tools/LocalSky/main.cpp -o build/local-sky
build/local-sky-tests
