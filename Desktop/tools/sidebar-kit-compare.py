#!/home/serge/.cache/open-desktop/venv/bin/python
"""Compare an Open Desktop sidebar page with the reference captures.

Renders a page in headless Chrome for Testing at the capture's viewport and
device scale, crops the sidebar column from the render and from the capture,
writes side-by-side and diff PNGs, and prints the mean pixel delta per region.
--page kit (default) renders Desktop/webui/sidebar-kit/index.html into
.re/sidebar-kit/; --page sidebar renders the sidebar front end's demo,
Desktop/webui/sidebar/demo.html, into .re/sidebar/.

Usage:
  /home/serge/.cache/open-desktop/venv/bin/python Desktop/tools/sidebar-kit-compare.py [--page kit|sidebar] [--state NAME|all]

NAME is light, dark (the default state) or essentials, pinned,
pinned-changed, hover, each with a -dark variant. Each maps to a capture in
.re/zen-capture/ and a kit query (?state=…&theme=…).

Mean delta = mean absolute difference per RGB channel (0-255) over the region.
">32" = share of pixels whose largest channel difference is above 32.
Regions come from the capture JSON (element bounding boxes, CSS px): one per
Essentials tile, pinned row, tab row, and the reset-pin and close buttons when
present. The script fails when a capture has a different row count than the
state expects. "fill" lines print the row background pixel at x 40 CSS px
(between favicon and label) in the capture and the kit.
"""

import argparse
import json
import subprocess
import tempfile
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw

REPO = Path(__file__).resolve().parents[2]
PAGES = {
    "kit": (REPO / "Desktop/webui/sidebar-kit/index.html", REPO / ".re/sidebar-kit"),
    "sidebar": (REPO / "Desktop/webui/sidebar/demo.html", REPO / ".re/sidebar"),
}
KIT, OUT_DIR = PAGES["kit"]
CAPTURE_DIR = REPO / ".re/zen-capture"
CHROME = Path.home() / ".cache/open-desktop/cft/160.0.8195.19/chrome-linux-arm64/chrome"

