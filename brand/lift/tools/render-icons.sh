#!/bin/sh
# Render the .icon bundles with Apple's ictool on a Mac. render-icons.sh <ssh host> <out dir>
# Writes <out>/<key>-<Rendition>-<px>.png
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
R=/tmp/open-lift-icons
ssh "$1" "rm -rf $R; mkdir -p $R/out"
(cd "$HERE/icons" && tar cf - ./*.icon) | ssh "$1" "tar xf - -C $R"
ssh "$1" "cd $R && T='/Applications/Xcode.app/Contents/Applications/Icon Composer.app/Contents/Executables/ictool'
for i in *.icon; do k=\${i#Open-}; k=\${k%.icon}
  for r in Default Dark ClearLight ClearDark TintedLight TintedDark; do
    \"\$T\" \$i --export-image --output-file out/\$k-\$r-1024.png --platform macOS --rendition \$r --width 1024 --height 1024 --scale 1 >/dev/null || echo fail \$k \$r
  done
  for n in 16 32 64 128 256 512; do
    \"\$T\" \$i --export-image --output-file out/\$k-Default-\$n.png --platform macOS --rendition Default --width \$n --height \$n --scale 1 >/dev/null
  done
done"
mkdir -p "$2"
ssh "$1" "cd $R/out && tar cf - *.png" | tar xf - -C "$2"
ssh "$1" "rm -rf $R"
