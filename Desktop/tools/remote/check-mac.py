"""Run from the M5 build root under kit/start.py. See docs/desktop/build-mac.md."""
import argparse
import concurrent.futures
import os
from pathlib import Path
import shlex
import subprocess
import sys
import time


def check(command, overlay):
    args = shlex.split(command)
    if (args[0] != "../../third_party/llvm-build/Release+Asserts/bin/clang++"
            or args[1:3] != ["-MMD", "-MF"] or args[-4::2] != ["-c", "-o"]):
        raise ValueError(f"unexpected compiler or output arguments for {args[-1]}")
    source = args[-3]
    # Retain all GN flags, including the Chromium plugins and their options.
    flags = args[4:-4]
    for plugin in ("find-bad-constructs", "raw-ptr-plugin"):
        if not any(flags[i:i+3] == ["-add-plugin", "-Xclang", plugin]
                   for i in range(len(flags))):
            raise ValueError(f"{source} missing {plugin}")
    if "check-raw-ptr-fields" not in flags or "-MF" in flags or "-o" in flags:
        raise ValueError(f"unexpected plugin or output flags for {source}")
    if overlay:
        flags.extend(["-ivfsoverlay", overlay])
    while os.getloadavg()[0] >= 16:
        time.sleep(2)
    start = time.monotonic()
    print(f"CHECK {source}", flush=True)
    result = subprocess.run([args[0], *flags, "-fsyntax-only", source],
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    status = "FAIL" if result.returncode else "PASS"
    print(result.stdout.decode(errors="replace") +
          f"{status} {source} {time.monotonic()-start:.1f}s", flush=True)
    return result.returncode


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--overlay", type=Path, help="optional Clang virtual file overlay")
    parser.add_argument("--jobs", type=int, choices=(1, 2), default=1)
    parser.add_argument("objects", nargs="+", help="Ninja object targets relative to src/out/Open")
    args = parser.parse_args()
    if os.environ.get("OPEN_HEAVY_KIND") != "exclusive":
        parser.error("run with the guarded exclusive M5 launcher")
    overlay = str(args.overlay.resolve(strict=True)) if args.overlay else None
    for key in ("SDKROOT", "CPATH", "LIBRARY_PATH"):
        os.environ.pop(key, None)
    os.chdir("src/out/Open")
    commands = subprocess.check_output(
        ["../../third_party/ninja/ninja", "-t", "commands", "-s", *args.objects],
        text=True).splitlines()
    if sorted(shlex.split(c)[-1] for c in commands) != sorted(args.objects):
        sys.exit("expected one Ninja command per object")
    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        results = list(pool.map(lambda c: check(c, overlay), commands))
    print(f"{len(results) - sum(bool(r) for r in results)}/{len(results)} passed")
    return int(any(results))


if __name__ == "__main__":
    sys.exit(main())
