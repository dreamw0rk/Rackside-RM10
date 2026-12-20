#!/bin/sh
# Build matched binary triplets. The top-level picture remains the global lock.
set -eu
lab=$(cd "$(dirname "$0")" && pwd)
dest=${1:?destination dvbm directory}
for size in 1920x1080 1920x1200 2560x1440 2304x1440; do
    folder="$dest/$size"
    if [ "$size" = 2304x1440 ]; then folder=$dest; fi
    mkdir -p "$folder"
    export RM10_SIZE=$size
    RM10_PROBE=isp-source sh "$lab/build-line-probe.sh" "$folder/isp-source"
    RM10_PROBE=online-probe sh "$lab/build-line-probe.sh" "$folder/synth"
    RM10_PROBE=picture-probe RM10_HEVC_ADAPTIVE=1 RM10_HEVC_REUSE=1 RM10_HEVC_SCHEDULE=1 \
        RM10_BLOCK422=1 RM10_CPU422="${RM10_CPU422:-1}" sh "$lab/build-line-probe.sh" "$folder/picture"
done
if [ "${RM10_CPU422:-1}" = 1 ]; then
    cp "$RM10_X265/COPYING.x265" "$dest/COPYING.x265"
fi
