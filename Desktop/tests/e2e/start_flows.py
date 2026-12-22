"""Drive the start page, which a window draws when nothing is open in it.

Run start_flows.py --open-binary /path/to/chrome [--out-dir DIR] [flow ...].

On macOS, typing, accent and menu_bar need a real window.
The flow `accent` needs macOS with a keyboard layout that has the dead key
Option+E. The first keys of a real input method are a test by hand, see
docs/desktop/spec/start.md.
"""

import argparse
import json
import statistics
import sys
import tempfile
import time
import traceback
from pathlib import Path

from PIL import Image

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from pages_flows import BASICS, Pages
from protocol import ProtocolError, choose_menu, wait_until
from scenarios.p0 import wait_durable
from scenarios.p1 import panel_click, set_click, set_element

NEW_TAB = "chrome://newtab/"


def median(image, box):
    pixels = list(image.crop(tuple(round(v) for v in box)).resize((64, 64), Image.Resampling.NEAREST).getdata())
    return tuple(statistics.median(p[i] for p in pixels) for i in range(3))


def bright(image):
    """The part of the picture that is white or nearly white."""
    grey = image.convert("L").resize((160, 100), Image.Resampling.BOX)
    return sum(v > 230 for v in grey.getdata()) / (160 * 100)


class Start(Pages):
    def launch(self, **settings):
        self.seed(**settings)
        self.browser.launch()
        return self.window

    def start(self, window):
        return self.call("ui.state", window=window)["start_page"]

    def shown(self, window, what):
        return wait_until(lambda: (s := self.start(window))["line"] and s, timeout=6, what=f"start page: {what}")

    def bar(self, window):
        return self.call("ui.state", window=window)["urlbar"]

    def key(self, window, chord):
        self.call("input.key", window=window, chord=chord)

    def open(self, window, path, **args):
        url = self.fixtures.url(path)
        tab = self.call("tab.open", window=window, url=url, foreground=True, **args)["tab"]
        self.browser.wait_for_load(tab, expected_url=url)
        return tab

    def selected(self, window):
        return next(row["active_tab"] for row in self.call("window.list") if row["id"] == window)

    def shot(self, window, name):
        path = self.out / f"{name}.png"
        shot = self.call("capture.window", window=window, path=str(path))
        with Image.open(path) as image:
            return image.convert("RGB"), shot

    def cloth(self, window, name):
        """The colors of the start page, away from its line and its lighter
        cloth, and of the sidebar beside it."""
        image, shot = self.shot(window, name)
        page, sidebar = (shot["layout"]["regions"][key] for key in ("content", "sidebar"))
        scale = shot["scale"]
        x, y, w, h = (page[key] * scale for key in ("x", "y", "width", "height"))
        left, top, width, height = (sidebar[key] * scale for key in ("x", "y", "width", "height"))
        return (median(image, (x + 8 * scale, y + h * .65, x + w * .25, y + h - 8 * scale)),
                median(image, (left, top, left + width, top + height)))


def near(a, b):
    return max(abs(x - y) for x, y in zip(a, b))


