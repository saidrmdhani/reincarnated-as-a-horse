#!/usr/bin/env bash
# Usage: [SCENES=stop,weave] [PORT=18990] ./Tools/RideFilm/film.sh <label> [extra Unreal flags]
# Films the scripted ride on this checkout's build at 120 simulated frames per second.
# Writes ValidationCaptures/Local/ride/<label>.mp4 (lossy, near-transparent) and <label>.csv (one row per frame).
set -euo pipefail
cd "$(dirname "$0")/../.."
label="${1:?label}"
out="$PWD/ValidationCaptures/Local/ride"
mkdir -p "$out" build
base="$out/$label"
size="${SIZE:-1280x720}"

exec 8>"${HORSE_GPU_LOCK:-/tmp/horse-gpu.lock}"
flock 8

rm -f "$base.bgra" "$base.csv" "$base.mp4"
mkfifo "$base.bgra"
trap 'rm -f "$base.bgra"' EXIT
ffmpeg -nostdin -loglevel error -y -f rawvideo -pix_fmt bgra -s "$size" -r 120 -i "$base.bgra" \
  -c:v libx264 -preset veryfast -crf 13 -pix_fmt yuv420p "$base.mp4" &
encoder=$!
BIND=127.0.0.1 PORT="${PORT:-18990}" ./Tools/server.sh host -PastureFeatures=RideFilm -Weather="${WEATHER:-Clear}" \
  -RideFilm="$base" ${SCENES:+-RideFilmScenes="$SCENES"} \
  -UseFixedTimeStep -FPS=120 -RenderOffscreen -windowed -ResX="${size%x*}" -ResY="${size#*x}" -ForceRes -NoVSync -unattended -nosound \
  -DisablePython -NoAssetRegistryCacheWrite -trace=none -stdout -FullStdOutLogOutput "${@:2}" >"build/film-$label.log" 2>&1 || true
# An early crash leaves the encoder waiting for a writer that never came.
if ! grep -aq "RideFilm done" "build/film-$label.log"; then
  kill "$encoder" 2>/dev/null || true
  echo "The film did not finish: build/film-$label.log" >&2
  exit 1
fi
wait "$encoder"
grep -a "RideFilm done" "build/film-$label.log"
echo "$base.mp4"
