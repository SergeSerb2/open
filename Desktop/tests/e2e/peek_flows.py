"""Peek, Split View sizes and the Little window through the automation socket.

Run with peek_flows.py --open-binary /path/to/Chromium [flow ...].
Each flow owns a fresh temporary profile and loopback fixture server. Motion is
on, unlike in the other suites: a page must have its final size after a movement.
What the movement looks like is judged by Desktop/tests/visual.
"""

import argparse
import json
import sys
import time
import traceback
from pathlib import Path

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import ProtocolError, wait_until
from scenarios.p0 import bootstrap_start, flatten_tree_tabs
from scenarios.p1 import lib_element, set_click, set_element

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

    def opened(self, source, url, why):
        """The link opened in one normal tab beside its source, and no Peek came."""
        tab = wait_until(lambda: (t := self.state()["content"]["tab"]) != source and t, timeout=5, what=why)
        self.stays(tab, url, why)
        assert self.url(source) == self.fixtures.url("peek-src"), (why, "the source page left its place")
        return tab

    def add(self, tab, html):
        self.call("page.eval", target={"tab": tab},
                  js=f"document.body.insertAdjacentHTML('afterbegin', {json.dumps(html)}); true")

    def rows(self):
        return [t["id"] for t in flatten_tree_tabs(self.call("sidebar.tree", window=self.window))]

    def shown(self, tab, depth):
        return wait_until(lambda: (g := self.state()["glance"]) and (g["tab"], g["depth"]) == (tab, depth),
                          timeout=5, what=f"Peek {depth} on top")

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

    def check_forms(self):
        """A form never opens a Peek, and its data arrives."""
        for method, path, answer in (("get", "/p/form", "/p/form?q=1"), ("post", "/route-post", "/route-post")):
            for target in ("_self", "_blank"):
                tab = self.source("pinned")
                self.add(tab, f'<form method="{method}" action="{self.other}{path}" target="{target}">'
                              '<input name="q" value="1"><button id="send">Send</button></form>')
                self.click(tab, "#send")
                why = f"a {method} form with target {target}"
                if target == "_self":
                    self.stays(tab, self.other + answer, why)
                    page = tab
                else:
                    page = self.opened(tab, self.other + answer, why)
                if method == "post":
                    assert self.call("page.eval", target={"tab": page},
                                     js="document.querySelector('#received').textContent") == "q=1", why

    def check_form_modifier(self):
        """Shift asks for a Peek only on a link. On a form it keeps Chromium's meaning."""
        tab = self.source()
        self.add(tab, f'<form action="{self.other}/p/form"><input name="q" value="1"><button id="send">Send</button></form>')
        self.click(tab, "#send", "Shift")
        page = wait_until(lambda: next((w["active_tab"] for w in self.call("window.list") if w["id"] != self.window), None),
                          timeout=5, what="a window for the form")
        self.browser.wait_for_load(page, expected_url=self.other + "/p/form?q=1")
        assert not self.state()["glance"] and self.url(tab) == self.fixtures.url("peek-src")

    def check_sign_in_and_payment(self):
        """The pages that need a tab, in both directions and behind a redirect."""
        signin = self.other + "/p/oauth/authorize"
        for path, end in (("/p/oauth/authorize", signin), ("/checkout/cart", self.other + "/checkout/cart"),
                          ("/to-signin", signin)):
            for target in ("_self", "_blank"):
                tab = self.source("pinned")
                before = len(self.rows())
                self.add(tab, f'<a id="to" target="{target}" href="{self.other}{path}">Go</a>')
                self.click(tab, "#to")
                if target == "_self":
                    self.stays(tab, end, path)
                    assert len(self.rows()) == before, (path, "a second page stayed open")
                else:
                    self.opened(tab, end, path)
                    assert len(self.rows()) == before + 1, path
                assert not self.undo_offers(), path
        tab = self.source("pinned", path="p/oauth/authorize")
        self.add(tab, f'<a id="back" href="{self.other}/p/alt">Signed in</a>')
        self.click(tab, "#back")
        self.stays(tab, self.other + "/p/alt", "the way back from a sign-in page")

    def check_old_modifier(self):
        """The Shift of an earlier click does not count for a later Enter, which alone opens a Peek here."""
        tab = self.source("pinned")
        self.click(tab, "h1", "Shift")
        self.call("page.eval", target={"tab": tab}, js="document.querySelector('#blank').focus(); true")
        self.key("Enter")
        self.peek(tab, self.other + "/p/blank")

    def check_frame(self):
        """A click in a frame of another site, which has its own process."""
        tab = self.source()
        self.add(tab, f'<iframe id="frame" width="300" height="200" src="{self.other}/peek-frame" '
                      'onload="document.documentElement.dataset.framed = 1"></iframe>')
        wait_until(lambda: self.call("page.eval", target={"tab": tab}, js="document.documentElement.dataset.framed"),
                   timeout=5, what="the frame")
        time.sleep(0.5)  # The first frame on screen.
        self.click(tab, "#frame", "Shift")
        self.peek(tab, self.other + "/p/glance-target")

    def check_opens_once(self):
        """The user leaves the tab while its link opens. The link is not lost."""
        for delay in (0, 0.02, 0.05, 0.1, 0.2):
            tab = self.source("pinned")
            self.click(tab, "#cross")
            time.sleep(delay)
            self.call("tab.activate", window=self.window, tab=self.root)
            time.sleep(1)
            self.call("tab.activate", window=self.window, tab=tab)
            time.sleep(0.5)
            glance, here = self.state()["glance"], self.url(tab) == self.other + "/p/alt"
            assert bool(glance) != here, (delay, glance, self.url(tab))
            if glance:
                assert self.url(glance["tab"]) == self.other + "/p/alt", glance

    def check_alt_download(self):
        """Without a Peek on Alt, Alt+click saves the target as in Chromium."""
        self.call("pref.set", name="glance.activation_modifiers", value="none")
        tab = self.source()
        self.click(tab, "#same", "Alt")
        time.sleep(0.5)
        state = self.state()
        assert not state["glance"] and not state["split"] and state["content"]["tab"] == tab, state
        assert self.url(tab) == self.fixtures.url("peek-src")
        self.call("library.toggle", window=self.window, tab="downloads")
        lib_element(self.browser, self.window, ".download-row")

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
        assert not set(peeks) & set(self.rows()), self.rows()

    def check_full_stack_new_tab(self):
        """A link with its own target follows the same rule in a full stack."""
        root, peeks = self.stack(LIMIT)
        before = len(self.rows())
        self.add(peeks[-1], f'<a id="out" target="_blank" href="{self.other}/p/alt">Other site</a>')
        self.click(peeks[-1], "#out")
        self.browser.wait_for_load(peeks[-1], expected_url=self.other + "/p/alt")
        time.sleep(0.5)
        self.shown(peeks[-1], LIMIT)
        assert len(self.rows()) == before, self.rows()

    def check_page_closes_itself(self):
        """A page that closes itself uncovers the page under it. There is nothing to undo."""
        root, (low, top) = self.stack(2)
        for page, under in ((top, low), (low, root)):
            self.call("page.eval", target={"tab": page}, js="setTimeout(() => window.close()); true")
            wait_until(lambda: self.gone(page), timeout=5, what="the page closed itself")
            wait_until(lambda: self.state()["content"]["tab"] == under, timeout=3, what="the page under it")
            assert not self.undo_offers(), self.state()["toasts"]
        assert not self.state()["glance"]

    def check_page_asks(self):
        """A page that asks before it closes stays until the answer. Undo comes after it."""
        root, (low, top) = self.stack(2)
        self.click(top, "h1")  # Chromium asks only after a click in the page.
        self.call("page.eval", target={"tab": top}, js="(onbeforeunload = event => event.preventDefault(), 1)")
        self.key("Escape")
        time.sleep(UNDO_SECONDS + 1)
        assert not self.gone(top) and not self.undo_offers(), "Undo was on offer before the answer"
        self.key("Escape")  # Cancel.
        time.sleep(0.5)
        self.shown(top, 2)
        assert not self.undo_offers(), "Undo for a page that stayed"
        self.key("Escape")
        time.sleep(0.5)
        self.key("Enter")  # Leave.
        wait_until(lambda: self.gone(top), timeout=5, what="the page closed")
        [back] = wait_until(self.undo_offers, timeout=3, what="Undo offered")
        self.shown(low, 1)
        self.press_undo(back)
        self.shown(back, 2)
        self.browser.wait_for_load(back, expected_url=self.fixtures.url("p/glance-target"))

    def check_other_window(self):
        """The source moves to another window: its open Peek goes with it, the closed one ends."""
        root, (low, top) = self.stack(2)
        self.key("Escape")
        wait_until(lambda: self.undo_offers() == [top], timeout=3, what="Undo offered")
        first, second = self.window, self.call("window.new")["window"]
        self.call("tab.activate", window=second, tab=root)
        wait_until(lambda: self.gone(top), timeout=2, what="no hidden page stays behind")
        assert not self.undo_offers(), "Undo without a page"
        self.window = second
        self.shown(low, 1)
        self.key("Escape")
        wait_until(lambda: self.undo_offers() == [low], timeout=3, what="Undo in the new window")
        self.call("window.close", window=second)
        wait_until(lambda: self.gone(low), timeout=3, what="the page closes with its window")
        self.window = first
        assert not self.undo_offers()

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

    def check_new_peek_ends_undo(self):
        """The buttons of a new Peek are where the Undo message was."""
        root, (old,) = self.stack(1)
        self.key("Escape")
        wait_until(lambda: self.undo_offers() == [old], timeout=3, what="Undo offered")
        self.click(root, "#same", "Shift")
        wait_until(lambda: (g := self.state()["glance"]) and g["tab"] != old, timeout=3, what="a new Peek")
        wait_until(lambda: not self.undo_offers(), timeout=1, what="the message makes room")
        wait_until(lambda: self.gone(old), timeout=6, what="the old Peek closed")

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

    def check_idle(self):
        """No animation stays alive after a Peek that was closed before its page came."""
        tab = self.source(path="peek-size")
        for _ in range(3):
            self.click(tab, "#g", "Shift")
            wait_until(lambda: self.state()["glance"], timeout=5, interval=0.01, what="Peek")
            self.key("Escape")
        wait_until(lambda: not self.undo_offers(), timeout=8, what="Undo ended")
        time.sleep(1)
        idle = self.call("perf.idle_state", window=self.window)
        assert not idle["vsync_enabled"], idle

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

    def check_split_interrupted(self):
        """A split changes again while its panes still move."""
        tabs = [self.source(path="peek-size") for _ in range(3)]
        for delay in (0, 0.03, 0.08):
            self.call("split.create", tabs=tabs[:2], layout="vsep")
            time.sleep(delay)
            self.call("tab.activate", window=self.window, tab=tabs[2])
            time.sleep(delay)
            self.call("tab.activate", window=self.window, tab=tabs[0])
            time.sleep(delay)
            self.key("Accel+Alt+U")
            wait_until(lambda: not self.state()["split"], timeout=3, interval=0.01, what="split closed")
            self.call("split.create", tabs=tabs[:2], layout="hsep")
            time.sleep(0.8)
            for tab in tabs[:2]:
                page, pane = self.size(tab), self.region(f"pane:{tab}")
                assert abs(page[0] - pane[0]) <= 1, (delay, page, pane)
            self.key("Accel+Alt+U")
            wait_until(lambda: not self.state()["split"], timeout=3, what="split closed")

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

    def check_split_closes_stack(self):
        """The source page is on screen again, so nothing of its stack stays behind it."""
        tab = self.source("essential")
        self.click(tab, "#cross")
        low = self.peek(tab, self.other + "/p/alt")
        self.click(low, "#g", "Shift")
        top = self.peek(tab, self.other + "/p/glance-target", 2)
        self.call("command.run", window=self.window, action="glance-split")
        state = wait_until(lambda: (s := self.state())["split"] and not s["glance"] and s, timeout=5, what="split")
        assert state["split"]["panes"][1]["tab"] == top, state["split"]
        wait_until(lambda: self.gone(low), timeout=3, what="the lower Peek closed")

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
        # On macOS a headless window cannot answer the beforeunload dialog.
        native_dialog = sys.platform == "darwin" and name == "page_asks"
        browser = OpenBackend(
            args.open_binary,
            extra_args=[] if native_dialog else ["--headless", f"--screen-info={{{SCREEN[0] * 2}x{SCREEN[1] * 2}}}"],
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
