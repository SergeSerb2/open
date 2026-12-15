"""Rebuild the Linux M3 gallery from paired PNG and JSON receipts. Requires Pillow."""

import json
from pathlib import Path

from PIL import Image, ImageChops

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
STYLE = """
body{background:#111519;color:#e6edf1;font:16px/1.5 system-ui;margin:3vw}
a{color:#8cded2} nav{position:sticky;top:0;background:#111519;padding:12px 0}
section{scroll-margin-top:52px;border-top:1px solid #495057;padding-bottom:28px}
.grid{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:12px}
img{display:block;width:100%;margin-top:6px} p,li{color:#c1cad1} h2{margin-bottom:0}
@media(max-width:760px){.grid{grid-template-columns:1fr}}
"""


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
    files, images, details = [], [], []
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
        details.append(f"<li>{app.title()} · {metrics(data)}</li>")
    diff = ImageChops.difference(*images)
    out = ROOT / theme / f"{key}-diff.png"
    diff.point(lambda v: min(255, v * 4)).save(out)
    files.append(out)
    peak = ImageChops.lighter(*diff.split()[:2])
    peak = ImageChops.lighter(peak, diff.getchannel("B"))
    share = sum(peak.histogram()[33:]) / (peak.width * peak.height)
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
    blocks = [section(theme, key, *state) for theme in ("light", "dark")
              for key, state in STATES.items()]
    (ROOT / "index.html").write_text(f"""<!doctype html><html lang="en"><meta charset="utf-8">
    <meta name="viewport" content="width=device-width, initial-scale=1">
    <title>Linux · M3 design review</title><style>{STYLE}</style>
    <h1>Open Desktop &amp; Zen 1.26b</h1>
    <p>Linux · 1440 × 900 · 1× · 96 dpi · Adwaita · DejaVu Sans. Select an image for full size.
    Measurements use the first full-width regular row, including offscreen rows in Compact Mode.
    Samples use window coordinates and list Open first. No registration or masks.</p>
    <nav><a href="#light-tabs">Light</a> &nbsp; <a href="#dark-tabs">Dark</a> &nbsp;
    <a href="light/open/env.txt">Open fonts</a> &nbsp; <a href="light/zen/env.txt">Zen fonts</a></nav>
    {''.join(blocks)}</html>""", encoding="utf-8")
    print(f"{len(blocks)} pairs at {ROOT / 'index.html'}")
