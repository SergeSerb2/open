#!/usr/bin/env python3
"""Judge recorded journeys. Usage: detect.py CLIP_DIR...   (writes verdict.json)

A clip fails on:
  flicker  an area changes and returns to its earlier pixels within 130 ms, and
           the change is not content that moved in from next to it
  jump     the same, but the content moved away and came back
  flash    an area turns one flat color that is in neither the settled picture
           before the step nor the one after it
  vanish   the page's magenta frame disappears while the step has it before and after
  reverse  an edge of the page or window moves back against its own direction
  edge-slip a split divider drag displaces or clips the fixed outer page border
  lag      the page's edge trails the window's edge by more than 8 points
  band     the settled page ends more than 8 points inside the pane it belongs to
  white    a white area in a growing Peek or a white strip during Mac window growth
  plate    a Peek covers its whole rectangle without growing to it
  backdrop the page behind a closing Peek returns to full contrast in one step
  late-row the split panes finish before the sidebar changes its rows
  snap     something that must move is at its end after fewer than 3 positions between
  leap     a closing Peek or a split pane covers over a fifth of its way in one 120 Hz refresh
  blink    the page of an opening Peek shows, vanishes behind its cover and shows again

The last eight need to know what the step is for, so they run only where the journey
says so in `Journey.expect`: `fills`, `grows`, `shrinks` and `moves`.

In a step that must grow or shrink, two pages of different size pass over each other. A
flicker, a jump or a flash of up to 2 frames can then be the passing content. Such an
event is marked `passing`: it does not fail the step, but the step cannot pass without a
look at it. Panes of a split keep their size. What they carry along with their edges is
known, so a flicker or jump there counts unless it moved exactly with an edge.

All distances are points: a capture with more pixels is judged at one pixel per point.

A clip with none of these passes only if the capture saw enough to say so: no two
captured frames in the moving part may be more than 2 refreshes (17 ms at 120 Hz)
apart. Otherwise it is INCONCLUSIVE. A PASS reports `blind_ms`: a fault that lasted
no longer than that could have fallen between two captured frames."""

from __future__ import annotations

import ctypes
import json
import sys
from collections import deque
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import cv2
import numpy as np

TILE = 4
AWAY, BACK = 16, 5  # Tile color distance that counts as changed, and as returned.
RETURN_MS = 130
MIN_POSITIONS = 3  # Positions between start and end that make a movement.
MIN_TILES = 40  # 640 px: a caret or a one-pixel line is smaller.
FLASH_TILES = 500
DIM = 0.3  # Strength of the page behind an open Peek, from pane_motion.cc.
BLINK = 0.03  # The least strength at which the frame of a Peek's page counts as seen.
LEAP = 0.2  # The largest part of the way in one refresh of a 120 Hz screen.
CLOSE_LEAP = 0.3  # The same for the first step of a closing Peek: its curve is steepest there, and one refresh can be missed.
LZ4 = 0x100

_lib = ctypes.CDLL("/usr/lib/libcompression.dylib")
_lib.compression_decode_buffer.restype = ctypes.c_size_t


