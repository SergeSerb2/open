#!/bin/bash
# Run inside guard.py on the M5, from ~/Developer/open-desktop.
set -euo pipefail
desktop=${1:?path to a git archive of Desktop}
kit=$(cd "$(dirname "$0")" && pwd)
source "$desktop/VERSIONS"
test "$PWD" = /Users/serge/Developer/open-desktop
test "$OPEN_HEAVY_KIND" = exclusive
export DEPOT_TOOLS_UPDATE=0 GOMAXPROCS=2
unset SDKROOT CPATH LIBRARY_PATH
export PATH="$PWD/climb/tsrs:$PWD/depot_tools:/opt/homebrew/bin:$PATH"
if [[ ! -f climb/synced ]]; then
  bash "$kit/sync.sh" "$desktop"
  echo "$CHROMIUM_COMMIT" > climb/synced
fi
test "$(cat climb/synced)" = "$CHROMIUM_COMMIT"
test "$(git -C src rev-parse HEAD)" = "$CHROMIUM_COMMIT"
test "$(git -C depot_tools rev-parse HEAD)" = "$DEPOT_TOOLS_COMMIT"
if [[ ! -x climb/tsrs/tsrs ]]; then
  curl -fsSL https://registry.npmjs.org/@tsrs/darwin-arm64/-/darwin-arm64-7.1.0-beta.tsrs5.tgz -o climb/tsrs.tgz
  test "$(openssl dgst -sha512 -binary climb/tsrs.tgz | openssl base64 -A)" = 'wRLJq3IDZjdLrh+lsipipCfYPpFjNW/0zjeM9azNLjA33OWjOIxT2THiKExf7bjkbr6SGCrrjDR+ZZyXYz4Rjg=='
  mkdir -p climb/tsrs
  tar -xzf climb/tsrs.tgz -C climb/tsrs --strip-components=1
fi
tsrs --version
# The Open agent GN action builds a local, dependency-free Go executable.
if [[ ! -x climb/go/bin/go ]]; then
  curl -fsSL --retry 3 https://go.dev/dl/go1.27.5.darwin-arm64.tar.gz -o climb/go.tgz
  echo "fc3e42ad253316ca380b8c79650e5949a2070035240bcba14020400eef19d2b0  climb/go.tgz" | shasum -a 256 -c -
  tar -xzf climb/go.tgz -C climb go
fi
climb/go/bin/go version | grep 'go1.27.5 darwin/arm64'
# Pinned Bergamot WASM+SIMD translation engine (fetched by URL + SHA-256).
mkdir -p climb/translate-engine
if [[ ! -f climb/translate-engine/bergamot-translator-worker.js ]] || \
   ! printf '%s  %s\n' "$TRANSLATE_ENGINE_JS_SHA256" climb/translate-engine/bergamot-translator-worker.js | shasum -a 256 -c - >/dev/null 2>&1; then
  curl -fsSL --retry 3 "$TRANSLATE_ENGINE_JS_URL" -o climb/translate-engine/bergamot-translator-worker.js.tmp
  printf '%s  %s\n' "$TRANSLATE_ENGINE_JS_SHA256" climb/translate-engine/bergamot-translator-worker.js.tmp | shasum -a 256 -c -
  mv climb/translate-engine/bergamot-translator-worker.js.tmp climb/translate-engine/bergamot-translator-worker.js
fi
if [[ ! -f climb/translate-engine/bergamot-translator-worker.wasm ]] || \
   ! printf '%s  %s\n' "$TRANSLATE_ENGINE_WASM_SHA256" climb/translate-engine/bergamot-translator-worker.wasm | shasum -a 256 -c - >/dev/null 2>&1; then
  curl -fsSL --retry 3 "$TRANSLATE_ENGINE_WASM_URL" -o climb/translate-engine/bergamot-translator-worker.wasm.tmp
  printf '%s  %s\n' "$TRANSLATE_ENGINE_WASM_SHA256" climb/translate-engine/bergamot-translator-worker.wasm.tmp | shasum -a 256 -c -
  mv climb/translate-engine/bergamot-translator-worker.wasm.tmp climb/translate-engine/bergamot-translator-worker.wasm
