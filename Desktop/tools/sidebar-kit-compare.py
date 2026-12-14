#!/home/serge/.cache/open-desktop/venv/bin/python
"""Compare the Open Desktop sidebar style kit with the reference capture.

Renders Desktop/webui/sidebar-kit/index.html in headless Chrome for Testing at
the capture's viewport and device scale, crops the sidebar column from the
render and from the capture, writes side-by-side and diff PNGs to
.re/sidebar-kit/, and prints the mean pixel delta per region.

Usage:
  /home/serge/.cache/open-desktop/venv/bin/python Desktop/tools/sidebar-kit-compare.py [--state light|dark|all|essentials]

Mean delta = mean absolute difference per RGB channel (0-255) over the region.
">32" = share of pixels whose largest channel difference is above 32.
Regions come from the capture JSON (element bounding boxes, CSS px).

--state essentials renders index.html?state=essentials in light and dark.
No capture exists for it, so there is no pixel diff: the script finds each
Essentials tile background in the render and prints its box next to the
box from .re/zen-capture/measure.json (essentials_grid.w186_n6).
"""

import argparse
import json
import subprocess
import tempfile
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw

REPO = Path(__file__).resolve().parents[2]
KIT = REPO / "Desktop/webui/sidebar-kit/index.html"
CAPTURE_DIR = REPO / ".re/zen-capture"
OUT_DIR = REPO / ".re/sidebar-kit"
CHROME = Path.home() / ".cache/open-desktop/cft/160.0.8195.19/chrome-linux-arm64/chrome"

STATES = {
    "light": ("default", ""),
    "dark": ("default-dark", "?theme=dark"),
}


def render(query: str, width: int, height: int, scale: int, out: Path) -> None:
    with tempfile.TemporaryDirectory(prefix="sidebar-kit-chrome-") as profile:
        cmd = [
            str(CHROME),
            "--headless",
            "--no-sandbox",
            "--disable-gpu",
            "--hide-scrollbars",
            "--no-first-run",
            f"--user-data-dir={profile}",
            f"--force-device-scale-factor={scale}",
            f"--window-size={width},{height}",
            f"--screenshot={out}",
            KIT.as_uri() + query,
        ]
        subprocess.run(cmd, check=True, capture_output=True, timeout=120)
    if not out.is_file():
        raise SystemExit(f"Chrome wrote no screenshot: {out}")


def bbox(elements: dict, key: str) -> dict:
    element = elements[key]
    if element is None or not element["visible"]:
        raise SystemExit(f"capture element {key} is missing or hidden")
    return element["bbox_css"]


def regions(capture: dict) -> list[tuple[str, tuple[float, float, float, float]]]:
    """Named regions in CSS px as (x0, y0, x1, y1), from the capture JSON."""
    el = capture["elements"]
    side = bbox(el, "navigator_toolbox")
    sx0, sx1 = side["x"], side["right"]
    top = bbox(el, "sidebar_top_buttons")
    url = bbox(el, "urlbar")
    header = bbox(el, "current_workspace_indicator")
    tabs = sorted(capture["element_lists"]["visible_tabs"], key=lambda t: t["bbox_css"]["y"])
    if len(tabs) != 2:
        raise SystemExit(f"expected 2 visible tabs in the capture, found {len(tabs)}")
    t0, t1 = tabs[0]["bbox_css"], tabs[1]["bbox_css"]
    active = bbox(el, "active_tab")
    if active["y"] != t1["y"]:
        raise SystemExit("expected the second tab to be the selected one")
    foot = bbox(el, "sidebar_foot_buttons")
    separator_bottom = header["bottom"] + 22  # design-system.md §2.2: 22px row
    if t0["y"] - separator_bottom != t0["height"]:
        raise SystemExit("New Tab row does not fill the gap between separator and first tab")
    return [
        ("sidebar (whole column)", (sx0, 0, sx1, side["bottom"])),
        ("top buttons", (sx0, top["y"], sx1, top["bottom"])),
        ("url bar", (sx0, url["y"], sx1, url["bottom"])),
        ("space header", (sx0, header["y"], sx1, header["bottom"])),
        ("separator", (sx0, header["bottom"], sx1, separator_bottom)),
        ("new tab row", (sx0, separator_bottom, sx1, t0["y"])),
        ("tab (inactive)", (sx0, t0["y"], sx1, t0["bottom"])),
        ("tab (selected)", (sx0, t1["y"], sx1, t1["bottom"])),
        ("empty list", (sx0, t1["bottom"], sx1, foot["y"])),
        ("footer", (sx0, foot["y"], sx1, side["bottom"])),
    ]


