"""One private, detached run on the M1. Use a new output directory each night."""
import argparse
import datetime as dt
import json
import os
from pathlib import Path
import secrets
import signal
import subprocess
import sys
import tempfile
import time
from types import SimpleNamespace

import bench
from apps import bundle, PINS, signature_digest, verify

ORDER = (
    "control", "cold", "warm", "navigation",
    "memory1", "memory10", "cpu",
    "area", "hidden", "disk",
    "memory30", "speedometer", "jetstream", "motionmark",
)
HIDDEN_BROWSERS = ("chrome", "open", "zen")
BROWSERS = ("open", "chrome", "zen", "helium", "ardia", "brave", "vivaldi", "floorp")
SCRIPT = Path(__file__).resolve()


def read(path):
    return json.loads(path.read_text())


def bounds(until_hm="07:00", priority_wait=True):
    hour, minute = (int(part) for part in until_hm.split(":"))
    now = dt.datetime.now()
    end = now.replace(hour=hour, minute=minute, second=0, microsecond=0)
    if now >= end:
        end += dt.timedelta(days=1)
    priority = (end - dt.timedelta(hours=7, minutes=30)).timestamp() if priority_wait else 0.0
    return priority, end.timestamp()


def busy():
    # Do not request a build slot to wait for the screen. Check both holders
    # and waiters, then close the race with nonblocking lockf under heavy.sh.
    if any(Path("/tmp/open-heavy-queue").glob("*")) or any(Path("/tmp/open-heavy-holders").glob("*")):
        return "build queue"
    code = subprocess.run(["pgrep", "-f", r"lockf .*open-onscreen-e2e\.lock"],
                          stdout=subprocess.DEVNULL).returncode
    if code not in (0, 1):
        raise RuntimeError("Cannot check screen queue")
    return "screen queue" if code == 0 else None


def warm(browser, path):
    import plistlib
    from fixtures import Site
    from measure import launch
    sample = dict(browser=browser, metric="uncounted", status="INVALID",
                  publication="NOT PUBLISHABLE")
    try:
        app = bundle(browser)
        if browser in PINS:
            verify(app)
            sample["signature_sha256"] = signature_digest(app)
        meta = plistlib.loads((app / "Contents/Info.plist").read_bytes())
        sample.update(app=str(app), version=meta["CFBundleShortVersionString"],
                      build=meta["CFBundleVersion"], executable=meta["CFBundleExecutable"])
        if browser == "zen" and sample["version"] != "1.27.1b":
            raise ValueError("Wrong Zen version")
        with tempfile.TemporaryDirectory(prefix="open-bench-") as tmp, Site() as site:
            with launch(app, Path(tmp), site, sample, False):
                pass
        sample["status"] = "READY"
    except Exception as exc:
        sample["error"] = f"{type(exc).__name__}: {exc}"
    bench.write(path, sample)


def worker(root, metric, index, path):
    import mac
    if not os.environ.get("OPEN_HEAVY_HELD") or bench.LOCK not in mac.output(
            "ps", "-ww", "-p", str(os.getppid()), "-o", "command="):
        raise SystemExit("Missing locks")
    config = read(root / "night.json")
    if config["code"] != bench.code_id():
        raise SystemExit("Harness changed")
    if config.get("open_app"):
        os.environ["BENCH_OPEN_APP"] = config["open_app"]

    def check_stop(*_):
        if time.time() >= config["until"] or (root / "STOP").exists():
            signal.setitimer(signal.ITIMER_REAL, 0)
            raise InterruptedError("Night stopped")

    check_stop()
    signal.signal(signal.SIGALRM, check_stop)
    signal.setitimer(signal.ITIMER_REAL, 1, 1)
    if metric == "uncounted":
        if index not in config["browsers"] or index not in BROWSERS:
            raise ValueError("Unexpected browser")
        warm(index, path)
    else:
        plan = read(root / metric / "plan.json")
        job = plan["jobs"][int(index)]
        if job["browser"] not in BROWSERS or plan["code"] != config["code"]:
            raise ValueError("Unexpected plan")
        receipt = read(root / f"warmup-{job['browser']}.json")
        bench.attempt(job, path, True, warmup=receipt)


