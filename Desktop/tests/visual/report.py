#!/usr/bin/env python3
"""Draw judged journeys, Open and Zen side by side. Usage: report.py RUN_DIR

Writes per journey, next to its clips:
  sheet.jpg       every step: 8 frames from the last still one to the first settled one
  events.jpg      every fault: the frame before, two during, the frame after
  slow.mp4        both browsers from the same input, 4 times slower than real
and for the run: summary.md with verdicts, frame numbers and input-to-frame times."""

from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import cv2
import numpy as np

from detect import Clip
from journeys import ALL

NAMES = ("open", "zen")
FFMPEG = shutil.which("ffmpeg") or os.path.expanduser("~/.local/bin/ffmpeg")


def label(picture: np.ndarray, text: str, bad: bool = False) -> np.ndarray:
    bar = np.full((22, picture.shape[1], 3), (40, 40, 200) if bad else (40, 40, 40), np.uint8)
    cv2.putText(bar, text, (5, 16), cv2.FONT_HERSHEY_SIMPLEX, 0.45, (255, 255, 255), 1, cv2.LINE_AA)
    return np.vstack([bar, picture])


def fit(picture: np.ndarray, width: int, height: int) -> np.ndarray:
    k = min(width / picture.shape[1], height / picture.shape[0])
    small = cv2.resize(picture, (max(1, int(picture.shape[1] * k)), max(1, int(picture.shape[0] * k))),
                       interpolation=cv2.INTER_AREA if k < 1 else cv2.INTER_NEAREST)
    out = np.zeros((height, width, 3), np.uint8)
    out[: small.shape[0], : small.shape[1]] = small
    return out


def stack(rows: list[list[np.ndarray]]) -> np.ndarray:
    lines = [np.hstack(row) for row in rows]
    width = max(line.shape[1] for line in lines)
    return np.vstack([np.pad(line, ((0, 4), (0, width - line.shape[1]), (0, 0))) for line in lines])


