#!/usr/bin/env python3
"""Record journeys in Open Desktop and Zen on this Mac. See README.md.

Frames are only recorded here. detect.py judges them and report.py draws them."""

from __future__ import annotations

import argparse
import json
import os
import shutil
import subprocess
import sys
import time
import traceback
from pathlib import Path

import pages
from drivers import WINDOW, NotDriven, Open, Zen, ticks
from journeys import ALL, CONTROL

REGION = (20, 33, 1400, 840)  # Holds WINDOW, its shadow and the ticker strip.
LAUNCHER = Path.home() / "Applications" / "OpenCapture.app"
HERE = Path(__file__).resolve().parent


class Recorder:
    """The recorder runs under OpenCapture.app, which holds the permission."""

    def __init__(self, out: Path, helper: Path, limit: float, pids: list[int], scale: int) -> None:
        self.out = out
        log = out / "recorder.log"
        self.job = subprocess.Popen(
            ["/usr/bin/open", "-n", "-W", str(LAUNCHER), "--args", str(HERE / "pixels.sh"), str(log),
             str(helper), str(out), *map(str, REGION), str(scale), str(limit), *map(str, pids)])
        end = time.monotonic() + 15
        while not (out / "ready").exists():
            if time.monotonic() > end or self.job.poll() is not None:
                raise RuntimeError(f"recorder did not start: {log.read_text() if log.exists() else 'no log'}")
            time.sleep(0.02)

    def stop(self) -> None:
        (self.out / "stop").touch()
        self.job.wait(timeout=60)
        if not (self.out / "index.json").exists():
            raise RuntimeError(f"recorder failed: {(self.out / 'recorder.log').read_text()}")


def intruders(out: Path, pid: int, restart: bool) -> str:
    """Name what another application did to this take, if anything."""
    index = json.loads((out / "index.json").read_text())
    if others := set(index["opened_by"]) - {pid}:
        return f"windows opened by {sorted(others)}"
    # Before a recorded launch, some other application has the focus.
    if not restart and (others := set(index["front"]) - {pid}):
        return f"focus taken by {sorted(others)}"
    return ""


def expected(expect: dict) -> dict:
    """The journey's window rectangles, as points of the recorded region."""
    dx, dy = WINDOW[0] - REGION[0], WINDOW[1] - REGION[1]
    place = lambda r: [r["x"] + dx, r["y"] + dy, r["width"], r["height"]]
    out = dict(expect)
    for name in {"grows", "shrinks"} & set(out):
        out[name] = place(out[name])
    if "fills" in out:
        out["fills"] = [{"rect": place(r), "sides": sides} for r, sides in out["fills"]]
    return out


def record(name: str, make, out: Path, helper: Path, url: str, scale: int) -> dict:
    journey = (ALL | CONTROL)[name]()
    out.mkdir(parents=True)
    browser = make(out)
    result = {"journey": name, "browser": browser.name, "window": WINDOW, "steps": []}
    recorder = None
    try:
        if name != "launch":
            browser.start()
            browser.attach()
            if browser.name == "zen":
                browser.place()
            time.sleep(1.0)
            journey.setup(browser, url)
            time.sleep(0.4)
        if journey.restart:
            if name == "restore":
                browser.quit()
            recorder = Recorder(out, helper, journey.limit, [], scale)
            result["steps"].append({"name": name, "sent": ticks()})
            browser.start()
            browser.attach()
            result["steps"][-1]["returned"] = ticks()
            time.sleep(2.5)
        else:
            recorder = Recorder(out, helper, journey.limit, [browser._proc.pid], scale)
            steps = journey.steps(browser, url)
            while True:
                journey.expect = {}
                # The generator runs a step's input after its yield, so the
                # stamp taken here is just before the input is sent.
                try:
                    step = next(steps)
                except StopIteration:
                    break
                finally:
                    if journey.expect:
                        result["steps"][-1]["expect"] = expected(journey.expect)
                result["steps"].append({"name": step, "sent": ticks()})
    except NotDriven as error:
        result["not_driven"] = str(error)
    except Exception as error:  # A broken journey is a result, and the next one still runs.
        result["error"] = f"{type(error).__name__}: {error}"
        (out / "error.txt").write_text(traceback.format_exc())
    finally:
        result["ended"] = ticks()
        if recorder:
            recorder.stop()
            result["intruders"] = intruders(out, browser._proc.pid if browser._proc else 0, journey.restart)
        result["argv"] = browser.argv if hasattr(browser, "argv") else []
        result["version"] = getattr(browser, "version", "unknown")
        browser.close()
        shutil.rmtree(browser.profile_dir, ignore_errors=True)
    (out / "steps.json").write_text(json.dumps(result, indent=1))
    return result


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open", type=Path, help="Open Desktop .app")
    parser.add_argument("--zen", type=Path, help="A private copy of Zen.app")
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--bin", type=Path, required=True, help="folder with recorder and pointer.dylib")
    parser.add_argument("--journey", action="append", choices=[*ALL, *CONTROL],
                        help="default: all but control")
    parser.add_argument("--no-pointer", action="store_true",
                        help="start Open without the preloaded pointer; steps that need it then fail")
    parser.add_argument("--scale", type=int, default=1, help="captured pixels per point")
    args = parser.parse_args()
    if not args.no_pointer:
        os.environ["OPEN_VISUAL_DYLIB"] = str(args.bin / "pointer.dylib")
    url = pages.serve()
    makers = {}
    if args.open:
        makers["open"] = lambda out: Open(args.open, url, out)
    if args.zen:
        makers["zen"] = lambda out: Zen(args.zen, url, out)
    for name in args.journey or ALL:
        for browser, make in makers.items():
            start = time.monotonic()
            out = args.out / name / browser
            for take in range(3):
                shutil.rmtree(out, ignore_errors=True)
                r = record(name, make, out, args.bin / "recorder", url, args.scale)
                if not r.get("intruders"):
                    break
                print(f"{name:16} {browser:5} take {take + 1} discarded: {r['intruders']}", flush=True)
            state = r.get("intruders") or r.get("error") or r.get("not_driven") or "recorded"
            print(f"{name:16} {browser:5} {time.monotonic() - start:5.1f}s {state}", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