def places(s):
    """Each place that shows the page, and none of them adds a tab."""
    w = s.launch()
    first = s.shown(w, "empty start")
    assert first["fills_window"] and first["focused"] and first["keys"] and not first["private_note"], first
    assert not s.tabs() and s.selected(w) is None
    s.shot(w, "empty-start")

    page = s.open(w, "p/one")
    assert not s.start(w)["shown"], "the start page stays above a page"
    second = s.call("window.new", synced=False)["window"]
    assert s.shown(second, "new window")["focused"]
    assert [tab["id"] for tab in s.tabs()] == [page], "a new window has a tab"
    s.call("window.close", window=second)

    # The last tab of a Space closes, and the window keeps the Space.
    home = s.call("sidebar.tree", window=w)["active_space"]
    empty = s.call("space.create", window=w, name="Empty")["space"]
    s.call("space.activate", window=w, space=empty)
    s.shown(w, "empty Space")
    s.open(w, "p/last", space=empty)
    s.key(w, "Accel+W")
    s.shown(w, "last tab closed")
    assert s.call("sidebar.tree", window=w)["active_space"] == empty
    s.call("space.activate", window=w, space=home)
    assert s.selected(w) == page and not s.start(w)["shown"]

    # Chromium's new tab page. It has a row in the sidebar.
    fresh = s.call("tab.open", window=w, url=NEW_TAB, foreground=True)["tab"]
    s.shown(w, "new tab page")
    # The line can appear while the new tab is still a pending navigation.
    s.browser.wait_for_load(fresh, expected_url=NEW_TAB)
    row = s.call("tab.get", tab=fresh)
    assert row["url"] == NEW_TAB and row["title"] == "New Tab", row
    s.call("tab.navigate", tab=fresh, url=s.fixtures.url("p/two"))
    s.browser.wait_for_load(fresh, expected_url=s.fixtures.url("p/two"))
    assert not s.start(w)["shown"], "the start page stays above the next page"

    # An empty half of a split.
    half = s.call("tab.open", window=w, url=NEW_TAB, foreground=True)["tab"]
    s.call("split.create", tabs=[page, half], layout="vsep")
    s.call("tab.activate", window=w, tab=half)
    state = s.shown(w, "empty split half")
    assert not state["fills_window"], state
    s.shot(w, "split")
    s.call("input.click", window=w, target={"surface": "start"})
    wait_until(lambda: s.bar(w)["open"], timeout=4, what="address bar from the split half")
    s.key(w, "Escape")
    s.call("tab.activate", window=w, tab=page)
    assert not s.start(w)["shown"], "the other half shows a page"


def private(s):
    """A Private window says what it forgets, and Incognito's page never shows."""
    w = s.launch()
    s.call("command.run", window=w, action="key_privatebrowsing")
    window = wait_until(lambda: {row["id"] for row in s.call("window.list")} - {w}, timeout=8,
                        what="Private window").pop()
    state = s.shown(window, "Private window")
    assert state["private_note"] and state["fills_window"], state
    assert not s.start(w)["private_note"]
    s.shot(window, "private")
    s.call("tab.open", window=window, url=NEW_TAB, foreground=True)
    assert s.shown(window, "new tab page of a Private window")["private_note"]


def extension(s):
    """A new tab page that the person installed wins."""
    w = s.launch()
    s.shown(w, "before the extension")
    folder = s.out / "newtab-extension"
    folder.mkdir(exist_ok=True)
    (folder / "manifest.json").write_text(json.dumps({
        "manifest_version": 3, "name": "Own New Tab", "version": "1",
        "chrome_url_overrides": {"newtab": "tab.html"}}))
    (folder / "tab.html").write_text("<!doctype html><title>Own New Tab</title><h1>Mine</h1>")
    s.call("extensions.load_unpacked", path=str(folder))
    window = s.call("window.new", synced=False)["window"]
    tab = wait_until(lambda: s.selected(window), timeout=6, what="a tab with the page of the extension")
    wait_until(lambda: s.call("tab.get", tab=tab)["title"] == "Own New Tab", timeout=6, what="that page")
    assert not s.start(window)["shown"], "the start page covers the page of the extension"


