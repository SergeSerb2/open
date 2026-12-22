#!/bin/bash
# Builds the Zen reader for this host: build.sh OUTPUT [extra g++ flags]
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
src=$(cd "$here/../../../src" && pwd)
out=$1; shift
include=$(mktemp -d)
trap 'rm -rf "$include"' EXIT
# Each Chromium header that the product files name becomes the shim.
grep -hoE '#include "(base|sql|url)/[^"]+"' "$src"/open/{moz_lz4,zen_profile,sidebar_file}.{h,cc} |
  cut -d'"' -f2 | sort -u | while read -r header; do
  mkdir -p "$include/$(dirname "$header")"
  echo "#include \"$here/shim.h\"" > "$include/$header"
done
g++ -std=c++23 -Wall -Wno-sign-compare "$@" -I"$include" -I"$src" \
  "$here/main.cc" "$src/open/moz_lz4.cc" "$src/open/zen_profile.cc" \
  -l:libsqlite3.so.0 -o "$out"
