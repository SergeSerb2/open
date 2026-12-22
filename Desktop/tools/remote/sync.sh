#!/bin/bash
set -euo pipefail
root=$HOME/Developer/open-desktop
cd "$root"
source "$1/VERSIONS"
test "$(git -C depot_tools rev-parse HEAD)" = "$DEPOT_TOOLS_COMMIT"
mkdir -p home tmp cache
export HOME="$root/home" TMPDIR="$root/tmp/" XDG_CACHE_HOME="$root/cache" CIPD_CACHE_DIR="$root/cache/cipd"
export PATH="$root/depot_tools:/usr/bin:/bin:/usr/sbin:/sbin"
export DEPOT_TOOLS_UPDATE=0 GIT_TERMINAL_PROMPT=0 GCLIENT_JOBS=2 GOMAXPROCS=2
export GIT_CONFIG_COUNT=5 GIT_CONFIG_KEY_0=pack.threads GIT_CONFIG_VALUE_0=2 GIT_CONFIG_KEY_1=checkout.workers GIT_CONFIG_VALUE_1=1
export GIT_CONFIG_KEY_2=pack.windowMemory GIT_CONFIG_VALUE_2=16m
export GIT_CONFIG_KEY_3=core.deltaBaseCacheLimit GIT_CONFIG_VALUE_3=16m
export GIT_CONFIG_KEY_4=core.packedGitLimit GIT_CONFIG_VALUE_4=64m
if [[ ! -d src && -f "$1/../boat-pack" ]]; then
  # Fetch the compressed depth-one pack through the private SSH reverse
  # tunnel. Only Git objects and the shallow boundary cross from Linux.
  url=http://127.0.0.1:51029
  until curl -fsS --max-time 10 "$url/manifest" -o climb/manifest; do sleep 10; done
  curl -fsS --retry 4 "$url/chromium.tar.zst" -o climb/chromium.tar.zst
  (cd climb && shasum -a 256 -c manifest)
  stage=$(mktemp -d "$PWD/climb/checkout.XXXXXXXX")
  git init -q "$stage"
  /opt/homebrew/bin/zstd -dc climb/chromium.tar.zst | tar -xf - -C "$stage/.git" shallow objects/pack
  test "$(cat "$stage/.git/shallow")" = "$CHROMIUM_COMMIT"
  git -C "$stage" remote add origin https://chromium.googlesource.com/chromium/src.git
  git -C "$stage" checkout --detach "$CHROMIUM_COMMIT"
  git -C "$stage" tag "$CHROMIUM_TAG" "$CHROMIUM_COMMIT"
  mv "$stage" src
  rm climb/chromium.tar.zst
elif [[ ! -d src ]]; then
  git clone --progress --depth 1 --single-branch --branch "$CHROMIUM_TAG" https://chromium.googlesource.com/chromium/src.git src
fi
test "$(git -C src rev-parse HEAD)" = "$CHROMIUM_COMMIT"
test "$(git -C src rev-parse --is-shallow-repository)" = true
gclient sync --jobs=2 --no-history --nohooks --revision "src@$CHROMIUM_COMMIT"
test "$(git -C src rev-parse HEAD)" = "$CHROMIUM_COMMIT"
gclient runhooks --jobs=1
