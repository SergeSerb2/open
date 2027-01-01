"""One locked, isolated sample. No browser-specific clocks."""
import contextlib
import os
import signal
import subprocess
import tempfile
import threading
import time
from pathlib import Path

import mac
from drivers import Chromium, SIZE, Zen, configure, wait_for
from fixtures import Site, SUITES, suite_root


def owns(pid, profile):
    proc = subprocess.run(["ps", "-ww", "-p", str(pid), "-o", "command="],
                          capture_output=True, text=True)
    args = proc.stdout.split()
    return proc.returncode == 0 and (str(profile) in args or f"--user-data-dir={profile}" in args)


def find_pid(binary, profile, old):
    for line in mac.output("ps", "-axww", "-o", "pid=,comm=").splitlines():
        pid, _, path = line.strip().partition(" ")
        if int(pid) not in old and path.strip() == str(binary) and owns(int(pid), profile):
            return int(pid)


def start_browser(app, args, binary, profile, old):
    # Start observing before LaunchServices. Its return time and ps latency
    # must not become part of the timestamp for an already visible window.
    seen = {}
    ready = threading.Event()
    stop = threading.Event()
    failed = []

    def observe():
        try:
            while not stop.is_set():
                windows = mac.windows()
                timestamp = time.monotonic()
                for owner, bounds in windows:
                    if owner not in old:
                        seen.setdefault(owner, (timestamp, bounds))
                ready.set()
                stop.wait(.002)
        except Exception as error:
            failed.append(error)
            ready.set()

    observer = threading.Thread(target=observe)
    observer.start()
    try:
        if not ready.wait(5) or failed:
            raise RuntimeError("Window observer failed to start")
        start = time.monotonic()
        subprocess.run(["/usr/bin/open", "-n", "-a", app, "--args", *args],
                       timeout=15, check=True)
        pid = wait_for(lambda: find_pid(binary, profile, old))
        first, initial = wait_for(lambda: seen.get(pid))
        if failed:
            raise failed[0]
        return pid, start, first, initial
    finally:
        stop.set()
        observer.join()


def window(pid):
    return [bounds for owner, bounds in mac.windows() if owner == pid]


def check_window(pid):
    bounds, = window(pid)
    if (bounds["Width"], bounds["Height"]) != SIZE:
        raise RuntimeError(f"Wrong window size {bounds}")
    return bounds


def check_driver(driver, count):
    if driver.count() != count or not driver.js("return document.hasFocus() && !document.hidden"):
        raise RuntimeError("Wrong tab count or fixture not foreground")


@contextlib.contextmanager
def launch(app, profile, site, sample, startup):
    url = site.url + "front"
    args, prefs = configure(sample["browser"], profile, url, sample["metric"] == "hidden", app)
    sample["settings"] = {"args": args, "prefs": prefs}
    binary = app / "Contents/MacOS" / sample["executable"]
    old = set(mac.processes())
    driver = pid = None
    # LaunchServices assigns a new resource coalition. A direct exec from
    # SSH can instead share the harness's coalition with unrelated processes.
    try:
        pid, start, first, initial = start_browser(app, args, binary, profile, old)
        painted, page = site.wait("front")
        if startup:
            sample["first_page"] = page
            sample["first_bounds"] = initial
            if (initial["Width"], initial["Height"]) != SIZE:
                raise RuntimeError("First window did not match requested dimensions")
            check_window(pid)
            # Chromium on macOS (kAlphaInsteadOfCATransaction) holds NSWindow alpha=0
            # until the first composited frame arrives, so the renderer's 2x rAF POST
            # can legitimately arrive slightly before WindowServer reports alpha > 0.
            # Record both milestones and visible_paint_ms = max(window_ms, paint_ms).
            window_ms = 1000 * (first - start)
            paint_ms = 1000 * (painted - start)
            sample["values"] = dict(window_ms=window_ms, paint_ms=paint_ms,
                                    visible_paint_ms=max(window_ms, paint_ms))
        if "marionette.port" in prefs:
            port = prefs["marionette.port"]
            # Never start a session on somebody else's port.
            wait_for(lambda: subprocess.run(
                ["lsof", "-nP", "-a", "-p", str(pid), f"-iTCP:{port}", "-sTCP:LISTEN"],
                stdout=subprocess.DEVNULL).returncode == 0)
            driver = Zen(port, url, pid)
        else:
            driver = Chromium(profile, url, sample["browser"])
        if not startup:
            driver.resize()
        time.sleep(1)
        sample["bounds"] = check_window(pid)
        check_driver(driver, 1)
        sample["display"] = driver.js("return [screen.width, screen.height, devicePixelRatio]")
        yield driver, pid
    finally:
        if pid is None:
            pid = find_pid(binary, profile, old)
        if pid and owns(pid, profile):
            try:
                if driver:
                    driver.close()
                    wait_for(lambda: not owns(pid, profile), timeout=10)
            finally:
                if owns(pid, profile):
                    os.kill(pid, signal.SIGTERM)
                    wait_for(lambda: not owns(pid, profile), timeout=10)


