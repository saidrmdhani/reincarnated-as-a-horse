#!/bin/bash
# Builds and runs the offline upheaval tests and the readout tool. No engine needed.
set -euo pipefail
cd "$(dirname "$0")/../.."
mkdir -p build
flags=(-std=c++20 -O2 -ffp-contract=off -Wall -Wextra -Wshadow -Wconversion -Wno-sign-conversion -ISource/HorseGame -ISource/HorseGame/Features/Planet)
"${CXX:-c++}" "${flags[@]}" Tools/Upheaval/tests.cpp -o build/upheaval-tests
build/upheaval-tests "$@"
