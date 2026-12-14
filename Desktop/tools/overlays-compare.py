#!/home/serge/.cache/open-desktop/venv/bin/python
"""Compare the three Open Desktop overlay WebUI demos with Zen 1.26b captures.

Renders Desktop/webui/overlays/{urlbar,compact,toast}/demo.html in headless
Chrome for Testing at each capture's viewport and device scale, crops each
overlay's bounding box (plus shadow context) from the capture and the render,
writes side-by-side and 4x diff PNGs into .re/overlays/, and prints the mean
absolute RGB channel delta (0-255) and >32 pixel share per state.

Usage:
  /home/serge/.cache/open-desktop/venv/bin/python Desktop/tools/overlays-compare.py [--surface all|urlbar|compact|toast] [--state NAME|all]
"""

from __future__ import annotations

import argparse
import json
import subprocess
import tempfile
from pathlib import Path

from PIL import Image, ImageChops

REPO = Path(__file__).resolve().parents[2]
CAPTURE_DIR = REPO / ".re/zen-capture"
OUT_DIR = REPO / ".re/overlays"
CHROME = Path.home() / ".cache/open-desktop/cft/160.0.8195.19/chrome-linux-arm64/chrome"

PAGES = {
    "urlbar": REPO / "Desktop/webui/overlays/urlbar/demo.html",
    "compact": REPO / "Desktop/webui/overlays/compact/demo.html",
    "toast": REPO / "Desktop/webui/overlays/toast/demo.html",
}

# state -> (surface, capture_stem, query)
STATES: dict[str, tuple[str, str, str]] = {
    "urlbar-newtab": ("urlbar", "urlbar-newtab", "?state=newtab&theme=light"),
    "urlbar-newtab-dark": ("urlbar", "urlbar-newtab-dark", "?state=newtab&theme=dark"),
    "urlbar-focus": ("urlbar", "urlbar-focus", "?state=focus&theme=light"),
    "urlbar-focus-dark": ("urlbar", "urlbar-focus-dark", "?state=focus&theme=dark"),
    "urlbar-commands": ("urlbar", "urlbar-commands", "?state=commands&theme=light"),
    "urlbar-commands-dark": ("urlbar", "urlbar-commands-dark", "?state=commands&theme=dark"),
    "urlbar-spaces": ("urlbar", "urlbar-spaces", "?state=spaces&theme=light"),
    "urlbar-spaces-dark": ("urlbar", "urlbar-spaces-dark", "?state=spaces&theme=dark"),
    "compact-reveal": ("compact", "compact-reveal", "?state=reveal&theme=light"),
    "compact-reveal-dark": ("compact", "compact-reveal-dark", "?state=reveal&theme=dark"),
    "toast-copy": ("toast", "toast-copy", "?state=copy&theme=light"),
    "toast-copy-dark": ("toast", "toast-copy-dark", "?state=copy&theme=dark"),
    "toast-shortcut": ("toast", "toast-shortcut", "?state=shortcut&theme=light"),
    "toast-shortcut-dark": ("toast", "toast-shortcut-dark", "?state=shortcut&theme=dark"),
    "toast-button": ("toast", "toast-button", "?state=button&theme=light"),
    "toast-button-dark": ("toast", "toast-button-dark", "?state=button&theme=dark"),
}


def render(page: Path, query: str, width: int, height: int, scale: int, out: Path) -> None:
    with tempfile.TemporaryDirectory(prefix="overlays-chrome-") as profile:
        cmd = [
            str(CHROME),
            "--headless",
            "--no-sandbox",
            "--disable-gpu",
            "--hide-scrollbars",
            "--no-first-run",
            "--allow-file-access-from-files",
            "--virtual-time-budget=2000",
            "--run-all-compositor-stages-before-draw",
            f"--user-data-dir={profile}",
            f"--force-device-scale-factor={scale}",
            f"--window-size={width},{height}",
            f"--screenshot={out}",
            page.as_uri() + query,
        ]
        subprocess.run(cmd, check=True, capture_output=True, timeout=120)
    if not out.is_file():
        raise SystemExit(f"Chrome wrote no screenshot: {out}")


def delta(a: Image.Image, b: Image.Image) -> tuple[float, float]:
    diff = ImageChops.difference(a, b)
    pixels = list(diff.get_flattened_data())
    total = sum(r + g + b_ for r, g, b_ in pixels)
    over = sum(1 for p in pixels if max(p) > 32)
    return total / (len(pixels) * 3), 100.0 * over / len(pixels)


def clamp_box(
    box: tuple[float, float, float, float], width: int, height: int
) -> tuple[float, float, float, float]:
    x0, y0, x1, y1 = box
    return (max(0.0, x0), max(0.0, y0), min(float(width), x1), min(float(height), y1))


