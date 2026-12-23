"""One locked, isolated sample. No browser-specific clocks."""
import contextlib
import os
import signal
import subprocess
import tempfile
import time
from pathlib import Path

import mac
from apps import PINS, verify
from drivers import Chromium, SIZE, Zen, configure, wait_for
from fixtures import Site, SUITES, suite_root


def owns(pid, profile):
    proc = subprocess.run(["ps", "-ww", "-p", str(pid), "-o", "command="],
                          capture_output=True, text=True)
    return proc.returncode == 0 and str(profile) in proc.stdout.split() or (
        proc.returncode == 0 and f"--user-data-dir={profile}" in proc.stdout.split())


def find_pid(binary, profile):
    for line in mac.output("ps", "-axo", "pid=,comm=").splitlines():
        pid, _, path = line.strip().partition(" ")
        if path.strip() == str(binary) and owns(int(pid), profile):
            return int(pid)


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
    args, prefs = configure(sample["browser"], profile, url, sample["metric"] == "hidden")
    sample["settings"] = {"args": args, "prefs": prefs}
    binary = app / "Contents/MacOS" / sample["executable"]
    driver = pid = None
    # LaunchServices assigns a new resource coalition. A direct exec from
    # SSH can instead share the harness's coalition with unrelated processes.
    try:
        start = time.monotonic()
        subprocess.run(["/usr/bin/open", "-n", "-a", app, "--args", *args],
                       timeout=15, check=True)
        pid = wait_for(lambda: find_pid(binary, profile))
        deadline = start + 30
        while not window(pid):
            if time.monotonic() > deadline:
                raise TimeoutError("No own on-screen window")
            time.sleep(.005)
        first = time.monotonic()
        painted, page = site.wait("front")
        if startup:
            sample["first_page"] = page
            sample["first_bounds"] = check_window(pid)
            if painted < first:
                raise RuntimeError("Missed first window before paint")
            sample["values"] = dict(window_ms=1000 * (first - start),
                                    paint_ms=1000 * (painted - start))
        if "marionette.port" in prefs:
            port = prefs["marionette.port"]
            # Never start a session on somebody else's port.
            wait_for(lambda: subprocess.run(
                ["lsof", "-nP", "-a", "-p", str(pid), f"-iTCP:{port}", "-sTCP:LISTEN"],
                stdout=subprocess.DEVNULL).returncode == 0)
            driver = Zen(port, url, pid)
        else:
            driver = Chromium(profile, url)
        if not startup:
            driver.resize()
        time.sleep(1)
        sample["bounds"] = check_window(pid)
        check_driver(driver, 1)
        yield driver, pid
    finally:
        if pid is None:
            pid = find_pid(binary, profile)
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
    sample["census"] = before = mac.census(pid, existing)
    if metric == "cpu":
        group = before["group"]
        t0 = time.monotonic()
        start = mac.usage(group)
        time.sleep(60)
        stop = mac.usage(group)
        sample["interval_s"] = time.monotonic() - t0
        sample["cpu_counters"] = [start, stop]
        sample["end_census"] = mac.census(pid, existing)
        sample["values"] = {"cpu_s": stop["cpu_s"] - start["cpu_s"]}
    else:
        sample["values"] = {"footprint_bytes": sum(before["bytes_by_pid"].values())}
    check_driver(driver, tabs)


def qualify(sample, key):
    state = sample[key] = mac.conditions()
    problems = mac.issues(state)
    if state["power"] != sample["before"]["power"]:
        problems.append("power source changed")
    if problems:
        sample["invalid"].extend(problems)
        return False
    return True


def measure(app, sample, suites):
    metric = sample["metric"]
    if sample["browser"] in PINS:
        verify(app)
    if metric == "disk":
        sample["values"] = {"allocated_bytes": int(mac.output("du", "-sk", app).split()[0]) * 1024}
        return
    root = suite_root(suites, metric) if metric in SUITES else None
    if metric in SUITES:
        sample["commit"] = SUITES[metric][1]
    with tempfile.TemporaryDirectory(prefix="open-bench-") as tmp:
        profile = Path(tmp)
        if metric == "warm":
            with Site() as priming, launch(app, profile, priming, sample, False):
                pass
            sample["priming"] = sample.pop("settings")
            time.sleep(2)
        existing = {row[2] for row in mac.processes().values()}
        with Site(root, sample["delay_ms"]) as site:
            if not qualify(sample, "at_launch"):
                return
            startup = metric in ("cold", "warm")
            with launch(app, profile, site, sample, startup) as (driver, pid):
                if not startup and not qualify(sample, "at_measurement"):
                    return
                if metric in ("navigation", "control"):
                    sample["values"] = site.navigate(driver)
                elif metric in ("area", "hidden"):
                    width, height = driver.js("return [innerWidth, innerHeight]")
                    sample["values"] = dict(width=width, height=height, page_px2=width * height)
                elif metric in SUITES:
                    sample["values"] = site.suite_score(driver, metric, sample)
                elif metric == "cpu" or metric.startswith("memory"):
                    resources(driver, site, pid, existing, sample)
                check_window(pid)
                check_driver(driver, 11 if metric == "cpu" else
                             int(metric[6:]) if metric.startswith("memory") else 1)
