#!/bin/bash
set -euo pipefail
cd /opt/e3
(cd src && find . -name .git -prune -o -type f \( -name '*.cc' -o -name '*.cpp' -o -name '*.c' -o -name '*.m' -o -name '*.mm' -o -name '*.h' -o -name '*.hpp' -o -name '*.inc' -o -name '*.inl' \) -print0) > src-inputs
tar -C src --null -T src-inputs -cf - | zstd -T2 -2 -o export/sources.zst
(cd export && sha256sum sources.zst > sources.sha256)
echo "seed ready"
