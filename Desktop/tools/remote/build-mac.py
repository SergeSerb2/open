#!/usr/bin/env python3
"""Linux coordinator for a pinned M5 build. Run from the Open repository."""
import argparse
import json
import re
import shlex
import signal
import subprocess
import sys
import tempfile
import time

from pathlib import Path

from farm import KIT, boat, wave

ROOT = "/Users/serge/Developer/open-desktop"


def mac(cmd, **kwargs):
    return subprocess.check_output(["ssh", "m5", "cd " + ROOT + " && " + cmd],
                                   **kwargs).decode(errors="replace").strip()


def ticket(stage, directory, *args):
    name = args[0] if stage == "compile" else stage
    log = f"{directory}/{name}.log"
    print("M5", log, flush=True)
    start = time.monotonic()
    print(mac(shlex.join(["/opt/homebrew/bin/python3", f"{directory}/kit/start.py",
                          log, "bash", f"{directory}/kit/{stage}.sh", *args])), flush=True)
    while True:
        tail = mac("tail -c 4096 " + log)
        if tail.splitlines() and tail.splitlines()[-1].startswith("guard="):
            print(tail)
            if not tail.endswith("guard=0"):
                raise SystemExit(f"failed, see {ROOT}/{log}")
            print(stage, round(time.monotonic() - start, 1), "seconds")
            if name == "proof":
                counts = re.search(r" actions=(\d+) python=(\d+) child_exit=0", tail)
                if not counts or not 0 < int(counts[1]) <= 6 or int(counts[2]) > 6:
                    raise SystemExit("missing local process evidence")
            return
        print(tail[-180:], flush=True)
        time.sleep(15)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("commit")
    parser.add_argument("--verify", action="store_true",
                        help="launch and check the built app after worker cleanup")
    parser.add_argument("--stage", choices=["prepare", "proof", "build"], default="build")
    args = parser.parse_args()
    if args.verify and args.stage != "build":
        parser.error("--verify requires the build stage")
    sha = subprocess.check_output(["git", "rev-parse", "--verify", "--end-of-options",
                                   args.commit + "^{commit}"], text=True).strip()
    directory = f"climb/{sha[:12]}-{time.time_ns()}"
    print("Open", sha, directory, flush=True)
    mac(f"mkdir -p {directory}/kit")
    mac(f"tar -xf - -C {directory}", input=subprocess.check_output(
        ["git", "archive", sha, "Desktop/VERSIONS", "Desktop/patches",
         "Desktop/tools/apply-p2.sh", "Desktop/src/open", "Desktop/webui",
         "Desktop/tests/e2e/backend_open.py", "Desktop/tests/e2e/protocol.py"]))
    mac(f"tar -xf - -C {directory}/kit", input=subprocess.check_output(
        ["tar", "-C", KIT, "--exclude=__pycache__", "-cf", "-", "."]))
    ticket("prepare", directory, f"{ROOT}/{directory}/Desktop")
    if args.stage == "prepare":
        return
    limits = json.loads(boat("billing"))["limits"]
    ttl = 3600 if args.stage == "proof" else 12 * 3600
    if limits["keepGoing"]["enabled"] or limits["creditBalanceSeconds"] < 4 * ttl:
        raise SystemExit("check included hours and extra-starts")
    proof = "climb/proven-" + subprocess.check_output(
        ["git", "rev-parse", sha + ":Desktop/VERSIONS"], text=True).strip()
    with wave(1, ttl):
        if args.stage == "proof" or mac(f"test -f {proof} && echo yes || echo no") != "yes":
            ticket("compile", directory, "proof", f"{directory}/proof")
            mac(f"echo {directory} > {proof}")
        if args.stage == "build":
            ticket("compile", directory, "build", f"{directory}/build")
    if args.verify:
        with tempfile.TemporaryDirectory() as tmp:
            clip = Path(tmp) / "codec.mp4"
            subprocess.run([
                "ffmpeg", "-loglevel", "error", "-f", "lavfi", "-i",
                "testsrc2=size=320x180:rate=24", "-f", "lavfi", "-i",
                "sine=frequency=440:sample_rate=48000", "-t", "2", "-threads", "2",
                "-c:v", "libx264", "-profile:v", "baseline", "-level", "3.0",
                "-pix_fmt", "yuv420p", "-c:a", "aac", "-movflags", "+faststart", clip,
            ], check=True)
            mac(f"cat > {directory}/codec.mp4", input=clip.read_bytes())
        ticket("verify", directory)
    if args.stage == "build":
        print(f"{ROOT}/src/out/Open/Chromium.app")


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(143))
    main()
