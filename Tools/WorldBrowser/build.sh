#!/bin/bash
# Builds and runs the offline WorldBrowser tests and the browser tool. No engine needed.
set -euo pipefail
cd "$(dirname "$0")/../.."
mkdir -p build
flags=(-std=c++20 -O2 -ffp-contract=off -Wall -Wextra -Wshadow -ISource/HorseGame -ISource/HorseGame/Features/Planet)
"${CXX:-c++}" "${flags[@]}" Tools/WorldBrowser/tests.cpp -o build/world-browser-tests
"${CXX:-c++}" "${flags[@]}" Tools/WorldBrowser/main.cpp -o build/world-browser
build/world-browser-tests
