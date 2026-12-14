"""P1 browser measurements. Input is sent only to the private X server."""

import gzip
import json
import math
import time
from pathlib import Path
from time import sleep


def trace(c, out, name, work, categories="blink.user_timing"):
    c.events.clear()
    c.call("Tracing.start", categories=categories, options="record-as-much-as-possible")
    value = work()
    c.call("Tracing.end")
    while not any(e["method"] == "Tracing.tracingComplete" for e in c.events):
        c.events.append(json.loads(c.ws.recv()))
    events = [
        event
        for msg in c.events
        if msg["method"] == "Tracing.dataCollected"
        for event in msg["params"]["value"]
    ]
    with gzip.open(out / (name + ".json.gz"), "wt", compresslevel=1) as f:
        f.write(json.dumps({"traceEvents": events}))
    return value, events


def switches(c, x, out, ids, colors):
    starts = []

    def histogram():
        return c.call("Browser.getHistograms", query="Browser.Tabs.TabSwitchResult3")["histograms"]

    before = histogram()

    def run():
        times = []
        for i in range(220):
            title = "Alpha" if i % 2 else "Beta"
            start = time.monotonic()
            starts.append(round(start * 1e6))
            c.call("Target.activateTarget", targetId=ids[title])
            while x.pixel(800, 500) != colors[title]:
                if time.monotonic() - start > 5:
                    x.shot(out / "switch-failed.png")
                    print("pixel mismatch", title, x.pixel(800, 500))
                    return times
                sleep(0.0005)
            times.append(round(1000 * (time.monotonic() - start), 3))
            sleep(0.075)
        sleep(0.25)
        return times

    times, events = trace(c, out, "switches", run, "latency,blink.user_timing")
    print("trace", len(events), "events")
    measured = sorted(times[20:])
    return {
        "startsUs": starts,
        "ms": times,
        "before": before,
        "after": histogram(),
        "n": len(measured),
        "percentiles": [measured[math.ceil(len(measured) * q) - 1] for q in (0.5, 0.95, 0.99)]
        if measured
        else [],
    }


def memory(c, out, count):
    sleep(1)
    targets = c.targets()
    pages = [t for t in targets if t["type"] == "page"]
    windows = [
        c.call("Browser.getWindowForTarget", targetId=t["targetId"])["windowId"] for t in pages
    ]
    shells = [
        c.attach(t["targetId"])
        for t in targets
        if t["type"] == "browser_ui" and t["url"] == "chrome://webui-browser/"
    ]

    def mark():
        for i, s in enumerate(shells):
            c.js(s, f"performance.mark('P1-window-{i}').name")

    _, events = trace(c, out, "pss-" + str(count), mark)
    markers = {e["name"]: e["pid"] for e in events if e["name"].startswith("P1-window-")}
    assert len(markers) == len(shells)
    renderers = [
        p["id"]
        for p in c.call("SystemInfo.getProcessInfo")["processInfo"]
        if p["type"] == "renderer"
    ]
    top = [
        pid
        for pid in renderers
        if b"--top-chrome-webui"
        in Path(f"/proc/{pid}/cmdline").read_bytes().replace(b"\0", b" ").split()
    ]
    samples = []
    for _ in range(3):
        sample = {}
        for pid in sorted(set(markers.values()).union(top)):
            assert pid in renderers
            lines = Path(f"/proc/{pid}/smaps_rollup").read_text().splitlines()
            sample[pid] = int(next(l for l in lines if l.startswith("Pss:")).split()[1])
        samples.append(sample)
        sleep(0.2)
    return {
        "windows": windows,
        "markers": markers,
        "pssKiB": samples,
        "shellKiB": [sum(s[p] for p in set(markers.values())) for s in samples],
        "topChrome": top,
        "renderers": renderers,
    }


def overlay(c, x, out, shell, page):
    # Change only the WebUI, never the page's hit-testing or input dispatch.
    before = c.js(page, "logEvents.length=0; [innerWidth,innerHeight]")
    c.js(
        shell,
        """(()=>{
        const layer=document.createElement('div'), box=document.createElement('div');
        window.probeLayer=layer;
        window.hits=[];
        layer.style.cssText='position:fixed;inset:0;z-index:2147483647;pointer-events:none';
        box.style.cssText='position:absolute;top:350px;left:300px;width:200px;height:200px;'+
                          'background:#be3264;pointer-events:auto';
        box.addEventListener('click',e=>hits.push([e.clientX,e.clientY,e.isTrusted]));
        layer.append(box);document.body.append(layer);
        return true;
    })()""",
    )
    sleep(0.3)
    x.shot(out / "overlay.png")
    pixels = [x.pixel(a, 400) for a in (350, 650)]
    for i in range(20):
        for a in (350, 650):
            x.click(a, 400 + i * 5)
            sleep(0.035)
    sleep(0.3)
    hits = c.js(shell, "probeLayer.remove(); hits")
    sleep(0.1)
    return {
        "before": before,
        "after": c.js(page, "[innerWidth,innerHeight]"),
        "pixels": pixels,
        "shell": hits,
        "page": c.js(page, "logEvents"),
    }


