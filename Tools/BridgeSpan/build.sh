#!/bin/bash
# Builds and runs the offline bridge span tests and the summary tool. No engine needed.
set -euo pipefail
cd "$(dirname "$0")/../.."
mkdir -p build
flags=(-std=c++20 -O2 -ffp-contract=off -Wall -Wextra -Wshadow -Wconversion -Wno-sign-conversion -ISource/HorseGame -ISource/HorseGame/Features/Planet)
"${CXX:-c++}" "${flags[@]}" Tools/BridgeSpan/tests.cpp -o build/bridge-span-tests
"${CXX:-c++}" "${flags[@]}" Tools/BridgeSpan/main.cpp -o build/bridge-span
build/bridge-span-tests
build/bridge-span 73
