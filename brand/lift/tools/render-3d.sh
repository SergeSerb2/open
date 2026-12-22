#!/bin/sh
# Render the three objects on a Mac with Blender. render-3d.sh <ssh host> <out dir> [res] [spp] [shots]
set -e
HERE=$(cd "$(dirname "$0")/../.." && pwd)
R=/tmp/open-lift-3d
ssh "$1" "mkdir -p $R"
(cd "$HERE" && tar cf - concepts/lib lift/mark3d.py lift/marks.py) | ssh "$1" "tar xf - -C $R"
mkdir -p "$2"
for k in ${5:-gores wayout flyaway}; do
  ssh "$1" "cd $R && nice ~/Applications/Blender.app/Contents/MacOS/Blender -b --factory-startup -P lift/mark3d.py -- --shot $k --res ${3:-450x450} --spp ${4:-32} --out $R/$k.png 2>&1 | grep -E 'STILL|Error|error|line ' || true; cat $R/$k.png" > "$2/3d-$k.tmp"
  python3 - "$2/3d-$k" <<'P'
import sys
b = open(sys.argv[1] + '.tmp', 'rb').read()
i = b.index(b'\x89PNG')
print(b[:i].decode().strip())
open(sys.argv[1] + '.png', 'wb').write(b[i:])
P
  rm "$2/3d-$k.tmp"
done