def keys(s):
    """Nonprinting keys, paste and the start button use a private clipboard."""
    w = s.launch()
    s.shown(w, "start")
    for chord in ("Space", "ArrowDown", "ArrowUp", "ArrowLeft", "ArrowRight", "Escape", "Backspace",
                  "Shift+ArrowDown", "Accel+A", "Tab"):
        s.key(w, chord)
        time.sleep(.2)
        assert not s.bar(w)["open"], f"{chord} opened the address bar"
        assert s.start(w)["focused"], f"{chord} took the keyboard away"

    # Paste. Headless mode has a clipboard of its own.
    s.key(w, "Accel+L")
    s.call("input.type", window=w, text="pasted once")
    s.key(w, "Accel+A")
    s.key(w, "Accel+C")
    s.key(w, "Escape")
    wait_until(lambda: not s.bar(w)["open"], timeout=4, what="closed address bar")
    s.key(w, "Accel+V")
    wait_until(lambda: s.bar(w)["query"], timeout=4, what="pasted text")
    time.sleep(.2)
    assert s.bar(w)["query"] == "pasted once", s.bar(w)["query"]
    s.key(w, "Escape")

    # The line is a button with a name and the shortcut.
    s.call("input.click", window=w, target={"surface": "start"})
    wait_until(lambda: s.bar(w)["open"], timeout=4, what="address bar from the line")
    url = s.fixtures.url("p/typed")
    s.call("input.type", window=w, text=url)
    wait_until(lambda: (bar := s.bar(w))["query"] == url and bar["complete"], timeout=5, what="results")
    s.key(w, "Enter")
    tab = wait_until(lambda: s.selected(w), timeout=5, what="the typed page")
    s.browser.wait_for_load(tab, expected_url=url)
    assert not s.start(w)["shown"] and len(s.tabs()) == 1

    # Negative control: a page keeps its letters.
    s.key(w, "H")
    time.sleep(.3)
    assert not s.bar(w)["open"], "a letter in a page opened the address bar"


def typing(s):
    """The native field receives both characters exactly once."""
    w = s.launch()
    s.shown(w, "start")
    for chord, text in (("H", "h"), ("Shift+J", "J"), ("7", "7")):
        s.key(w, chord)
        wait_until(lambda: s.bar(w)["open"], timeout=4, what=f"address bar after {chord}")
        s.key(w, "K")
        wait_until(lambda: len(s.bar(w)["query"]) > 1, timeout=4, what="the second key")
        time.sleep(.2)
        assert s.bar(w)["query"] == text + "k", (chord, s.bar(w)["query"])
        s.key(w, "Escape")
        wait_until(lambda: not s.bar(w)["open"], timeout=4, what="closed address bar")
        assert s.start(w)["focused"], "the keyboard does not come back"


def accent(s):
    """A dead key as first key starts its composition in the address bar."""
    if sys.platform != "darwin":
        print("accent: macOS only", flush=True)
        return
    w = s.launch()
    s.shown(w, "start")
    s.key(w, "Alt+E")
    wait_until(lambda: s.bar(w)["open"], timeout=4, what="address bar after a dead key")
    s.key(w, "E")
    wait_until(lambda: "é" in s.bar(w)["query"], timeout=4, what="é in the address bar")
    assert s.bar(w)["query"] == "é", s.bar(w)["query"]


def colors(s):
    """The page has the color of its Space, in light and in dark."""
    w = s.launch(seen=False)
    wait_until(lambda: s.call("welcome.state", window=w)["active"], what="the setup")
    for _ in range(12):
        state = s.call("welcome.state", window=w)
        if state["page_id"] == "colors":
            panel_click(s.browser, w, "welcome", 'input[value="#5ca4e0"]')
            wait_until(lambda: s.call("welcome.state", window=w).get("user_color") == 0x5CA4E0,
                       what="the color of the Space")
            state = s.call("welcome.state", window=w)
        if state["page_id"] == "finish":
            break
        s.call("welcome.advance", window=w)
        wait_until(lambda: s.call("welcome.state", window=w) != state, what="the next question")
    panel_click(s.browser, w, "welcome", ".primary")
    wait_until(lambda: not s.call("welcome.state", window=w)["active"], timeout=20, what="the end of the setup")
    blue = s.call("sidebar.tree", window=w)["active_space"]
    plain = s.call("space.create", window=w, name="Plain")["space"]
    s.open(w, "p/plain", space=plain)
    [basics] = s.tabs(BASICS)
    # Setup pins Basics. Closing a pin can unload it and keep its row.
    s.call("tab.set_kind", tab=basics["id"], kind="normal")
    s.call("tab.close", tab=basics["id"])
    wait_until(lambda: not s.tabs(BASICS), what="Basics tab closed")
    second = s.call("space.create", window=w, name="Empty")["space"]
    seen = {}
    for scheme in ("light", "dark"):
        s.call("command.run", window=w, action=f"appearance-{scheme}")
        for name, space in (("blue", blue), ("none", second)):
            s.call("space.activate", window=w, space=space)
            s.shown(w, f"{name} Space, {scheme}")
            page, sidebar = wait_until(
                lambda: (c := s.cloth(w, f"{name}-{scheme}")) and near(*c) <= 10 and c, timeout=6,
                what=f"one color for the page and the sidebar: {name}, {scheme}")
            seen[name, scheme] = page
        assert near(seen["blue", scheme], seen["none", scheme]) > 8, ("the Space color does not show", seen)
    for name in ("blue", "none"):
        assert statistics.mean(seen[name, "light"]) > 160 > 90 > statistics.mean(seen[name, "dark"]), seen


