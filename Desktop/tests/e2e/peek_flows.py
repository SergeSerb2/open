"""Peek, Split View sizes and the Little window through the automation socket.

Run with peek_flows.py --open-binary /path/to/Chromium [flow ...].
Each flow owns a fresh temporary profile and loopback fixture server. Motion is
on, unlike in the other suites: a page must have its final size after a movement.
What the movement looks like is judged by Desktop/tests/visual.
"""

import argparse
import json
import time
import traceback
from pathlib import Path

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import ProtocolError, wait_until
from scenarios.p0 import bootstrap_start, flatten_tree_tabs
from scenarios.p1 import set_click, set_element

LIMIT = 5
UNDO_SECONDS = 5
SCREEN = (1600, 1000)  # In points, at the scale of 2 that the backend sets.


class Flows:
    def __init__(self, browser: OpenBackend, fixtures: FixtureServer):
        self.browser = browser
        self.fixtures = fixtures
        self.call = browser.call
        self.window, self.space, self.root = bootstrap_start(browser, fixtures)
        self.other = fixtures.alt_origin

    def state(self):
        return self.call("ui.state", window=self.window)

    def url(self, tab):
        return self.call("tab.get", tab=tab)["url"]

    def source(self, kind=None, path="peek-src"):
        url = self.fixtures.url(path)
        tab = self.call("tab.open", window=self.window, url=url, foreground=True)["tab"]
        self.browser.wait_for_load(tab, expected_url=url)
        if kind:
            self.call("tab.set_kind", tab=tab, kind=kind)
            self.call("tab.activate", window=self.window, tab=tab)
        return tab

    def click(self, tab, selector, *modifiers):
        self.call("input.click", window=self.window, modifiers=list(modifiers),
                  target={"surface": "page", "tab": tab, "selector": selector})

    def key(self, chord):
        self.call("input.key", window=self.window, chord=chord)

    def peek(self, parent, url, depth=1):
        shown = wait_until(lambda: (g := self.state()["glance"]) and g["depth"] == depth and g,
                           timeout=5, what=f"Peek {depth} on screen")
        assert shown["parent"] == parent, shown
        self.browser.wait_for_load(shown["tab"], expected_url=url)
        return shown["tab"]

    def stays(self, tab, url, why):
        """The link opened in its own tab, and no Peek came."""
        self.browser.wait_for_load(tab, expected_url=url)
        time.sleep(0.5)
        state = self.state()
        assert not state["glance"] and state["content"]["tab"] == tab, (why, state["glance"])

    def gone(self, tab):
        try:
            self.call("tab.get", tab=tab)
        except ProtocolError as error:
            assert error.code == "no_such_tab", error
            return True
        return False

    def undo_offers(self):
        return [t["kind"].removeprefix("peek-closed:") for t in self.state()["toasts"]
                if t["kind"].startswith("peek-closed:") and t["undo"]]

    def press_undo(self, peek):
        # The toast draws after the browser has added it.
        def pressed():
            try:
                self.call("input.click", window=self.window, target={
                    "surface": "toast", "tab": self.state()["content"]["tab"],
                    "selector": f'[data-id="peek-closed:{peek}"] [data-open="toast-button"]'})
            except ProtocolError as error:
                if error.code not in ("no_such_element", "not_visible"):
                    raise
                return False
            return True

        wait_until(pressed, timeout=3, interval=0.05, what="Undo pressed")

    def size(self, tab):
        return self.call("page.eval", target={"tab": tab}, js="[innerWidth, innerHeight]")

    def region(self, name):
        r = self.call("ui.layout", window=self.window)["regions"][name]
        return [r["width"], r["height"]]

    def sizes(self, tab):
        return self.call("page.eval", target={"tab": tab}, js="JSON.parse(document.documentElement.dataset.sizes)")

    # Which links open in a Peek.

    def check_other_site(self):
        for kind in ("pinned", "essential"):
            for link, path in (("#cross", "/p/alt"), ("#blank", "/p/blank")):
                tab = self.source(kind)
                self.click(tab, link)
                self.peek(tab, self.other + path)
                assert self.url(tab) == self.fixtures.url("peek-src"), "the source page left its place"

    def check_other_site_controls(self):
        plain = self.source()
        self.click(plain, "#cross")
        self.stays(plain, self.other + "/p/alt", "a normal tab")
        for link, url, why in (("#same", self.fixtures.url("p/same"), "the same site"),
                               ("#signin", self.other + "/p/oauth/authorize", "a sign-in page")):
            tab = self.source("pinned")
            self.click(tab, link)
            self.stays(tab, url, why)
        self.call("pref.set", name="peek.other_sites", value=False)
        tab = self.source("pinned")
        self.click(tab, "#cross")
        self.stays(tab, self.other + "/p/alt", "the setting is off")

    def check_modifiers(self):
        tab = self.source()
        self.click(tab, "#same", "Shift")
        self.peek(tab, self.fixtures.url("p/same"))
        self.key("Escape")
        self.call("pref.set", name="glance.activation_modifiers", value="alt")
        self.click(tab, "#cross", "Alt")
        self.peek(tab, self.other + "/p/alt")
        self.key("Escape")
        self.call("pref.set", name="peek.shift_click", value=False)
        self.click(tab, "#same", "Shift")
        wait_until(lambda: len(self.call("window.list")) == 2, timeout=5, what="Shift+click opens a window again")
        assert not self.state()["glance"]

    def check_settings(self):
        self.call("settings.open", pane="links")
        for pref, link, modifiers in (("peek-other-sites", "#cross", ()), ("peek-shift", "#same", ("Shift",))):
            selector = f"#pref-{pref}"
            assert set_element(self.browser, selector)["checked"] is True, pref
            set_click(self.browser, self.window, selector)
            wait_until(lambda: set_element(self.browser, selector)["checked"] is False, timeout=5, what=f"{pref} off")
        text = set_element(self.browser, '[data-setting-id="peek-other-sites"]')["text"]
        assert "Peek" in text and "Glance" not in text, text
        self.call("settings.close")
        tab = self.source("pinned")
        self.click(tab, "#cross")
        self.stays(tab, self.other + "/p/alt", "the switch is off")

    # The stack, Escape and Undo.

    def stack(self, count):
        root = self.source()
        self.click(root, "#same", "Shift")
        peeks = [self.peek(root, self.fixtures.url("p/same"))]
        while len(peeks) < count:
            self.click(peeks[-1], "#g", "Shift")
            peeks.append(self.peek(root, self.fixtures.url("p/glance-target"), len(peeks) + 1))
        assert len(set(peeks)) == count, peeks
        return root, peeks

    def check_stack(self):
        root, peeks = self.stack(LIMIT)
        # The stack is full: the top page follows the link itself.
        self.click(peeks[-1], "#next", "Shift")
        self.browser.wait_for_load(peeks[-1], expected_url=self.fixtures.url("p/glance-target-2"))
        shown = self.state()["glance"]
        assert shown["depth"] == LIMIT and shown["tab"] == peeks[-1], shown
        # One Escape closes one Peek.
        for depth in range(LIMIT - 1, 0, -1):
            self.key("Escape")
            shown = wait_until(lambda: (g := self.state()["glance"]) and g["depth"] == depth and g,
                               timeout=3, what=f"{depth} left")
            assert shown["tab"] == peeks[depth - 1], shown
        self.key("Escape")
        wait_until(lambda: not self.state()["glance"], timeout=3, what="stack closed")
        assert self.state()["content"]["tab"] == root
        rows = [t["id"] for t in flatten_tree_tabs(self.call("sidebar.tree", window=self.window))]
        assert not set(peeks) & set(rows), rows

    def check_undo(self):
        root, (low, top) = self.stack(2)
        nonce = self.call("page.nonce.set", tab=top)["nonce"]
        self.call("page.eval", target={"tab": top}, js="document.querySelector('#draft').value = 'kept'; true")
        self.key("Escape")
        wait_until(lambda: self.undo_offers() == [top], timeout=3, what="Undo offered")
        assert self.state()["glance"]["tab"] == low
        self.press_undo(top)
        shown = wait_until(lambda: (g := self.state()["glance"]) and g["tab"] == top and g, timeout=3, what="Peek is back")
        assert shown["depth"] == 2, shown
        assert self.call("page.nonce.get", tab=top)["nonce"] == nonce, "Undo loaded the page again"
        assert self.call("page.eval", target={"tab": top}, js="document.querySelector('#draft').value") == "kept"
        wait_until(lambda: not self.undo_offers(), timeout=3, what="offer used")

    def check_undo_ends(self):
        root, (peek,) = self.stack(1)
        self.key("Escape")
        wait_until(lambda: self.undo_offers() == [peek], timeout=3, what="Undo offered")
        time.sleep(UNDO_SECONDS - 2)
        assert not self.gone(peek), "the page closed while Undo was on offer"
        wait_until(lambda: self.gone(peek) and not self.undo_offers(), timeout=4, what="Undo ended")

    def check_undo_source_closed(self):
        root, (peek,) = self.stack(1)
        self.key("Escape")
        wait_until(lambda: self.undo_offers() == [peek], timeout=3, what="Undo offered")
        self.call("tab.close", tab=root)
        wait_until(lambda: self.gone(peek), timeout=3, what="a closed Peek does not outlive its source")

    def check_interrupt(self):
        """Each command comes while the movement of the last one runs."""
        tab = self.source(path="peek-size")
        for _ in range(5):
            self.click(tab, "#g", "Shift")
            wait_until(lambda: self.state()["glance"], timeout=5, interval=0.01, what="Peek")
            peek = self.state()["glance"]["tab"]
            self.key("Escape")
            wait_until(lambda: not self.state()["glance"], timeout=3, interval=0.01, what="Escape")
            self.press_undo(peek)
            wait_until(lambda: self.state()["glance"], timeout=3, interval=0.01, what="Undo")
            self.key("Escape")
            wait_until(lambda: not self.state()["glance"], timeout=3, interval=0.01, what="second Escape")
        time.sleep(0.6)
        assert self.size(tab)[0] == self.region(f"pane:{tab}")[0]

    # Page sizes with motion on.

    def check_fills(self):
        tab = self.source()
        self.click(tab, "#size", "Shift")
        peek = self.peek(tab, self.fixtures.url("peek-size"))
        time.sleep(0.6)
        page, frame = self.size(peek), self.region("glance")
        assert all(abs(a - b) <= 1 for a, b in zip(page, frame)), f"page {page} in a frame of {frame}"
        # The page may start at the size of its source. It never has a size of the movement.
        assert len(self.sizes(peek)) <= 2, self.sizes(peek)
        self.call("command.run", window=self.window, action="glance-expand")
        time.sleep(0.6)
        assert self.size(peek)[0] == self.region(f"pane:{peek}")[0], (self.size(peek), self.region(f"pane:{peek}"))
        assert len(self.sizes(peek)) <= 3, self.sizes(peek)

    def check_split_sizes(self):
        tabs = [self.source(path="peek-size") for _ in range(2)]
        for tab in tabs:  # Both pages have their full size before.
            self.call("tab.activate", window=self.window, tab=tab)
            time.sleep(0.2)
        before = {tab: self.sizes(tab) for tab in tabs}
        self.call("split.create", tabs=tabs, layout="vsep")
        time.sleep(0.6)
        for tab in tabs:
            assert abs(self.size(tab)[0] - self.region(f"pane:{tab}")[0]) <= 1, (self.size(tab), self.region(f"pane:{tab}"))
            new = self.sizes(tab)[len(before[tab]):]
            assert len(new) == 1, f"the split laid a page out {len(new)} times: {new}"
        self.key("Accel+Alt+U")
        wait_until(lambda: not self.state()["split"], timeout=3, what="split closed")
        time.sleep(0.6)
        shown = self.state()["content"]["tab"]
        assert self.sizes(shown)[-1] == before[shown][-1], (self.sizes(shown), before[shown])

    # Split View and the sidebar.

    def check_split_from_essential(self):
        tab = self.source("essential")
        self.click(tab, "#cross")
        peek = self.peek(tab, self.other + "/p/alt")
        nonce = self.call("page.nonce.set", tab=peek)["nonce"]
        self.call("command.run", window=self.window, action="glance-split")
        state = wait_until(lambda: (s := self.state())["split"] and not s["glance"] and s, timeout=5, what="split")
        left, right = [p["tab"] for p in state["split"]["panes"]]
        assert right == peek and left != tab, state["split"]
        assert self.call("page.nonce.get", tab=peek)["nonce"] == nonce, "the Peek loaded again"
        self.browser.wait_for_load(left, expected_url=self.fixtures.url("peek-src"))
        essential = self.call("tab.get", tab=tab)
        assert essential["kind"] == "essential" and essential["split"] is None, essential

    def badges(self):
        return self.call("page.eval", target={"surface": "sidebar", "window": self.window}, js=
                         "[...document.querySelectorAll('[data-open=tab-peek]')].map(e => e.closest('[data-id]').dataset.id)")

    def check_badge(self):
        tab = self.source()
        assert self.badges() == []
        self.click(tab, "#same", "Shift")
        self.peek(tab, self.fixtures.url("p/same"))
        wait_until(lambda: self.badges() == [tab], timeout=3, what="badge on the source row only")
        self.call("tab.activate", window=self.window, tab=self.root)
        assert self.badges() == [tab], "the badge belongs to a Peek, not to the selected row"
        self.call("tab.activate", window=self.window, tab=tab)
        self.key("Escape")
        wait_until(lambda: self.badges() == [], timeout=3, what="badge gone")

    # The Little window.

    def little(self, path, **args):
        return self.call("little_window.open", url=self.fixtures.url(path), **args)

    def check_little_reuse(self):
        first = self.little("p/one")
        assert first["is_little"]
        page = next(w["active_tab"] for w in self.call("window.list") if w["id"] == first["window"])
        self.browser.wait_for_load(page, expected_url=self.fixtures.url("p/one"))
        nonce = self.call("page.nonce.set", tab=page)["nonce"]
        assert self.little("p/one") == first, "the same page opened twice"
        assert self.call("page.nonce.get", tab=page)["nonce"] == nonce, "the page loaded again"
        # A page that is open in a tab is shown there.
        self.call("tab.activate", window=self.window, tab=self.root)
        shown = self.source(path="p/two")
        self.call("tab.activate", window=self.window, tab=self.root)
        there = self.little("p/two")
        assert there == {"window": self.window, "is_little": False}, there
        assert self.state()["content"]["tab"] == shown
        # Controls: another page and another container are not the same page.
        assert self.little("p/three")["window"] not in (first["window"], self.window)
        box = self.call("container.create", name="Box")["container"]
        boxed = self.little("p/one", container=box)
        assert boxed["is_little"] and boxed["window"] != first["window"], boxed

    def check_little_click(self):
        tab = self.source("pinned")
        self.click(tab, "#cross", "Accel", "Alt")
        little = wait_until(lambda: next((w for w in self.call("window.list") if w["kind"] == "little"), None),
                            timeout=5, what="Little window from a link")
        self.browser.wait_for_load(little["active_tab"], expected_url=self.other + "/p/alt")
        assert not self.state()["glance"] and self.url(tab) == self.fixtures.url("peek-src")

    def check_little_size(self):
        field = self.call("little_window.open")["window"]
        state = self.call("little_window.state", window=field)
        assert state["urlbar_only"] and (state["width"], state["height"]) == (490, 66), state
        place = next(w["bounds"] for w in self.call("window.list") if w["id"] == field)
        assert (place["x"] + place["width"], place["y"]) == (SCREEN[0] - 20, 20), place
        page = self.call("little_window.state", window=self.little("p/one")["window"])
        assert (page["width"], page["height"]) == (1185, 832), page


def main():
    flows = {key.removeprefix("check_"): fn for key, fn in vars(Flows).items() if key.startswith("check_")}
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--out-dir", type=Path, default=Path(".re/peek-flows"))
    parser.add_argument("flows", nargs="*", help=", ".join(flows))
    args = parser.parse_args()
    results = {}
    for name in args.flows or flows:
        fixtures = FixtureServer()
        browser = OpenBackend(
            args.open_binary, extra_args=["--headless", f"--screen-info={{{SCREEN[0] * 2}x{SCREEN[1] * 2}}}"],
            omit_args=("--force-prefers-reduced-motion",), fixture_origin=fixtures.origin, log_dir=args.out_dir / name)
        try:
            browser.launch()
            flows[name](Flows(browser, fixtures))
            results[name] = "PASS"
        except Exception:
            results[name] = "FAIL"
            traceback.print_exc()
        finally:
            browser.close()
            fixtures.close()
        print(name, results[name], flush=True)
    print(json.dumps(results))
    return int("FAIL" in results.values())


if __name__ == "__main__":
    raise SystemExit(main())
