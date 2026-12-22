"""Exercise the Compact Mode sidebar through the Open Desktop socket.

Run sidebar_reveal_flows.py --open-binary /path/to/chrome [flow ...].

`ui.reveal_frames` gives the offsets that the browser applied to the header and
to the sidebar card on each compositor frame. Each flow also runs its check on
a case that must fail, so a check that sees nothing cannot pass.
"""

import argparse
import math
import sys
import tempfile
import time
import traceback
from pathlib import Path

from PIL import Image

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import wait_until
from scenarios.p0 import BACK_CHORD, FORWARD_CHORD, bootstrap_start
from scenarios.p1 import panel_read

SHOW = "Accel+Alt+S"
COMPACT = "Accel+S"
PAGE = (200, 30, 140)
LIST = "document.querySelector('[data-open=space-page]:not([inert]) [data-open=space-scroll]')"


def same_offset(frames):
    """The header and the card move together. Returns the moving frames."""
    moving = [f for f in frames if f["moving"]]
    assert len(moving) >= 3, f"only {len(moving)} moving frames"
    apart = [f for f in frames if f["header"] != f["card"]]
    assert not apart, apart[:5]
    return moving


def must_fail(check, *args):
    try:
        check(*args)
    except AssertionError:
        return
    raise RuntimeError(f"negative control passed: {check.__name__}")


def bare_area(path):
    """The share of opaque pixels that are pure white or pure black."""
    image = Image.open(path).convert("RGBA")
    bare = sum(count for count, (r, g, b, a) in image.getcolors(image.width * image.height)
               if a == 255 and (r, g, b) in ((255, 255, 255), (0, 0, 0)))
    return bare / (image.width * image.height)


def page_edge(path):
    """The first column, at two thirds of the height, that shows only the page."""
    image = Image.open(path).convert("RGB")
    y = image.height * 2 // 3
    run = 0
    for x in range(image.width):
        run = run + 1 if image.getpixel((x, y)) == PAGE else 0
        if run == 20:
            return (x - 19) / image.width
    return 1.0


def page_share(path, left):
    """The share of the window right of `left` that shows the page's own color."""
    image = Image.open(path).convert("RGB")
    image = image.crop((int(left * image.width) + 24, 0, image.width, image.height))
    seen = dict((color, count) for count, color in image.getcolors(image.width * image.height))
    return seen.get(PAGE, 0) / (image.width * image.height)