def first_frames(s):
    """No picture of a new window is white in dark mode."""
    w = s.launch()
    s.shown(w, "start")

    def frames(name):
        window = s.call("window.new", synced=False)["window"]
        end, found = time.monotonic() + 1.5, []
        while time.monotonic() < end:
            try:
                image, _ = s.shot(window, f"{name}-{len(found):02}")
            except ProtocolError as error:
                if error.code != "not_visible":
                    raise
                continue
            found.append(round(bright(image), 3))
        s.shown(window, name)
        s.call("window.close", window=window)
        assert len(found) > 3, found
        return found

    s.call("command.run", window=w, action="appearance-dark")
    wait_until(lambda: bright(s.shot(w, "dark")[0]) < .05, timeout=5, what="dark window")
    dark = frames("dark")
    # Positive control: the same check sees a light window.
    s.call("command.run", window=w, action="appearance-light")
    wait_until(lambda: bright(s.shot(w, "light")[0]) > .3, timeout=5, what="light window")
    light = frames("light")
    print("  bright part, dark:", dark, "light:", light, flush=True)
    assert max(dark) < .05, ("a bright frame in dark mode", dark)
    assert max(light) > .3, light


def crash_bubble(s):
    """Restore in the bubble after a crash brings the pages back on screen."""
    w = s.launch()
    s.call("settings.open", pane="general")
    assert set_element(s.browser, "#pref-restore-session")["checked"]
    set_click(s.browser, w, "#pref-restore-session")
    wait_until(lambda: not set_element(s.browser, "#pref-restore-session")["checked"], timeout=5, what="the setting")
    s.call("settings.close")
    # The setting is on disk after a clean end.
    s.browser.quit()
    s.browser.relaunch()
    w = s.window
    s.shown(w, "start without the last pages")
    assert not s.state()["bubbles"], s.state()["bubbles"]
    tabs = [s.open(w, "p/one"), s.open(w, "p/two")]
    wait_durable(s.browser, tabs)
    # Preferences and the session file are written independently. Killing
    # before the marker reaches disk looks like the previous clean exit.
    prefs = s.browser.profile_dir / "Default" / "Preferences"
    wait_until(lambda: json.loads(prefs.read_text())["profile"].get("exit_type") == "Crashed",
               timeout=20, what="unclean exit marker on disk")
    s.browser.kill()
    s.browser.relaunch()
    w = s.window
    assert s.shown(w, "start after a crash")["blank"]
    wait_until(lambda: len(s.state()["bubbles"]) == 1, timeout=8, what="the bubble")
    time.sleep(.8)  # Views rejects clicks within the double-click interval after showing a bubble.
    s.call("input.click", window=w, target={"surface": "bubble"})
    wait_until(lambda: (tab := s.selected(w)) and s.call("tab.get", tab=tab)["url"] == s.fixtures.url("p/two"),
               timeout=8, what="the last page")
    wait_until(lambda: not s.start(w)["shown"], timeout=5, what="the page in place of the start page")
    wait_until(lambda: not s.start(w)["blank"], timeout=5, what="the end of the blank")
    assert {t["url"] for t in s.tabs()} >= {s.fixtures.url("p/one"), s.fixtures.url("p/two")}, s.tabs()
    assert len(s.call("window.list")) == 1


