#!/bin/bash
# film.sh <work folder> [film|film-plain|tall|short] [render.mjs options]: one cut with its music.
# Two processes: one draws the inside and then the end, the other one the middle.
# Frames that exist are kept, so a run that was stopped goes on where it was.
set -e
here=$(dirname "$(realpath "$0")")/.. work=$1 cut=${2:-film}; shift; [ $# -gt 0 ] && shift
mkdir -p "$work"
render() { nice -n 15 node "$here/tools/render.mjs" "$work/pictures" "$work/frames" --cut "$cut" --frames "$@"; }
[ -d "$work/pictures" ] || node "$here/windows/build.mjs" "$work/pictures"
out=420; [ "$cut" = short ] && out=75
all=$(node --input-type=module -e "import {cuts} from '$(realpath "$here")/timeline.ts'; console.log(cuts['$cut'].bars * 60)") half=$((out + (all - out) * 54 / 100))
{ render 0-$((out - 1)) "$@"; render $half-99999 "$@"; } & one=$!
render $out-$((half - 1)) "$@" & two=$!
score=score; [ "$cut" = short ] && score=short
[ "$cut" = short ] && export LEVEL=.80   # as loud as the film
nice -n 15 node "$here/music/$score.mjs" "$work/music.wav" "$cut"
wait $one; wait $two
kind=jpg; [ -f "$work/frames/00000.png" ] && kind=png
nice -n 15 ffmpeg -v error -y -framerate 24 -i "$work/frames/%05d.$kind" -i "$work/music.wav" -threads 2 -c:v libx264 -preset slow -crf 17 -pix_fmt yuv420p \
  -colorspace bt709 -color_primaries bt709 -color_trc bt709 -c:a aac -b:a 256k -shortest -movflags +faststart "$work/film.mp4"
