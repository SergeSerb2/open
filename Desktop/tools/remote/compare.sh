#!/bin/bash
# Replay the exact Ninja commands, one at a time under a separate ticket.
set -euo pipefail
test "$OPEN_HEAVY_KIND" = exclusive
unset SDKROOT CPATH LIBRARY_PATH
log=$PWD/${1:?proof directory}
kit=$(cd "$(dirname "$0")" && pwd)
cd src/out/Open
if [[ -f "$kit/local.sha256" ]]; then
  awk '{print $2}' "$kit/local.sha256" | cmp - "$log/objects"
  exec /usr/bin/shasum -a 256 -c "$kit/local.sha256"
fi
while read -r obj; do
  cmd=$(awk -v o="$obj" '{for (i=1;i<NF;i++) if ($i=="-o" && $(i+1)==o) print}' "$log/commands")
  [[ "$cmd" != *$'\n'* ]]
  [[ "$cmd" == ../../third_party/llvm-build/Release+Asserts/bin/clang++\ * ]]
  [[ "$cmd" == *" -o $obj"* ]]
  # Keep the original output name, working directory and response flags.
  cp "$obj" "$log/$(basename "$obj").remote"
  /bin/sh -ec "$cmd"
  cmp "$obj" "$log/$(basename "$obj").remote"
  shasum -a 256 "$obj" "$log/$(basename "$obj").remote"
done < "$log/objects"
