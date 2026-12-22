#!/bin/bash
# Run in /opt/e3 on a fresh Linux machine with pinned src and depot_tools.
set -euo pipefail
source ~/e3/VERSIONS
test "$(git -C src rev-parse HEAD)" = "$CHROMIUM_COMMIT"
test "$(git -C depot_tools rev-parse HEAD)" = "$DEPOT_TOOLS_COMMIT"
export PATH="$PWD/depot_tools:$PATH" DEPOT_TOOLS_UPDATE=0 GIT_TERMINAL_PROMPT=0
cat > .gclient <<'CONFIG'
solutions = [{
  "name": "src",
  "url": "https://chromium.googlesource.com/chromium/src.git",
  "managed": False,
  "custom_deps": {},
  "custom_vars": {"host_os": "mac", "host_cpu": "arm64", "checkout_src_internal": False},
}]
target_os = ["mac"]
target_os_only = True
target_cpu = ["arm64"]
target_cpu_only = True
CONFIG
# gclient uses the custom vars for DEPS conditions. Its CIPD client still
# expands package templates on the Linux host. Resolve only the checkout's
# ensure file for a Mac, leaving vpython and depot_tools on Linux.
mkdir -p mac-cipd
cat > mac-cipd/cipd <<'WRAPPER'
#!/usr/bin/env python3
import os
from pathlib import Path
import sys
args = sys.argv[1:]
if args[0] == "ensure" and "-root" in args and Path(args[args.index("-root")+1]) == Path("/opt/e3"):
    i = args.index("-ensure-file") + 1
    text = Path(args[i]).read_text()
    for k,v in (("platform","mac-arm64"),("arch","arm64"),("os","mac")):
        text = text.replace("${"+k+"}",v)
    assert "${" not in text
    path = Path("/opt/e3/mac.ensure")
    path.write_text(text)
    args[i] = str(path)
os.execv("/opt/e3/depot_tools/cipd", ["cipd", *args])
WRAPPER
chmod +x mac-cipd/cipd
export PATH="$PWD/mac-cipd:$PATH"
gclient sync -j2 --no-history --nohooks --noprehooks --revision "src@$CHROMIUM_COMMIT"
grep -F 'build/siso/mac-arm64 ' mac.ensure
for tool in src/buildtools/mac/gn src/third_party/ninja/ninja src/third_party/siso/cipd/siso src/third_party/llvm-build/Release+Asserts/bin/clang; do
  file -L "$tool" | grep 'Mach-O.*arm64'
done
test ! -e src/third_party/widevine/cdm/mac/.git
echo "Synced $CHROMIUM_COMMIT"
