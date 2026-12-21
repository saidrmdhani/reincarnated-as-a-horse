#!/bin/bash
# Builds and runs the offline biome recipe tests and the counts tool. No engine needed.
set -euo pipefail
cd "$(dirname "$0")/../.."
mkdir -p build
flags=(-std=c++20 -O2 -ffp-contract=off -Wall -Wextra -Wshadow -Wconversion -Wno-sign-conversion -ISource/HorseGame -ITools/fast)
"${CXX:-c++}" "${flags[@]}" Tools/BiomeRecipes/tests.cpp -o build/biome-recipes-tests
"${CXX:-c++}" "${flags[@]}" Tools/BiomeRecipes/main.cpp -o build/biome-recipes
build/biome-recipes-tests
for p in AlpineMeadow PineForest DryGrassland AlpineMeadow:PineForest; do build/biome-recipes "$p" 73 2x2; done
