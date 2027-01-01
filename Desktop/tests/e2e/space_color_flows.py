"""End-to-end Space color gradient and picker flows for the Mac build lane.

Run space_color_flows.py --open-binary /path/to/chrome.

Verifies:
1. Picker opens from the Space menu ("Change Color…") and command bar ("Change Space Color").
2. Live multi-color vertical gradient matches across the sidebar/frame seam
   (sRGB sample left and right of it, difference of at most 2 per channel).
3. Escape brings back the theme from before the picker opened.
4. Restart keeps the saved multi-color theme.
5. Swiping between two two-color Spaces blends frame and sidebar live.
"""

import argparse
import json
import statistics
from pathlib import Path

from PIL import Image

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import choose_menu, wait_until
from scenarios.p0 import bootstrap_start


def distance(a, b):
    return max(abs(x - y) for x, y in zip(a, b))


def median_rgb(image, box):
    left, top, right, bottom = (
        max(0, min(v, limit))
        for v, limit in zip(box, (image.width, image.height, image.width, image.height))
    )
    assert right > left and bottom > top, f"Empty sample box {box} for {image.size}"
    pixels = list(image.crop((left, top, right, bottom)).getdata())
    return tuple(int(statistics.median(p[i] for p in pixels)) for i in range(3))


def scaled(box, scale):
    x, y, w, h = box
    return (
        int(round(x * scale)),
        int(round(y * scale)),
        int(round((x + w) * scale)),
        int(round((y + h) * scale)),
    )


def sample_seam(call, window, out_dir, name):
    """Capture the window and sample sRGB pixels left and right of the sidebar/frame seam."""
    path = out_dir / f"{name}.png"
    capture = call("capture.window", window=window, path=str(path))
    layout = capture["layout"]
    scale = capture["scale"]
    client = layout["client"]
    regions = layout["regions"]
    sidebar = regions["sidebar"]
    toolbar = regions["toolbar"]
    content = regions["content"]
    assert sidebar["visible"] and toolbar["visible"], regions
    image = Image.open(path).convert("RGB")

    # Sample at three vertical positions spanning the window gradient:
    # - top seam (native toolbar above sidebar vs top of sidebar body)
    # - mid-window left/right of the sidebar/frame boundary
    # - lower-window left/right of the sidebar/frame boundary
    seam_x = sidebar["x"] + sidebar["width"]
    body_top = toolbar["y"] + toolbar["height"]
    frame_right_x = client["width"] - 2
    assert frame_right_x > content["x"] + content["width"], (client, content)

    samples = []
    for frac in (0.35, 0.72):
        y = max(body_top + 12, int(round(client["height"] * frac)))
        # Left of the seam: inside the sidebar (near its outer edge, clear of tab rows).
        left_box = scaled((sidebar["x"] + 2, y, 4, 10), scale)
        # Right of the seam: native window frame at the exact same window Y.
        right_box = scaled((frame_right_x - 2, y, 2, 10), scale)
        left_rgb = median_rgb(image, left_box)
        right_rgb = median_rgb(image, right_box)
        samples.append((y, left_rgb, right_rgb, distance(left_rgb, right_rgb)))

    # Also check vertical seam directly between native toolbar and sidebar WebUI.
    top_above = median_rgb(image, scaled((sidebar["x"] + 2, body_top - 4, 6, 3), scale))
    top_below = median_rgb(image, scaled((sidebar["x"] + 2, body_top + 2, 6, 3), scale))
    samples.append((body_top, top_above, top_below, distance(top_above, top_below)))
    return samples


