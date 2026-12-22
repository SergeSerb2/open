#!/bin/bash
# Cache the shallow Mac checkout separately from the root Git pack.
set -euo pipefail
source ~/e3/VERSIONS
test "$(git -C src rev-parse HEAD)" = "$CHROMIUM_COMMIT"
test "$(git -C src rev-parse --is-shallow-repository)" = true
test -f src/build/config/gclient_args.gni
test -f .gclient_entries
mkdir -p export
# Each part can be transferred and checked independently, even after a pause.
tar --exclude=src/.git/objects/pack -cf - .gclient_entries .gcs_entries src |
  zstd -T4 -2 | split -b 128M -d -a 4 - export/mac.part.
(cd export && sha256sum mac.part.* > mac.sha256)
echo "Exported $CHROMIUM_COMMIT"
