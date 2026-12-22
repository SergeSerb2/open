#!/bin/sh
# Screenshot of a local page. shot.sh <page.html[?query]> <out.png> <width> <height> [scale]
CHROME=${CHROME:-$HOME/.cache/open-desktop/cft/160.0.8195.19/chrome-linux-arm64/chrome}
D=$(mktemp -d)
"$CHROME" --headless=new --no-sandbox --disable-gpu --hide-scrollbars --allow-file-access-from-files \
  --force-color-profile=srgb --user-data-dir="$D" --window-size="$3,$4" --force-device-scale-factor="${5:-1}" \
  --virtual-time-budget="${BUDGET:-3000}" --run-all-compositor-stages-before-draw --screenshot="$2" "$1" >/dev/null 2>&1
rm -rf "$D"
test -s "$2"