class Reveal:
    def __init__(self, browser, fixtures, out):
        self.browser = browser
        self.call = browser.call
        self.out = out
        self.window, self.space, _ = bootstrap_start(browser, fixtures)
        self.url = f"{fixtures.loopback_origin}/p/reveal"
        self.tab = self.call("tab.open", window=self.window, space=self.space,
                             url=self.url, foreground=True)["tab"]
        browser.wait_for_load(self.tab, expected_url=self.url)
        self.page("document.body.style.background = 'rgb(200, 30, 140)';"
                  "document.body.replaceChildren(); true")

    def page(self, js):
        return self.call("page.eval", target={"tab": self.tab}, js=js)

    def sidebar(self, js):
        return panel_read(self.browser, self.window, "sidebar", js)

    def key(self, chord):
        self.call("input.key", window=self.window, chord=chord)

    def reveal(self):
        return self.call("ui.state", window=self.window)["sidebar"]["reveal"]

    def frames(self):
        return self.call("ui.reveal_frames", window=self.window)["frames"]

    def until(self, state):
        wait_until(lambda: self.reveal()["state"] == state, interval=.02, timeout=5,
                   what=f"sidebar {state}")
        return self.reveal()

    def compact(self):
        self.key(COMPACT)
        state = self.until("hidden")
        assert not state["takes_input"], state
        self.frames()

    def click_page(self, selector):
        self.call("input.click", window=self.window,
                  target={"surface": "page", "tab": self.tab, "selector": selector})

    def edges(self):
        pin = self.call("tab.open", window=self.window, space=self.space,
                        url=self.url + "?essential", foreground=False)["tab"]
        self.call("tab.set_kind", tab=pin, kind="essential")
        wait_until(lambda: self.sidebar("!!document.querySelector('[essential] [data-open=tab-background]')"),
                   what="Essential tile")
        regions = self.call("ui.layout", window=self.window)["regions"]
        pill = regions["urlbar"]
        edges = self.sidebar("""(() => {
          const backgrounds = selector => Array.from(document.querySelectorAll(
            selector + ' > [data-open=tab-background]')).filter(el =>
              el.checkVisibility() && !el.closest('[inert]')).map(el => el.getBoundingClientRect());
          const tiles = backgrounds('[data-open=tab][essential]');
          const rows = backgrounds('[data-open=tab-list] > [data-open=tab][selected]');
          return [[tiles[0].left, tiles.at(-1).right], [rows[0].left, rows[0].right]];
        })()""")
        for left, right in edges:
            start = regions["sidebar"]["x"]
            assert abs(left + start - pill["x"]) < 1, (edges, pill)
            assert abs(right + start - pill["x"] - pill["width"]) < 1, (edges, pill)

    def narrow_history(self):
        """Exercise real sidebar WebUI selections and their native toolbar."""
        def row():
            return self.call("ui.layout", window=self.window)["regions"]

        def check(arrows, fixed=None):
            def ready():
                r = row()
                if all(r[k]["visible"] == arrows for k in ("back", "forward")):
                    return r
            regions = wait_until(ready, what=f"both navigation arrows visible = {arrows}")
            outer = (regions["toggle"], regions["reload"])
            assert all(c["visible"] for c in outer), regions
            if fixed is not None:
                assert outer == fixed, (outer, fixed)
            if arrows:
                controls = [regions[k] for k in ("toggle", "back", "forward", "reload")]
                assert all(a["x"] + a["width"] <= b["x"]
                           for a, b in zip(controls, controls[1:])), regions
            return outer

        def select(tab):
            selector = f'[data-open=tab][data-id="{tab}"]'
            wait_until(lambda: self.sidebar(f"""!!document.querySelector('{selector}')"""),
                       what="sidebar row")
            self.call("input.click", window=self.window, target={"surface": "sidebar", "tab": tab})
            wait_until(lambda: self.sidebar(f"""!!document.querySelector('{selector}[selected]')"""),
                       what="selected sidebar row")

        self.call("sidebar.minimum_width", window=self.window)
        wait_until(lambda: row()["sidebar"]["width"] <= 169, what="minimum width")
        fixed = check(False)
        assert fixed[1]["x"] + fixed[1]["width"] - fixed[0]["x"] < 4 * 28
        next_url = self.url + "?second"
        self.call("tab.navigate", tab=self.tab, url=next_url)
        self.browser.wait_for_load(self.tab, expected_url=next_url)
        check(True, fixed)
        self.key(BACK_CHORD)
        self.browser.wait_for_load(self.tab, expected_url=self.url)
        check(True, fixed)  # Only Forward can navigate.
        self.key(FORWARD_CHORD)
        self.browser.wait_for_load(self.tab, expected_url=next_url)
        fresh = self.call("tab.open", window=self.window, space=self.space,
                          url=self.url + "?fresh", foreground=False)["tab"]
        select(fresh)
        check(False, fixed)
        select(self.tab)
        check(True, fixed)
        select(fresh)
        check(False, fixed)
        self.call("sidebar.minimum_width", window=self.window, restore=True)
        wait_until(lambda: row()["sidebar"]["width"] > 169, what="default width")
        check(True)
        wide = row()
        assert all(wide[k]["width"] == 28 for k in ("toggle", "back", "forward", "reload")), wide

    def menu_dots(self, name):
        """Count the painted dots after the menu returns to a narrow or fullscreen row."""
        path = (self.out / (name + ".png")).resolve()

        def painted():
            frame = self.call("ui.layout", window=self.window)
            menu = frame["regions"]["menu"]
            assert menu["visible"], frame
            self.call("capture.window", window=self.window, path=str(path))
            with Image.open(path) as image:
                scale = image.width / frame["client"]["width"]
                x = (menu["x"] + menu["width"] / 2) * scale
                y = (menu["y"] + menu["height"] / 2) * scale
                icon = image.crop((round(x - 10 * scale), round(y - 3 * scale),
                                   round(x + 10 * scale), round(y + 3 * scale))).convert("L")
            # Collapse the center band into columns. Each dot contrasts with
            # the local background, independent of theme or display scale.
            background = icon.getpixel((0, 0))
            ink = [any(abs(icon.getpixel((i, j)) - background) > 45 for j in range(icon.height))
                   for i in range(icon.width)]
            return sum(on and (i == 0 or not ink[i - 1]) for i, on in enumerate(ink)) == 3

        wait_until(painted, what=f"three app menu dots in {path}")

    def window_buttons(self):
        layout = lambda: self.call("ui.layout", window=self.window)

        def check(hidden=False, fullscreen=False, menu=None, right=False, horizontal=False):
            frame = layout()
            regions = frame["regions"]
            buttons = frame["buttons"]
            assert len(buttons) == 3, frame
            assert frame["fullscreen"] == fullscreen, frame
            assert all(b["visible"] == (not hidden and not fullscreen)
                       for b in buttons), frame
            if hidden:
                assert not regions["sidebar"]["visible"], frame
                return
            if menu is not None:
                assert regions["menu"]["visible"] == menu, frame
            # The initial tab has no history. Only narrow rows omit the arrows.
            end = regions["reload"]["x"] + regions["reload"]["width"]
            fits = end - regions["toggle"]["x"] >= 4 * 28
            assert all(regions[k]["visible"] == fits for k in ("back", "forward")), frame
            keys = ("toggle", "back", "forward", "reload") if fits else ("toggle", "reload")
            controls = [regions[k] for k in keys]
            assert all(c["visible"] and c["width"] >= 16 for c in controls), frame
            if regions["menu"]["visible"]:
                assert regions["menu"]["inner_width"] >= 20, frame
                controls.insert(0, regions["menu"])
            if horizontal:
                page = regions["content"]
                for control in (regions["urlbar"], regions["reload"]):
                    assert control["x"] + control["width"] == page["x"] + page["width"], frame
            assert all(a["x"] + a["width"] <= b["x"]
                       for a, b in zip(controls, controls[1:])), frame
            if fullscreen:
                return
            for b in buttons:
                assert b["width"] > 0 and b["height"] > 0 and b["x"] >= 0, frame
                for c in controls:
                    assert b["x"] + b["width"] <= c["x"], frame
                    assert abs(b["y"] + b["height"]/2 - c["y"] - c["height"]/2) <= 1, frame
                if right or horizontal:
                    assert b["y"] + b["height"] <= regions["content"]["y"], frame
            if not horizontal:
                strip = regions["sidebar"]
                assert strip["x"] <= controls[0]["x"], frame
                assert controls[-1]["x"] + controls[-1]["width"] <= strip["x"] + strip["width"], frame

        check()
        for mode in ("multiple", "collapsed", "single"):
            self.call("settings.open", pane="appearance")
            self.call("settings.select_layout", layout=mode)
            self.call("settings.close")
            def settled():
                regions = layout()["regions"]
                return ((regions["sidebar"]["width"] < 100) == (mode == "collapsed")
                        and (regions["toolbar"]["width"] > regions["sidebar"]["width"]) == (mode != "single"))
            wait_until(settled, what=mode + " toolbar")
            check(horizontal=mode != "single")
        self.call("sidebar.minimum_width", window=self.window)
        wait_until(lambda: layout()["regions"]["sidebar"]["width"] <= 169,
                   what="Mac minimum sidebar width")
        check(menu=False)
        for right in (False, True):
            self.call("pref.set", name="sidebar.on_right", value=right)
            wait_until(lambda: (layout()["regions"]["sidebar"]["x"] > 100) == right,
                       what="sidebar side")
            check(menu=right, right=right)
            if right:
                self.menu_dots("narrow-right")
            self.compact()
            check(hidden=True)
            self.key(SHOW)
            self.until("shown")
            check(right=right)
            self.key(SHOW)
            self.until("hidden")
            check(hidden=True)
            self.key(COMPACT)
            self.until("docked")
        self.call("pref.set", name="sidebar.on_right", value=False)
        for full in (True, False):
            self.key("Ctrl+Accel+F")
            self.wait_fullscreen(full)
            check(fullscreen=full, menu=full)
            if full:
                self.menu_dots("narrow-fullscreen")

    def wait_fullscreen(self, full):
        def ready():
            frame = self.call("ui.layout", window=self.window)
            screen = frame["screen"]
            if (not screen["transitioning"] and frame["fullscreen"] == full
                    and screen["native_fullscreen"] == full):
                return frame

        frame = wait_until(ready, timeout=12, what=f"native fullscreen {full}")
        print("Mac frame", frame["screen"], frame["client"], flush=True)
        return frame

    def fullscreen(self):
        """Browser fullscreen keeps the same sidebar host. DOM fullscreen hides it."""
        layout = lambda: self.call("ui.layout", window=self.window)
        state = lambda: self.call("ui.state", window=self.window)
        initial = layout()
        width = initial["regions"]["sidebar"]["width"]

        def transition(full):
            self.key("Ctrl+Accel+F")
            frame = self.wait_fullscreen(full)
            if full:
                screen = frame["screen"]
                assert abs(frame["client"]["height"] + screen["window_top"]
                           - screen["screen_height"]) <= 1, frame
            else:
                assert frame["client"] == initial["client"], frame
            return frame

        def check(frame, *, right=False, horizontal=False, split=False):
            r = frame["regions"]
            strip, pill, page = r["sidebar"], r["urlbar"], r["content"]
            assert frame["fullscreen"] and frame["toolbar_in_window"] and frame["anchors_in_window"], frame
            assert not any(b["visible"] for b in frame["buttons"]), frame
            inset = frame["screen"]["titlebar_offset"]
            assert frame["screen"]["reveal_inset"] > 0 and strip["visible"], frame
            assert strip["y"] - inset in (0, 4), frame  # Docked or floating.
            assert r["menu"]["inner_width"] >= 20, frame
            assert (strip["x"] > frame["client"]["width"] / 2) == right, frame
            assert pill["visible"] and r["sidebar_body"]["visible"], frame
            keys = ["menu", "toggle"] if split else ["menu", "toggle", "back", "forward", "reload"]
            controls = [r[k] for k in keys]
            for c in controls:
                assert c["visible"] and inset <= c["y"] and c["y"] + c["height"] <= pill["y"] + 1, frame
            assert all(a["x"] + a["width"] <= b["x"]
                       for a, b in zip(controls, controls[1:])), frame
            if horizontal:
                # The page reserves the resting height. The system bars move
                # the toolbar over the page without resizing the page.
                assert pill["width"] > strip["width"] and page["y"] >= pill["y"] - inset + pill["height"], frame
                assert r["sidebar_body"]["y"] <= strip["y"] + 2, frame
                for control in (pill, r["reload"]):
                    assert control["x"] + control["width"] == page["x"] + page["width"], frame
            else:
                for item in [pill, *controls]:
                    assert strip["x"] <= item["x"] and item["x"] + item["width"] <= strip["x"] + strip["width"], frame
                assert controls[0]["x"] - strip["x"] <= 6, frame
                assert abs(r["sidebar_body"]["y"] - pill["y"] - pill["height"]) <= 2, frame
                if not split:
                    assert page["y"] <= 9, frame  # No toolbar strip over a plain page.

        def move(x):
            self.call("input.sidebar_move", window=self.window, x=x, y=layout()["client"]["height"] // 2)

        def slide(*, right=False, horizontal=False, split=False, click=False):
            # Feed the same progress method as the AppKit notification.
            # No cursor movement or system event injection.
            def progress(percent):
                self.call("input.menubar_progress", window=self.window, percent=percent)
                frame = layout()
                expected = math.ceil(frame["screen"]["reveal_inset"] * percent / 100)
                assert frame["screen"]["titlebar_offset"] == expected, frame
                check(frame, right=right, horizontal=horizontal, split=split)
                return frame["regions"], expected

            rest, _ = progress(0)
            assert rest["sidebar"]["y"] == initial["regions"]["sidebar"]["y"], rest
            moving = ["menu", "toggle", "urlbar", "sidebar", "sidebar_body"]
            if split:
                moving.extend(k for k in rest if k.startswith("header:") and rest[k]["visible"])
                assert len(moving) == 7, rest
            for percent in (25, 50, 100, 50, 0):
                now, offset = progress(percent)
                assert now["content"] == rest["content"], (rest, now)
                for name in moving:
                    assert now[name] == dict(rest[name], y=rest[name]["y"] + offset), (name, rest, now)
                for name in rest:
                    if name.startswith("pane:"):
                        assert now[name] == rest[name], (name, rest, now)
                if click and percent == 100:
                    def suggestions():
                        # The native omnibox popup is an owned window. The
                        # floating command bar's results do not include it.
                        root = self.call("ui.accessible", window=self.window)
                        return any(child.get("role") == "window" for child in root["children"])

                    assert not suggestions()
                    self.call("input.click", window=self.window,
                              target={"surface": "urlbar", "tab": self.tab})
                    wait_until(lambda: state()["focus"]["area"] == "urlbar", what="moved address hit")
                    wait_until(suggestions, what="address suggestions")
                    self.key("Escape")
                    wait_until(lambda: not suggestions(), what="address suggestions closed")
                    if state()["focus"]["area"] == "urlbar":
                        self.key("Escape")
                    wait_until(lambda: state()["focus"]["area"] == "page", what="focus back in page")
                    assert not state()["urlbar"]["open"]

        def compact_edges(right):
            self.compact()
            frame = layout()
            screen_width = frame["client"]["width"]
            page = frame["regions"]["content"]
            assert page["width"] >= screen_width - 18 and page["y"] <= 9, frame
            assert not frame["regions"]["sidebar"]["visible"], frame
            off = self.reveal()
            assert off["card_offset"] == off["header_offset"] == off["hidden_offset"] != 0, off
            must_fail(check, frame)
            move(screen_width - 2 if right else 1)
            assert "hover" in self.until("shown")["holds"]
            shown = layout()
            check(shown, right=right)
            assert shown["regions"]["content"] == page, shown
            move(screen_width // 2)
            self.until("hidden")
            self.key(COMPACT)
            self.until("docked")

        # A focused page editor must survive entry, and the command bar must
        # retain focus in the same widget when leaving.
        self.page("""document.body.style.padding = "120px";
            document.body.innerHTML = '<input id="editor"><button id="video">Video</button>';
            document.getElementById("video").onclick = () => document.documentElement.requestFullscreen();
            true""")
        self.click_page("#editor")
        editor = "document.activeElement.id === 'editor' && document.hasFocus()"
        wait_until(lambda: self.page(editor), what="page input focus")
        entry = transition(True)
        check(entry)
        assert not entry["exit_notice"], entry
        self.menu_dots("fullscreen")
        assert self.page(editor)
        self.key("Accel+L")
        wait_until(lambda: state()["urlbar"]["open"], what="fullscreen address editor")
        self.call("input.type", window=self.window, text="keep this draft")
        wait_until(lambda: state()["urlbar"]["query"] == "keep this draft", what="editor draft")
        for full in (False, True):
            transition(full)
            focused = state()
            assert focused["focus"]["area"] == "urlbar", focused["focus"]
            assert focused["urlbar"]["query"] == "keep this draft", focused["urlbar"]
        self.key("Escape")
        wait_until(lambda: not state()["urlbar"]["open"], what="closed editor")
        check(layout())

        for right in (False, True):
            self.call("pref.set", name="sidebar.on_right", value=right)
            wait_until(lambda: (layout()["regions"]["sidebar"]["x"] > 100) == right,
                       what="sidebar side")
            check(layout(), right=right)
            slide(right=right, click=not right)
            compact_edges(right)
            self.call("pref.set", name="view.use_single_toolbar", value=False)
            wait_until(lambda: layout()["regions"]["urlbar"]["width"] > width,
                       what="horizontal toolbar")
            check(layout(), right=right, horizontal=True)
            slide(right=right, horizontal=True)
            compact_edges(right)
            self.call("pref.set", name="view.sidebar_expanded", value=False)
            wait_until(lambda: layout()["regions"]["sidebar"]["width"] <= 56, what="collapsed rail")
            check(layout(), right=right, horizontal=True)
            slide(right=right, horizontal=True)
            compact_edges(right)
            self.call("pref.set", name="view.sidebar_expanded", value=True)
            wait_until(lambda: layout()["regions"]["sidebar"]["width"] == width, what="expanded sidebar")
            self.call("pref.set", name="view.use_single_toolbar", value=True)
            wait_until(lambda: layout()["regions"]["urlbar"]["width"] < width,
                       what="sidebar address")
        self.call("pref.set", name="sidebar.on_right", value=False)
        wait_until(lambda: layout()["regions"]["sidebar"]["x"] == 0, what="sidebar left")

        # Use a trusted page click both inside browser fullscreen and from
        # a regular window. Only the second case needs an AppKit transition.
        for nested in (True, False):
            self.click_page("#video")
            wait_until(lambda: self.page("!!document.fullscreenElement"), what="DOM fullscreen")
            self.wait_fullscreen(True)
            wait_until(lambda: layout()["exit_notice"], what="page fullscreen exit notice")
            frame = wait_until(lambda: (f := layout()) and not f["regions"]["sidebar"]["visible"] and f,
                               what="page alone")
            assert not frame["regions"]["urlbar"]["visible"] and not self.reveal()["takes_input"], frame
            assert frame["regions"]["content"]["width"] >= frame["client"]["width"] - 2, frame
            assert frame["regions"]["content"]["y"] <= 1, frame
            self.page("document.exitFullscreen(); true")
            wait_until(lambda: not self.page("!!document.fullscreenElement"), what="DOM exit")
            self.wait_fullscreen(nested)
            wait_until(lambda: layout()["regions"]["sidebar"]["visible"], what="sidebar restored")
            if nested:
                check(layout())
                transition(False)

        other = self.call("tab.open", window=self.window, space=self.space,
                          url=self.url + "?second", foreground=True)["tab"]
        self.browser.wait_for_load(other)
        self.call("split.create", tabs=[self.tab, other], layout="vsep")
        wait_until(lambda: state()["split"], what="two panes")
        frame = transition(True)
        check(frame, split=True)
        slide(split=True)
        transition(False)
        assert len(state()["split"]["panes"]) == 2
        self.key("Accel+Alt+U")
        wait_until(lambda: not state()["split"], what="end split")
        self.compact()
        for full in (True, False):
            frame = transition(full)
            assert not frame["regions"]["sidebar"]["visible"] and not self.reveal()["takes_input"], frame

    # Acceptance 1.
    def offsets(self):
        self.compact()
        away = self.reveal()["hidden_offset"]
        assert away < 0, away

        self.key(SHOW)
        self.until("shown")
        shown = self.frames()
        same_offset(shown)
        assert shown[-1]["card"] == 0, shown[-1]

        self.key(SHOW)
        self.until("hidden")
        hidden = self.frames()
        same_offset(hidden)
        assert hidden[-1]["card"] == away, hidden[-1]

        # A second key press during the reveal turns the sidebar around.
        self.key(SHOW)
        wait_until(lambda: away < self.reveal()["card_offset"] < 0,
                   interval=.005, timeout=2, what="first motion before reversal")
        self.key(SHOW)
        self.until("hidden")
        turned = [f["card"] for f in same_offset(self.frames())]
        peak = turned.index(max(turned))
        assert away < turned[peak] < 0, f"the reveal ended before the turn: {turned}"
        assert peak < len(turned) - 1, turned
        steps = [abs(b - a) for a, b in zip(turned, turned[1:])]
        assert max(steps) < abs(away) / 2, f"the sidebar jumped: {turned}"

        shown[len(shown) // 2]["header"] += 1
        must_fail(same_offset, shown)
        must_fail(same_offset, [])

    # The same motion, mirrored.
    def right(self):
        self.call("pref.set", name="sidebar.on_right", value=True)
        self.compact()
        away = self.reveal()["hidden_offset"]
        assert away > 0, away
        for state, end in (("shown", 0), ("hidden", away)):
            self.key(SHOW)
            self.until(state)
            frames = self.frames()
            same_offset(frames)
            assert frames[-1]["card"] == end, frames[-1]

    # Acceptance 2.
    def fill(self):
        folder = Path(tempfile.mkdtemp(dir=self.out))
        shot = lambda name: str(folder / f"{name}.png")
        take = lambda name: self.call("capture.window", window=self.window, path=shot(name))
        self.compact()
        take("hidden")
        self.key(SHOW)
        self.until("shown")
        take("shown")
        low, high = page_edge(shot("hidden")), page_edge(shot("shown"))
        assert high - low > .05, (low, high)
        limit = max(bare_area(shot("hidden")), bare_area(shot("shown"))) + .002

        # A surface above the page can also hide it with the window's own color.
        clear = page_share(shot("hidden"), high) - .002
        between = 0
        for i in range(24):
            self.key(SHOW)
            time.sleep(i % 12 * .015)
            take(f"move-{i}")
            edge = page_edge(shot(f"move-{i}"))
            between += low + .01 < edge < high - .01
            area = bare_area(shot(f"move-{i}"))
            assert area <= limit, f"bare area {area:.4f} > {limit:.4f} in {shot(f'move-{i}')}"
            share = page_share(shot(f"move-{i}"), high)
            assert share >= clear, f"page {share:.4f} < {clear:.4f} in {shot(f'move-{i}')}"
            self.until("hidden" if i % 2 == 0 else "shown")
        assert between >= 3, f"only {between} captures show the sidebar in motion"

        self.page("document.body.innerHTML = '<div style=\"position:fixed;right:0;top:0;"
                  "width:200px;height:200px;background:#fff\"></div>'; true")
        take("control")
        if bare_area(shot("control")) <= limit or page_share(shot("control"), high) >= clear:
            raise RuntimeError("negative control passed: a white area is not seen")

    # Acceptance 3.
    def visibility(self):
        self.sidebar("window.__seen = 0; document.addEventListener('visibilitychange',"
                     " () => ++window.__seen); true")
        self.compact()
        for _ in range(3):
            self.key(SHOW)
            self.until("shown")
            assert self.sidebar("document.visibilityState") == "visible"
            self.key(SHOW)
            self.until("hidden")
        same_offset(self.frames())
        # page.eval only addresses a visible sidebar. The listener has run
        # throughout the hides and this final reveal.
        self.key(SHOW)
        self.until("shown")
        assert self.sidebar("window.__seen") == 0
        self.sidebar("document.dispatchEvent(new Event('visibilitychange')); true")
        if self.sidebar("window.__seen") != 1:
            raise RuntimeError("negative control passed: the listener is not in place")

    # Acceptance 4.
    def clicks(self):
        # One button below the rows, one at the height of the header, where a
        # press must not start a window drag.
        self.page("document.body.innerHTML = '<button id=low></button><button id=high></button>';"
                  "for (const [id, top] of [['low', '66vh'], ['high', '12px']])"
                  "  document.getElementById(id).style.cssText = "
                  "    `position:fixed;left:90px;top:${top};width:24px;height:16px`;"
                  "window.__clicks = [];"
                  "addEventListener('click', e => window.__clicks.push(e.target.id)); true")
        self.compact()
        region = self.call("ui.layout", window=self.window)["regions"]["sidebar"]
        for button in ("low", "high"):
            self.click_page(f"#{button}")
        wait_until(lambda: self.page("window.__clicks") == ["low", "high"],
                   timeout=5, what="page clicks below the hidden sidebar")
        point = self.call("input.click", window=self.window,
                          target={"surface": "page", "tab": self.tab, "selector": "#low"})
        assert region["x"] < point["x"] < region["x"] + region["width"], (point, region)
        assert self.reveal()["state"] == "hidden", self.reveal()

        self.key(SHOW)
        assert self.until("shown")["takes_input"]
        before = self.page("window.__clicks.length")
        self.click_page("#low")
        time.sleep(.3)
        if self.page("window.__clicks.length") != before:
            raise RuntimeError("negative control passed: the page got a click through the sidebar")

        # The click above put the pointer in the sidebar, which holds it open.
        assert "hover" in self.reveal()["holds"], self.reveal()
        self.key(SHOW)
        time.sleep(.4)
        assert self.reveal()["state"] == "shown", self.reveal()
        self.page("document.getElementById('low').style.left = '70vw'; true")
        self.click_page("#low")
        self.until("hidden")

    # Acceptance 5.
    def scroll(self):
        for _ in range(40):
            self.call("tab.open", window=self.window, space=self.space, url=self.url,
                      foreground=False)
        wait_until(lambda: self.sidebar(f"{LIST}.scrollHeight - {LIST}.clientHeight") > 300,
                   timeout=10, what="a sidebar list that scrolls")
        self.sidebar(f"window.__document = 1; {LIST}.scrollTop = 200; true")

        def in_place():
            top = self.sidebar(f"{LIST}.scrollTop")
            assert top == 200, top

        in_place()
        self.compact()
        self.key(SHOW)
        self.until("shown")
        in_place()
        self.key(SHOW)
        self.until("hidden")
        self.key(SHOW)
        self.until("shown")
        same_offset(self.frames())
        in_place()
        assert self.sidebar("window.__document") == 1, "the sidebar page was loaded again"
        self.sidebar(f"{LIST}.scrollTop = 160; true")
        must_fail(in_place)

    # The page changes its size once for each toggle and each collapse.
    def reflow(self):
        self.page("window.__widths = [innerWidth]; addEventListener('resize', () => {"
                  "  if (innerWidth !== window.__widths.at(-1)) window.__widths.push(innerWidth);"
                  "}); true")
        changes = lambda: len(self.page("window.__widths")) - 1

        def once(act, done):
            before = changes()
            act()
            done()
            time.sleep(.5)
            assert changes() == before + 1, self.page("window.__widths")

        def twice():
            self.key(COMPACT)
            self.until("hidden")
            time.sleep(.3)
            self.key(COMPACT)
            self.until("docked")

        once(lambda: self.key(COMPACT), lambda: self.until("hidden"))
        same_offset(self.frames())
        once(lambda: self.key(COMPACT), lambda: self.until("docked"))
        same_offset(self.frames())
        must_fail(once, twice, lambda: None)

        self.call("settings.open", pane="appearance")
        width = lambda: self.call("ui.layout", window=self.window)["regions"]["sidebar"]["width"]
        full = width()
        layout = lambda name: self.call("settings.select_layout", layout=name)
        once(lambda: layout("collapsed"),
             lambda: wait_until(lambda: width() < full, what="collapsed sidebar"))
        once(lambda: layout("single"),
             lambda: wait_until(lambda: width() == full, what="expanded sidebar"))

    # A bubble below the header holds the sidebar open until it closes.
    def bubble(self):
        assert self.page("isSecureContext && !!navigator.geolocation")
        self.compact()
        self.key(SHOW)
        self.until("shown")
        self.page("navigator.geolocation.getCurrentPosition(() => {}, () => {}); true")
        wait_until(lambda: "bubble" in self.reveal()["holds"], timeout=10,
                   what="a permission prompt that holds the sidebar")
        self.key(SHOW)
        time.sleep(.6)
        assert self.reveal()["state"] == "shown", self.reveal()
        self.call("tab.navigate", tab=self.tab, url=self.url + "-2")
        self.until("hidden")
        assert "bubble" not in self.reveal()["holds"], self.reveal()

        # Without a bubble the same key hides the sidebar at once.
        self.key(SHOW)
        self.until("shown")
        self.key(SHOW)
        self.until("hidden")

    # Run with --force-prefers-reduced-motion.
    def reduced(self):
        self.key(COMPACT)
        self.until("hidden")
        for state in ("shown", "hidden"):
            self.key(SHOW)
            self.until(state)
        frames = self.frames()
        assert not [f for f in frames if f["moving"]], frames[:5]
        must_fail(same_offset, frames)


FLOWS = {"edges": Reveal.edges, "offsets": Reveal.offsets, "right": Reveal.right,
         "fill": Reveal.fill, "visibility": Reveal.visibility,
         "clicks": Reveal.clicks, "scroll": Reveal.scroll, "reflow": Reveal.reflow,
         "bubble": Reveal.bubble, "reduced": Reveal.reduced}


if sys.platform == "darwin":
    FLOWS["window_buttons"] = Reveal.window_buttons
    FLOWS["narrow_history"] = Reveal.narrow_history
    FLOWS["fullscreen"] = Reveal.fullscreen


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--out-dir", type=Path, default=Path(".re/sidebar-reveal-flows"))
    parser.add_argument("flows", nargs="*", help=", ".join(FLOWS))
    args = parser.parse_args()
    if not __debug__ or set(args.flows) - FLOWS.keys():
        parser.error("Enable assertions and select only named flows")
    failed = False
    for name in args.flows or FLOWS:
        fixtures = FixtureServer()
        out = args.out_dir / name
        out.mkdir(parents=True, exist_ok=True)
        browser = OpenBackend(
            args.open_binary, fixture_origin=fixtures.origin, log_dir=out,
            extra_args=[] if name in ("bubble", "window_buttons", "narrow_history", "fullscreen") else ["--headless", "--screen-info={3200x2000}"],
            omit_args=() if name == "reduced" else ("--force-prefers-reduced-motion",),
        )
        if name == "fill":
            # PAGE is an exact CSS sRGB triple. A Display P3 capture encodes
            # the same color with different channel values.
            browser.extra_args.append("--force-color-profile=srgb")
        try:
            browser.launch()
            FLOWS[name](Reveal(browser, fixtures, out))
            print(name, "PASS", flush=True)
        except Exception:
            failed = True
            print(name, "FAIL", flush=True)
            traceback.print_exc()
        finally:
            browser.close()
            fixtures.close()
    raise SystemExit(int(failed))


if __name__ == "__main__":
    main()