def exercise(browser, fixtures, out_dir):
    call = browser.call
    window, home, root = bootstrap_start(browser, fixtures)

    def picker_eval(js):
        return call("page.eval", target={"surface": "space-color", "window": window}, js=js)

    def sidebar_eval(js):
        return call("page.eval", target={"surface": "sidebar", "window": window}, js=js)

    def space_theme(space_id):
        tree = call("sidebar.tree", window=window)
        for space in tree["spaces"]:
            if space["id"] == space_id:
                return space.get("theme", "")
        raise AssertionError(f"Space {space_id} not found")

    def picker_open():
        return bool(call("ui.state", window=window).get("space_color", {}).get("open"))

    def picker_ready():
        return picker_open() and picker_eval(
            "Boolean(document.querySelector('[data-action=done]')?.getClientRects().length)"
        )

    def open_via_command_bar():
        call("input.key", window=window, chord="Accel+T")
        call("input.key", window=window, chord="Tab")
        call("input.type", window=window, text="Change Space Color")
        wait_until(
            lambda: any(
                r.get("title") == "Change Space Color"
                for r in call("ui.state", window=window)["urlbar"]["results"]
            ),
            what="Change Space Color command bar result",
        )
        call("input.key", window=window, chord="Enter")

    # 1. Open the picker from the Space menu ("Change Color…").
    call(
        "input.click",
        window=window,
        button="right",
        target={"surface": "sidebar", "selector": '[data-open="space-header"]'},
    )
    choose_menu(call, window, "space-color")
    wait_until(picker_ready, what="Space color picker to open from Space menu")

    # Set a vivid two-color theme with weave = 0 so sRGB seam sampling is exact.
    initial_theme = space_theme(home)
    picker_eval("""(() => {
        document.querySelector('[data-cloth=Flame]').click();
        document.querySelector('[data-action=add]').click();
        document.querySelector('[data-cloth=Lagoon]').click();
        const s = document.querySelector('[data-control=strength]');
        s.value = '0.78';
        s.dispatchEvent(new Event('input', {bubbles: true}));
        const w = document.querySelector('[data-control=weave]');
        w.value = '0';
        w.dispatchEvent(new Event('input', {bubbles: true}));
    })()""")
    wait_until(
        lambda: len(json.loads(space_theme(home) or "{}").get("gradientColors", [])) == 2,
        what="live two-color theme preview",
    )

    # 2. Sample live color left and right of the seam: <= 2 per channel, and vertical gradient varies.
    # The preview model arrives before the sidebar's composited frame. Let
    # the renderer paint the last slider change before measuring the seam.
    sidebar_eval("""(() => {
        const layer = document.querySelector('[data-open=space-theme]');
        function onFrame() {
            if (layer.style.backgroundImage.includes('linear-gradient') &&
                layer.style.getPropertyValue('--open-weave-opacity') === '0') {
                requestAnimationFrame(() => layer.dataset.previewPainted = 'yes');
            } else {
                requestAnimationFrame(onFrame);
            }
        }
        requestAnimationFrame(onFrame);
    })()""")
    wait_until(
        lambda: sidebar_eval("Boolean(document.querySelector('[data-preview-painted]'))"),
        what="sidebar painted the two-color preview without weave",
    )
    seam_live = sample_seam(call, window, out_dir, "live-two-color")
    for y, left_rgb, right_rgb, diff in seam_live:
        assert diff <= 2, f"Seam mismatch at y={y}: left={left_rgb} right={right_rgb} diff={diff}"
    assert distance(seam_live[0][1], seam_live[1][1]) >= 8, (
        f"Expected visible vertical gradient between y={seam_live[0][0]} and y={seam_live[1][0]}: {seam_live}"
    )

    # 3. Escape restores the theme from before the picker opened.
    call("input.key", window=window, chord="Escape")
    wait_until(lambda: not picker_open(), what="picker to close on Escape")
    wait_until(
        lambda: space_theme(home) == initial_theme,
        what="Escape to restore previous Space theme",
    )

    # 4. Open from command bar ("Change Space Color"), set two-color theme, Done, and verify restart keeps it.
    open_via_command_bar()
    wait_until(picker_ready, what="picker to open from Change Space Color action")
    picker_eval("""(() => {
        document.querySelector('[data-cloth=Flame]').click();
        document.querySelector('[data-action=add]').click();
        document.querySelector('[data-cloth=Sky]').click();
        const s = document.querySelector('[data-control=strength]');
        s.value = '0.75';
        s.dispatchEvent(new Event('input', {bubbles: true}));
        const w = document.querySelector('[data-control=weave]');
        w.value = '0';
        w.dispatchEvent(new Event('input', {bubbles: true}));
    })()""")
    call("input.click", window=window, target={"surface": "space-color", "selector": "[data-action=done]"})
    wait_until(lambda: not picker_open(), what="picker to close on Done")
    saved_theme = space_theme(home)
    parsed = json.loads(saved_theme)
    assert len(parsed["gradientColors"]) == 2, parsed

    # Create a second Space with a different two-color theme for the Space swipe check.
    second = call("space.create", window=window, name="Lagoon")["space"]
    call("space.activate", window=window, space=second)
    url2 = fixtures.url("p/lagoon")
    tab2 = call("tab.open", window=window, url=url2)["tab"]
    browser.wait_for_load(tab2, expected_url=url2)
    open_via_command_bar()
    wait_until(picker_ready, what="picker to open on second Space")
    picker_eval("""(() => {
        document.querySelector('[data-cloth=Meadow]').click();
        document.querySelector('[data-action=add]').click();
        document.querySelector('[data-cloth=Dusk]').click();
        const s = document.querySelector('[data-control=strength]');
        s.value = '0.75';
        s.dispatchEvent(new Event('input', {bubbles: true}));
        const w = document.querySelector('[data-control=weave]');
        w.value = '0';
        w.dispatchEvent(new Event('input', {bubbles: true}));
    })()""")
    call("input.click", window=window, target={"surface": "space-color", "selector": "[data-action=done]"})
    wait_until(lambda: not picker_open(), what="second picker to close")

    # Another Space right after a change, before the timed save: the picker saves and closes.
    before = space_theme(second)
    open_via_command_bar()
    wait_until(picker_ready, what="picker to open before the Space change")
    # The first change is saved at once; the second one waits for the timer.
    picker_eval("""(() => {
        document.querySelector('[data-cloth=Flame]').click();
        document.querySelector('[data-cloth=Sky]').click();
    })()""")
    call("space.activate", window=window, space=home)
    wait_until(lambda: not picker_open(), what="picker to close with the Space change")
    assert space_theme(second) != before, "the change before the Space switch was lost"
    call("space.activate", window=window, space=second)
    second_theme = space_theme(second)

    # 5. Two-color Space swipe: scroll pager halfway between home and second, verify live seam matches.
    sidebar_eval("""(() => {
        const pager = document.querySelector('[data-open=space-pager]');
        pager.style.scrollSnapType = 'none';
        pager.scrollTo({left: 1.5 * pager.clientWidth, behavior: 'instant'});
    })()""")
    wait_until(
        lambda: all(diff <= 2 for _, _, _, diff in sample_seam(call, window, out_dir, "mid-swipe")),
        what="mid-swipe two-color blend to match across frame and sidebar seam",
    )
    sidebar_eval("document.querySelector('[data-open=space-pager]').style.scrollSnapType = ''")
    call("space.activate", window=window, space=home)
    return home, saved_theme, second, second_theme


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--out-dir", default=Path("out/space-color"), type=Path)
    args = parser.parse_args()
    args.out_dir.mkdir(parents=True, exist_ok=True)
    fixtures = FixtureServer()
    browser = OpenBackend(
        args.open_binary,
        fixture_origin=fixtures.origin,
        log_dir=args.out_dir,
        extra_args=["--headless"],
    )
    try:
        browser.launch()
        home, saved_theme, second, second_theme = exercise(browser, fixtures, args.out_dir)

        # The saved themes survive a restart.
        browser.quit()
        browser.relaunch()
        window = browser.call("window.list")[0]["id"]
        wait_until(
            lambda: any(
                s["id"] == home and s.get("theme") == saved_theme
                for s in browser.call("sidebar.tree", window=window)["spaces"]
            ),
            what="saved multi-color Space theme to survive restart",
        )
        spaces = {s["id"]: s.get("theme") for s in browser.call("sidebar.tree", window=window)["spaces"]}
        assert spaces.get(home) == saved_theme, (spaces.get(home), saved_theme)
        assert spaces.get(second) == second_theme, (spaces.get(second), second_theme)
        print("space_color PASS")
    finally:
        browser.close()
        fixtures.close()


if __name__ == "__main__":
    main()