# Compare name -> (capture stem, kit query, expected Essentials, pinned rows,
# tab rows, extras). Extras: "reset-pin" (one changed pinned row) and "hover"
# (one hovered tab row with its close button). A capture that has an extra the
# view does not expect, or lacks one it does, fails the run.
STATES = {
    "light": ("default", "", 0, 0, 2, ()),
    "dark": ("default-dark", "?theme=dark", 0, 0, 2, ()),
    "essentials": ("essentials", "?state=essentials", 6, 0, 2, ()),
    "essentials-dark": ("essentials-dark", "?state=essentials&theme=dark", 6, 0, 2, ()),
    "pinned": ("pinned", "?state=pinned", 0, 3, 2, ()),
    "pinned-dark": ("pinned-dark", "?state=pinned&theme=dark", 0, 3, 2, ()),
    "pinned-changed": ("pinned-changed", "?state=pinned-changed", 0, 3, 2, ("reset-pin",)),
    "pinned-changed-dark": ("pinned-changed-dark", "?state=pinned-changed&theme=dark", 0, 3, 2, ("reset-pin",)),
    "hover": ("hover", "?state=hover", 0, 0, 2, ("hover",)),
    "hover-dark": ("hover-dark", "?state=hover&theme=dark", 0, 0, 2, ("hover",)),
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
            # The sidebar demo loads ES modules, which file:// blocks otherwise.
            "--allow-file-access-from-files",
            # The captures show settled states: let transitions finish.
            "--virtual-time-budget=2000",
            "--run-all-compositor-stages-before-draw",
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


def rows(capture: dict, key: str, expected: int) -> list[dict]:
    items = sorted(capture["element_lists"][key], key=lambda t: t["bbox_css"]["y"])
    if len(items) != expected:
        raise SystemExit(f"expected {expected} {key} in the capture, found {len(items)}")
    if any(not t["visible"] for t in items):
        raise SystemExit(f"a {key} entry is hidden in the capture")
    return items


def row_name(kind: str, i: int, row: dict, hovered_y: float | None) -> str:
    flags = []
    attrs = row["attributes"]
    if "selected" in attrs:
        flags.append("selected")
    if attrs.get("zen-pinned-changed") == "true":
        flags.append("changed")
    if hovered_y is not None and row["bbox_css"]["y"] == hovered_y:
        flags.append("hover")
    return f"{kind} {i + 1}" + (f" ({', '.join(flags)})" if flags else "")


def regions(capture: dict, n_ess: int, n_pin: int, n_norm: int, extras: tuple[str, ...]) -> list[tuple[str, tuple[float, float, float, float]]]:
    """Named regions in CSS px as (x0, y0, x1, y1), from the capture JSON."""
    el = capture["elements"]
    side = bbox(el, "navigator_toolbox")
    sx0, sx1 = side["x"], side["right"]
    top = bbox(el, "sidebar_top_buttons")
    url = bbox(el, "urlbar")
    header = bbox(el, "current_workspace_indicator")
    sep = bbox(el, "pinned_separator")
    foot = bbox(el, "sidebar_foot_buttons")
    for extra, key in (("reset-pin", "reset_pin_button"), ("hover", "hovered_tab")):
        if (extra in extras) != (el.get(key) is not None):
            raise SystemExit(f"capture {key} is {'missing' if extra in extras else 'present'}; the view expects {extras}")
    hovered_y = bbox(el, "hovered_tab")["y"] if "hover" in extras else None
    out = [
        ("sidebar (whole column)", (sx0, 0, sx1, side["bottom"])),
        # The part the sidebar WebUI draws: under the URL field (Views).
        ("webui (under url bar)", (sx0, url["bottom"], sx1, side["bottom"])),
        ("top buttons", (sx0, top["y"], sx1, top["bottom"])),
        ("url bar", (sx0, url["y"], sx1, url["bottom"])),
    ]
    if n_ess:
        grid = bbox(el, "essentials_container")
        out.append(("essentials grid", (sx0, grid["y"], sx1, grid["bottom"])))
        for i, t in enumerate(rows(capture, "essential_tiles", n_ess)):
            b = t["bbox_css"]
            out.append((f"  essential {i + 1}", (b["x"], b["y"], b["right"], b["bottom"])))
    elif capture["element_lists"]["essential_tiles"]:
        raise SystemExit("capture has Essentials, the state expects none")
    out.append(("space header", (sx0, header["y"], sx1, header["bottom"])))
    for i, t in enumerate(rows(capture, "pinned_tabs", n_pin)):
        b = t["bbox_css"]
        out.append((row_name("pinned", i, t, hovered_y), (sx0, b["y"], sx1, b["bottom"])))
    if "reset-pin" in extras:
        b = bbox(el, "reset_pin_button")
        out.append(("  reset-pin button", (b["x"], b["y"], b["right"], b["bottom"])))
    out.append(("separator", (sx0, sep["y"], sx1, sep["bottom"])))
    normal = rows(capture, "normal_tabs", n_norm)
    out.append(("new tab row", (sx0, sep["bottom"], sx1, normal[0]["bbox_css"]["y"])))
    for i, t in enumerate(normal):
        b = t["bbox_css"]
        out.append((row_name("tab", i, t, hovered_y), (sx0, b["y"], sx1, b["bottom"])))
    if "hover" in extras:
        b = bbox(el, "hovered_close_button")
        out.append(("  hover close button", (b["x"], b["y"], b["right"], b["bottom"])))
    out.append(("empty list", (sx0, normal[-1]["bbox_css"]["bottom"], sx1, foot["y"])))
    out.append(("footer", (sx0, foot["y"], sx1, side["bottom"])))
    return out


def fill_samples(capture: dict, ref: Image.Image, out: Image.Image, scale: float) -> list[str]:
    """Row background pixel at x 40 (between favicon and label), row center."""
    lines = []
    for key in ("pinned_tabs", "normal_tabs"):
        for t in sorted(capture["element_lists"][key], key=lambda t: t["bbox_css"]["y"]):
            b = t["bbox_css"]
            p = (int(40 * scale), int((b["y"] + b["height"] / 2) * scale))
            lines.append(f"  fill {key[:-5]:7} y {b['y']:<6g} capture {ref.getpixel(p)} kit {out.getpixel(p)}")
    return lines


def delta(a: Image.Image, b: Image.Image) -> tuple[float, float]:
    diff = ImageChops.difference(a, b)
    pixels = list(diff.get_flattened_data())
    total = sum(r + g + b_ for r, g, b_ in pixels)
    over = sum(1 for p in pixels if max(p) > 32)
    return total / (len(pixels) * 3), 100.0 * over / len(pixels)


DIGITS = 2


def compare(state: str) -> None:
    stem, query, n_ess, n_pin, n_norm, extras = STATES[state]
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

    regs = regions(capture, n_ess, n_pin, n_norm, extras)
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
        if name.startswith(("  ", "webui")):
            continue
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
        print(f"  {name:24} {coords:28} {mean:6.{DIGITS}f} {over:6.2f}%")
    for line in fill_samples(capture, ref, out, scale):
        print(line)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--page", choices=list(PAGES), default="kit")
    parser.add_argument("--state", choices=[*STATES, "all"], default="all")
    parser.add_argument("--digits", type=int, default=2, help="decimals of the mean delta")
    args = parser.parse_args()
    global KIT, OUT_DIR, DIGITS
    KIT, OUT_DIR = PAGES[args.page]
    DIGITS = args.digits
    if not CHROME.is_file():
        raise SystemExit(f"Chrome for Testing not found at {CHROME}")
    for state in (list(STATES) if args.state == "all" else [args.state]):
        compare(state)
    print(f"\nPNGs in {OUT_DIR.relative_to(REPO)}/")


if __name__ == "__main__":
    main()
