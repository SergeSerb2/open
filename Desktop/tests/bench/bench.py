"""A randomized, matched series of single-browser samples on one Mac."""
import argparse
import hashlib
import json
import os
import platform
import plistlib
import random
import secrets
import signal
import subprocess
import sys
import time
from pathlib import Path

from apps import BASE, INSTALLED, PINS, bundle, signature_digest, verify
from fixtures import SUITES, prepare

METRICS = ("cold", "warm", "navigation", "control", "memory1", "memory10", "memory30",
           "cpu", "disk", "area", "hidden", *SUITES)
LOCK = "/tmp/open-onscreen-e2e.lock"
HERE = Path(__file__).resolve().parent
SUITE_DIR = BASE / "suites"


def write(path, record):
    with path.open("x") as out:
        json.dump(record, out, indent=2, allow_nan=False)
        out.write("\n")


def code_id():
    digest = hashlib.sha256()
    for path in sorted(HERE.glob("*.py")):
        digest.update(path.read_bytes())
    return digest.hexdigest()


def schedule(args):
    names = args.browsers.split(",")
    if len(set(names)) != len(names) or set(names) - (INSTALLED.keys() | PINS.keys()):
        raise SystemExit("Supply distinct browser IDs from apps.py")
    if args.rounds < 5:
        raise SystemExit("At least five rounds required")
    if args.metric != "disk" and {"aside", "dia"}.intersection(names):
        raise SystemExit("Account required at setup per competitor research. Do not launch.")
    if args.metric != "disk" and "orion" in names:
        raise SystemExit("No verified disposable Orion profile switch")
    if args.metric == "hidden" and set(names) - {"chrome", "open", "zen"}:
        raise SystemExit("Sidebar hiding not established for this app")
    rng = random.Random(args.seed)
    jobs = []
    arms = ["A", "B", "delay"] if args.metric == "control" else ["main"]
    for number in range(1, args.rounds + 1):
        order = [(name, arm) for name in names for arm in arms]
        rng.shuffle(order)
        for index, (browser, arm) in enumerate(order):
            jobs.append(dict(browser=browser, metric=args.metric, round=number,
                             index=index, arm=arm, delay_ms=200 if arm == "delay" else 0,
                             publication="NOT PUBLISHABLE" if browser == "open" else "UNREVIEWED"))
    return dict(seed=args.seed, rounds=args.rounds, code=code_id(), jobs=jobs)


def attempt(job, path, locked, *, warmup=None):
    import mac
    sample = dict(job, invalid=[], status="INVALID")
    if warmup is not None:
        users = mac.cpu_users()
        sample.update(top_cpu=users[:12], scanners=mac.scanners(users))
        if mac.scanning(users):
            sample["invalid"].append("macOS scan active")
    before = sample["before"] = mac.conditions()
    sample["invalid"].extend(mac.issues(before))
    if not locked and not sample["invalid"]:
        return False
    try:
        app = bundle(job["browser"])
        meta = plistlib.loads((app / "Contents/Info.plist").read_bytes())
        sample.update(app=str(app), version=meta["CFBundleShortVersionString"],
                      build=meta["CFBundleVersion"], executable=meta["CFBundleExecutable"],
                      macOS=platform.mac_ver()[0], os_build=mac.output("sw_vers", "-buildVersion"),
                      model=mac.output("sysctl", "-n", "hw.model"), os_display=mac.display())
        if warmup is not None and (warmup["status"] != "READY" or any(
                sample[key] != warmup[key] for key in ("app", "browser", "version", "build"))):
            raise RuntimeError("Browser differs from the uncounted launch")
        if warmup is not None and job["browser"] in PINS:
            if signature_digest(app) != warmup.get("signature_sha256"):
                raise RuntimeError("App signature changed since warmup")
        if not sample["invalid"]:
            from measure import measure, qualify
            if job["browser"] in PINS and warmup is None:
                verify(app)
            time.sleep(10)
            if qualify(sample, "second_preflight"):
                measure(app, sample, SUITE_DIR)
    except Exception as e:
        sample["error"] = f"{type(e).__name__}: {e}"
        sample["invalid"].append("measurement failed")
    finally:
        after = sample["after"] = mac.conditions()
        sample["invalid"].extend(mac.issues(after, before=False))
        if before["power"] != after["power"]:
            sample["invalid"].append("power changed")
        sample["invalid"] = sorted(set(sample["invalid"]))
        if not sample["invalid"] and sample.get("values"):
            sample["status"] = "VALID"
        write(path, sample)
    return True


def run(args):
    plan = schedule(args)
    folder = args.out.resolve()
    folder.mkdir(parents=True, exist_ok=False)
    write(folder / "plan.json", plan)
    heavy = Path(os.environ.get("BENCH_HEAVY", "~/Library/Caches/OpenRE/scripts/heavy.sh")).expanduser()
    stopped = set()
    for i, job in enumerate(plan["jobs"]):
        file = folder / f"sample-{i:04}.json"
        if job["browser"] in stopped:
            continue
        if not attempt(job, file, False):
            # A separate ticket per browser/sample, including a second preflight
            # inside the lock. No screen or build slot during rejected preflights.
            subprocess.run([heavy, "/usr/bin/lockf", "-k", LOCK, sys.executable,
                            __file__, "_sample", folder, str(i)], check=True,
                           env=dict(os.environ, OPEN_HEAVY_EXCLUSIVE="1"))
        result = json.loads(file.read_text())
        print(file.name, job["browser"], result["status"], result["invalid"],
              result.get("error", ""), flush=True)
        if "error" in result:
            stopped.add(job["browser"])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="action", required=True)
    commands.add_parser("prepare")
    series = commands.add_parser("run")
    series.add_argument("out", type=Path)
    series.add_argument("browsers", help="one ID or comma-separated IDs")
    series.add_argument("metric", choices=METRICS)
    series.add_argument("--seed", type=int, default=secrets.randbits(64))
    series.add_argument("--rounds", type=int, default=5)
    worker = commands.add_parser("_sample")
    worker.add_argument("out", type=Path)
    worker.add_argument("index", type=int)
    args = parser.parse_args()
    if args.action == "prepare":
        prepare(SUITE_DIR)
        return
    if sys.platform != "darwin":
        raise SystemExit("Measurements require macOS")
    if args.action == "run":
        run(args)
    else:
        if not os.environ.get("OPEN_HEAVY_HELD") or LOCK not in subprocess.check_output(
                ["ps", "-p", str(os.getppid()), "-o", "command="], text=True):
            raise SystemExit("Worker needs the heavy and screen locks")
        plan = json.loads((args.out / "plan.json").read_text())
        if plan["code"] != code_id():
            raise SystemExit("Harness changed during series")
        job = plan["jobs"][args.index]
        attempt(job, args.out / f"sample-{args.index:04}.json", True)


if __name__ == "__main__":
    def interrupted(*_):
        raise KeyboardInterrupt
    for sig in (signal.SIGTERM, signal.SIGHUP):
        signal.signal(sig, interrupted)
    main()