def quit_on_start(s):
    """Only start pages at the end, and the next start has one, in the same Space."""
    w = s.launch()
    s.shown(w, "start")
    empty = s.call("space.create", window=w, name="Empty")["space"]
    s.call("space.activate", window=w, space=empty)
    s.shown(w, "empty Space")
    s.browser.quit()
    s.browser.relaunch()
    w = s.window
    s.shown(w, "next start")
    assert not s.tabs() and s.selected(w) is None, s.tabs()
    assert s.call("sidebar.tree", window=w)["active_space"] == empty


def commands(s):
    """What needs a page is off on the start page, in every place."""
    w = s.launch()
    s.shown(w, "start")

    def offered(text):
        s.key(w, "Accel+T")
        s.key(w, "Tab")  # Only commands.
        s.call("input.type", window=w, text=text)
        bar = wait_until(lambda: (b := s.bar(w))["query"] == text and b["complete"] and b, timeout=6, what="results")
        s.key(w, "Escape")
        wait_until(lambda: not s.bar(w)["open"], timeout=4, what="closed address bar")
        return {row.get("action") for row in bar["results"]}

    for action in ("key_reload", "key_find", "key_savePage", "duplicate-tab", "dev-tools", "view-source",
                   "copy-url", "copy-url-markdown"):
        try:
            s.call("command.run", window=w, action=action)
        except ProtocolError as error:
            assert error.code == "rejected", error
        else:
            raise AssertionError(f"{action} ran on the start page")
    assert "duplicate-tab" not in offered("duplicate current tab")
    assert "key_reload" not in offered("reload tab")
    assert not s.tabs() and s.start(w)["line"]

    # Positive control: the same checks with a page.
    s.open(w, "p/one")
    assert "duplicate-tab" in offered("duplicate current tab")
    assert "key_reload" in offered("reload tab")
    s.call("command.run", window=w, action="copy-url")
    s.call("command.run", window=w, action="duplicate-tab")
    wait_until(lambda: len(s.tabs()) == 2, timeout=6, what="the copy of the page")


def menu_bar(s):
    """The Mac menu bar validates commands against the active window."""
    if sys.platform != "darwin":
        print("menu_bar: macOS only", flush=True)
        return
    w = s.launch()
    s.shown(w, "start")
    menu = {"duplicate-tab", "bookmark", "print", "reload", "zoom-in"}

    def enabled():
        entries = s.call("ui.menu_bar", window=w, item="list")
        found = {row["item"]: row["enabled"] for row in entries if row["item"] in menu}
        assert found.keys() == menu, found
        return {item for item, on in found.items() if on}

    assert not enabled(), enabled()
    s.open(w, "p/one")
    assert enabled() == menu, menu - enabled()
    home = s.call("sidebar.tree", window=w)["active_space"]
    empty = s.call("space.create", window=w, name="Empty")["space"]
    s.call("space.activate", window=w, space=empty)
    s.shown(w, "empty Space")
    assert not enabled(), enabled()
    s.call("space.activate", window=w, space=home)
    assert enabled() == menu, menu - enabled()


def extension_tabs(s):
    """An extension sees the pages and never the blank."""
    w = s.launch()
    s.shown(w, "start")
    s.call("extensions.load_unpacked", path=str(s.fixtures.prepare_test_extension()))
    s.fixtures.wait_for_ext(timeout=20)
    ask = s.fixtures.ext_query
    home = s.call("sidebar.tree", window=w)["active_space"]
    s.open(w, "p/one")
    [page] = ask({"q": "tabs"})
    empty = s.call("space.create", window=w, name="Empty")["space"]
    ask({"q": "events"})
    s.call("space.activate", window=w, space=empty)
    assert s.shown(w, "empty Space")["blank"]
    assert [tab["id"] for tab in ask({"q": "tabs"})] == [page["id"]]
    assert [[tab["id"] for tab in window["tabs"]] for window in ask({"q": "windows"})] == [[page["id"]]]
    assert ask({"q": "active", "windowId": page["windowId"]}) == []
    # The IDs of tabs and windows count up together.
    near_ids = list(range(max(1, page["id"] - 30), page["id"] + 30))
    assert ask({"q": "valid", "ids": near_ids}) == [page["id"]]
    s.call("space.activate", window=w, space=home)
    wait_until(lambda: not s.start(w)["blank"], timeout=5, what="the end of the blank")
    events = s.fixtures.wait_for_ext_events(1)
    assert {event["tabId"] for event in events} == {page["id"]}, events
    assert ask({"q": "active", "windowId": page["windowId"]})[0]["id"] == page["id"]


