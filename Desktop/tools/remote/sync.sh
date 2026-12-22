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
export GIT_CONFIG_COUNT=2 GIT_CONFIG_KEY_0=pack.threads GIT_CONFIG_VALUE_0=2 GIT_CONFIG_KEY_1=checkout.workers GIT_CONFIG_VALUE_1=1
if [[ ! -d src ]]; then
  git clone --progress --depth 1 --single-branch --branch "$CHROMIUM_TAG" https://chromium.googlesource.com/chromium/src.git src
fi
test "$(git -C src rev-parse HEAD)" = "$CHROMIUM_COMMIT"
test "$(git -C src rev-parse --is-shallow-repository)" = true
gclient sync --jobs=2 --no-history --nohooks --revision "src@$CHROMIUM_COMMIT"
test "$(git -C src rev-parse HEAD)" = "$CHROMIUM_COMMIT"
gclient runhooks --jobs=1
