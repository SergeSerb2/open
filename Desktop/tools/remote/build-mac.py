#!/usr/bin/env python3
"""Linux coordinator for a pinned M5 build. Run from the Open repository."""
from contextlib import contextmanager
import argparse
import hashlib
import json
import re
import shlex
import signal
import subprocess
import sys
import tempfile
import time

from pathlib import Path

from farm import KIT, boat, bootstrap, wave

ROOT = "/Users/serge/Developer/open-desktop"


def mac(cmd, **kwargs):
    return subprocess.check_output(["ssh", "m5", "cd " + ROOT + " && " + cmd],
                                   **kwargs).decode(errors="replace").strip()


@contextmanager
def checkout_source(directory, cache):
    if mac("test -d src && echo yes || echo no") == "yes":
        yield
        return
    if not cache:
        raise SystemExit("Fresh Mac checkout requires --cache and an export from --bootstrap")
    pack = cache / "cache"
    server = subprocess.Popen([sys.executable, "-m", "http.server", "--bind", "127.0.0.1",
                               "--directory", pack, "51039"])
    tunnel = subprocess.Popen(["ssh", "-S", "none", "-NT", "-o", "ExitOnForwardFailure=yes",
                               "-R", "127.0.0.1:0:127.0.0.1:51039", "m5"],
                              stderr=subprocess.PIPE, text=True)
    try:
        port = re.match(r"Allocated port (\d+) ", tunnel.stderr.readline())
        time.sleep(1)
        if not port or server.poll() is not None or tunnel.poll() is not None:
            raise RuntimeError("checkout tunnel failed")
        mac(f"echo {port[1]} > {directory}/boat-pack")
        yield
    finally:
        for p in (server, tunnel):
            p.terminate()
            p.wait()


def wait_before_wave(directory, shared):
    # Avoid paying for idle workers before the M5 can start. guard.py
    # repeats this check after the exclusive ticket has been granted.
    while True:
        stats = mac('/opt/homebrew/bin/python3 -c "import os,shutil; '
                    'print(os.getloadavg()[0],shutil.disk_usage(os.getcwd()).free)" '
                    '&& sysctl -n kern.memorystatus_vm_pressure_level')
        load, free, pressure = map(float, stats.split())
        if free < 45 * 2**30:
            raise SystemExit("M5 below 45 GiB")
        if shared:
            memory = int(mac(f"/opt/homebrew/bin/python3 {directory}/kit/shared.py free"))
            print("memory free", memory, "percent", flush=True)
            if pressure == 1 and load < 16 and memory >= 45:
                return
        elif pressure < 2 and load < 12:
            return
        print("waiting before wave", pressure, load, flush=True)
        time.sleep(30)


def ticket(stage, directory, *args):
    name = args[0] if stage in ("compile", "incremental", "flows") else stage
    log = f"{directory}/{name}.log"
    print("M5", log, flush=True)
    start = time.monotonic()
    print(mac(shlex.join(["/opt/homebrew/bin/python3", f"{directory}/kit/start.py",
                          log, "bash", f"{directory}/kit/{stage}.sh", *args])), flush=True)
    while True:
        tail = mac("tail -c 4096 " + log)
        if re.search(r"^guard=", tail, re.M):
            print(tail)
            if stage == "flows" and tail.endswith("guard=1") and "child_exit=1" in tail:
                print(name, "FAIL", log, flush=True)
                return False
            if not tail.endswith("guard=0"):
                raise SystemExit(f"failed, see {ROOT}/{log}")
            print(stage, round(time.monotonic() - start, 1), "seconds")
            if name == "proof":
                counts = re.search(r" actions=(\d+) python=(\d+) child_exit=0", tail)
                if not counts or not 0 < int(counts[1]) <= 6:
                    raise SystemExit("missing local process evidence")
            return True
        print(tail[-180:], flush=True)
        time.sleep(15)


def verify(directory):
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


