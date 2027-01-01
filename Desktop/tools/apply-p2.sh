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
# The pinned Rust sources are large and have their own zero-fuzz patch.
gzip -dc "$desktop/patches/adblock-rust.patch.gz" | patch -s -p1 -F0 -t -N
mkdir -p open/webui
cp -R "$desktop/src/open/." open/
printf 'inline constexpr char kChromiumRevision[] = "%s";\n' "$(git rev-parse HEAD)" > open/chromium_revision.h
printf 'inline constexpr char kOpenDesktopVersion[] = "%s";\n' "$OPEN_DESKTOP_VERSION" >> open/chromium_revision.h
mkdir -p open/translate
printf 'inline constexpr char kTranslateModelBaseUrl[] = "%s";\n' "${OPEN_TRANSLATE_MODEL_BASE_URL:-}" > open/translate/build_config.h
printf 'inline constexpr char kTranslateManifestPublicKey[] = "%s";\n' "${OPEN_TRANSLATE_MANIFEST_PUBLIC_KEY:-}" >> open/translate/build_config.h
printf 'inline constexpr unsigned long long kTranslateManifestMinSerial = %sULL;\n' "${OPEN_TRANSLATE_MANIFEST_MIN_SERIAL:-1}" >> open/translate/build_config.h
cp "$desktop/webui/prototype/compile.py" open/webui/
cp "$desktop/webui/sidebar/"{BUILD.gn,tsconfig_base.json,page.html,page.ts,page.css,panels.html,panels.css,panels.ts,overlay.html,overlay.ts,sidebar.html,sidebar.css,tokens.css,mark.png} open/webui/
mkdir -p open/webui/sidebar open/webui/overlays/{toast,urlbar}
cp "$desktop/webui/sidebar/"{sidebar,calendar,cloths,media,model,render,reveal,favicon,folder-icon,space-pager,drag-layout,drag}.ts open/webui/sidebar/
cp "$desktop/webui/overlays/"{elements,surface}.ts open/webui/overlays/
mkdir -p open/webui/lift open/webui/welcome
cp "$desktop/webui/lift/"*.ts open/webui/lift/
cp "$desktop/webui/welcome/"*.{ts,css,jpg} open/webui/welcome/
mkdir -p open/webui/pages
cp "$desktop/webui/pages/"*.{ts,css,html,jpg} open/webui/pages/
cp "$desktop/site/content/releases.json" open/webui/pages/
for name in toast urlbar; do
  cp "$desktop/webui/overlays/$name/"{main.ts,model.ts,render.ts,"$name.css"} "open/webui/overlays/$name/"
done
cp "$desktop/webui/overlays/urlbar/urlbar.html" open/webui/overlays/urlbar/
cp "$desktop/webui/overlays/toast/toast.html" open/webui/overlays/toast/
mkdir -p open/webui/overlays/site
cp "$desktop/webui/overlays/site/"{main.ts,editor.ts,controls.ts,site.css,site.html} open/webui/overlays/site/
mkdir -p open/webui/overlays/space-color
cp "$desktop/webui/overlays/space-color/"{field.ts,model.ts,render.ts,main.ts,space-color.css,space-color.html} open/webui/overlays/space-color/
mkdir -p open/webui/panels
cp "$desktop/webui/panels/"{BUILD.gn,archive.ts,common.ts,icons.ts,library.html,library.css,library.ts,settings.html,settings.css,settings.ts} open/webui/panels/
mkdir -p open/webui/translate
cp "$desktop/webui/translate/page.ts" open/webui/translate/
mkdir -p open/webui/translate_engine/vendor
cp "$desktop/webui/translate_engine/"{BUILD.gn,index.html,main.ts,engine.ts,worker.ts} open/webui/translate_engine/
if [[ -n "${OPEN_TRANSLATE_ENGINE_DIR:-}" ]]; then
  cp "$OPEN_TRANSLATE_ENGINE_DIR/bergamot-translator-worker.js" open/webui/translate_engine/vendor/
  cp "$OPEN_TRANSLATE_ENGINE_DIR/bergamot-translator-worker.wasm" open/webui/translate_engine/vendor/
fi
mkdir -p open/webui/panels/overlays/translate
cp "$desktop/webui/overlays/translate/"{main.ts,model.ts,render.ts,translate.css,translate.html} open/webui/panels/overlays/translate/