def draw(folder: Path) -> str:
    found = {n: folder / n for n in NAMES if (folder / n / "verdict.json").exists()}
    verdict = {n: json.loads((p / "verdict.json").read_text()) for n, p in found.items()}
    wanted: dict[str, set[int]] = {n: set() for n in found}
    plan, strips = {}, []
    for n, v in verdict.items():
        for s in v["steps"]:
            a, z = s.get("first_change"), s.get("last_change")
            if a is None:
                a, z = s.get("first_frame"), s.get("last_frame")
            if a is None:
                continue
            picks = sorted({int(round(f)) for f in np.linspace(max(0, a - 1), z, 8)})
            plan[n, s["name"]] = picks
            wanted[n].update(picks)
            for e in sorted(s["events"], key=lambda e: -e.get("pixels", 1 << 30))[:4]:
                last = v["frames"] - 1
                frames = [max(0, e["frame"] - 1), e["frame"], max(e["frame"], (e["frame"] + e["until"]) // 2), min(last, e["until"] + 1)]
                strips.append((n, s["name"], e, frames))
                wanted[n].update(frames)
    kept = {n: {i: (ns, p) for i, (_, ns, p) in enumerate(Clip(path).frames()) if i in wanted[n]} for n, path in found.items()}

    rows = []
    steps = list(dict.fromkeys(name for _, name in plan))
    for name in steps:
        for n in found:
            info = next((s for s in verdict[n]["steps"] if s["name"] == name), None)
            if (n, name) not in plan:
                continue
            sent = next(s["sent"] for s in Clip(found[n]).steps["steps"] if s["name"] == name)
            bad = {f for e in info["events"] for f in range(e["frame"], e["until"] + 1)}
            rows.append([label(fit(kept[n][i][1], 340, 201), f"{n} {name} #{i} {(kept[n][i][0] - sent) / 1e6:.0f} ms", i in bad)
                         for i in plan[n, name]])
    if rows:
        cv2.imwrite(str(folder / "sheet.jpg"), stack(rows), [cv2.IMWRITE_JPEG_QUALITY, 88])
    rows = []
    for n, name, e, frames in strips:
        row = []
        for k, i in enumerate(frames):
            p = kept[n][i][1].copy()
            if "box" in e:
                x, y, w, h = e["box"]
                cv2.rectangle(p, (x - 2, y - 2), (x + w + 2, y + h + 2), (0, 0, 255), 2)
            text = f"{n} {name} {e['kind']} {e.get('ms', '')} ms" if k == 0 else ["", "first", "middle", "after"][k]
            row.append(label(fit(p, 560, 331), f"{text} #{i}", k in (1, 2)))
        rows.append(row)
    if rows:
        cv2.imwrite(str(folder / "events.jpg"), stack(rows), [cv2.IMWRITE_JPEG_QUALITY, 88])
    video(folder, found)
    return folder.name


def video(folder: Path, found: dict[str, Path]) -> None:
    clips = {n: Clip(p) for n, p in found.items()}
    w, h = 700, 432
    size = f"{w * len(clips)}x{h}"
    out = subprocess.Popen(
        [FFMPEG, "-loglevel", "error", "-y", "-f", "rawvideo", "-pix_fmt", "bgr24", "-s", size, "-r", "30", "-i", "-",
         "-c:v", "h264_videotoolbox", "-b:v", "6M", "-pix_fmt", "yuv420p", str(folder / "slow.mp4")],
        stdin=subprocess.PIPE)
    sources = {n: enumerate(c.frames()) for n, c in clips.items()}
    now = {n: next(s) for n, s in sources.items()}
    ahead = {n: next(s, None) for n, s in sources.items()}
    stamps = {n: [s["sent"] for s in c.steps["steps"]] + [c.steps["ended"]] for n, c in clips.items()}
    views: dict[str, tuple[int, np.ndarray]] = {}
    for k in range(min(len(s) for s in stamps.values()) - 1):
        length = max(s[k + 1] - s[k] for s in stamps.values())
        for tick in range(int(length / 1e9 * 120)):
            row = []
            for n, c in clips.items():
                at = min(stamps[n][k] + tick * 1e9 / 120, stamps[n][k + 1])
                while ahead[n] and ahead[n][1][1] <= at:
                    now[n], ahead[n] = ahead[n], next(sources[n], None)
                i, (_, _, picture) = now[n]
                if n not in views or views[n][0] != i:
                    views[n] = (i, fit(picture, w, h - 22))
                name = c.steps["steps"][k]["name"]
                row.append(label(views[n][1], f"{n} {name} #{i} +{tick * 1000 // 120} ms  (4x slow)"))
            out.stdin.write(np.hstack(row).tobytes())
    out.stdin.close()
    out.wait()


def summary(run: Path, folders: list[Path]) -> str:
    text = ["| Journey | Step | Open | Open: first / last changed frame | Zen | Zen: first / last changed frame |",
            "| --- | --- | --- | --- | --- | --- |"]

    def cell(s: dict | None) -> tuple[str, str]:
        if not s:
            return "not reached", ""
        faults = ", ".join(f"{e['kind']} #{e['frame']}-{e['until']}" for e in s["events"][:4])
        more = f" +{len(s['events']) - 4}" if len(s["events"]) > 4 else ""
        blind = f" (blind {s['blind_ms']} ms)" if s["verdict"] != "FAIL" and "blind_ms" in s else ""
        return (f"{s['verdict']}{': ' + faults + more if faults else ''}{blind}{' ' + s['note'] if 'note' in s else ''}",
                f"{s['input_to_first_ms']:.0f} / {s['input_to_last_ms']:.0f} ms" if "input_to_first_ms" in s else "none")

    for folder in folders:
        v = {n: json.loads((folder / n / "verdict.json").read_text()) for n in NAMES if (folder / n / "verdict.json").exists()}
        steps = {n: {s["name"]: s for s in r["steps"]} for n, r in v.items()}
        for name in dict.fromkeys(k for r in steps.values() for k in r):
            cells = [cell(steps.get(n, {}).get(name)) for n in NAMES]
            text.append(f"| {folder.name} | {name} | {cells[0][0]} | {cells[0][1]} | {cells[1][0]} | {cells[1][1]} |")
        for n, r in v.items():
            if r["error"] or r["not_driven"]:
                text.append(f"| {folder.name} | **{n}** | {r['error'] or 'not driven: ' + r['not_driven']} | | | |")
    (run / "summary.md").write_text("\n".join(text) + "\n")
    return "\n".join(text)


if __name__ == "__main__":
    cv2.setNumThreads(1)
    run = Path(sys.argv[1])
    folders = sorted((p for p in run.iterdir() if p.is_dir()), key=lambda p: [*ALL, p.name].index(p.name))
    with ProcessPoolExecutor(4) as pool:
        for name in pool.map(draw, folders):
            print(name, flush=True)
    summary(run, folders)
