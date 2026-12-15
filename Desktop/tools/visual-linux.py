"""Rebuild the Linux M3 gallery from paired PNG and JSON receipts. Requires Pillow."""

import argparse
import json
import sys
import time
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
    "media": ("Media bar", "Background playing tab displays the bottom sidebar media control bar."),
    "live-folder": ("Live Folder", "RSS Live Folder row with icon, collapsed/expanded feed items, and error/retry styling."),
}
STYLE = """
body{background:#111519;color:#e6edf1;font:16px/1.5 system-ui;margin:3vw}
a{color:#8cded2} nav{position:sticky;top:0;background:#111519;padding:12px 0}
section{scroll-margin-top:52px;border-top:1px solid #495057;padding-bottom:28px}
.grid{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:12px}
img{display:block;width:100%;margin-top:6px} p,li{color:#c1cad1} h2{margin-bottom:0}
@media(max-width:760px){.grid{grid-template-columns:1fr}}
"""


def metrics(receipt, key=None):
    layout = receipt["ui.layout"]
    if layout["scale"] != 1 or layout["client"] != {"width": 1440, "height": 900}:
        raise ValueError(layout["client"])
    sb_w = layout["regions"]["sidebar"]["width"]
    row = next(r for k, r in layout["regions"].items()
               if k.startswith("tab:") and r["width"] == 174 and r["height"] == 40)
    bg = next(a for a in receipt["css"] if a[0] == "tab-background" and a[1]["width"] == 170)
    label = next(a for a in receipt["css"] if a[0] in ("tab-label", "tab-text tab-label"))
    parts = [
        f'sidebar box {sb_w:g}px',
        f'row {row["height"]:g}px',
        f'fill {bg[1]["height"]:g}px',
        f'inset {(row["width"] - bg[1]["width"])/2:g}px per side',
        f'radius {bg[4]}',
        f'label {label[5]} / {label[6]}',
        f'label box {label[1]["height"]:.1f}px',
    ]
    if key == "media":
        mc = layout["regions"]["media_controls"]
        if not mc.get("visible") or mc["width"] <= 0 or mc["height"] <= 0:
            raise ValueError(f"media_controls missing or hidden: {mc}")
        parts.append(f'media_controls {mc["width"]:g}×{mc["height"]:g} at ({mc["x"]:g},{mc["y"]:g})')
    elif key == "live-folder":
        _, fr = next((k, r) for k, r in layout["regions"].items()
                     if k.startswith("folder:") and r.get("visible"))
        parts.append(f'folder {fr["width"]:g}×{fr["height"]:g} at ({fr["x"]:g},{fr["y"]:g})')
    return " · ".join(parts)


def compare_pair(theme, key, root=ROOT):
    from PIL import Image, ImageChops

    files, images, receipts = [], [], []
    for app in ("open", "zen"):
        base = root / theme / app
        name = "menu-root" if (app, key) == ("zen", "menu") else key
        path = base / f"{name}.png"
        image = Image.open(path).convert("RGB")
        if image.size != (1440, 900):
            raise ValueError(path)
        files.append(path)
        images.append(image)
        receipts.append(json.loads((base / f"{key}.json").read_text()))
    diff = ImageChops.difference(*images)
    out = root / theme / f"{key}-diff.png"
    diff.point(lambda v: min(255, v * 4)).save(out)
    peak = ImageChops.lighter(*diff.split()[:2])
    peak = ImageChops.lighter(peak, diff.getchannel("B"))
    total_share = sum(peak.histogram()[33:]) / (peak.width * peak.height)
    sb_w = int(round(receipts[0]["ui.layout"]["regions"]["sidebar"]["width"]))
    if sb_w <= 0:
        raise ValueError(f"Invalid measured sidebar width: {sb_w}")
    sb_crop = peak.crop((0, 0, sb_w, 900))
    sidebar_share = sum(sb_crop.histogram()[33:]) / (sb_crop.width * sb_crop.height)
    return files, images, receipts, out, total_share, sidebar_share, sb_w


