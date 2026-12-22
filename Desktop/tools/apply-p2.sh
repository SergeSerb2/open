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
for diff in "$desktop"/patches/[0-9]*-p2-*.patch; do
  patch -p1 -F0 -t -N < "$diff"
done
mkdir -p open/webui
cp -R "$desktop/src/open/." open/
printf 'inline constexpr char kChromiumRevision[] = "%s";\n' "$(git rev-parse HEAD)" > open/chromium_revision.h
printf 'inline constexpr char kOpenDesktopVersion[] = "%s";\n' "$OPEN_DESKTOP_VERSION" >> open/chromium_revision.h
cp "$desktop/webui/prototype/compile.py" open/webui/
cp "$desktop/webui/sidebar/"{BUILD.gn,page.html,page.ts,page.css,panels.html,panels.css,panels.ts,overlay.html,overlay.ts,sidebar.html,sidebar.css,tokens.css} open/webui/
mkdir -p open/webui/sidebar open/webui/overlays/{compact,menu,toast,urlbar}
cp "$desktop/webui/sidebar/"{sidebar,calendar,media,model,render,folder-icon,space-pager}.ts open/webui/sidebar/
cp "$desktop/webui/overlays/surface.ts" open/webui/overlays/
for name in compact toast urlbar; do
  cp "$desktop/webui/overlays/$name/"{main.ts,model.ts,render.ts,"$name.css"} "open/webui/overlays/$name/"
done
cp "$desktop/webui/overlays/menu/"{main.ts,menu.css,menu.html} open/webui/overlays/menu/
cp "$desktop/webui/overlays/urlbar/urlbar.html" open/webui/overlays/urlbar/
cp "$desktop/webui/overlays/toast/toast.html" open/webui/overlays/toast/
mkdir -p open/webui/overlays/site
cp "$desktop/webui/overlays/site/"{main.ts,editor.ts,controls.ts,site.css,site.html} open/webui/overlays/site/
mkdir -p open/webui/panels
cp "$desktop/webui/panels/"{BUILD.gn,common.ts,icons.ts,library.html,library.css,library.ts,settings.html,settings.css,settings.ts} open/webui/panels/
