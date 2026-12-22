#!/bin/bash
set -euo pipefail
root=$HOME/Developer/open-desktop
kit=$(cd "$(dirname "$0")" && pwd)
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
if [[ ! -d src ]]; then
  test -f "$1/../boat-pack"
  port=$(cat "$1/../boat-pack")
  (cd climb && /opt/homebrew/bin/python3 -u "$kit/fetch.py" "$port")
  stage=$(mktemp -d "$PWD/climb/checkout.XXXXXXXX")
  trap 'rm -rf "$stage"' EXIT
  (cd climb && awk '{print $2}' mac.sha256 | xargs cat) |
    /opt/homebrew/bin/zstd -dc | tar -xf - -C "$stage"
  /opt/homebrew/bin/zstd -dc climb/chromium.tar.zst |
    tar -xf - -C "$stage/src/.git" shallow objects/pack
  test "$(cat "$stage/src/.git/shallow")" = "$CHROMIUM_COMMIT"
  test "$(git -C "$stage/src" rev-parse HEAD)" = "$CHROMIUM_COMMIT"
  git -C "$stage/src" cat-file -e "HEAD^{tree}"
  git -C "$stage/src" config core.ignorecase true
  git -C "$stage/src" config core.precomposeunicode true
  mv "$stage"/.gclient_entries "$stage"/.gcs_entries .
  mv "$stage/src" src
  (cd climb && awk '{print $2}' mac.sha256 | xargs rm && rm chromium.tar.zst)
fi
test "$(git -C src rev-parse HEAD)" = "$CHROMIUM_COMMIT"
test "$(git -C src rev-parse --is-shallow-repository)" = true
gclient runhooks --jobs=1