def copy_to_m1(directory):
    ticket("archive", directory)
    # A new directory per run preserves previous apps and avoids any checkout.
    dest = "Developer/open-desktop-builds/" + Path(directory).name
    home = subprocess.check_output(["ssh", "m1-dev", "pwd"], text=True).strip()
    subprocess.run(["ssh", "m1-dev", f"mkdir -p Developer/open-desktop-builds && mkdir {dest}"],
                   check=True)
    for name in ("m1.sha256", "m1.tar"):
        subprocess.run(["scp", "-3", f"m5:{ROOT}/{directory}/{name}",
                        f"m1-dev:{dest}/{name}"], check=True)
    subprocess.run(["ssh", "m1-dev", f"cd {dest} && /bin/bash -se"], input="""\
/usr/bin/shasum -a 256 -c m1.sha256
/usr/bin/tar -xf m1.tar
rm m1.tar
source Desktop/VERSIONS
/usr/bin/lockf -k /tmp/open-onscreen-e2e.lock /usr/bin/python3 -u kit/verify-app.py "$CHROMIUM_TAG" "$CHROMIUM_COMMIT"
""", text=True, check=True)
    mac(f"rm {directory}/m1.tar")
    print("M1 verified", f"{home}/{dest}/src/out/Open/Chromium.app", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("commit")
    parser.add_argument("--cache", type=Path, help="directory with bootstrap.sh scheduler artifacts")
    parser.add_argument("--bootstrap", action="store_true", help="populate --cache on a fresh sandbox")
    parser.add_argument("--budget-start", type=int, help="initial boat creditUsedSeconds for this task")
    parser.add_argument("--workers", type=int, choices=range(1, 12), default=10)
    parser.add_argument("--shared-m5", action="store_true",
                        help="use two local slots and gate the Mac framework link on free memory")
    parser.add_argument("--local-reference", type=Path,
                        help="SHA-256 manifest from a previous local comparison on this M5")
    parser.add_argument("--m1", action="store_true", help="copy and verify the app on m1-dev")
    parser.add_argument("--flows", action="store_true",
                        help="check tab close and restart, sidebar state and Archive on the M5")
    parser.add_argument("--incrementals", action="store_true",
                        help="measure separate C++ and WebUI touches after verification")
    parser.add_argument("--verify", action="store_true",
                        help="launch and check the built app after worker cleanup")
    parser.add_argument("--stage", choices=["prepare", "owned", "proof", "build"], default="build")
    args = parser.parse_args()
    if args.m1 or args.incrementals or args.flows:
        args.verify = True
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
         "Desktop/site/content/releases.json", "Desktop/tests/e2e"]))
    mac(f"tar -xf - -C {directory}/kit", input=subprocess.check_output(
        ["tar", "-C", KIT, "--exclude=__pycache__", "-cf", "-", "."]))
    if args.shared_m5:
        mac(f"touch {directory}/kit/shared-m5")
    if args.local_reference:
        manifest = args.local_reference.read_text()
        lines = manifest.splitlines()
        if len(lines) != 4 or not all(re.fullmatch(
                r"[0-9a-f]{64}  obj/third_party/angle/\w+/\w+\.o", line) for line in lines):
            parser.error("expected four local ANGLE object hashes")
        mac(f"cat > {directory}/kit/local.sha256", input=manifest.encode())
    baseline = args.budget_start
    if baseline is None and (args.bootstrap or args.stage != "prepare"):
        baseline = json.loads(boat("billing"))["limits"]["creditUsedSeconds"]
        print("budget start", baseline, flush=True)
    if args.bootstrap:
        if not args.cache:
            parser.error("--bootstrap requires --cache")
        with tempfile.TemporaryDirectory() as tmp:
            versions = Path(tmp) / "VERSIONS"
            versions.write_bytes(subprocess.check_output(["git", "show", sha + ":Desktop/VERSIONS"]))
            bootstrap(args.cache, versions, baseline)
    with checkout_source(directory, args.cache):
        ticket("prepare", directory, f"{ROOT}/{directory}/Desktop")
    if args.stage == "prepare":
        return
    if args.stage == "owned":
        wait_before_wave(directory, args.shared_m5)
        with wave(args.workers, 2 * 3600, args.cache, baseline):
            ticket("compile", directory, "owned", f"{directory}/owned")
        return
    proof_hash = hashlib.sha256()
    if args.shared_m5:
        proof_hash.update((KIT / "shared.py").read_bytes())
    for path in [KIT / f for f in ("args.gn", "compile.sh", "compare.sh", "guard.py",
                                   "verify-remote.py", "clang_remote_wrapper",
                                   "rewrapper_mac.cfg", "setup-node.sh", "nativelink-worker.json5")]:
        proof_hash.update(path.read_bytes())
    proof_hash.update(subprocess.check_output(["git", "show", sha + ":Desktop/VERSIONS"]))
    proof = "climb/proven-" + proof_hash.hexdigest()
    if args.stage == "proof" or mac(f"test -f {proof} && echo yes || echo no") != "yes":
        wait_before_wave(directory, args.shared_m5)
        with wave(1, 3600, args.cache, baseline):
            ticket("compile", directory, "proof", f"{directory}/proof")
        ticket("compare", directory, f"{directory}/proof")
        mac(f"echo {directory} > {proof}")
    if args.stage == "build":
        wait_before_wave(directory, args.shared_m5)
        with wave(args.workers, 4 * 3600, args.cache, baseline):
            ticket("compile", directory, "build", f"{directory}/build")
    failures = []
    if args.flows:
        for suite in ("pins", "state_store_flows", "archive_flows"):
            if not ticket("flows", directory, suite):
                failures.append(suite)
    if args.verify:
        verify(directory)
    if args.m1:
        copy_to_m1(directory)
    if args.incrementals:
        wait_before_wave(directory, args.shared_m5)
        with wave(1, 3600, args.cache, baseline):
            for kind in ("cpp", "webui"):
                ticket("incremental", directory, kind, f"{directory}/{kind}")
    if args.stage == "build":
        print(f"{ROOT}/src/out/Open/Chromium.app")
    if failures:
        raise SystemExit("failed flows: " + ", ".join(failures))


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(143))
    main()