def section(theme, key, title, note, root=ROOT):
    files, images, receipts, out, share, sidebar_share, sb_w = compare_pair(theme, key, root=root)
    details = []
    for app, data in zip(("open", "zen"), receipts):
        details.append(f"<li>{app.title()} · {metrics(data, key=key)}</li>")
    files.append(out)
    for point in [(50, 20), (600, 2), (250, 400), (800, 400), (50, 804), (1250, 25)]:
        colors = " / ".join("#" + bytes(im.getpixel(point)).hex() for im in images)
        details.append(f"<li>{point} &nbsp; {colors}</li>")
    cards = ""
    for label, path in zip(("Open", "Zen", "Absolute RGB difference ×4"), files):
        url = path.relative_to(root)
        cards += f'<a href="{url}">{label}<img loading="lazy" alt="{title} {label}" src="{url}"></a>'
    return (
        f"""<section id="{theme}-{key}"><h2>{theme.title()} · {title}</h2>
    <p>{note} {share:.2%} of pixels differ by more than 32 in any channel ({sidebar_share:.2%} in sidebar 0..{sb_w}px).</p>
    <div class="grid">{cards}</div><ul>{''.join(details)}</ul></section>""",
        share,
        sidebar_share,
    )


def capture_states(app: str, root: Path, open_binary: Path | None, selected: list[str]) -> None:
    e2e_dir = Path(__file__).resolve().parents[1] / "tests" / "e2e"
    if str(e2e_dir) not in sys.path:
        sys.path.insert(0, str(e2e_dir))
    from fixtures_server import FixtureServer
    from protocol import wait_until
    from scenarios.p0 import bootstrap_start

    for theme in ("light", "dark"):
        dark = theme == "dark"
        out_dir = root / theme / app
        out_dir.mkdir(parents=True, exist_ok=True)
        for key in selected:
            if key not in ("media", "live-folder"):
                raise ValueError(f"--capture supports media and live-folder, got {key}")
            fx = FixtureServer(port=43147)
            if app == "zen":
                from backend_zen import ZenBackend
                backend = ZenBackend(
                    fixture_origin=fx.origin,
                    alt_origin=fx.alt_origin,
                    scale=1,
                    dark_mode=dark,
                )
            else:
                from backend_open import OpenBackend
                assert open_binary is not None
                backend = OpenBackend(
                    open_binary,
                    scale=1,
                    dark_mode=dark,
                    fixture_origin=fx.origin,
                )
            try:
                backend.launch()
                w1, s1, root_tab = bootstrap_start(backend, fx)
                if key == "media":
                    url_a = fx.url("media?title=Track+One&artist=Tester")
                    a = backend.call("tab.open", window=w1, url=url_a, space=s1, foreground=True)["tab"]
                    backend.wait_for_load(a, expected_url=url_a)
                    backend.call("input.click", window=w1, target={"surface": "page", "tab": a, "selector": "#play"})
                    time.sleep(0.4)
                    backend.call("tab.activate", window=w1, tab=root_tab)
                    wait_until(
                        lambda: (st := backend.call("media.state", window=w1))["bar_visible"]
                        and any(c["visible"] for c in st["cards"]),
                        timeout=8.0,
                        interval=0.2,
                        what="media bar visible for capture",
                    )
                    time.sleep(0.5)
                elif key == "live-folder":
                    fid = backend.call(
                        "live_folder.create", window=w1, type="rss", url=fx.url("rss.xml"), name="News"
                    )["folder"]
                    wait_until(
                        lambda: backend.call("live_folder.get", folder=fid)["item_count"] == 3,
                        timeout=10.0,
                        interval=0.2,
                        what="live folder populated for capture",
                    )
                    backend.call("folder.set_collapsed", folder=fid, collapsed=False)
                    time.sleep(0.5)
                png_path = out_dir / f"{key}.png"
                cap = backend.call("capture.window", window=w1, path=str(png_path))
                layout = cap.get("layout") or backend.call("ui.layout", window=w1)
                if app == "open":
                    css = backend.call(
                        "page.eval",
                        target={"surface": "sidebar", "window": w1},
                        js="""(() => Array.from(document.querySelectorAll('[data-open="tab-background"], [data-open="tab-label"]')).flatMap(el => {
                            const r = el.getBoundingClientRect();
                            if (!r.width || !r.height) return [];
                            const cs = getComputedStyle(el);
                            return [[el.dataset.open, {x: r.x, y: r.y, width: r.width, height: r.height}, cs.backgroundColor, cs.color, cs.borderRadius, cs.fontSize, cs.fontWeight]];
                        }))()""",
                    )
                else:
                    css = backend._client.execute_script(
                        """return Array.from(document.querySelectorAll('.tabbrowser-tab .tab-background, .tabbrowser-tab .tab-label')).flatMap(el => {
                            const r = el.getBoundingClientRect();
                            if (!r.width || !r.height) return [];
                            const cs = getComputedStyle(el);
                            return [[el.className, {x: r.x, y: r.y, width: r.width, height: r.height}, cs.backgroundColor, cs.color, cs.borderRadius, cs.fontSize, cs.fontWeight]];
                        });"""
                    )
                    if key == "media" and "media_controls" not in layout["regions"]:
                        mc = backend._client.execute_script(
                            """const el = document.getElementById('zen-media-controls-toolbar');
                            if (!el || el.hasAttribute('hidden')) return null;
                            const r = el.getBoundingClientRect();
                            return {x: r.x, y: r.y, width: r.width, height: r.height, visible: r.width > 0 && r.height > 0};"""
                        )
                        if mc:
                            layout["regions"]["media_controls"] = mc
                    elif key == "live-folder":
                        fr = backend._client.execute_script(
                            """const f = document.querySelector('zen-folder');
                            const lbl = f?.querySelector('.tab-group-label-container');
                            if (!f || !lbl) return null;
                            const r = lbl.getBoundingClientRect();
                            return {id: f.id, x: r.x, y: r.y, width: r.width, height: r.height, visible: r.width > 0 && r.height > 0};"""
                        )
                        if fr:
                            layout["regions"][f'folder:{fr["id"]}'] = {k: fr[k] for k in ("x", "y", "width", "height", "visible")}
                (out_dir / f"{key}.json").write_text(
                    json.dumps({"ui.layout": layout, "css": css}, indent=2), encoding="utf-8"
                )
                print(f"captured {app} {theme} {key} -> {png_path}", flush=True)
            finally:
                backend.close()
                fx.close()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=ROOT)
    parser.add_argument("--only", default="", help="Comma-separated state keys to process")
    parser.add_argument("--capture", choices=("zen", "open"), default=None,
                        help="Capture media/live-folder states for zen or open instead of building diff")
    parser.add_argument("--open-binary", type=Path, default=None)
    args = parser.parse_args()
    selected = [k.strip() for k in args.only.split(",") if k.strip()] if args.only else list(STATES.keys())
    if args.capture:
        capture_states(args.capture, args.root, args.open_binary, selected)
        raise SystemExit(0)
    blocks = []
    rows = []
    for theme in ("light", "dark"):
        for key in selected:
            title, note = STATES[key]
            html_block, share, sb_share = section(theme, key, title, note, root=args.root)
            blocks.append(html_block)
            rows.append((theme, key, share, sb_share))
    (args.root / "index.html").write_text(f"""<!doctype html><html lang="en"><meta charset="utf-8">
    <meta name="viewport" content="width=device-width, initial-scale=1">
    <title>Linux · M3 design review</title><style>{STYLE}</style>
    <h1>Open Desktop &amp; Zen 1.26b</h1>
    <p>Linux · 1440 × 900 · 1× · 96 dpi · Adwaita · DejaVu Sans. Select an image for full size.
    Measurements use the first full-width regular row, including offscreen rows in Compact Mode.
    Samples use window coordinates and list Open first. No registration or masks.</p>
    <nav><a href="#light-{selected[0]}">Light</a> &nbsp; <a href="#dark-{selected[0]}">Dark</a></nav>
    {''.join(blocks)}</html>""", encoding="utf-8")
    for theme, key, share, sb_share in rows:
        print(f"{theme:5s} {key:12s} full={share:.2%} sidebar={sb_share:.2%}")
    print(f"{len(blocks)} pairs at {args.root / 'index.html'}")
