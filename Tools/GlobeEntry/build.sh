#!/bin/bash
# Builds and runs the offline GlobeEntry tests and the region tool. No engine needed.
set -euo pipefail
cd "$(dirname "$0")/../.."
mkdir -p build
flags=(-std=c++20 -O2 -ffp-contract=off -Wall -Wextra -Wshadow -ISource/HorseGame -ISource/HorseGame/Features/Planet)
"${CXX:-c++}" "${flags[@]}" Tools/GlobeEntry/tests.cpp -o build/globe-entry-tests
"${CXX:-c++}" "${flags[@]}" Tools/GlobeEntry/main.cpp -o build/globe-entry
build/globe-entry-tests
