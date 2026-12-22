#!/bin/bash
# Run on one fresh large sandbox. The coordinator keeps the verified export.
set -euo pipefail
source "$HOME/e3/VERSIONS"
sudo mkdir -p /opt/e3
sudo chown user:user /opt/e3
cd /opt/e3
git clone --depth 1 --single-branch --branch "$CHROMIUM_TAG" https://chromium.googlesource.com/chromium/src.git src
test "$(git -C src rev-parse HEAD)" = "$CHROMIUM_COMMIT"
mkdir export
tar -C src/.git -cf - shallow objects/pack | zstd -1 -T1 -o export/chromium.tar.zst
(cd export && sha256sum chromium.tar.zst > manifest)
git clone -q --depth 1 https://chromium.googlesource.com/chromium/tools/depot_tools.git depot_tools
git -C depot_tools fetch -q --depth 1 origin "$DEPOT_TOOLS_COMMIT"
git -C depot_tools checkout -q --detach "$DEPOT_TOOLS_COMMIT"
bash ~/e3/boat-deps.sh
bash ~/e3/export.sh
bash ~/e3/seed-inputs.sh
# NativeLink's stock 64 KiB batch size throttles uploads across the tunnel.
git clone -q --depth 1 --branch v1.8.3 https://github.com/TraceMachina/nativelink.git nativelink-src
cd nativelink-src
test "$(git rev-parse HEAD)" = bd336137d794a6a4e7ac32e561ab55e2d7e70ff3
sed -i 's/^const MAX_BATCH_TOTAL_SIZE: i64 = 64 \* 1024;/const MAX_BATCH_TOTAL_SIZE: i64 = 4 * 1024 * 1024;/' nativelink-service/src/capabilities_server.rs
grep '^const MAX_BATCH_TOTAL_SIZE: i64 = 4 ' nativelink-service/src/capabilities_server.rs
export RUSTUP_HOME=/usr/local/rustup CARGO_HOME=/usr/local/cargo
export PATH=$CARGO_HOME/bin:$PATH
cargo build --release --bin nativelink -j5
cp target/release/nativelink ../export/nativelink-batch4m
cd ../export
sha256sum sources.zst nativelink-batch4m > scheduler.sha256
