#!/bin/bash
# Time one input change in the private Git archive and its Chromium overlay.
set -euo pipefail
test "$OPEN_HEAVY_KIND" = exclusive
kit=$(cd "$(dirname "$0")" && pwd)
desktop=$kit/../Desktop
test -x src/out/Open/Chromium.app/Contents/MacOS/Chromium
case "$1" in
  cpp)
    input=$desktop/src/open/sidebar_ui.cc
    overlay=src/open/sidebar_ui.cc
    ;;
  webui)
    input=$desktop/webui/sidebar/page.ts
    overlay=src/open/webui/page.ts
    ;;
  *) exit 2 ;;
esac
cmp "$input" "$overlay"
stat -f 'before %m %N' "$input" "$overlay"
touch "$input"
touch -r "$input" "$overlay"
stat -f 'after %m %N' "$input" "$overlay"
exec /usr/bin/time -p bash "$kit/compile.sh" build "$2"