def regions(surface: str, capture: dict) -> list[tuple[str, tuple[float, float, float, float]]]:
    w = capture["window"]["innerWidth"]
    h = capture["window"]["innerHeight"]
    el = capture["elements"]
    if surface == "urlbar":
        u = el["urlbar"]["bbox_css"]
        bar = (u["x"], u["y"], u["right"], u["bottom"])
        padded = clamp_box((u["x"] - 24, u["y"] - 24, u["right"] + 24, u["bottom"] + 36), w, h)
        inp = (u["x"], u["y"], u["right"], u["y"] + 62)
        res = (u["x"], u["y"] + 62, u["right"], u["bottom"])
        return [
            ("urlbar (element)", bar),
            ("urlbar (+shadow)", padded),
            ("  input row", inp),
            ("  results area", res),
        ]
    if surface == "compact":
        t = el["titlebar"]["bbox_css"]
        u = el["urlbar"]["bbox_css"]
        card = (t["x"], t["y"], t["right"], t["bottom"])
        padded = clamp_box((0, 0, t["right"] + 16, h), w, h)
        webui = (t["x"], u["bottom"], t["right"], t["bottom"])
        return [
            ("compact card", card),
            ("compact (+shadow)", padded),
            ("  webui (under url)", webui),
        ]
    if surface == "toast":
        t = el["toast"]["bbox_css"]
        pill = (t["x"], t["y"], t["right"], t["bottom"])
        padded = clamp_box((t["x"] - 24, t["y"] - 16, w, t["bottom"] + 24), w, h)
        return [
            ("toast (pill)", pill),
            ("toast (+shadow)", padded),
        ]
    raise SystemExit(f"unknown surface: {surface}")


def compare(state: str, digits: int) -> tuple[str, float, float, float]:
    surface, stem, query = STATES[state]
    capture = json.loads((CAPTURE_DIR / f"{stem}.json").read_text())
    window = capture["window"]
    scale = capture["scale"]
    ref = Image.open(CAPTURE_DIR / f"{stem}.png").convert("RGB")
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    render_path = OUT_DIR / f"{state}-render.png"
    render(PAGES[surface], query, window["innerWidth"], window["innerHeight"], scale, render_path)
    out = Image.open(render_path).convert("RGB")
    if out.size != ref.size:
        raise SystemExit(f"{state}: render {out.size} != capture {ref.size}")

    regs = regions(surface, capture)
    # Use the padded region for the visual side-by-side inspection sheet.
    sheet_box = tuple(int(round(v * scale)) for v in regs[1][1])
    ref_crop = ref.crop(sheet_box)
    out_crop = out.crop(sheet_box)
    diff = ImageChops.difference(ref_crop, out_crop).point(lambda v: min(255, v * 4))

    cw, ch = ref_crop.size
    gap = 12
    # Stack vertically for wide elements (urlbar, toast) and horizontally for tall (compact).
    if cw > ch * 1.4:
        sheet = Image.new("RGB", (cw, ch * 3 + gap * 2), (255, 0, 255))
        sheet.paste(ref_crop, (0, 0))
        sheet.paste(out_crop, (0, ch + gap))
        sheet.paste(diff, (0, 2 * (ch + gap)))
    else:
        sheet = Image.new("RGB", (cw * 3 + gap * 2, ch), (255, 0, 255))
        sheet.paste(ref_crop, (0, 0))
        sheet.paste(out_crop, (cw + gap, 0))
        sheet.paste(diff, (2 * (cw + gap), 0))
    sheet.save(OUT_DIR / f"{state}-side-by-side.png")

    print(f"\n{state}: capture {stem}.png vs {render_path.relative_to(REPO)}")
    print(f"  {'region':22} {'css box (x0,y0,x1,y1)':28} {'mean':>7} {'>32':>7}")
    primary_mean = 0.0
    primary_over = 0.0
    padded_mean = 0.0
    for i, (name, (x0, y0, x1, y1)) in enumerate(regs):
        b = tuple(int(round(v * scale)) for v in (x0, y0, x1, y1))
        mean, over = delta(ref.crop(b), out.crop(b))
        if i == 0:
            primary_mean, primary_over = mean, over
        elif i == 1:
            padded_mean = mean
        coords = f"({x0:g},{y0:g},{x1:g},{y1:g})"
        print(f"  {name:22} {coords:28} {mean:7.{digits}f} {over:6.2f}%")
    return state, primary_mean, primary_over, padded_mean


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--surface", choices=("all", "urlbar", "compact", "toast"), default="all")
    parser.add_argument("--state", choices=[*STATES, "all"], default="all")
    parser.add_argument("--digits", type=int, default=2)
    args = parser.parse_args()
    if not CHROME.is_file():
        raise SystemExit(f"Chrome for Testing not found at {CHROME}")

    if args.state != "all":
        selected = [args.state]
    elif args.surface != "all":
        selected = [k for k, (s, _, _) in STATES.items() if s == args.surface]
    else:
        selected = list(STATES)

    summary = [compare(state, args.digits) for state in selected]
    print("\nSummary (element mean / >32% / +shadow mean):")
    for state, m, o, pm in summary:
        print(f"  {state:22}  {m:6.{args.digits}f}  {o:5.2f}%  {pm:6.{args.digits}f}")
    print(f"\nSide-by-side PNGs in {OUT_DIR.relative_to(REPO)}/")


if __name__ == "__main__":
    main()
