#!/bin/bash
# Apply once to a clean pinned Chromium src. Recopy open/ for later UI edits.
set -euo pipefail
desktop=$(cd "$(dirname "$0")/.." && pwd)
source "$desktop/VERSIONS"
cd "${1:?usage: apply-p2.sh /path/to/chromium/src}"
version=$(awk -F= '{v=v sep $2; sep="."} END{print v}' chrome/VERSION)
if [[ "$version" != "$CHROMIUM_TAG" ]]; then
  echo "Expected Chromium $CHROMIUM_TAG, found $version" >&2
  exit 1
fi
for diff in "$desktop"/patches/00*-p2-*.patch; do
  patch -p1 -F0 -t -N < "$diff"
done
mkdir -p open/webui
cp -R "$desktop/src/open/." open/
printf 'inline constexpr char kChromiumRevision[] = "%s";\n' "$(git rev-parse HEAD)" > open/chromium_revision.h
cp "$desktop/webui/prototype/"{compile.py,overlay.css,overlay.html} open/webui/
cp "$desktop/webui/sidebar/"{BUILD.gn,sidebar.html,sidebar.css,tokens.css,sidebar.ts,model.ts,render.ts,folder-icon.ts} open/webui/