class Night:
    def __init__(self, root):
        self.root = root
        self.config = read(root / "night.json")
        self.status = dict(pid=os.getpid(), until=time.ctime(self.config["until"]),
                           valid=0, invalid=0, excluded={}, publication="NOT PUBLISHABLE")
        self.last_log = 0
        self.free_since = None
        self.started = False

    def report(self, state, **fields):
        tmp = self.root / "status.tmp"
        tmp.write_text(json.dumps(dict(self.status, state=state, at=time.ctime()) | fields,
                                  indent=2) + "\n")
        tmp.replace(self.root / "status.json")

    def done(self):
        return time.time() >= self.config["until"] or (self.root / "STOP").exists()

    def log(self, reason, users, state):
        import mac
        row = dict(at=time.ctime(), reason=reason, load=state["load"], pressure=state["pressure"],
                   top_cpu=users[:12], scanners=mac.scanners(users))
        if not self.last_log or time.monotonic() - self.last_log >= 60:
            self.last_log = time.monotonic()
            with (self.root / "waiting.jsonl").open("a") as out:
                print(json.dumps(row), file=out)
        self.report("waiting", **row)

    def wait(self, warmup):
        import mac
        waited = False
        while not self.done():
            state = mac.conditions()
            users = mac.cpu_users()
            queue = busy()
            now = time.time()
            if queue:
                self.free_since = None
            elif self.free_since is None:
                self.free_since = now
            reasons = [queue] if queue else []
            if not warmup:
                reasons += mac.issues(state)
                if mac.scanning(users):
                    reasons.append("macOS scan active")
                if (not self.started and not self.config["dry"] and now < self.config["priority_until"]
                        and (self.free_since is None or now - self.free_since < 600)):
                    reasons.append("evening lanes have priority")
            if not reasons:
                if waited and not warmup and not self.config["dry"]:
                    # Confirm quietness holds for 5 s after a wait so we do not grab
                    # an exclusive lock during a 1-second dip below load1 3.5.
                    time.sleep(max(0, min(5, self.config["until"] - time.time())))
                    waited = False
                    continue
                return True
            waited = True
            self.log(reasons, users, state)
            if self.config["dry"]:
                self.status.update(invalid=1, reasons=reasons, last="rejected.json")
                bench.write(self.root / "rejected.json", dict(status="INVALID", invalid=reasons,
                            before=state, top_cpu=users[:12], scanners=mac.scanners(users)))
                return False
            time.sleep(max(0, min(5, self.config["until"] - time.time())))
        return False

    def ticket(self, metric, index, path):
        import mac
        self.report("requesting locks")
        cmd = [self.config["heavy"], "/usr/bin/lockf", "-k", "-t", "0", bench.LOCK,
               sys.executable, SCRIPT, "_one", self.root, metric, str(index), path]
        proc = subprocess.Popen(cmd, env=dict(os.environ, OPEN_HEAVY_EXCLUSIVE="1"))
        marker = self.root / "active"
        requested = time.monotonic()
        running = False
        while proc.poll() is None:
            if not running and marker.exists():
                running = True
                self.report("running")
            if not running:
                if self.done():
                    # Only the ticket shell can be waiting here. A racing
                    # worker checks the same stop condition before launch.
                    if any(Path("/tmp/open-heavy-queue").glob(f"*-{proc.pid:07d}")):
                        proc.terminate()
                elif time.monotonic() - max(self.last_log, requested) >= 60:
                    self.log(["requesting locks"], mac.cpu_users(), mac.conditions())
            time.sleep(1)
        marker.unlink(missing_ok=True)
        if self.done():
            return False
        if proc.returncode == 75 and not path.exists():
            return False
        if proc.returncode or not path.exists():
            # Seen once: the helper died after a good launch. Drop the attempt.
            failures = self.status.setdefault("worker_failures", [])
            failures.append(dict(metric=metric, index=index, code=proc.returncode))
            path.unlink(missing_ok=True)
            if len(failures) > 5:
                raise RuntimeError(f"Worker exited {proc.returncode} without a usable receipt")
            return False
        return True

    def run(self):
        self.report("starting")
        # Hold no persistent power setting. The assertion ends with this PID.
        if not self.config["dry"]:
            subprocess.Popen(["/usr/bin/caffeinate", "-di", "-w", str(os.getpid())])
        names = self.config["browsers"]
        excluded = self.status["excluded"]
        # A busy dry cycle must reject before any launch, including warmup.
        if self.config["dry"] and not self.wait(False):
            return "rejected"
        for name in names:
            self.status.update(browser=name, metric="uncounted")
            path = self.root / f"warmup-{name}.json"
            while self.wait(True):
                if self.ticket("uncounted", name, path):
                    break
                time.sleep(5)
            else:
                return "stopped" if self.done() else "rejected"
            result = read(path)
            if result["status"] != "READY":
                excluded[name] = result["error"]
            self.report("warmup complete")
        metrics = self.config.get("metrics") or list(ORDER)
        for metric in metrics:
            active = [name for name in names if name not in excluded]
            if not active:
                raise RuntimeError("No eligible browsers")
            if metric == "control":
                # One reference browser x 3 arms x 5 rounds = 15 samples proves machine
                # stability and clock calibration without burning hours on all 7 apps.
                active = ["chrome"] if "chrome" in active else [active[0]]
            elif metric == "hidden":
                active = [name for name in active if name in HIDDEN_BROWSERS]
                if not active:
                    continue
            folder = self.root / metric
            folder.mkdir()
            plan = bench.schedule(SimpleNamespace(browsers=",".join(active), metric=metric,
                                   rounds=self.config["rounds"], seed=secrets.randbits(64)))
            bench.write(folder / "plan.json", plan)
            for index, job in enumerate(plan["jobs"]):
                browser = job["browser"]
                if browser in excluded:
                    continue
                self.status.update(metric=metric, browser=browser, arm=job["arm"], round=job["round"])
                attempt = 0
                while self.wait(False):
                    raw = folder / f"attempt-{index:04}-{attempt:04}.json"
                    if not self.ticket(metric, index, raw):
                        time.sleep(5)
                        continue
                    self.started = True
                    result = read(raw)
                    valid = result["status"] == "VALID"
                    self.status["valid" if valid else "invalid"] += 1
                    self.status["last"] = str(raw.relative_to(self.root))
                    if "error" in result:
                        if metric in ("cold", "warm") and "First window did not match" in result["error"]:
                            self.status.setdefault("startup_errors", {})[browser] = result["error"]
                        else:
                            excluded[browser] = result["error"]
                    self.report("sample complete", reasons=result["invalid"])
                    if valid or "error" in result or self.config["dry"]:
                        os.link(raw, folder / f"sample-{index:04}.json")
                        if self.config["dry"]:
                            return "valid" if valid else "rejected"
                        break
                    attempt += 1
                    time.sleep(10)
                else:
                    return "stopped" if self.done() else "rejected"
        return "complete"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    parser.add_argument("--browsers", required=True)
    parser.add_argument("--rounds", type=int, default=5)
    parser.add_argument("--metrics", help="comma-separated subset of ORDER")
    parser.add_argument("--open-app", type=Path, help="path to Open Desktop .app bundle")
    parser.add_argument("--until", default="07:00", help="HH:MM stop time (default 07:00)")
    parser.add_argument("--no-priority-wait", action="store_true",
                        help="skip the 10-minute evening grace period before 23:30")
    parser.add_argument("--dry-run", action="store_true")
    args = parser.parse_args()
    names = args.browsers.split(",")
    if args.rounds < 5 or len(names) != len(set(names)) or set(names) - set(BROWSERS):
        parser.error("Need distinct supported browsers and at least five rounds")
    metrics = args.metrics.split(",") if args.metrics else list(ORDER)
    if len(metrics) != len(set(metrics)) or set(metrics) - set(ORDER):
        parser.error(f"Metrics must be distinct entries from {','.join(ORDER)}")
    open_app = None
    if args.open_app:
        open_app = str(args.open_app.expanduser().resolve(strict=True))
    elif os.environ.get("BENCH_OPEN_APP"):
        open_app = str(Path(os.environ["BENCH_OPEN_APP"]).expanduser().resolve(strict=True))
    heavy = Path(os.environ["BENCH_HEAVY"]).expanduser().resolve(strict=True)
    root = args.out.resolve()
    root.mkdir(parents=True, exist_ok=False)
    priority, until = bounds(args.until, priority_wait=not args.no_priority_wait)
    bench.write(root / "night.json", dict(code=bench.code_id(), browsers=names, metrics=metrics,
                rounds=args.rounds, dry=args.dry_run, heavy=str(heavy), open_app=open_app,
                priority_until=priority, until=until))
    if args.dry_run:
        run(root)
    else:
        with (root / "runner.log").open("x") as log:
            proc = subprocess.Popen([sys.executable, SCRIPT, "_run", root], start_new_session=True,
                                    stdin=subprocess.DEVNULL, stdout=log, stderr=log)
        print(proc.pid, root / "status.json")


def run(root):
    night = Night(root)
    try:
        night.report(night.run())
    except BaseException as error:
        night.report("failed", error=str(error))
        raise


if __name__ == "__main__":
    os.umask(0o077)
    if sys.platform != "darwin":
        raise SystemExit("Measurements require macOS")
    if sys.argv[1:2] == ["_run"]:
        run(Path(sys.argv[2]))
    elif sys.argv[1:2] == ["_one"]:
        root = Path(sys.argv[2])
        (root / "active").touch()
        worker(root, sys.argv[3], sys.argv[4], Path(sys.argv[5]))
    else:
        main()
