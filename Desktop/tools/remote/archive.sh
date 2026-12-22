#!/bin/bash
# Run under the exclusive M5 watchdog, after verifying the app.
set -euo pipefail
test "$OPEN_HEAVY_KIND" = exclusive
run=$(cd "$(dirname "$0")/.." && pwd)
test -x src/out/Open/Chromium.app/Contents/MacOS/Chromium
/usr/bin/tar -cf "$run/m1.tar" src/out/Open/Chromium.app -C "$run" \
  Desktop/VERSIONS Desktop/tests/e2e/backend_open.py Desktop/tests/e2e/protocol.py \
  kit/verify-app.py codec.mp4
(cd "$run" && shasum -a 256 m1.tar > m1.sha256)