def delta(a: Image.Image, b: Image.Image) -> tuple[float, float]:
    diff = ImageChops.difference(a, b)
    pixels = list(diff.get_flattened_data())
    total = sum(r + g + b_ for r, g, b_ in pixels)
    over = sum(1 for p in pixels if max(p) > 32)
    return total / (len(pixels) * 3), 100.0 * over / len(pixels)


def compare(state: str) -> None:
    stem, query = STATES[state]
    capture = json.loads((CAPTURE_DIR / f"{stem}.json").read_text())
    window = capture["window"]
    scale = capture["scale"]
    ref = Image.open(CAPTURE_DIR / f"{stem}.png").convert("RGB")
    expected = (window["innerWidth"] * scale, window["innerHeight"] * scale)
    if ref.size != expected:
        raise SystemExit(f"{stem}.png is {ref.size}, JSON says {expected}")

    OUT_DIR.mkdir(parents=True, exist_ok=True)
    render_path = OUT_DIR / f"{state}-render.png"
    render(query, window["innerWidth"], window["innerHeight"], scale, render_path)
    out = Image.open(render_path).convert("RGB")
    if out.size != ref.size:
        raise SystemExit(f"render is {out.size}, capture is {ref.size}")

    regs = regions(capture)
    sx0, sy0, sx1, sy1 = regs[0][1]
    box = tuple(int(round(v * scale)) for v in (sx0, sy0, sx1, sy1))
    ref_crop, out_crop = ref.crop(box), out.crop(box)
    diff = ImageChops.difference(ref_crop, out_crop).point(lambda v: min(255, v * 4))
    diff.save(OUT_DIR / f"{state}-diff.png")

    w, h = ref_crop.size
    gap = 12
    sheet = Image.new("RGB", (w * 3 + gap * 2, h), (255, 0, 255))
    sheet.paste(ref_crop, (0, 0))
    sheet.paste(out_crop, (w + gap, 0))
    sheet.paste(diff, (2 * (w + gap), 0))
    draw = ImageDraw.Draw(sheet)
    for name, (x0, y0, x1, y1) in regs[1:]:
        y = int(round(y0 * scale))
        draw.line([(2 * (w + gap), y), (3 * w + 2 * gap, y)], fill=(255, 0, 0), width=1)
    sheet.save(OUT_DIR / f"{state}-side-by-side.png")
    top = int(round(300 * scale))
    sheet.crop((0, 0, sheet.width, top)).save(OUT_DIR / f"{state}-side-by-side-top.png")
    bottom = int(round(regs[-1][1][1] * scale)) - 40
    sheet.crop((0, bottom, sheet.width, h)).save(OUT_DIR / f"{state}-side-by-side-footer.png")

    print(f"\n{state}: capture {stem}.png vs {render_path.relative_to(REPO)}")
    print(f"  {'region':24} {'css box (x0,y0,x1,y1)':28} {'mean':>6} {'>32':>7}")
    for name, (x0, y0, x1, y1) in regs:
        b = tuple(int(round(v * scale)) for v in (x0, y0, x1, y1))
        mean, over = delta(ref.crop(b), out.crop(b))
        coords = f"({x0:g},{y0:g},{x1:g},{y1:g})"
        print(f"  {name:24} {coords:28} {mean:6.2f} {over:6.2f}%")


