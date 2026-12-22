#!/bin/sh
# PNG files of every size from the SVG drawings. export-png.sh <out dir>
HERE=$(cd "$(dirname "$0")/.." && pwd)
CHROME=${CHROME:-$HOME/.cache/open-desktop/cft/160.0.8195.19/chrome-linux-arm64/chrome}
mkdir -p "$1"
one() {
  D=$(mktemp -d)
  # A window has a smallest size, so the page is one tile wide and the picture is cut by --window-size.
  "$CHROME" --headless=new --no-sandbox --disable-gpu --hide-scrollbars --force-color-profile=srgb --default-background-color=00000000 \
    --user-data-dir="$D" --window-size="$3,$3" --screenshot="$2" "file://$1" >/dev/null 2>&1
  rm -rf "$D"
}
n=0
for f in "$HERE"/svg/*/icon-*.svg; do
  s=${f##*-}; s=${s%.svg}; k=$(basename "$(dirname "$f")")
  one "$f" "$1/$k-$s.png" "$s" & n=$((n+1)); [ $((n%5)) = 0 ] && wait
done
wait
