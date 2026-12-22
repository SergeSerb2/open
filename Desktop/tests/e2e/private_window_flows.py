"""Verify that a Private window stays dark in light mode and uses "Private" wording.

Run private_window_flows.py --open-binary /path/to/chrome [flow ...].
"""

import argparse
import re
import statistics
import tempfile
import traceback
from pathlib import Path

from PIL import Image

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import wait_until
from scenarios.p0 import bootstrap_start

# Lift ground colors from Desktop/src/open/space_theme.h and tokens.css.
LIGHT_GROUND = (0xF4, 0xEC, 0xDD)
DARK_GROUND = (0x14, 0x1A, 0x29)
RGB_RE = re.compile(r"rgba?\(\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)")


def parse_rgb(css):
    match = RGB_RE.search(css or "")
    assert match, f"Expected rgb() color, got {css!r}"
    return tuple(int(match.group(i)) for i in (1, 2, 3))


def distance(a, b):
    return max(abs(x - y) for x, y in zip(a, b))


def luma(rgb):
    return (0.2126 * rgb[0] + 0.7152 * rgb[1] + 0.0722 * rgb[2]) / 255.0


def median_rgb(image, box):
    left, top, right, bottom = (max(0, min(v, limit)) for v, limit in
                                zip(box, (image.width, image.height, image.width, image.height)))
    assert right > left and bottom > top, f"Empty sample box {box} for {image.size}"
    pixels = list(image.crop((left, top, right, bottom)).getdata())
    return tuple(int(statistics.median(p[i] for p in pixels)) for i in range(3))


def scaled(box, scale):
    x, y, w, h = box
    return (int(round(x * scale)), int(round(y * scale)),
            int(round((x + w) * scale)), int(round((y + h) * scale)))


def sample_window(call, window, out_dir, name):
    """Capture a window and sample its frame, header, address pill and sidebar body."""
    path = out_dir / f"{name}.png"
    capture = call("capture.window", window=window, path=str(path))
    layout = capture["layout"]
    scale = capture["scale"]
    client = layout["client"]
    regions = layout["regions"]
    sidebar = regions["sidebar"]
    toolbar = regions["toolbar"]
    urlbar = regions["urlbar"]
    content = regions["content"]
    assert sidebar["visible"] and toolbar["visible"] and urlbar["visible"], regions

    image = Image.open(path).convert("RGB")

    # Frame: bottom margin below the content card, or right margin if wider.
    bottom_h = client["height"] - (content["y"] + content["height"])
    right_w = client["width"] - (content["x"] + content["width"])
    if bottom_h >= 4:
        frame_dip = (content["x"] + content["width"] * 0.25,
                     content["y"] + content["height"] + 1,
                     content["width"] * 0.5,
                     bottom_h - 2)
    else:
        assert right_w >= 4, f"No visible frame margin around content: {content} in {client}"
        frame_dip = (content["x"] + content["width"] + 1,
                     content["y"] + content["height"] * 0.25,
                     right_w - 2,
                     content["height"] * 0.5)

    # Sidebar header background: strip below the address pill inside toolbar,
    # falling back to the right gutter beside the pill if the bottom inset is tight.
    below_pill = (toolbar["y"] + toolbar["height"]) - (urlbar["y"] + urlbar["height"])
    if below_pill >= 4:
        header_dip = (toolbar["x"] + 6,
                      urlbar["y"] + urlbar["height"] + 1,
                      toolbar["width"] - 12,
                      below_pill - 2)
    else:
        header_dip = (toolbar["x"] + 2,
                      urlbar["y"] + 4,
                      max(2, urlbar["x"] - toolbar["x"] - 3),
                      urlbar["height"] - 8)

    # Address pill interior (away from the rounded corners and text edge).
    pill_dip = (urlbar["x"] + urlbar["width"] * 0.45,
                urlbar["y"] + 4,
                urlbar["width"] * 0.3,
                urlbar["height"] - 8)

    # Sidebar WebUI body below the native header (empty lower area).
    body_top = toolbar["y"] + toolbar["height"]
    body_h = (sidebar["y"] + sidebar["height"]) - body_top
    assert body_h >= 80, f"Sidebar body too short: {sidebar} below {toolbar}"
    body_dip = (sidebar["x"] + 12,
                body_top + body_h * 0.65,
                sidebar["width"] - 24,
                body_h * 0.2)

    sidebar_info = call("page.eval", target={"surface": "sidebar", "window": window}, js="""(() => {
      const root = document.documentElement;
      return {
        scheme: root.getAttribute('scheme'),
        bg: getComputedStyle(root).backgroundColor,
        text: document.body.innerText,
      };
    })()""")

    return {
        "frame": median_rgb(image, scaled(frame_dip, scale)),
        "header": median_rgb(image, scaled(header_dip, scale)),
        "pill": median_rgb(image, scaled(pill_dip, scale)),
        "sidebar_pixels": median_rgb(image, scaled(body_dip, scale)),
        "sidebar_css": parse_rgb(sidebar_info["bg"]),
        "scheme": sidebar_info["scheme"],
        "sidebar_text": sidebar_info["text"],
    }


def assert_dark_look(sample, label):
    assert sample["scheme"] == "dark", f"{label}: expected dark scheme, got {sample}"
    for part in ("frame", "header", "sidebar_pixels", "sidebar_css"):
        assert distance(sample[part], DARK_GROUND) <= 20, (
            f"{label}: {part}={sample[part]} does not match dark ground {DARK_GROUND}")
    assert distance(sample["frame"], sample["header"]) <= 12, sample
    assert distance(sample["header"], sample["sidebar_pixels"]) <= 12, sample
    assert luma(sample["pill"]) < 0.25, f"{label}: address pill is too light: {sample['pill']}"
    assert distance(sample["pill"], LIGHT_GROUND) > 100, sample


