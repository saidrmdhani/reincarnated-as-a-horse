#!/bin/bash
# Builds the sampler that feeds preview.py. The rule tests run with Tools/check George.
set -euo pipefail
cd "$(dirname "$0")/../.."
mkdir -p build/george
"${CXX:-c++}" -std=c++20 -O1 -Wall -Wextra -Wshadow -ISource/HorseGame Tools/George/main.cpp -o build/george/sample
