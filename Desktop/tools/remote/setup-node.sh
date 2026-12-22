#!/bin/bash
# E3 node setup: NativeLink + Chromium's pinned Linux clang (same revision as the M5 tree).
set -euo pipefail
NL_VER=1.8.3
NL_SHA=1a6596c96f059d4e99f7352164321e1f1cdff435275667ad8489e83f7e2977c5
CL_OBJ=Linux_x64/clang-llvmorg-24-init-22876-g87a9299d-2.tar.xz
CL_SHA=d678aaa385dd23b077984713cf97ad08361b7751d8bb5a0e6ee12bd8caa58745
sudo mkdir -p /opt/e3 /opt/cr-clang
sudo chown user:user /opt/e3 /opt/cr-clang
cd /opt/e3
if [ ! -x /opt/e3/nativelink ]; then
  curl -fsSL -o nl.tgz "https://github.com/TraceMachina/nativelink/releases/download/v${NL_VER}/nativelink-${NL_VER}-x86_64-unknown-linux-musl.tar.gz"
  echo "$NL_SHA  nl.tgz" | sha256sum -c -
  mkdir -p nlx && tar -xzf nl.tgz -C nlx && find nlx -type f -name nativelink -exec cp {} /opt/e3/nativelink \; && chmod +x /opt/e3/nativelink && rm -rf nl.tgz nlx
fi
if [[ ${1:-} == scheduler ]]; then exit 0; fi
if [ ! -x /opt/cr-clang/bin/clang ]; then
  curl -fsSL -o cl.txz "https://commondatastorage.googleapis.com/chromium-browser-clang/${CL_OBJ}"
  echo "$CL_SHA  cl.txz" | sha256sum -c -
  tar -xJf cl.txz -C /opt/cr-clang && rm cl.txz
fi
/opt/e3/nativelink --version
/opt/cr-clang/bin/clang --version | head -1
test "$(cat /opt/cr-clang/cr_build_revision)" = "llvmorg-24-init-22876-g87a9299d-2"
