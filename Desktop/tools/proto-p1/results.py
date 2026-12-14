"""Summarize saved P1 runs without launching a browser."""

import gzip
import json
import math
import os
import sys
from bisect import bisect_right
from collections import Counter, defaultdict
from pathlib import Path


def percentiles(values):
    ordered = sorted(values)
    if not ordered:
        return []
    return [round(ordered[math.ceil(len(values) * p) - 1], 3) for p in (0.50, 0.95, 0.99)]


def latency(folder):
    times = json.loads((folder / "times.json").read_text())
    starts = times["startsUs"]
    with gzip.open(folder / "switches.json.gz") as f:
        trace = json.load(f)["traceEvents"]
    pending = {}
    switches = defaultdict(list)
    for e in trace:
        if e["name"] != "TabSwitching::Latency":
            continue
        key = (e["pid"], e["id"])
        if e["ph"] == "b":
            pending[key] = e
        elif e["ph"] == "e" and key in pending:
            begin = pending.pop(key)
            i = bisect_right(starts, begin["ts"]) - 1
            switches[i].append((begin, e["ts"]))
    statuses = Counter()
    browser, cdp = [], []
    for i in range(20, len(times["ms"])):
        if len(switches[i]) != 1:
            statuses["missing or ambiguous"] += 1
            continue
        ((begin, end),) = switches[i]
        result = begin["args"]["tab_switch_measurement"]["result"]
        statuses[result] += 1
        if result == "RESULT_SUCCESS":
            browser.append((end - begin["ts"]) / 1000)
            cdp.append((end - starts[i]) / 1000)
    print(
        "INFO",
        dict(statuses),
        "browser to presentation",
        percentiles(browser),
        "CDP to presentation",
        percentiles(cdp),
        "CDP to X pixel",
        times["n"],
        times["percentiles"],
    )


def flows(folder):
    def read(name):
        return json.loads((folder / (name + ".json")).read_text())

    for name in ("native", "beta-native"):
        rows = read(name)
        print(
            name,
            [
                (a["role"], a["name"], a["selected"], a["rect"])
                for a in rows
                if a["role"] in ("page tab", "document web")
                or (a["role"] == "static" and a["name"] in ("Alpha", "Beta") and a["rect"][1] < 50)
            ],
        )
    if (folder / "shell.json").exists():
        print("CDP tabs", sum(n["role"]["value"] == "tab" for n in read("shell")["nodes"]))
    steps = read("focus")
    for k in (
        "F6-1",
        "F6-2",
        "F6-3",
        "F6-4",
        "Ctrl-L",
        "z",
        "Esc",
        "Esc-2",
        "click-edit",
        "before-shortcut",
        "Ctrl-2",
    ):
        if k in steps:
            print(
                k,
                steps[k]["native"],
                steps[k]["pages"]["Alpha"],
                steps[k].get("shell", [None, []])[1][-2:],
            )
    print("shortcut pixel", steps["afterPixel"])
    edits = read("edits")
    print(
        "z entered",
        sum(t["value"] == "z" for t in edits),
        "/",
        len(edits),
        "trusted page keydowns",
        Counter(e[4] for t in edits for e in t["keys"] if e[5]),
    )
    if (folder / "overlay.json").exists():
        hits = read("overlay")
        clicks = [(e[1], e[2]) for e in hits["page"] if e[0] == "click" and e[5]]
        shell = [(x, y) for x, y, trusted in hits["shell"] if trusted]
        print(
            "overlay",
            hits["pixels"],
            hits["before"],
            hits["after"],
            len(shell),
            len(clicks),
            "correct routes",
            shell == [(350, 400 + 5 * i) for i in range(20)]
            and clicks == [(650, 309 + 5 * i) for i in range(20)],
            "resizes",
            sum(e[0] == "resize" for e in hits["page"]),
        )
    drags = []
    destinations = Counter()
    runs = [folder]
    if folder.parent.name == "Bguest":
        runs += [folder / f"drop-{i:02}" for i in range(2, 21)]
    for run in runs:
        targets = json.loads((run / "info.json").read_text())["targets"]
        ids = {t["targetId"]: t["title"] for t in targets if t["type"] == "page"}
        for drag in json.loads((run / "drag.json").read_text()):
            drags.append(drag)
            destinations.update(
                ids.get(t, "new") for t, v in drag["targets"].items() if v.endswith("/Drop")
            )
    print(
        "drag",
        drags[0]["source"],
        drags[0]["dest"],
        len(drags),
        "destinations",
        destinations,
        "trusted events",
        Counter(
            (e[0], e[3]) for d in drags for e in d["events"] if e[5] and e[0].startswith("drag")
        ),
    )


if __name__ == "__main__":
    for name in sys.argv[1:] or ["A", "B", "Bplus", "Bguest"]:
        print(name)
        folder = Path(os.environ.get("OUT", ".re/proto-p1/final")) / name
        for count in (1, 3):
            sample = json.loads((folder / "pss" / f"memory-{count}.json").read_text())
            print(
                count,
                "windows",
                sample["markers"],
                sample["topChrome"],
                sample["pssKiB"],
                "total KiB",
                [sum(s.values()) for s in sample["pssKiB"]],
            )
        latency(folder / "switch")
        flows(folder / "flows")
