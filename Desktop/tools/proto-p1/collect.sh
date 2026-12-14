#!/usr/bin/env bash
# Reproduce the measured tag on Ubuntu 24.04 arm64. Run from the repository root.
set -euo pipefail
tools=Desktop/tools/proto-p1
export OUT="${OUT:-.re/proto-p1/final}"
cache=$HOME/.cache/open-desktop/cft/160.0.8195.19
export CFT="$cache/chrome-linux-arm64/chrome"
mkdir -p "$cache"
if [[ ! -e "$CFT" ]]; then
  archive=$cache/chrome-linux-arm64.zip
  curl -fsSL --retry 3 -o "$archive" \
    https://storage.googleapis.com/chrome-for-testing-public/160.0.8195.19/linux-arm64/chrome-linux-arm64.zip
  echo "ec3473850f295bdb38f8452a9e98d2e0ec270f2344791545d8e3ad9228248b30  $archive" | sha256sum -c -
  /usr/bin/python3 - "$archive" "$cache" <<'PY'
from pathlib import Path
import sys
from zipfile import ZipFile

with ZipFile(sys.argv[1]) as archive:
    for entry in archive.infolist():
        path = Path(archive.extract(entry, sys.argv[2]))
        if (entry.external_attr >> 16) & 0o111:
            path.chmod(0o755)
PY
fi
"$CFT" --version | grep -F '160.0.8195.19'
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
export PYTHONPATH=$work/py PYTHONDONTWRITEBYTECODE=1
uv pip install --no-cache --target "$PYTHONPATH" --python /usr/bin/python3 \
  websocket-client==1.9.2 pillow==13.0.0 python-xlib==0.33
export REGISTRY=/usr/libexec/at-spi2-registryd
if [[ ! -x "$REGISTRY" ]]; then
  curl -fsSL --retry 3 -o "$work/spi.deb" \
    https://ports.ubuntu.com/ubuntu-ports/pool/main/a/at-spi2-core/at-spi2-core_2.52.0-1build1_arm64.deb
  echo "7ba62c0df9d56b1f196ba8483f7062eded873e286a4ce249586d7258ccab489a  $work/spi.deb" | sha256sum -c -
  dpkg-deb -x "$work/spi.deb" "$work/spi"
  export REGISTRY="$work/spi$REGISTRY"
fi
/usr/bin/python3 -u "$tools/run.py" "$@"
if [[ -z ${MODES:-} ]]; then
  /usr/bin/python3 "$tools/results.py" "$@"
fi
