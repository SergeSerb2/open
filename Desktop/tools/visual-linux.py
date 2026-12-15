"""Rebuild the Linux M3 gallery from paired PNG and JSON receipts. Requires Pillow."""

import argparse
import json
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2] / ".re/visual/linux"
# Review annotations for the first Linux run. Open first throughout.
STATES = {
    "tabs": ("Two Essentials · two pins · three tabs",
             "Top strip and card frame differ. Compare the navigation buttons and address field."),
    "folder": ("Research expanded", "Child rows start at x23 / x21. First child label at x60.3 / x58.3."),
    "work": ("Work active", "Both switchers measure 110 × 30 at (39,865). The page begins at y9 / y8."),
    "split": ("Split View", "Open puts controls below the pages. Zen has a toolbar above each page."),
    "glance": ("Glance", "Compare the painted page bounds and the visibility of the page behind it."),
    "compact": ("Compact · hidden", "Both sidebars are offscreen. Compare the top and right frame."),
    "drawer": ("Compact · revealed", "First Essential at y10 / y90.5. Open leaves the navigation strip offscreen."),
    "bar": ("Command bar · Close Tab", "Compare the original address field behind the floating result."),
    "toast": ("Split limit", "Lower left / upper right. Zen used its toast presenter after the rejected request."),
    "menu": ("Tab menu", "Three actions / multi-section popup. Zen includes the native popup via Xvfb."),
}
SITE = {
    "site-control": ("Site Control", "Opened from the URL pill on the start fixture."),
    "boost-editor": ("Boost editor", "New Boost before any changes."),
}
STATES.update(SITE)
STYLE = """
body{background:#111519;color:#e6edf1;font:16px/1.5 system-ui;margin:3vw}
a{color:#8cded2} nav{position:sticky;top:0;background:#111519;padding:12px 0}
section{scroll-margin-top:52px;border-top:1px solid #495057;padding-bottom:28px}
.grid{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:12px}
img{display:block;width:100%;margin-top:6px} p,li{color:#c1cad1} h2{margin-bottom:0}
@media(max-width:760px){.grid{grid-template-columns:1fr}}
"""


def capture_site(app, binary):
    import sys
    import time

    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tests/e2e"))
    from fixtures_server import FixtureServer
    from scenarios.p0 import bootstrap_start
    from scenarios.p1 import open_site, site_click, site_element

    for theme in ("light", "dark"):
        dest = ROOT / theme / app
        dest.mkdir(parents=True, exist_ok=True)
        fixture = FixtureServer()
        opts = dict(fixture_origin=fixture.origin, scale=1, dark_mode=theme == "dark", log_dir=dest)
        if app == "open":
            from backend_open import OpenBackend
            args = ["--headless", "--screen-info={1440x900}"]
            browser = OpenBackend(binary.resolve(), extra_args=args, **opts)
            # Keep the capture independent of the host's macOS appearance.
            prefs = browser.profile_dir / "Default" / "Preferences"
            prefs.parent.mkdir()
            prefs.write_text(json.dumps({"browser": {"theme": {"color_scheme2": 1 if theme == "light" else 2}}}))
        else:
            from backend_zen import ZenBackend
            from PIL import ImageGrab
            browser = ZenBackend(alt_origin=fixture.alt_origin, **opts)
        try:
            browser.launch()
            w, _, tab = bootstrap_start(browser, fixture)
            for key in SITE:
                png = dest / f"{key}.png"
                if app == "open":
                    if key == "site-control":
                        box = open_site(browser, w, tab)
                    else:
                        site_click(browser, w, tab, "#boost")
                        box = site_element(browser, w, "#boost-editor")
                    time.sleep(.6)  # settle fonts and the compositor after layout
                    browser.call("capture.window", window=w, path=str(png))
                    rect = [box[k] for k in ("x", "y", "width", "height")]
                else:
                    if key == "site-control":
                        browser.call("site_control.open", window=w)
                    else:
                        browser._client.execute_script('document.getElementById("zen-site-data-header-boost").click()')
                    time.sleep(1)
                    # Both native popups are separate from the browser's content snapshot.
                    rect = browser._client.execute_script("""
                        const editor = arguments[0];
                        const win = editor ? Services.wm.getMostRecentWindow("Zen:BoostEditor") : window;
                        const root = win.document.getElementById(
                            editor ? "zen-boost-editor-root" : "zen-unified-site-data-panel");
                        const {width, height} = root.getBoundingClientRect();
                        return [root.screenX, root.screenY, width, height];
                    """, script_args=[key == "boost-editor"])
                    ImageGrab.grab(xdisplay=browser.display).save(png)
                (dest / f"{key}.json").write_text(json.dumps({"rect": rect}))
                print(png, rect, flush=True)
        finally:
            browser.close()
            fixture.close()


def changed(diff):
    peak = ImageChops.lighter(*diff.split()[:2])
    peak = ImageChops.lighter(peak, diff.getchannel("B"))
    return sum(peak.histogram()[33:]) / (peak.width * peak.height)


