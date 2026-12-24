#!/bin/sh
# From the workspace root. The temporary raw capture takes about 1 GiB.
set -eu
frames=$(mktemp -d)
trap 'rm -rf "$frames"' EXIT
mkdir -p build
blood build examples/sandbox_human -o build/sandbox_human
mode=${1:-motion}
case "$mode" in
    motion|physics|recovery|locomotion|terrain|response|jump|air|navigation|traversal|mantle|platforms|play) ;;
    *) echo 'usage: motion.sh [motion|physics|recovery|locomotion|terrain|response|jump|air|navigation|traversal|mantle|platforms|play]' >&2; exit 2 ;;
esac
flag=$mode
if [ "$mode" = play ]; then flag=play-demo; fi
preset=${2:-wobbly}
if [ "$mode" = motion ]; then
    build/sandbox_human --motion "$frames" "$preset"
else
    build/sandbox_human "--$flag" "$frames"
    preset=wobbly
fi
ffmpeg -loglevel error -y -f image2 -vcodec rawvideo -pixel_format rgba -video_size 768x512 \
    -framerate 48 -i "$frames/%d.rgba" -c:v libx264 -pix_fmt yuv420p -crf 16 \
    -movflags +faststart "build/$preset-$mode.mp4"