def resources(driver, site, pid, existing, sample):
    metric = sample["metric"]
    tabs = 11 if metric == "cpu" else int(metric.removeprefix("memory"))
    for i in range(1, tabs):
        name = str(i)
        driver.background(site.url + name)
        site.wait(name, "loaded")
    check_driver(driver, tabs)
    time.sleep(60)
    if not qualify(sample, "after_settling", before=False):
        return
    sample["census"] = before = mac.census(pid, existing)
    if metric == "cpu":
        group = before["group"]
        t0 = time.monotonic()
        start = mac.usage(group)
        time.sleep(60)
        stop = mac.usage(group)
        sample["interval_s"] = time.monotonic() - t0
        if abs(sample["interval_s"] - 60) > 0.1:
            raise RuntimeError("CPU interval drifted by more than 100 ms")
        sample["cpu_counters"] = [start, stop]
        sample["end_census"] = mac.census(pid, existing)
        sample["values"] = {"cpu_s": stop["cpu_s"] - start["cpu_s"]}
    else:
        sample["values"] = {"footprint_bytes": sum(before["bytes_by_pid"].values())}
    if site.left:
        raise RuntimeError("Fixture left or reloaded during idle period")


@contextlib.contextmanager
def monitor(sample):
    done = threading.Event()
    readings = sample["during"] = []

    def collect():
        try:
            while not done.wait(5):
                state = mac.conditions()
                readings.append(state)
                sample["invalid"].extend(mac.issues(state, before=False))
                if state["power"] != sample["before"]["power"]:
                    sample["invalid"].append("power source changed")
        except Exception:
            sample["invalid"].append("condition monitor failed")
            raise

    worker = threading.Thread(target=collect)
    worker.start()
    try:
        yield
    finally:
        done.set()
        worker.join()


def qualify(sample, key, before=True):
    # Load1 must be low before a browser starts. Afterwards it contains that
    # browser's own work, so it is recorded, never a reason to drop a sample.
    state = sample[key] = mac.conditions()
    problems = mac.issues(state, before)
    if "scanners" in sample:
        users = mac.cpu_users()
        state["scanners"] = mac.scanners(users)
        if mac.scanning(users):
            problems.append("macOS scan active")
    if state["power"] != sample["before"]["power"]:
        problems.append("power source changed")
    if problems:
        sample["invalid"].extend(problems)
        return False
    return True


def measure(app, sample, suites):
    metric = sample["metric"]
    if metric == "disk":
        if not qualify(sample, "at_measurement"):
            return
        sample["values"] = {"allocated_bytes": int(mac.output("du", "-sk", app).split()[0]) * 1024}
        return
    root = suite_root(suites, metric) if metric in SUITES else None
    if metric in SUITES:
        sample["commit"] = SUITES[metric][1]
    if metric == "hidden" and sample["browser"] != "chrome":
        baseline = dict(sample, metric="area")
        with tempfile.TemporaryDirectory(prefix="open-bench-") as control, Site() as site:
            with launch(app, Path(control), site, baseline, False) as (driver, _):
                sample["default_width"] = driver.js("return innerWidth")
                sample["default_settings"] = baseline["settings"]
    with tempfile.TemporaryDirectory(prefix="open-bench-") as tmp:
        profile = Path(tmp)
        if metric == "warm":
            with Site() as priming, launch(app, profile, priming, sample, False) as (driver, _):
                driver.clear_priming()
            sample["priming"] = sample.pop("settings")
            time.sleep(2)
        existing = {row[2] for row in mac.processes().values()}
        with Site(root, sample["delay_ms"]) as site:
            if not qualify(sample, "at_launch"):
                return
            startup = metric in ("cold", "warm")
            with launch(app, profile, site, sample, startup) as (driver, pid):
                if not startup and not qualify(sample, "at_measurement", before=False):
                    return
                if metric in ("navigation", "control"):
                    sample["values"] = site.navigate(driver)
                elif metric in ("area", "hidden"):
                    width, height = driver.js("return [innerWidth, innerHeight]")
                    if "default_width" in sample and width <= sample["default_width"]:
                        raise RuntimeError("Could not verify a hidden sidebar")
                    sample["values"] = dict(width=width, height=height, page_px2=width * height)
                elif metric in SUITES:
                    with monitor(sample):
                        sample["values"] = site.suite_score(driver, metric, sample)
                elif metric == "cpu" or metric.startswith("memory"):
                    with monitor(sample):
                        resources(driver, site, pid, existing, sample)
                check_window(pid)
                check_driver(driver, 11 if metric == "cpu" else
                             int(metric[6:]) if metric.startswith("memory") else 1)