def assert_light_look(sample, label):
    assert sample["scheme"] == "light", f"{label}: expected light scheme, got {sample}"
    for part in ("frame", "header", "sidebar_pixels", "sidebar_css"):
        assert distance(sample[part], LIGHT_GROUND) <= 20, (
            f"{label}: {part}={sample[part]} does not match light ground {LIGHT_GROUND}")
    assert luma(sample["pill"]) > 0.7, f"{label}: address pill is too dark: {sample['pill']}"


class Flows:
    def __init__(self, browser, fixtures, out_dir):
        self.browser = browser
        self.call = browser.call
        self.fixtures = fixtures
        self.out_dir = out_dir
        self.normal, _, _ = bootstrap_start(browser, fixtures)

    def open_private(self):
        before = {row["id"] for row in self.call("window.list")}
        self.call("command.run", window=self.normal, action="key_privatebrowsing")

        def new_window():
            for row in self.call("window.list"):
                if row["id"] not in before and row.get("active_tab"):
                    return row["id"]
            return None

        private = wait_until(new_window, timeout=10, what="Private window to open")
        wait_until(
            lambda: self.call("ui.state", window=private)["sidebar"]["visible"],
            timeout=10,
            what="Private sidebar visible",
        )
        wait_until(
            lambda: self.call("page.eval", target={"surface": "sidebar", "window": private},
                              js="document.documentElement.getAttribute('scheme')"),
            timeout=10,
            what="Private sidebar scheme ready",
        )
        return private

    def check_light_system_private_is_dark(self):
        """With the system in light mode, a normal window is light and a Private window is dark."""
        folder = Path(tempfile.mkdtemp(dir=self.out_dir))
        normal_light = sample_window(self.call, self.normal, folder, "normal-light")
        assert_light_look(normal_light, "normal window in light mode")

        private = self.open_private()
        private_sample = sample_window(self.call, private, folder, "private-in-light")
        assert_dark_look(private_sample, "Private window in light mode")

        # Command bar opened inside the Private window also uses the dark scheme.
        self.call("input.key", window=private, chord="Accel+L")
        wait_until(
            lambda: self.call("ui.state", window=private)["urlbar"]["floating"],
            timeout=5,
            what="Private command bar open",
        )
        urlbar_scheme = self.call(
            "page.eval",
            target={"surface": "urlbar", "window": private},
            js="document.documentElement.getAttribute('scheme')",
        )
        assert urlbar_scheme == "dark", f"Private command bar scheme={urlbar_scheme!r}"
        self.call("input.key", window=private, chord="Escape")

        # Switching appearance while both windows are open updates the normal
        # window and leaves the Private window dark.
        self.call("command.run", window=self.normal, action="appearance-dark")
        wait_until(
            lambda: self.call("page.eval", target={"surface": "sidebar", "window": self.normal},
                              js="document.documentElement.getAttribute('scheme')") == "dark",
            timeout=5,
            what="normal window switched to dark",
        )
        assert_dark_look(sample_window(self.call, self.normal, folder, "normal-dark"),
                         "normal window switched dark")
        assert_dark_look(sample_window(self.call, private, folder, "private-after-dark"),
                         "Private window after dark switch")

        self.call("command.run", window=self.normal, action="appearance-light")
        wait_until(
            lambda: self.call("page.eval", target={"surface": "sidebar", "window": self.normal},
                              js="document.documentElement.getAttribute('scheme')") == "light",
            timeout=5,
            what="normal window switched back to light",
        )
        assert_light_look(sample_window(self.call, self.normal, folder, "normal-light-again"),
                          "normal window switched back to light")
        assert_dark_look(sample_window(self.call, private, folder, "private-after-light"),
                         "Private window stays dark after light switch")

        # Private tab title and sidebar text use "Private", never "Incognito".
        tab_id = self.call("ui.state", window=private)["content"]["tab"]
        title = wait_until(lambda: self.call("tab.get", tab=tab_id)["title"],
                           timeout=5, what="Private tab title")
        assert "incognito" not in title.lower(), f"Tab title leaked Incognito: {title!r}"
        assert "private" in title.lower(), f"Expected Private in tab title: {title!r}"
        assert "incognito" not in private_sample["sidebar_text"].lower(), (
            f"Sidebar leaked Incognito: {private_sample['sidebar_text']!r}")

        self.call("window.close", window=private)


def main():
    flows = {k.removeprefix("check_"): fn for k, fn in vars(Flows).items()
             if k.startswith("check_")}
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--out-dir", type=Path, default=Path(".re/private-window-flows"))
    parser.add_argument("flows", nargs="*", help=", ".join(flows))
    args = parser.parse_args()
    args.out_dir.mkdir(parents=True, exist_ok=True)
    failed = False
    for name in args.flows or flows:
        flow = flows[name]
        fixtures = FixtureServer()
        browser = OpenBackend(
            args.open_binary,
            dark_mode=False,
            extra_args=["--headless", "--screen-info={3200x2000}"],
            fixture_origin=fixtures.origin,
            log_dir=args.out_dir / name,
        )
        try:
            browser.launch()
            flow(Flows(browser, fixtures, args.out_dir / name))
            print(name, "PASS", flush=True)
        except Exception:
            failed = True
            print(name, "FAIL", flush=True)
            traceback.print_exc()
        finally:
            browser.close()
            fixtures.close()
    return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())
