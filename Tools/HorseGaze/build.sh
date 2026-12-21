#!/bin/bash
# Builds and runs the offline gaze tests. They need no Unreal Engine.
set -euo pipefail
cd "$(dirname "$0")/../.."
mkdir -p build/horse-gaze
flags=(-std=c++20 -O2 -Wall -Wextra -Wshadow -Werror -ISource/HorseGame)
"${CXX:-c++}" "${flags[@]}" Tools/HorseGaze/tests.cpp -o build/horse-gaze/tests
build/horse-gaze/tests
