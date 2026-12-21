#!/bin/bash
# Builds and runs the offline neigh tests, then writes the placeholder calls as WAV files.
set -euo pipefail
cd "$(dirname "$0")/../.."
mkdir -p build/neigh
flags=(-std=c++20 -O2 -Wall -Wextra -Wshadow -ISource/HorseGame -ISource/HorseGame/Features/Neigh)
"${CXX:-c++}" "${flags[@]}" Tools/Neigh/tests.cpp -o build/neigh/tests
"${CXX:-c++}" "${flags[@]}" Tools/Neigh/main.cpp -o build/neigh/sample
build/neigh/tests
build/neigh/sample build/neigh
