#!/usr/bin/env bash
# Captures the world browser at 1600 x 900 on the GlobeEntry route: globe, regional map, trail
# close-up with inspection, high contrast, and riding captions with and without high contrast.
# A dedicated server and one rendered client. Screenshots land in Saved/Screenshots.
# Usage: ./Tools/WorldBrowser/review.sh [extra game flags]
set -euo pipefail
cd "$(dirname "$0")/../.."
port="${PORT:-17991}"
features=GroundStreaming,GlobeEntry,WorldBrowser
mkdir -p build
logs=$(mktemp -d build/worldreview-XXXXXX)
echo "Review logs in $logs"
pids=()
cleanup() {
    kill "${pids[@]}" 2>/dev/null || true
    wait 2>/dev/null || true
}
trap cleanup EXIT
PORT="$port" ./Tools/server.sh run -PastureFeatures="$features" >"$logs/server" 2>&1 &
pids+=("$!")
for _ in $(seq 1 300); do
    grep -aq "WorldBrowser server" "$logs/server" && break
    sleep 0.2
done
./Tools/TrailMenu/play.sh "127.0.0.1:$port" -PastureFeatures="$features" -WorldBrowserReview -RenderOffscreen -ForceRes -ResX=1600 -ResY=900 \
    -stdout -FullStdOutLogOutput "$@" >"$logs/client" 2>&1 &
client=$!
pids+=("$client")
for _ in $(seq 1 900); do
    if grep -aq "WorldBrowser review: done" "$logs/client"; then
        grep -a "WorldBrowser review: captured" "$logs/client" | sed 's/.*review: //'
        echo "Screenshots in Saved/Screenshots (WorldBrowser-*)."
        exit 0
    fi
    kill -0 "$client" 2>/dev/null || { echo "The client exited early; see $logs/client" >&2; exit 1; }
    sleep 0.2
done
echo "The review timed out; see $logs/client" >&2
exit 1