def runs(pixels: list[tuple[int, int, int]], fill: tuple[int, int, int]) -> list[tuple[int, int]]:
    """Half-open index runs where a pixel is within 3 of the tile fill."""
    out, start = [], None
    for i, p in enumerate(pixels):
        on = max(abs(a - b) for a, b in zip(p, fill)) <= 3
        if on and start is None:
            start = i
        if not on and start is not None:
            out.append((start, i))
            start = None
    if start is not None:
        out.append((start, len(pixels)))
    return out


def essentials() -> None:
    measure = json.loads((CAPTURE_DIR / "measure.json").read_text())
    grid = measure["essentials_grid"]["w186_n6"]
    window = measure["window_logical_size"]
    scale = 2
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    for theme in ("light", "dark"):
        path = OUT_DIR / f"essentials-{theme}-render.png"
        render(f"?state=essentials&theme={theme}", window["width"], window["height"], scale, path)
        im = Image.open(path).convert("RGB")
        im.crop((0, 0, grid["sidebar_width_actual_css_px"] * scale, im.height)).save(
            OUT_DIR / f"essentials-{theme}-sidebar.png")
        print(f"\nessentials, {theme}: {path.relative_to(REPO)} (no capture; geometry vs measure.json)")
        print(f"  {'tile':5} {'measure.json bg box (x,y,w,h)':34} {'render bg box':34} result")
        worst = 0.0
        for tile in grid["tiles"]:
            inset = (tile["width"] - tile["bg_width"]) / 2
            want = (tile["x"] + inset, tile["y"] + inset, tile["bg_width"], tile["bg_height"])
            # Scan through the straight part of each edge, away from corners and the favicon.
            row_y = int((want[1] + want[3] - 15) * scale)
            col_x = int((want[0] + 15) * scale)
            x0, x1 = int((tile["x"] - 0.5) * scale), int((tile["x"] + tile["width"] + 0.5) * scale)
            y0, y1 = int((tile["y"] - 0.5) * scale), int((tile["y"] + tile["height"] + 0.5) * scale)
            fill = im.getpixel((col_x, row_y))
            xr = runs([im.getpixel((x, row_y)) for x in range(x0, x1)], fill)
            yr = runs([im.getpixel((col_x, y)) for y in range(y0, y1)], fill)
            if len(xr) != 1 or len(yr) != 1:
                raise SystemExit(f"tile {tile['index']}: expected one background run, got x {xr} y {yr}")
            got = ((x0 + xr[0][0]) / scale, (y0 + yr[0][0]) / scale,
                   (xr[0][1] - xr[0][0]) / scale, (yr[0][1] - yr[0][0]) / scale)
            err = max(abs(a - b) for a, b in zip(want, got))
            worst = max(worst, err)
            fmt = lambda b: "(" + ",".join(f"{v:g}" for v in (round(b[0], 2), round(b[1], 2), round(b[2], 2), round(b[3], 2))) + ")"
            print(f"  {tile['index']:<5} {fmt(want):34} {fmt(got):34} {'ok' if err <= 0.5 else 'OFF'} ({err:.2f}px)")
        print(f"  largest box error {worst:.2f}px (0.5px = one device pixel at 2x). Visuals: NOT VERIFIED, no capture.")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--state", choices=["light", "dark", "all", "essentials"], default="all")
    args = parser.parse_args()
    if not CHROME.is_file():
        raise SystemExit(f"Chrome for Testing not found at {CHROME}")
    if args.state == "essentials":
        essentials()
    else:
        for state in (["light", "dark"] if args.state == "all" else [args.state]):
            compare(state)
    print(f"\nPNGs in {OUT_DIR.relative_to(REPO)}/")


if __name__ == "__main__":
    main()
