"""Exercise typing, shortcuts and native menus through the automation socket.

Run input_flows.py --open-binary /path/to/chrome [flow ...].
Each flow has a new profile and a loopback fixture server, and each has a
negative control that fails if the check itself proves nothing.
"""

import argparse
import sys
import threading
import time
import traceback
from pathlib import Path

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import ProtocolError, choose_menu, read_menu, wait_until
from scenarios.p0 import find_folder_in_tree, flatten_tree_tabs, follow_link
from urlbar_flows import Flows as UrlbarFlows

MAC = sys.platform == "darwin"
TEXT = "hello world"
# Accel+Left moves by line on macOS and by word elsewhere.
LEFT_CARET = 0 if MAC else TEXT.index("world")
# The Back shortcut that is also a text chord on macOS.
BACK = "Accel+ArrowLeft" if MAC else "Alt+ArrowLeft"
QUIT = "Accel+Shift+Q" if sys.platform == "win32" else "Accel+Q"


class Flows(UrlbarFlows):
    def eval(self, tab, js):
        return self.call("page.eval", target={"tab": tab}, js=js)

    def click(self, tab, selector):
        self.call("input.click", window=self.window,
                  target={"surface": "page", "tab": tab, "selector": selector})

    def url(self, tab):
        return self.call("tab.get", tab=tab)["url"]

    def form(self):
        """A page with a Back entry and a focused text area."""
        first = self.fixtures.url("p/first")
        tab = self.page("first")
        self.eval(tab, f"""document.body.innerHTML =
            '<a id="next" href="{self.fixtures.url("p/form")}">next</a>'; true""")
        follow_link(self.browser, self.window, tab, self.fixtures.url("p/form"))
        self.eval(tab, f"""document.body.innerHTML =
            '<textarea id="t" rows="5" cols="40">{TEXT}</textarea><p id="out">outside</p>'; true""")
        self.click(tab, "#t")
        self.eval(tab, "{const t = document.querySelector('#t'); t.setSelectionRange(t.value.length, t.value.length);} true")
        assert self.eval(tab, "document.activeElement.id") == "t"
        return tab, first

    def check_page_form(self):
        tab, first = self.form()
        form = self.url(tab)
        self.key("Accel+ArrowLeft")
        wait_until(lambda: self.eval(tab, "document.querySelector('#t').selectionStart") == LEFT_CARET, timeout=4,
                   what="caret moved in the page's text area")
        assert self.url(tab) == form, self.url(tab)
        self.type("X")
        want = TEXT[:LEFT_CARET] + "X" + TEXT[LEFT_CARET:]
        wait_until(lambda: self.eval(tab, "document.querySelector('#t').value") == want, timeout=4, what="text at the caret")
        self.key("Accel+A")
        self.type("replaced")
        wait_until(lambda: self.eval(tab, "document.querySelector('#t').value") == "replaced", timeout=4, what="selected text replaced")

        # A page that handles the chord outside a field keeps it on macOS.
        if MAC:
            self.eval(tab, """document.activeElement.blur(); window.seen = 0;
                window.keep = e => { if (e.key === 'ArrowLeft') { seen++; e.preventDefault(); } };
                addEventListener('keydown', keep); true""")
            self.key(BACK)
            assert self.eval(tab, "seen") == 1 and self.url(tab) == form
            self.eval(tab, "removeEventListener('keydown', keep); true")
        # Negative control: with no field in focus the same shortcut goes back.
        self.eval(tab, "document.activeElement.blur(); true")
        self.key(BACK)
        self.browser.wait_for_load(tab, expected_url=first)

    def check_address_bar(self):
        self.page("bar")
        self.key("Accel+L")
        self.type(TEXT)
        wait_until(lambda: self.bar()["query"] == TEXT, timeout=4, what="typed text")
        assert self.bar()["selection_start"] == len(TEXT), self.bar()
        self.key("Accel+ArrowLeft")
        wait_until(lambda: self.bar()["selection_start"] == LEFT_CARET, timeout=4,
                   what="caret moved in the address bar")
        self.type("X")
        want = TEXT[:LEFT_CARET] + "X" + TEXT[LEFT_CARET:]
        wait_until(lambda: self.bar()["query"] == want, timeout=4, what="text at the caret")
        # Negative control: a chord with no text meaning is not typed text. It
        # closes the bar and runs.
        before = self.state()["compact"]["enabled"]
        self.key("Accel+S")
        wait_until(lambda: self.state()["compact"]["enabled"] != before, timeout=4,
                   what="shortcut ran with the address bar open")
        assert not self.bar()["open"], self.bar()
        self.key("Accel+S")
        wait_until(lambda: self.state()["compact"]["enabled"] == before, timeout=4, what="restored layout")
        # The locked set also works from the address bar.
        tab = self.page("close")
        self.key("Accel+L")
        self.key("Accel+W")
        wait_until(lambda: tab not in [t["id"] for t in flatten_tree_tabs(self.tree())],
                   timeout=4, what="tab closed with the address bar open")

    def check_blank_address(self):
        self.page("address")
        self.key("Accel+L")
        # Negative control: a real page shows its address.
        assert self.bar()["query"] == self.fixtures.url("p/address"), self.bar()
        self.key("Escape")
        space = self.call("space.create", window=self.window, name="Blank")["space"]
        self.call("space.activate", window=self.window, space=space)
        assert self.state()["content"]["tab"] is None
        self.key("Accel+L")
        assert self.bar()["open"] and self.bar()["query"] == "", self.bar()

    def check_composition(self):
        # Keep a second result after composition even without network suggestions.
        self.page("fixtureni", foreground=False)
        self.query("fixture")

        def selected():
            return [r["selected"] for r in self.bar()["results"]].index(True)

        def compose(text):
            self.call("input.type", window=self.window, text=text, composition=True)

        wait_until(lambda: len(self.bar()["results"]) > 1, timeout=4, what="several results")
        compose("ni")
        wait_until(lambda: (bar := self.bar())["query"] == "fixtureni" and bar["complete"]
                   and len(bar["results"]) > 1 and any(r["selected"] for r in bar["results"]),
                   timeout=4, what="composition in the address bar")
        row = selected()
        self.key("ArrowDown")
        # The input method owns this key. The result list must not move.
        assert self.bar()["open"] and selected() == row, self.bar()
        # The input method cannot use this chord, so the shortcut runs.
        compact = self.state()["compact"]["enabled"]
        self.key("Accel+S")
        wait_until(lambda: self.state()["compact"]["enabled"] != compact, timeout=4,
                   what="shortcut during composition")
        self.call("command.run", window=self.window, action="compact-mode-toggle")
        # Negative control: committed text gives the same key to the list.
        self.query("fixture")
        wait_until(lambda: len(self.bar()["results"]) > 1, timeout=4, what="several results")
        row = selected()
        self.key("ArrowDown")
        assert selected() != row, self.bar()

    def check_hung_page(self):
        tab = self.page("hung")
        self.eval(tab, """document.body.innerHTML = '<p id="p">text</p>'; true""")
        self.click(tab, "#p")
        compact = self.state()["compact"]["enabled"]
        # Negative control: a page that answers and keeps the key blocks it.
        self.eval(tab, "window.keep = e => e.preventDefault(); addEventListener('keydown', keep); true")
        self.key("Accel+S")
        assert self.state()["compact"]["enabled"] == compact
        self.eval(tab, "removeEventListener('keydown', keep); true")
        # Outlast the "press again to override" offer of the blocked shortcut.
        time.sleep(3.2)

        self.eval(tab, "setTimeout(() => { const end = Date.now() + 9000; while (Date.now() < end); }, 50); true")
        time.sleep(0.3)
        results = []

        # The server takes two connections and answers one request at a time on
        # each. The harness holds both, so this waits on its event connection.
        def press():
            try:
                results.append(self.browser._event_client.call("input.key", window=self.window, chord="Accel+S"))
            except Exception as error:
                results.append(error)

        waiting = threading.Thread(target=press)
        waiting.start()
        time.sleep(0.3)
        assert not results, f"the page was not hung: {results}"
        assert self.state()["compact"]["enabled"] == compact
        # The locked set does not wait behind it.
        start = time.monotonic()
        self.key("Accel+T")
        assert self.bar()["open"] and time.monotonic() - start < 2, self.bar()
        self.key("Escape")
        assert not self.bar()["open"]
        # This one waits behind the first and must run after it.
        self.key("Accel+Shift+C")
        toasts = self.state()["toasts"]
        waiting.join(20)
        assert results and not isinstance(results[0], Exception), results
        assert self.state()["compact"]["enabled"] != compact, "the waiting shortcut was dropped"
        assert "copy-url" in [t["kind"] for t in toasts], toasts

    def check_background_window(self):
        """A shortcut that waits for a page is dropped with its window's focus.

        check_hung_page is the control: the same shortcut runs if the window
        stays active.
        """
        tab = self.page("hung")
        self.eval(tab, """document.body.innerHTML = '<p id="p">text</p>'; true""")
        self.click(tab, "#p")
        compact = self.state()["compact"]["enabled"]
        self.eval(tab, "setTimeout(() => { const end = Date.now() + 9000; while (Date.now() < end); }, 50); true")
        time.sleep(0.3)
        results = []

        def press():
            try:
                results.append(self.browser._event_client.call("input.key", window=self.window, chord="Accel+S"))
            except Exception as error:
                results.append(error)

        waiting = threading.Thread(target=press)
        waiting.start()
        time.sleep(0.3)
        assert not results, f"the page was not hung: {results}"
        self.call("window.new", synced=True)
        waiting.join(3)
        assert results and getattr(results[0], "code", None) == "timeout", results
        # Outlast the page's five seconds.
        time.sleep(6)
        assert self.state()["compact"]["enabled"] == compact, "the shortcut ran in the background"

    def check_option_f(self):
        tab, _ = self.form()

        def menu_open():
            return self.call("popover.state", window=self.window)["open"]

        self.key("Alt+F")
        if MAC:
            assert not menu_open() and self.eval(tab, "document.activeElement.id") == "t"
            # Negative control: the check can see an open app menu.
            self.call("popover.open", window=self.window, kind="app-menu")
        wait_until(menu_open, timeout=4, what="app menu")

    def check_quit_toast(self):
        # Negative control: nothing shows this toast before the shortcut.
        assert not [t for t in self.state()["toasts"] if t["kind"] == "quit-confirm"]
        self.key(QUIT)
        [toast] = [t for t in self.state()["toasts"] if t["kind"] == "quit-confirm"]
        assert toast["text"] == " again to quit", toast
        assert toast["shortcut"].endswith("+Q") and " " not in toast["shortcut"], toast

    def check_enter(self):
        tab = self.page("current")
        target = self.fixtures.url("p/target")
        # urlbar_flows.py covers Accel+Enter, which opens behind the bar.
        self.query(target)
        self.key("Alt+Enter")
        new = wait_until(lambda: t if (t := self.state()["content"]["tab"]) != tab else None,
                         timeout=4, what="new tab from Alt+Enter")
        self.browser.wait_for_load(new, expected_url=target)
        assert self.url(tab) == self.fixtures.url("p/current")
        self.activate(tab)
        # Reusing the first address would select Switch to Tab.
        target = self.fixtures.url("p/plain-enter")
        # Negative control: plain Enter uses the current tab.
        self.query(target)
        self.key("Enter")
        self.browser.wait_for_load(tab, expected_url=target)
        assert self.state()["content"]["tab"] == tab

    def check_tab_menu(self):
        tab = self.page("menu")

        def open_menu():
            self.call("ui.context_menu", window=self.window, tab=tab)
            return read_menu(self.call, self.window)

        menu = open_menu()
        for item in ("new-tab-below", "folder-new", "split-add", "reload", "mute", "add-essential",
                     "pin", "unload", "duplicate", "bookmark", "move-start", "move-end",
                     "move-new-window", "share-copy-url", "share-copy-md", "container:",
                     "select-all", "close", "close-duplicates", "close-above", "close-below",
                     "close-others", "reopen-closed"):
            assert item in menu, (item, sorted(menu))
        assert menu["add-essential"]["label"] == "Add to Essentials (0 / 12)", menu["add-essential"]
        # Negative controls: a disabled item does not run, and closing the menu
        # changes nothing.
        assert not menu["close-duplicates"]["enabled"]
        self.expect_error("not_visible", "ui.context_menu", window=self.window, action="choose",
                          id="close-duplicates")
        before = self.tree()
        self.call("ui.context_menu", window=self.window, action="close")
        assert not self.call("ui.context_menu", window=self.window, action="read")["open"]
        assert self.tree() == before
        open_menu()
        choose_menu(self.call, self.window, "pin")
        wait_until(lambda: self.call("tab.get", tab=tab)["kind"] == "pinned", timeout=4, what="pinned tab")
        open_menu()
        choose_menu(self.call, self.window, "unpin")
        wait_until(lambda: self.call("tab.get", tab=tab)["kind"] == "normal", timeout=4, what="normal tab")

        # Move to New Window must not add a blank tab to the shared sidebar.
        ids = sorted(t["id"] for t in flatten_tree_tabs(self.tree()))
        open_menu()
        choose_menu(self.call, self.window, "move-new-window")
        windows = wait_until(lambda: w if len(w := self.call("window.list")) == 2 else None,
                             timeout=8, what="second window")
        [other] = [w["id"] for w in windows if w["id"] != self.window]
        wait_until(lambda: self.call("ui.state", window=other)["content"]["tab"] == tab,
                   timeout=8, what="moved tab")
        assert sorted(t["id"] for t in flatten_tree_tabs(self.call("sidebar.tree", window=other))) == ids

    def check_sidebar_menus(self):
        def right_click(selector):
            self.call("input.click", window=self.window, button="right",
                      target={"surface": "sidebar", "selector": selector})
            return read_menu(self.call, self.window)

        def dialog(selector):
            return self.call("page.eval", target={"surface": "sidebar", "window": self.window},
                             js=f"Boolean(document.querySelector('{selector}[open]'))")

        tab = self.page("folder")
        folder = self.call("folder.create", tabs=[tab], name="A & B")["folder"]
        assert find_folder_in_tree(self.tree(), folder)
        label = f'[data-open="folder"][data-id="{folder}"] > [data-open="folder-label"]'
        menu = right_click(label)
        assert {"folder-menu-rename", "folder-menu-unload", "folder-menu-subfolder"} == set(menu), menu
        # Negative control: closing the menu runs nothing.
        self.call("ui.context_menu", window=self.window, action="close")
        time.sleep(0.3)
        assert not dialog("#folder-editor")
        right_click(label)
        choose_menu(self.call, self.window, "folder-menu-rename")
        wait_until(lambda: dialog("#folder-editor"), timeout=4, what="folder rename dialog")
        self.key("Escape")
        wait_until(lambda: not dialog("#folder-editor"), timeout=4, what="closed rename dialog")

        menu = right_click('[data-open="space-scroll"]')
        for item in ("menu-new-folder", "menu-new-rss-live-folder", "unload-other-spaces", "space-share",
                     "import-space", "import-bookmarks", "import-arc"):
            assert menu[item]["enabled"], (item, menu)
        lock = self.state()["space_lock"]["supported"]
        assert ("space-lock-toggle" in menu) == lock, menu
        if lock:
            assert not menu["space-lock-toggle"]["checked"] and not menu["space-lock-note"]["enabled"], menu
        choose_menu(self.call, self.window, "menu-new-folder")
        wait_until(lambda: dialog("#folder-editor"), timeout=4, what="new folder dialog")

    def check_menu_bar(self):
        if not MAC:
            self.expect_error("not_implemented", "ui.menu_bar", window=self.window, item="new-tab")
            return

        # The initial tab can retain focus in the native address field.
        self.page("menu-bar")
        tabs = len(flatten_tree_tabs(self.tree()))
        # Negative control: neither surface is open before the menu runs.
        assert not self.bar()["open"] and not self.settings_open()
        self.call("ui.menu_bar", window=self.window, item="new-tab")
        wait_until(lambda: self.bar()["open"] and self.bar()["newtab"], timeout=4, what="New Tab address bar")
        assert len(flatten_tree_tabs(self.tree())) == tabs
        self.key("Escape")
        self.call("ui.menu_bar", window=self.window, item="settings")
        wait_until(self.settings_open, timeout=8, what="Open's Settings")
        assert len(flatten_tree_tabs(self.tree())) == tabs, "Chromium's settings page opened"

    def check_menu_commands(self):
        if not MAC:
            self.expect_error("not_implemented", "ui.menu_bar", window=self.window, item="list")
            return
        self.page("mac-menu")
        self.expect_error("invalid_args", "ui.menu_bar", window=self.window, item="unknown")
        entries = self.call("ui.menu_bar", window=self.window, item="list")
        for group in (
            ("copy-link", "send-tab", "qr-code", "create-shortcut"),
            ("translate", "reading-mode"),
            ("web-store", "passwords", "payments", "contact-info", "performance"),
        ):
            parents = set()
            for name in group:
                matches = [entry for entry in entries if entry["item"] == name]
                assert len(matches) == 1, (name, entries)
                entry = matches[0]
                assert not entry["hidden"] and entry["title"], entry
                parents.add(entry["menu"])
                if not entry["enabled"]:
                    self.expect_error("not_visible", "ui.menu_bar", window=self.window, item=name)
            assert len(parents) == 1, (group, entries)

    def check_menu_bar_popup(self):
        if not MAC:
            print("menu_bar_popup: macOS only, nothing checked")
            return
        tab = self.page("opener")
        before = {w["id"] for w in self.call("window.list")}
        self.eval(tab, f"""document.body.innerHTML = '<button id="b">open</button>';
            document.querySelector('#b').onclick = () =>
                window.open('{self.fixtures.url("p/popup")}', '', 'popup,width=400,height=300'); true""")
        self.click(tab, "#b")

        def opened():
            return [w for w in self.call("window.list") if w["id"] not in before]

        window = wait_until(opened, timeout=8, what="popup window")[0]
        assert window["kind"] == "popup", window
        popup = window["id"]
        tabs = len(flatten_tree_tabs(self.tree()))
        self.call("window.focus", window=popup)
        self.call("ui.menu_bar", window=popup, item="new-tab")
        wait_until(lambda: self.bar()["open"] and self.bar()["newtab"], timeout=4,
                   what="New Tab address bar in the normal window")
        self.key("Escape")
        self.call("window.focus", window=popup)
        self.call("ui.menu_bar", window=popup, item="settings")
        wait_until(self.settings_open, timeout=8, what="Open's Settings in the normal window")
        assert len(flatten_tree_tabs(self.tree())) == tabs, "a Chromium surface opened"

    def check_menu_bar_locked(self):
        if not MAC or not self.state()["space_lock"]["supported"]:
            print("menu_bar_locked: needs macOS and Space Lock, nothing checked")
            return
        self.page("home")
        # Negative control: the item runs while the Space is unlocked.
        self.call("ui.menu_bar", window=self.window, item="new-tab")
        wait_until(lambda: self.bar()["open"], timeout=4, what="New Tab address bar")
        self.key("Escape")
        for item, done in (("toggle", "enabled"), ("now", "locked")):
            self.call("input.click", window=self.window, button="right",
                      target={"surface": "sidebar", "selector": "[data-open=space-header]"})
            choose_menu(self.call, self.window, f"space-lock-{item}")
            wait_until(lambda: self.state()["space_lock"][done], timeout=8, what=f"Space {done}")
        self.expect_error("not_visible", "ui.menu_bar", window=self.window, item="new-tab")
        assert not self.bar()["open"]

    def settings_open(self):
        try:
            return self.call("page.eval", target={"surface": "settings", "window": self.window},
                             js="document.readyState") == "complete"
        except ProtocolError as error:
            if error.code != "not_visible":
                raise
            return False


def main():
    # Only this file's checks. The address bar's own flows stay in their file.
    flows = {key.removeprefix("check_"): fn for key, fn in vars(Flows).items() if key.startswith("check_")}
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--out-dir", type=Path, default=Path(".re/input-flows"))
    parser.add_argument("flows", nargs="*", help=", ".join(flows))
    args = parser.parse_args()
    failed = False
    for name in args.flows or flows:
        fixtures = FixtureServer()
        browser = OpenBackend(args.open_binary, extra_args=["--headless", "--screen-info={1600x1000}"],
                              fixture_origin=fixtures.origin, log_dir=args.out_dir / name)
        try:
            browser.launch()
            flows[name](Flows(browser, fixtures))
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
