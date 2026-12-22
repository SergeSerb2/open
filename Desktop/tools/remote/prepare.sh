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
# Recreate just the patch inputs from the pinned Git objects. Keep unchanged
# build inputs (including their mtimes) across Open revisions.
stage=$(mktemp -d "$PWD/climb/stage.XXXXXXXX")
trap 'rm -rf "$stage"' EXIT
paths=(chrome/VERSION)
while IFS= read -r path; do paths+=("$path"); done < <(
  sed -n 's|^--- a/||p' "$desktop"/patches/00*-p2-*.patch | sort -u
)
git -C src archive HEAD -- "${paths[@]}" | tar -xf - -C "$stage"
GIT_DIR="$PWD/src/.git" bash "$desktop/tools/apply-p2.sh" "$stage"
find "$stage" -name '*.orig' -delete
rsync -rc --exclude=/open/ "$stage/" src/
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