fi
# Recreate just the patch inputs from the pinned Git objects. Keep unchanged
# build inputs (including their mtimes) across Open revisions.
stage=$(mktemp -d "$PWD/climb/stage.XXXXXXXX")
trap 'rm -rf "$stage"' EXIT
export LC_ALL=C
patch_paths() {
  sed -n -e 's|^--- a/||p' -e 's|^+++ b/||p' "$@" | sort -u
}
# A removed patch can leave edits behind outside src/open. Include the
# previous patch set in the restore, even after an interrupted copy.
if [[ ! -f climb/patch-paths ]]; then
  {
    patch_paths climb/*/Desktop/patches/[0-9]*-p2-*.patch
    for rust in climb/*/Desktop/patches/adblock-rust.patch.gz; do
      [[ ! -f "$rust" ]] || gzip -dc "$rust"
    done | patch_paths
  } | sort -u > climb/patch-paths.tmp
  mv climb/patch-paths.tmp climb/patch-paths
fi
{
  patch_paths "$desktop"/patches/[0-9]*-p2-*.patch
  gzip -dc "$desktop/patches/adblock-rust.patch.gz" | patch_paths
} | sort -u > "$desktop/../patch-paths"
sort -u climb/patch-paths "$desktop/../patch-paths" > climb/patch-paths.tmp
if grep -Ev "^[A-Za-z0-9_][A-Za-z0-9_./+-]*$" climb/patch-paths.tmp || grep -F ".." climb/patch-paths.tmp; then
  echo "invalid Chromium patch path" >&2
  exit 1
fi
paths=(chrome/VERSION)
while IFS= read -r path; do paths+=("$path"); done < climb/patch-paths.tmp
git -C src ls-files -- "${paths[@]}" > "$desktop/../base-paths"
grep -Fxq chrome/VERSION "$desktop/../base-paths"
paths=()
while IFS= read -r path; do paths+=("$path"); done < "$desktop/../base-paths"
git -C src archive HEAD -- "${paths[@]}" | tar -xf - -C "$stage"
GIT_DIR="$PWD/src/.git" OPEN_TRANSLATE_ENGINE_DIR="$PWD/climb/translate-engine" bash "$desktop/tools/apply-p2.sh" "$stage"
find "$stage" -name '*.orig' -delete
mv climb/patch-paths.tmp climb/patch-paths
while IFS= read -r path; do
  if [[ ! -f "$stage/$path" ]]; then rm -f "src/$path"; fi
done < climb/patch-paths
rsync -rc --exclude=/open/ "$stage/" src/
cp "$desktop/../patch-paths" climb/patch-paths.tmp
mv climb/patch-paths.tmp climb/patch-paths
mkdir -p src/open
rsync -rc --delete "$stage/open/" src/open/
cd src
clang=third_party/llvm-build/Release+Asserts/bin/clang
"$clang" --version | grep -F '87a9299d'
"$clang" -### -target arm64-apple-macos -c -x objective-c++ /dev/null 2>&1 | grep -F '"-target-linker-version" "1249"'
cfg=buildtools/reclient_cfgs/chromium-browser-clang
mkdir -p "$cfg" out/Open
rsync -rcp "$kit"/{clang_remote_wrapper,rewrapper_mac.cfg} "$cfg/"
rsync -c "$kit/args.gn" out/Open/args.gn
gn gen --fail-on-unused-args --threads=3 out/Open
test -d out/Open/sdk/xcode_links/MacOSX27.2.sdk
if [[ -f "$kit/shared-m5" ]]; then
  /opt/homebrew/bin/python3 "$kit/shared.py" prepare
fi