def metrics(receipt):
    layout = receipt["ui.layout"]
    if layout["scale"] != 1 or layout["client"] != {"width": 1440, "height": 900}:
        raise ValueError(layout["client"])
    row = next(r for k, r in layout["regions"].items()
               if k.startswith("tab:") and r["width"] == 174 and r["height"] == 40)
    bg = next(a for a in receipt["css"] if a[0] == "tab-background" and a[1]["width"] == 170)
    label = next(a for a in receipt["css"] if a[0] in ("tab-label", "tab-text tab-label"))
    return (f'sidebar box {layout["regions"]["sidebar"]["width"]:g}px · '
            f'row {row["height"]:g}px · fill {bg[1]["height"]:g}px · '
            f'inset {(row["width"] - bg[1]["width"])/2:g}px per side · '
            f'radius {bg[4]} · label {label[5]} / {label[6]} · label box {label[1]["height"]:.1f}px')


def section(theme, key, title, note):
    files, images, details, boxes = [], [], [], []
    for app in ("open", "zen"):
        base = ROOT / theme / app
        name = "menu-root" if (app, key) == ("zen", "menu") else key
        path = base / f"{name}.png"
        image = Image.open(path).convert("RGB")
        if image.size != (1440, 900):
            raise ValueError(path)
        files.append(path)
        images.append(image)
        data = json.loads((base / f"{key}.json").read_text())
        if key in SITE:
            rect = tuple(round(v) for v in data["rect"])
            boxes.append(rect)
            details.append(f"<li>{app.title()} · x, y, width, height {rect}</li>")
        else:
            details.append(f"<li>{app.title()} · {metrics(data)}</li>")
    diff = ImageChops.difference(*images)
    out = ROOT / theme / f"{key}-diff.png"
    diff.point(lambda v: min(255, v * 4)).save(out)
    files.append(out)
    share = changed(diff)
    if boxes:
        # Align by measured origins. Include the background around a smaller panel.
        width, height = (max(box[i] for box in boxes) for i in (2, 3))
        crops = [im.crop((x, y, x + width, y + height))
                 for im, (x, y, _, _) in zip(images, boxes)]
        panel = ImageChops.difference(*crops)
        panel.point(lambda v: min(255, v * 4)).save(ROOT / theme / f"{key}-panel-diff.png")
        note += f" Aligned {width} × {height} panel difference {changed(panel):.2%}."
        print(theme, key, boxes, f"panel {changed(panel):.2%}, window {share:.2%}")
    for point in [(50, 20), (600, 2), (250, 400), (800, 400), (50, 804), (1250, 25)]:
        colors = " / ".join("#" + bytes(im.getpixel(point)).hex() for im in images)
        details.append(f"<li>{point} &nbsp; {colors}</li>")
    cards = ""
    for label, path in zip(("Open", "Zen", "Absolute RGB difference ×4"), files):
        url = path.relative_to(ROOT)
        cards += f'<a href="{url}">{label}<img loading="lazy" alt="{title} {label}" src="{url}"></a>'
    return f"""<section id="{theme}-{key}"><h2>{theme.title()} · {title}</h2>
    <p>{note} {share:.2%} of pixels differ by more than 32 in any channel.</p>
    <div class="grid">{cards}</div><ul>{''.join(details)}</ul></section>"""


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--site-capture", choices=("open", "zen"))
    parser.add_argument("--open-binary", type=Path)
    parser.add_argument("--site-only", action="store_true")
    parser.add_argument("--output", type=Path, default=ROOT)
    args = parser.parse_args()
    ROOT = args.output.resolve()
    if args.site_capture:
        if args.site_capture == "open" and not args.open_binary:
            parser.error("Open captures require --open-binary")
        capture_site(args.site_capture, args.open_binary)
        raise SystemExit
    from PIL import Image, ImageChops

    blocks = [section(theme, key, *state) for theme in ("light", "dark")
              for key, state in (SITE if args.site_only else STATES).items()]
    index = ROOT / ("site.html" if args.site_only else "index.html")
    nav = ("<a href='#light-site-control'>Light</a> · <a href='#dark-site-control'>Dark</a>"
           if args.site_only else '<a href="#light-tabs">Light</a> · <a href="#dark-tabs">Dark</a> · '
           '<a href="light/open/env.txt">Open fonts</a> · <a href="light/zen/env.txt">Zen fonts</a>')
    index.write_text(f"""<!doctype html><html lang="en"><meta charset="utf-8">
    <meta name="viewport" content="width=device-width, initial-scale=1">
    <title>Linux · M3 design review</title><style>{STYLE}</style>
    <h1>Open Desktop &amp; Zen 1.26b</h1>
    <p>Linux · 1440 × 900 · 1× · 96 dpi · Adwaita · DejaVu Sans. Select an image for full size.
    Full-window differences use the original captures. Panel comparisons align measured origins.
    Samples use window coordinates and list Open first. No masks.</p>
    <nav>{nav}</nav>
    {''.join(blocks)}</html>""", encoding="utf-8")
    print(f"{len(blocks)} pairs at {index}")
