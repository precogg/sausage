#!/bin/sh
# From the workspace root. The temporary raw capture takes about 1 GiB.
set -eu
frames=$(mktemp -d)
trap 'rm -rf "$frames"' EXIT
mkdir -p build
blood build examples/sandbox_human -o build/sandbox_human
build/sandbox_human --motion "$frames"
ffmpeg -loglevel error -y -f image2 -vcodec rawvideo -pixel_format rgba -video_size 768x512 \
    -framerate 48 -i "$frames/%d.rgba" -c:v libx264 -pix_fmt yuv420p -crf 16 \
    -movflags +faststart build/wobbly-motion.mp4
