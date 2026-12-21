#!/bin/bash
# Builds and runs the offline succession tests and the history tool. No engine needed.
set -euo pipefail
cd "$(dirname "$0")/../.."
mkdir -p build
flags=(-std=c++20 -O2 -ffp-contract=off -Wall -Wextra -Wshadow -Wconversion -Wno-sign-conversion -ISource/HorseGame)
"${CXX:-c++}" "${flags[@]}" Tools/Succession/tests.cpp -o build/succession-tests
"${CXX:-c++}" "${flags[@]}" Tools/Succession/main.cpp -o build/succession
build/succession-tests
build/succession route 6x1 8
