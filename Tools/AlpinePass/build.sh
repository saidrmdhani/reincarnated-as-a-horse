#!/bin/bash
# Builds and runs the offline alpine pass tests and the readout tool. No engine needed.
set -euo pipefail
cd "$(dirname "$0")/../.."
mkdir -p build
flags=(-std=c++20 -O2 -ffp-contract=off -Wall -Wextra -Wshadow -Wconversion -Wno-sign-conversion -ISource/HorseGame)
"${CXX:-c++}" "${flags[@]}" Tools/AlpinePass/tests.cpp -o build/alpine-pass-tests
"${CXX:-c++}" "${flags[@]}" Tools/AlpinePass/main.cpp -o build/alpine-pass
build/alpine-pass-tests
build/alpine-pass sample
