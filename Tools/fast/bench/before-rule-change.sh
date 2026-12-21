#!/usr/bin/env bash
# Baseline: how long the pre-existing workflow takes to report a broken gait rule.
# Breaks the gallop speed (772 -> 200) in Pasture.cpp, then runs the narrowest existing check that
# notices (incremental Unreal build + HorseGame.RailFixture automation tests). Restores the file.
set -uo pipefail
cd "$(dirname "$0")/../../.."
file=Source/HorseGame/Pasture.cpp
grep -q '153.f, 348.f, 486.67f, 772.f' "$file" || { echo "Pasture.cpp no longer holds the speeds; run on the baseline commit"; exit 2; }
cp "$file" build/bench-pasture.bak
trap 'cp build/bench-pasture.bak "$file"' EXIT
now() { date +%s.%N; }
sed -i 's/153.f, 348.f, 486.67f, 772.f/153.f, 348.f, 486.67f, 200.f/' "$file"
t0=$(now)
./Tools/server.sh build >build/bench-before-build.log 2>&1; b=$?
t1=$(now)
./Tools/test-unit.sh HorseGame.RailFixture >build/bench-before-unit.log 2>&1; u=$?
t2=$(now)
python3 - "$t0" "$t1" "$t2" "$b" "$u" <<'PY'
import sys
t0, t1, t2 = map(float, sys.argv[1:4]); b, u = sys.argv[4:6]
print(f"before: build {t1-t0:.1f}s (exit {b}), unit HorseGame.RailFixture {t2-t1:.1f}s (exit {u}), total {t2-t0:.1f}s")
print("detected broken rule" if u != "0" else "MISSED broken rule")
PY