class Clip:
    def __init__(self, path: Path) -> None:
        self.path = path
        self.index = json.loads((path / "index.json").read_text())
        self.steps = json.loads((path / "steps.json").read_text())
        self.dense = self.index["scale"]  # Captured pixels per point.
        self.w, self.h = self.index["width"] // self.dense, self.index["height"] // self.dense
        self.scale = 1
        self.cell = int(self.index["ticker"]["cell"])

    def frames(self):
        """Yield (refresh number, ns, BGR picture without the ticker strip, a pixel per point)."""
        w, h = self.index["width"], self.index["height"]
        size = w * h * 4
        now, delta = np.zeros(size, np.uint8), np.empty(size, np.uint8)
        data = np.memmap(self.path / "frames.bin", np.uint8, "r")
        last = None
        for row in self.index["frames"]:
            part = np.ascontiguousarray(data[row["offset"]:row["offset"] + row["length"]])
            got = _lib.compression_decode_buffer(
                delta.ctypes.data_as(ctypes.c_void_p), ctypes.c_size_t(size),
                part.ctypes.data_as(ctypes.c_void_p), ctypes.c_size_t(len(part)), None, LZ4)
            if got != size:
                raise RuntimeError(f"{self.path}: damaged frame")
            now ^= delta
            picture = now.reshape(h, w, 4)
            y = h - self.cell // 2
            lit = picture[y, self.cell // 2: self.cell * 16: self.cell, 1] > 128
            count = int(np.dot(lit, 1 << np.arange(16)))
            if last is not None and count < last - 1000:
                count += 1 << 16
            last = count
            picture = picture[: h - self.cell - TILE * self.dense, :, :3]
            if self.dense > 1:
                picture = cv2.resize(picture, None, fx=1 / self.dense, fy=1 / self.dense, interpolation=cv2.INTER_AREA)
            yield count, row["display"] * self.index["ns_per_tick"], picture.copy()


def tiles(picture: np.ndarray) -> np.ndarray:
    h, w = picture.shape[:2]
    return cv2.resize(picture, (w // TILE, h // TILE), interpolation=cv2.INTER_AREA)


def distance(a: np.ndarray, b: np.ndarray) -> np.ndarray:
    return cv2.absdiff(a, b).max(axis=2)


def areas(mask: np.ndarray, least: int):
    count, labels, stats, _ = cv2.connectedComponentsWithStats(mask.astype(np.uint8), connectivity=8)
    for n in range(1, count):
        x, y, w, h, size = stats[n]
        if size >= least and w > 2 and h > 2:
            yield labels == n, (int(x), int(y), int(w), int(h)), int(size)


def shift(old: np.ndarray, new: np.ndarray, box: tuple[int, int, int, int]):
    """Best move (dx, dy) that explains `new` inside box from `old`, or None."""
    pad, reach = 12, 110
    x, y, w, h = (v * TILE for v in box)
    H, W = new.shape[:2]
    x0, y0, x1, y1 = max(0, x - pad), max(0, y - pad), min(W, x + w + pad), min(H, y + h + pad)
    X0, Y0, X1, Y1 = max(0, x0 - reach), max(0, y0 - reach), min(W, x1 + reach), min(H, y1 + reach)
    patch = new[y0:y1, x0:x1]
    fit = cv2.matchTemplate(old[Y0:Y1, X0:X1], patch, cv2.TM_SQDIFF) / patch.size
    still = max(float(fit[y0 - Y0, x0 - X0]), 1e-3)
    best, _, at, _ = cv2.minMaxLoc(fit)
    if best > 0.25 * still:
        return None
    return X0 + at[0] - x0, Y0 + at[1] - y0


def carried(old: np.ndarray, new: np.ndarray, box: tuple[int, int, int, int], was: tuple, now: tuple) -> bool:
    """Whether `new` inside box is `old`, moved by as much as an upright page edge moved."""
    x, y, w, h = (v * TILE for v in box)
    patch, H, W = new[y:y + h, x:x + w], *new.shape[:2]
    still = float(cv2.matchTemplate(old[y:y + h, x:x + w], patch, cv2.TM_SQDIFF)[0, 0])
    for dx in {v - u for u in was for v in now if max(u, v) < 100000 and 2 < abs(v - u) < 220}:
        # The part of the box that the edge uncovered or covered did not move with it.
        X0, X1 = max(0, x - dx - 2), min(W, x + w - dx + 2)
        Y0, Y1 = max(0, y - 14), min(H, y + h + 14)
        if X1 - X0 < w or Y1 - Y0 < h:
            continue
        if cv2.matchTemplate(old[Y0:Y1, X0:X1], patch, cv2.TM_SQDIFF).min() < 0.25 * still:
            return True
    return False


def edges(picture: np.ndarray) -> dict[str, float] | None:
    """Page frame and window edges, in captured pixels."""
    p = picture.astype(np.int16)
    out = {}
    ring = (p[:, :, 0] > 190) & (p[:, :, 2] > 190) & (p[:, :, 1] < 110)
    cols, rows = ring.sum(0), ring.sum(1)
    if cols.max() > 60 and rows.max() > 60:
        xs, ys = np.flatnonzero(cols > 0.5 * cols.max()), np.flatnonzero(rows > 0.5 * rows.max())
        out |= {"page_left": xs[0], "page_right": xs[-1], "page_top": ys[0], "page_bottom": ys[-1]}
        # While a page slides, one of its sides can be outside the window.
        if xs[-1] - xs[0] < 60:
            del out["page_left"], out["page_right"]
            out["page_part"] = xs[0]
        if ys[-1] - ys[0] < 60:
            del out["page_top"], out["page_bottom"]
    h, w = ring.shape
    for line, low, high in ((p[h // 2], "window_left", "window_right"), (p[:, w // 2], "window_top", "window_bottom")):
        b, g, r = line[:, 0], line[:, 1], line[:, 2]
        inside = np.flatnonzero(~((abs(g - 0.556 * b) < 8) & (abs(r - 0.25 * b) < 8)))
        if len(inside) > 100:
            out |= {low: inside[0], high: inside[-1]}
    return {k: float(v) for k, v in out.items()}


def ring_lines(picture: np.ndarray) -> tuple[int, ...]:
    """Places of the upright and level parts of all undimmed page frames, in captured pixels."""
    p = picture.astype(np.int16)
    ring = (p[:, :, 0] > 190) & (p[:, :, 2] > 190) & (p[:, :, 1] < 110)
    out = []
    for offset, sums in ((0, ring.sum(0)), (100000, ring.sum(1))):
        on = np.concatenate(([False], sums > 60, [False]))
        out += [int(v) + offset for v in np.flatnonzero(on[1:] & ~on[:-1])]
    return tuple(out)


def pixels(clip, rect: list[float]) -> tuple[int, int, int, int]:
    """Left, top, right and bottom of a rectangle given in points of the captured region."""
    x, y, w, h = (v * clip.scale for v in rect)
    return round(x), round(y), round(x + w), round(y + h)


def bands(clip, picture: np.ndarray, fills: list[dict]) -> list[dict]:
    """Sides of a pane that the settled page does not reach."""
    p = picture.astype(np.int16)
    ring = (p[:, :, 0] > 190) & (p[:, :, 2] > 190) & (p[:, :, 1] < 110)
    near, out = round(8 * clip.scale), []
    for fill in fills:
        x0, y0, x1, y1 = pixels(clip, fill["rect"])
        inside = ring[max(0, y0): y1, max(0, x0): x1]
        # Lines of pixels from each side inward, as columns of one array.
        looks = {"left": inside.T, "right": inside.T[::-1], "top": inside, "bottom": inside[::-1]}
        for side in fill["sides"]:
            look = looks[side]
            if look[:near + 1].any(axis=0).mean() < 0.8:
                lit = np.flatnonzero(look.mean(axis=1) > 0.5)
                out.append({"kind": "band", "side": side, "points": round(float(lit[0]) / clip.scale, 1) if len(lit) else None})
    return out


def behind(clip, t: np.ndarray, rect: list[float]) -> np.ndarray:
    """Main color of the page behind a Peek, from a strip that stays free to the left of it."""
    x0, y0, _, y1 = (v // TILE for v in pixels(clip, rect))
    reach = round(70 * clip.scale) // TILE, round(30 * clip.scale) // TILE  # Outside the shadow.
    return np.median(t[y0:y1, x0 - reach[0]: x0 - reach[1]].reshape(-1, 3), axis=0)


def covered(clip, t: np.ndarray, rect: list[float], limit: int) -> float:
    """Part of a Peek's final rectangle that does not show the page behind it."""
    x0, y0, x1, y1 = (v // TILE for v in pixels(clip, rect))
    return float((np.abs(t[y0:y1, x0:x1].astype(np.int16) - behind(clip, t, rect)).max(axis=2) > limit).mean())


def dimmed(source: np.ndarray, strips: np.ndarray, n: int, back: int) -> np.ndarray:
    """The page behind a Peek as picture n must show it.

    source is the page without the Peek. The page goes from full strength to
    DIM over the color of the window. strips has the main color of the free
    strip in each picture, and `back` is the picture with the page at DIM.
    """
    full = strips[-1 - back]
    window = (strips[back] - DIM * full) / (1 - DIM)
    way = full - window
    strength = np.clip((strips[n] - window) @ way / max(way @ way, 1), 0, 1)
    return window + (source - window) * strength


def judge(path: Path) -> dict:
    clip = Clip(path)
    counts, times, small, lines, places, events = [], [], [], [], [], []
    ends, last = [s["sent"] for s in clip.steps["steps"][1:]] + [clip.steps["ended"]], {}
    recent: deque = deque()  # (n, ns, picture, tiles, changed tiles)
    for n, (count, ns, picture) in enumerate(clip.frames()):
        t = tiles(picture)
        changed = distance(t, recent[-1][3]) > AWAY if recent else np.zeros(t.shape[:2], bool)
        counts.append(count)
        times.append(ns)
        small.append(t)
        lines.append(edges(picture) if changed.any() or not lines else lines[-1])
        places.append(ring_lines(picture) if changed.any() or not places else places[-1])
        if step_at := [i for i, end in enumerate(ends) if ns < end]:
            last[step_at[0]] = picture
        recent.append([n, ns, picture, t, changed])
        while ns - recent[1][1] > RETURN_MS * 1e6 if len(recent) > 1 else False:
            recent.popleft()
        if changed.any():
            for k in range(1, len(recent) - 1):
                before, start = recent[k - 1], recent[k]
                if start[4].sum() < MIN_TILES:
                    continue
                mask = start[4] & (distance(t, before[3]) < BACK)
                if mask.sum() < MIN_TILES:
                    continue
                for area, box, size in areas(mask, MIN_TILES):
                    start[4] &= ~area
                    come = shift(before[2], start[2], box)
                    kind = "flicker"
                    if come:
                        go = shift(recent[-2][2], picture, box)
                        if not go or come[0] * go[0] + come[1] * go[1] >= 0:
                            continue  # Content passed over this place.
                        kind = "jump"
                    peak = int(distance(start[3], before[3])[area].max())
                    flat = start[3][area].std(axis=0).max() < 6
                    color = [int(v) for v in start[3][area].mean(axis=0)[::-1]]
                    events.append({"kind": kind, "frame": start[0], "until": n, "ms": round((ns - start[1]) / 1e6, 1),
                                   "box": [v * TILE for v in box], "pixels": size * TILE * TILE, "peak": peak,
                                   "flat_color": color if flat else None, "moved": come,
                                   "carried": carried(before[2], start[2], box, places[before[0]], places[start[0]])})
    times, small = np.array(times), np.array(small)
    # The ticker changes at every refresh, so each refresh without a captured
    # frame was missed. Display times count the refreshes; the ticker's own
    # number checks them.
    ticker, counts = np.array(counts), np.round((times - times[0]) * clip.index["refresh_hz"] / 1e9).astype(int)
    steps = clip.steps["steps"]
    found = []
    for i, step in enumerate(steps):
        end = steps[i + 1]["sent"] if i + 1 < len(steps) else clip.steps["ended"]
        found.append(judge_step(clip, step, end, counts, times, small, lines, places, last.get(i), events))
    if clip.steps.get("intruders"):  # Not a picture of the browser alone.
        for s in found:
            s["verdict"] = "INCONCLUSIVE"
    first = steps[0]["sent"] if steps else 0
    stray = [e for e in events if times[e["frame"]] < first]
    verdicts = [s["verdict"] for s in found]
    result = {
        "journey": clip.steps["journey"], "browser": clip.steps["browser"], "version": clip.steps["version"],
        "error": clip.steps.get("error") or clip.steps.get("intruders"), "not_driven": clip.steps.get("not_driven"),
        "frames": len(times), "refreshes": int(counts[-1] - counts[0] + 1),
        "captured_fps": round((len(times) - 1) / ((times[-1] - times[0]) / 1e9), 1),
        "missed_refreshes": int(counts[-1] - counts[0] + 1 - len(times)),
        "ticker_disagrees": int((np.abs(np.diff(ticker) - np.diff(counts)) > 1).sum()),
        "verdict": "FAIL" if "FAIL" in verdicts else "INCONCLUSIVE" if "INCONCLUSIVE" in verdicts or not verdicts else "PASS",
        "steps": found, "before_first_step": stray,
    }
    (path / "verdict.json").write_text(json.dumps(result, indent=1))
    np.savez_compressed(path / "track.npz", counts=counts, times=times)
    return result


def whole_shape(t: np.ndarray, seed: np.ndarray) -> tuple[float, float, int]:
    """Center and size of the one-color shape that the seed area is part of."""
    color = np.median(t[seed], axis=0)
    _, labels, stats, centers = cv2.connectedComponentsWithStats(
        (np.abs(t.astype(np.int16) - color).max(axis=2) < 8).astype(np.uint8), connectivity=8)
    label = np.bincount(labels[seed]).argmax()
    return centers[label][0] * TILE, centers[label][1] * TILE, int(stats[label][4])


def judge_step(clip, step, end, counts, times, small, lines, places, settled, events) -> dict:
    inside = np.flatnonzero((times >= step["sent"]) & (times < end))
    out = {"name": step["name"], "events": [], "verdict": "INCONCLUSIVE"}
    if len(inside) < 2:
        return out | {"note": "no frames"}
    a, z = max(0, inside[0] - 1), inside[-1]
    before, after = small[a], small[z]
    moving = [n for n in inside if n > 0 and (distance(small[n], small[n - 1]) > 2).sum() >= 12]
    out |= {"first_frame": int(a), "last_frame": int(z)}
    expect = step.get("expect", {})
    peek = expect.get("grows") or expect.get("shrinks")
    passing = bool(peek or expect.get("moves"))
    if not moving:
        return out | {"note": "nothing changed on screen"}
    first, last = moving[0], moving[-1]
    gaps = np.diff(counts[max(0, first - 1): last + 1])
    out |= {
        "first_change": int(first), "last_change": int(last),
        "input_to_first_ms": round((times[first] - step["sent"]) / 1e6, 1),
        "input_to_last_ms": round((times[last] - step["sent"]) / 1e6, 1),
        "changed_frames": len(moving), "longest_gap_refreshes": int(gaps.max()),
        "missed_refreshes": int((gaps - 1).sum()),
        # A fault that lasted no longer than this could sit in a capture gap.
        "blind_ms": round(float(gaps.max() - 1) * 1000 / clip.index["refresh_hz"], 1),
    }
    found = [{k: v for k, v in e.items() if k != "carried"} for e in events
             if inside[0] <= e["frame"] <= z and not (expect.get("moves") and e["carried"])]

    if clip.steps["journey"] == "window-growth":
        # A single tile wide strip along either edge is enough. The new tab
        # itself can be white, so only judge its surrounding window frame.
        strip = None
        for n in range(first, last + 1):
            white = cv2.inRange(small[n], (251, 251, 251), (255, 255, 255))
            if step["name"] == "new-window":
                x, y, w, h = clip.steps["window"]
                left, top = clip.index["region"][:2]
                right = (x + w - left - 6) * clip.scale // TILE
                bottom = (y + h - top - 6) * clip.scale // TILE
                white[:bottom, :right] = 0
            length = 120 * clip.scale // TILE
            if not any(cv2.erode(white, np.ones(shape, np.uint8), borderValue=0).any()
                       for shape in ((1, length), (length, 1))):
                strip = None
                continue
            if strip is None:
                strip = {"kind": "white", "frame": n}
                found.append(strip)
            strip["until"] = n
            strip["ms"] = round((times[min(n + 1, z)] - times[strip["frame"]]) / 1e6, 1)

    if "grows" in expect:
        # A moving rectangle can escape the stationary flash test. Neither the
        # colored fixtures nor Lift's light and dark card fills are white.
        x0, y0, x1, y1 = (v // TILE for v in pixels(clip, peek))
        for n in moving:
            white = cv2.inRange(small[n][y0:y1, x0:x1], (251, 251, 251), (255, 255, 255))
            hit = max(areas(white, FLASH_TILES), key=lambda c: c[2], default=None)
            if hit:
                x, y, w, h = hit[1]
                found.append({"kind": "white", "frame": n, "until": n,
                              "box": [(x0 + x) * TILE, (y0 + y) * TILE, w * TILE, h * TILE]})
                break

    # Flat areas in colors the settled pictures do not have.
    low = np.minimum(before, after).astype(np.int16) - 20
    high = np.maximum(before, after).astype(np.int16) + 20
    flash = None
    if peek:
        strips = np.array([behind(clip, t, peek) for t in small[a:z + 1]])
        # An opening card can come near to the color of the page while its cover fades. When a card
        # closes, the thin lines of that page become darker, and they are not a part of the card.
        part = np.array([covered(clip, t, peek, 14 if "grows" in expect else 30) for t in small[a:z + 1]])
        shut, dim = (before, -1) if "grows" in expect else (after, 0)
    for n in range(first, last + 1):
        t = small[n].astype(np.int16)
        strange = ((t < low) | (t > high)).any(axis=2)
        if "grows" in expect and (part[n - a] < 0.9 * part[-1] or page_shows(clip, small[n], peek) > 0.4):
            # A cover belongs to a card that still grows, and to a page that appears through it.
            x0, y0, x1, y1 = (v // TILE for v in pixels(clip, peek))
            strange[y0:y1 + 1, x0:x1 + 1] = False
        if peek:  # The page behind a Peek dims to colors that neither picture has here.
            strange &= np.abs(t - strips[n - a]).max(axis=2) > 14
            strange &= np.abs(t - dimmed(shut.astype(float), strips, n - a, dim)).max(axis=2) > 14
        hit = None
        if strange.sum() >= FLASH_TILES:
            # A flat area has almost no local change of color.
            flat = cv2.morphologyEx(small[n], cv2.MORPH_GRADIENT, np.ones((3, 3), np.uint8)).max(axis=2) < 6
            hit = max(areas(strange & flat, FLASH_TILES), key=lambda c: c[2], default=None)
        whole = hit and whole_shape(small[n], hit[0])
        if hit and flash and flash["until"] == n - 1:
            flash["until"] = n
            flash["path"].append(whole)
            if hit[2] * TILE * TILE > flash["pixels"]:
                flash |= {"pixels": hit[2] * TILE * TILE, "box": [v * TILE for v in hit[1]]}
        elif hit:
            color = [int(v) for v in small[n][hit[0]].mean(axis=0)[::-1]]
            flash = {"kind": "flash", "frame": n, "until": n, "box": [v * TILE for v in hit[1]],
                     "pixels": hit[2] * TILE * TILE, "flat_color": color, "path": [whole]}
            found.append(flash)
    # A flash stays in place. A flat thing that keeps its size and travels is an
    # object that moves across the page.
    for e in [e for e in found if e["kind"] == "flash"]:
        (x0, y0, s0), (x1, y1, s1) = (path := e.pop("path"))[len(path) // 4], path[-1 - len(path) // 4]
        if abs(x1 - x0) + abs(y1 - y0) > 24 and 0.6 < s1 / s0 < 1.6:
            found.remove(e)
        else:
            e["ms"] = round((times[min(e["until"] + 1, len(times) - 1)] - times[e["frame"]]) / 1e6, 1)

    # Edges of the page and the window.
    track = lines[a: z + 1]
    # The page behind a Peek dims, and the card covers its frame.
    if not peek and all({"page_left", "page_part"} & set(track[n]) for n in (0, -1)):
        gone = [a + n for n, e in enumerate(track) if "page_left" not in e and "page_part" not in e]
        if gone:
            found.append({"kind": "vanish", "frame": gone[0], "until": gone[-1], "frames": len(gone),
                          "ms": round((times[min(gone[-1] + 1, len(times) - 1)] - times[gone[0]]) / 1e6, 1)})
    divider = clip.steps["journey"] == "split-view" and step["name"].startswith("resize-")
    if divider:
        # A clipped outer border makes the divider look like the right edge.
        # Track the actual border, including its disappearance for one refresh.
        outer = max((x for x in places[a] if x < 100000), default=None)
        if outer is None:
            out["note"] = "no right border before the drag"
        else:
            for n in range(a + 1, z + 1):
                if not any(abs(x - outer) <= clip.scale for x in places[n]):
                    found.append({"kind": "edge-slip", "frame": n, "until": n,
                                  "box": [int(outer - 8 * clip.scale), 0, int(16 * clip.scale), clip.h]})
                    break
    out["edges"] = {}
    for name in ("page_left", "page_right", "page_top", "page_bottom", "window_left", "window_right", "window_bottom"):
        at = [(a + n, e[name]) for n, e in enumerate(track) if name in e]
        if len(at) < 3:
            continue
        x = np.array([v for _, v in at]) / clip.scale
        total = x[-1] - x[0]
        if x.max() - x.min() < 4:
            continue
        jumps = np.abs(np.diff(x))
        out["edges"][name] = {"from": x[0], "to": x[-1], "positions": len(np.unique(x)), "largest_step": float(jumps.max())}
        toward = np.sign(total) if abs(total) >= 4 else np.sign(x[np.argmax(abs(x - x[0]))] - x[0])
        s = x * toward
        back = np.maximum.accumulate(s) - s
        # In a step that moves pages, these edges belong to different pages in turn.
        if back.max() >= 6 and not (passing and name.startswith("page")) and not (divider and name == "page_right"):
            n = int(back.argmax())
            found.append({"kind": "reverse", "edge": name, "frame": at[n][0], "until": at[n][0], "points": float(back.max())})
    for page, window in (("page_right", "window_right"), ("page_bottom", "window_bottom")):
        gap = [(a + n, (e[window] - e[page]) / clip.scale) for n, e in enumerate(track) if page in e and window in e]
        if len(gap) < 3 or window not in out["edges"]:
            continue
        rest = gap[-1][1]
        late = [(n, abs(g - rest)) for n, g in gap if abs(g - rest) > 8]
        if late:
            worst = max(late, key=lambda v: v[1])
            found.append({"kind": "lag", "edge": page, "frame": worst[0], "until": worst[0], "points": round(worst[1], 1),
                          "frames": len(late)})

    # What the journey says that this step must do.
    for e in bands(clip, settled, expect.get("fills", [])):
        found.append(e | {"frame": int(z), "until": int(z)})
    if peek and abs(part[-1] - part[0]) < 0.3:
        out["note"] = "the Peek did not open or close"
        peek = None
    if peek:
        part = (part - part[0]) / (part[-1] - part[0])
        out |= movement(found, "plate" if "grows" in expect else "snap", a, (part > 0.1) & (part < 0.9), part >= 0.9, counts)
        if "grows" in expect:
            show = np.array([page_shows(clip, t, peek) for t in small[a:z + 1]])
            peak = np.maximum.accumulate(show)
            after = np.maximum.accumulate(show[::-1])[::-1]
            hidden = np.flatnonzero((peak > BLINK) & (show < 0.4 * peak) & (after > peak))
            if len(hidden):
                found.append({"kind": "blink", "frame": a + int(hidden[0]), "until": a + int(hidden[-1])})
        else:
            # The card's area is the square of its size.
            leap(found, a, 1 - np.sqrt(np.clip(1 - part, 0, 1)), times, CLOSE_LEAP)
        if "shrinks" in expect:
            # Sample the source beyond the card. Its dimming must unwind even
            # when window.close() destroyed the preview's renderer.
            delta = strips[-1] - strips[0]
            if np.linalg.norm(delta) > 15:
                tone = (strips - strips[0]) @ delta / (delta @ delta)
                intermediate = (tone > 0.1) & (tone < 0.9)
                result = movement(found, "backdrop", a, intermediate, tone >= 0.9, counts)
                out["backdrop_positions"] = result["positions"]
        back = np.maximum.accumulate(part) - part
        if back.max() > 0.1:
            n = a + int(back.argmax())
            found.append({"kind": "reverse", "edge": "peek", "frame": n, "until": n, "part": round(float(back.max()), 2)})
    if expect.get("moves"):
        same = lambda p, q: len(p) == len(q) and all(abs(u - v) <= 2 for u, v in zip(p, q))
        track = places[a: z + 1]
        between = np.array([not same(p, track[0]) and not same(p, track[-1]) for p in track])
        there = np.array([same(p, track[-1]) for p in track])
        if there[0]:
            found.append({"kind": "snap", "frame": int(first), "until": int(first), "positions": 0})
        else:
            new = np.array([n == 0 or not same(track[n], track[n - 1]) for n in range(len(track))])
            out |= movement(found, "snap", a, between & new, there, counts)
            if (clip.steps["journey"] == "split-view" and clip.steps["browser"] == "open"
                    and "page_left" in lines[a]):
                pane_way(found, a, places[a:z + 1], times)
                # The fixture opens with its docked sidebar on the left. Use
                # only tiles that change between the two settled row layouts.
                left = int(lines[a]["page_left"] - 12 * clip.scale) // TILE
                rows = np.s_[round(110 * clip.scale / TILE):-round(70 * clip.scale / TILE), :left]
                mask = distance(before[rows], after[rows]) > 16
                if mask.sum() >= MIN_TILES:
                    end_panes = a + int(np.flatnonzero(there)[0])
                    row = next(n for n in range(a, z + 1)
                               if (distance(small[n][rows], after[rows])[mask] < 8).mean() > 0.5)
                    out["row_frame"] = row
                    if row > end_panes:
                        found.append({"kind": "late-row", "frame": end_panes, "until": row - 1})
    out["events"] = [e | {k: int(v) for k, v in e.items() if isinstance(v, np.integer)} for e in sorted(found, key=lambda e: e["frame"])]
    if passing:
        # The card and the page behind it pass over each other until the card is at rest.
        rest = int(a + np.flatnonzero(np.abs(part - part[-1]) > 0.02).max(initial=0)) + 1 if peek else 0
        for e in out["events"]:
            e["passing"] = (e["kind"] in ("flicker", "jump") and e["frame"] <= rest
                            or e["kind"] == "flash" and e["until"] - e["frame"] < 2)
    sure = [e for e in out["events"] if not e.get("passing")]
    out["verdict"] = ("FAIL" if sure else "INCONCLUSIVE" if found or "note" in out or out["longest_gap_refreshes"] > 2
                      else "PASS")
    return out



def page_shows(clip, t: np.ndarray, rect: list[float]) -> float:
    """How strongly the upright sides of a Peek's magenta frame show, from 0 to 1."""
    x0, y0, x1, y1 = (v // TILE for v in pixels(clip, rect))
    p = t[y0 + 3:y1, x0 - 15:x1 + 2].astype(np.int16)
    magenta = np.clip(np.minimum(p[:, :, 0], p[:, :, 2]) - p[:, :, 1], 0, 255) / 255
    # A side of the page is one or two tiles wide. The page itself can be purple too.
    side = magenta[:, 3:-3] - np.maximum(magenta[:, :-6], magenta[:, 6:])
    return float(np.sort(side, axis=0)[-12:].mean(axis=0).max())


def leap(found: list, a: int, way: np.ndarray, times: np.ndarray, first: float = LEAP) -> None:
    """Report a part of the way, from 0 to 1, that no picture shows."""
    refresh = 1e9 / 120
    moves = [n for n in range(1, len(way)) if abs(way[n] - way[n - 1]) >= 0.005]
    for k, n in enumerate(moves):
        step, since = way[n] - way[n - 1], times[a + n] - times[a + n - 1]
        if way[n - 1] > 0.02:
            # On the way, a picture that comes twice, before or after this one, is a missed refresh.
            since = max(times[a + n] - times[a + moves[k - 1]] if k else since,
                        times[a + moves[k + 1]] - times[a + n] if k + 1 < len(moves) else since)
        if step > (LEAP if way[n - 1] > 0.02 else first) * since / refresh + 0.01:
            found.append({"kind": "leap", "frame": a + n, "until": a + n, "part": round(float(step), 2)})
            return


def pane_way(found: list, a: int, track: list, times: np.ndarray) -> None:
    """Follow the left edge of the right pane between the outer borders of the split."""
    upright = [[x for x in p if x < 100000] for p in track]
    if not upright[0] or not upright[-1]:
        return
    left, right = min(upright[0] + upright[-1]), max(upright[0] + upright[-1])
    at = np.array([max([left] + [x for x in p if x < right - 20]) for p in upright], float)
    if abs(at[-1] - at[0]) < 60:
        return
    way = (at - at[0]) / (at[-1] - at[0])
    leap(found, a, way, times)
    back = np.maximum.accumulate(way) - way
    if back.max() > 0.05:
        n = a + int(back.argmax())
        found.append({"kind": "reverse", "edge": "pane", "frame": n, "until": n, "part": round(float(back.max()), 2)})


def movement(found: list, kind: str, a: int, between: np.ndarray, there: np.ndarray, counts) -> dict:
    """Count the pictures between start and end, and report a change without enough of them."""
    end = int(np.flatnonzero(there)[0]) if there.any() else len(there) - 1
    positions = int(between[:end].sum())
    if positions < MIN_POSITIONS:
        start = int(np.flatnonzero(between[:end])[0]) if positions else end
        # A longer capture gap here can hide the movement: the step is then INCONCLUSIVE.
        if np.diff(counts[a + max(0, start - 1): a + end + 1]).max(initial=0) <= 2:
            found.append({"kind": kind, "frame": a + start, "until": a + end, "positions": positions})
    return {"positions": positions}


def line(result: dict) -> str:
    text = [f"{result['journey']:15} {result['browser']:5} {result['verdict']:12} {result['captured_fps']:5} fps"
            f" missed {result['missed_refreshes']}/{result['refreshes']}"
            + (f"  ERROR {result['error']}" if result["error"] else "")
            + (f"  NOT DRIVEN {result['not_driven']}" if result["not_driven"] else "")]
    for s in result["steps"]:
        kinds: dict[str, int] = {}
        for e in s["events"]:
            kind = e["kind"] + ("?" if e.get("passing") else "")
            kinds[kind] = kinds.get(kind, 0) + 1
        text.append(f"    {s['name']:16} {s['verdict']:12} first {s.get('input_to_first_ms', '-')} last {s.get('input_to_last_ms', '-')} ms"
                    f" blind {s.get('blind_ms', '-')}" + (f" positions {s['positions']}" if "positions" in s else "")
                    + f" {kinds or ''} {s.get('note', '')}")
    return "\n".join(text)


if __name__ == "__main__":
    cv2.setNumThreads(1)
    with ProcessPoolExecutor(4) as pool:
        for r in pool.map(judge, map(Path, sys.argv[1:])):
            print(line(r), flush=True)
