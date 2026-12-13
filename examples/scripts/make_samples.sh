#!/usr/bin/env bash
# Generates small Annex-B test streams for the FluxRTC examples using FFmpeg.
#   ./examples/scripts/make_samples.sh [output-dir]
# Produces: sample.h264 and sample.h265 (10 s, 1280x720 @30 fps, IDR every 2 s, with AUD + SEI)
set -euo pipefail

OUT_DIR="${1:-$(dirname "$0")/../media}"
mkdir -p "$OUT_DIR"
FFMPEG="${FFMPEG:-ffmpeg}"

common=(-hide_banner -loglevel error -y -f lavfi -i "testsrc2=size=1280x720:rate=30" -t 10 -pix_fmt yuv420p)

"$FFMPEG" "${common[@]}" -c:v libx264 -profile:v baseline -preset veryfast -tune zerolatency -b:v 2M -maxrate 2M -bufsize 1M \
    -g 60 -bf 0 -x264-params "aud=1:repeat-headers=1" -bsf:v h264_mp4toannexb -f h264 "$OUT_DIR/sample.h264"

"$FFMPEG" "${common[@]}" -c:v libx265 -preset veryfast -tune zerolatency -b:v 2M -maxrate 2M -bufsize 1M \
    -x265-params "keyint=60:min-keyint=60:bframes=0:aud=1:repeat-headers=1:log-level=error" -f hevc "$OUT_DIR/sample.h265"

ls -l "$OUT_DIR"/sample.h26?