def accessible(s):
    """A screen reader finds the line and the private note in every place."""
    def nodes(node):
        yield node
        for child in node.get("children", []):
            yield from nodes(child)

    def groups(window):
        return [node for node in nodes(s.call("ui.accessible", window=window)) if node.get("name") == "Start page"]

    def check(window, what):
        s.shown(window, what)
        [group] = groups(window)
        assert group["role"] == "group" and group["description"] == "Type to go anywhere", (what, group)
        [line] = [node for node in nodes(group) if node["role"] == "button"]
        assert line["name"] == "Type to go anywhere" and line["keys"], (what, line)
        return {node.get("name") for node in nodes(group)}

    note = "History and cookies from Private windows are gone once you close them all."
    w = s.launch()
    assert note not in check(w, "empty Space")
    page = s.open(w, "p/one")
    assert not groups(w), "a page still has the start page for a screen reader"
    half = s.call("tab.open", window=w, url=NEW_TAB, foreground=True)["tab"]
    check(w, "new tab page")
    s.call("split.create", tabs=[page, half], layout="vsep")
    s.call("tab.activate", window=w, tab=half)
    check(w, "split half")
    s.call("command.run", window=w, action="key_privatebrowsing")
    window = wait_until(lambda: {row["id"] for row in s.call("window.list")} - {w}, timeout=8,
                        what="Private window").pop()
    assert note in check(window, "Private window")


def move_only_tab(s):
    """The only tab of another window moves to a new window from this sidebar."""
    w = s.launch()
    page = s.open(w, "p/one")
    peer = s.call("window.new", synced=True)["window"]
    s.shown(peer, "second window")
    far = s.open(peer, "p/far")
    s.call("ui.context_menu", window=w, tab=far)
    choose_menu(s.call, w, "move-new-window")
    created = wait_until(lambda: {row["id"] for row in s.call("window.list")} - {w, peer}, timeout=8,
                         what="new window").pop()
    wait_until(lambda: s.selected(created) == far, timeout=6, what="the tab in the new window")
    s.shown(peer, "the window that had the tab")
    assert s.selected(w) == page and not s.start(w)["shown"], "the window of the menu lost its page"


FLOWS = {flow.__name__: flow for flow in (
    places, private, extension, keys, typing, accent, colors, first_frames, crash_bubble, quit_on_start, commands,
    menu_bar, extension_tabs, accessible, move_only_tab)}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--open-binary", type=Path, required=True)
    parser.add_argument("--out-dir", type=Path, default=Path(tempfile.gettempdir()) / "open-start-flows")
    parser.add_argument("flows", nargs="*")
    args = parser.parse_args()
    if not __debug__ or set(args.flows) - FLOWS.keys():
        parser.error("Enable assertions and select only named flows")
    failed = False
    for name in args.flows or FLOWS:
        fixtures = FixtureServer()
        out = args.out_dir / name
        out.mkdir(parents=True, exist_ok=True)
        # AppKit needs a key window for typing and native menu validation.
        # Keep the clipboard checks in their own headless browser.
        live = sys.platform == "darwin" and name in ("typing", "accent", "menu_bar")
        browser = OpenBackend(args.open_binary, fixture_origin=fixtures.origin, log_dir=out,
                              extra_args=[] if live else ["--headless", "--screen-info={1600x1000}"])
        try:
            FLOWS[name](Start(browser, fixtures, out))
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