def drag(c, x, out, ids, src, dst, first):
    def center(rect):
        a, b, w, h = rect
        return a + w // 2, b + h // 2

    a, b = center(src)
    u, v = center(dst)
    c.js(ids["Alpha"], "logEvents.length=0")
    x.move(a, b)
    sleep(0.08)
    x.button(True)
    try:
        for i in range(1, 31):
            x.move(round(a + (u - a) * i / 30), round(b + (v - b) * i / 30))
            sleep(0.012)
        sleep(0.15)
        if first:
            x.shot(out / "drag.png")
    finally:
        x.button(False)
    sleep(0.45)
    if first:
        x.shot(out / "dropped.png")
    result = {
        "source": [a, b],
        "dest": [u, v],
        "targets": {t["targetId"]: t["url"] for t in c.targets() if t["type"] == "page"},
    }
    result["events"] = c.js(ids["Alpha"], "window.logEvents")
    return result


def focus(c, x, out, ids, shell, native, deep):
    steps = {}

    def snapshot(step):
        rows = [a for a in native() if a["focused"] and a["role"] != "section"]
        result = {
            "native": [(a["role"], a["name"], a.get("text")) for a in rows],
            "pages": {
                k: c.js(s, "[document.hasFocus(),document.visibilityState]") for k, s in ids.items()
            },
        }
        if shell:
            result["shell"] = c.js(
                shell,
                "(()=>{"
                + deep
                + """
            return [document.hasFocus(),focused(),all().filter(e=>e.localName=='input'&&rect(e)[2]>0).map(e=>e.value)]
            })()""",
            )
        steps[step] = result

    x.click(800, 500)
    sleep(0.1)
    snapshot("page")
    for i in range(4):
        x.key("F6")
        snapshot("F6-" + str(i + 1))
    x.click(800, 500)
    x.key("Control_L", "l")
    snapshot("Ctrl-L")
    x.key("z")
    snapshot("z")
    x.key("Escape")
    snapshot("Esc")
    x.key("Escape")
    snapshot("Esc-2")
    x.shot(out / "escape.png")
    x.click(800, 500)
    if shell:
        c.js(
            shell,
            "(()=>{"
            + deep
            + """
            const tab=all().find(e=>e.localName=='webui-browser-tab');
            tab.focus();return focused()})()""",
        )
        snapshot("host.focus")
        # Use a real click in the shell, then reverse tab order to reach a tab control.
        x.click(500, 65)
        sleep(0.15)
        x.key("Control_L", "a")
        x.key("x")
        snapshot("click-edit")
        x.key("Escape")
        for i in range(12):
            x.key("Shift_L", "Tab")
            path = c.js(shell, "(()=>{" + deep + "return focused()})()")
            steps["shiftTab" + str(i)] = path
            if any(k.startswith("webui-browser-tab#") for k in path):
                break
    else:
        x.key("F6")
        x.key("F6")
    snapshot("before-shortcut")
    x.shot(out / "shortcut.png")
    x.key("Control_L", "2")
    sleep(0.3)
    snapshot("Ctrl-2")
    steps["afterPixel"] = x.pixel(800, 500)
    steps["events"] = c.js(ids["Alpha"], "logEvents")
    return steps


def repeat_edit(c, x, page, shell, native, deep):
    """Repeat from a page click, including one letter with no submission."""
    rows = []
    for _ in range(20):
        x.click(800, 500)
        sleep(0.1)
        c.js(page, "logEvents.length=0")
        x.key("Control_L", "l")
        x.key("z")
        if shell:
            value = c.js(
                shell,
                "(()=>{"
                + deep
                + """
                return all().find(e=>e.localName=='input'&&rect(e)[2]>0).value})()""",
            )
        else:
            value = next(
                (a["text"] for a in native() if a["focused"] and a["role"] == "entry"), None
            )
        x.key("Escape")
        x.key("Escape")
        rows.append({"value": value, "keys": c.js(page, "logEvents.filter(e=>e[0]=='keydown')")})
    return rows
