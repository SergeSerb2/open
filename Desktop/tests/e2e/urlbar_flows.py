"""Exercise the real address bar through the Open Desktop automation socket.

Run urlbar_flows.py --open-binary /path/to/chrome [flow ...].
Each flow has a new profile and a loopback fixture server.
"""

import argparse
import sys
import time
import traceback
from pathlib import Path

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import ProtocolError, wait_until
from review_flows import Flows as BrowserFlows
from scenarios.p0 import find_folder_in_tree, find_space, flatten_tree_tabs


def check_blank_split_shortcuts(call, window, space, *, locked):
    def tabs():
        return sorted(t["id"] for t in flatten_tree_tabs(call("sidebar.tree", window=window)))

    original = tabs()
    assert original, "Expected a real tab outside the blank"

    def unchanged(trigger):
        state = call("ui.state", window=window)
        lock = state["space_lock"]
        assert state["active_space"] == space and lock["blank"] and lock["locked"] == locked, (trigger, state)
        assert not lock["requests"] and not lock["pending"], (trigger, lock)
        assert state["content"]["tab"] is None and state["split"] is None, (trigger, state)
        assert not state["urlbar"]["open"] and state["focus"]["area"] != "urlbar", (trigger, state)
        current = tabs()
        assert current == original, (trigger, original, current)

    def rejected(action):
        try:
            call("command.run", window=window, action=action)
        except ProtocolError as error:
            assert error.code == "rejected" and error.data["reason"] == "unavailable", error
        else:
            raise AssertionError(f"Space blank accepted {action}")
        # A command can report failure after it has already created a tab.
        unchanged(action)

    unchanged("initial")
    for chord, action in (("Accel+Shift+8", "new-empty-split-view"),
                          ("Accel+Alt+G", "split-view-grid"),
                          ("Accel+Alt+H", "split-view-horizontal"),
                          ("Accel+Alt+V", "split-view-vertical")):
        call("input.key", window=window, chord=chord)
        unchanged(chord)
        rejected(action)
    rejected("new-split-view")
    if sys.platform != "darwin":
        # Chromium also registers this outside the editable Open shortcuts.
        call("input.key", window=window, chord="Alt+Shift+N")
        unchanged("native split")


class Flows(BrowserFlows):
    def key(self, chord):
        self.call("input.key", window=self.window, chord=chord)

    def type(self, text):
        self.call("input.type", window=self.window, text=text)

    def tree(self):
        return self.call("sidebar.tree", window=self.window)

    def bar(self):
        return self.state()["urlbar"]

    def rendered(self, expression):
        return self.call("page.eval", target={"surface": "urlbar", "window": self.window}, js=expression)

    def query(self, text):
        # A tab switch after inline rename can still be restoring page focus.
        # Retry only when the browser rejected the input without typing it.
        def enter_query():
            # In an open bar the same chord closes it.
            if self.bar()["open"]:
                self.key("Escape")
            self.key("Accel+L")
            try:
                self.type(text)
                return True
            except ProtocolError as error:
                if error.code != "not_visible" or error.message != "No focused text input":
                    raise
                return False

        wait_until(enter_query, timeout=3, what="focused address bar")

        def ready():
            bar = self.bar()
            if not bar["open"] or bar["query"] != text or not bar["complete"] or not bar["results"]:
                return None
            # Check the rendered list as well as the model. Negative cases
            # must see a populated popup for this query before excluding a row.
            view = self.rendered("""({
                value: document.querySelector('[data-open=urlbar-input]')?.value,
                titles: Array.from(document.querySelectorAll('[data-open=urlbar-title]'), e => e.textContent)
            })""")
            if view and view.get("value") == text and view["titles"] == [r["title"] for r in bar["results"]]:
                return bar["results"]

        return wait_until(ready, timeout=10, what=f"rendered results for {text!r}")

    def sidebar(self, text):
        return [r for r in self.query(text) if r["type"] in ("tab", "folder")]

    def select(self, row):
        rows = self.bar()["results"]
        for _ in range(len(rows)):
            if any(r["selected"] and r.get(row["type"]) == row[row["type"]] for r in rows):
                return
            self.key("ArrowDown")
            rows = self.bar()["results"]
        raise AssertionError((row, rows))

    def rename(self, tab, label):
        result = self.call("ui.rename_tab", window=self.window, tab=tab, text=label)
        assert result["static_label"] and result["title"] == label, result

    def folder(self, name, tab, parent=None):
        args = {"parent": parent} if parent else {}
        return self.call("folder.create", tabs=[tab], name=name, **args)["folder"]

    def check_labels(self):
        tab = self.page("original-doc")
        label = "Quarterly Résumé Invoices"
        self.rename(tab, label)
        self.activate(self.root)
        assert self.sidebar("invoices yearly") == []
        assert self.sidebar("page original-doc") == []
        rows = self.sidebar("invoicES   RÉSUMÉ quart")
        assert [(r["type"], r["tab"], r["title"], r["url"]) for r in rows] == [
            ("tab", tab, label, self.fixtures.url("p/original-doc"))
        ], rows
        assert self.rendered("document.querySelector('[kind=switch-tab] [data-open=urlbar-action]').textContent") == "Switch to Tab"
        self.select(rows[0])
        self.key("Enter")
        assert not self.bar()["open"] and self.state()["content"]["tab"] == tab
        assert len(flatten_tree_tabs(self.tree())) == 2

    def check_current(self):
        tab = self.page("same")
        self.rename(tab, "Onlyhere")
        assert self.sidebar("onlyhere") == []
        self.key("Escape")
        self.page("same")
        assert self.sidebar("onlyhere") == []
        self.key("Escape")
        self.activate(self.root)
        assert [r["tab"] for r in self.sidebar("onlyhere")] == [tab]

    def check_stale(self):
        tab = self.page("old")
        self.rename(tab, "Savedlabel")
        self.activate(self.root)
        rows = self.sidebar("savedlabel")
        assert [r["tab"] for r in rows] == [tab]
        self.select(rows[0])
        url = self.fixtures.url("p/new")
        self.call("tab.navigate", tab=tab, url=url)
        self.browser.wait_for_load(tab, expected_url=url)
        self.key("Enter")
        assert self.state()["content"]["tab"] == self.root
        assert self.call("tab.get", tab=tab)["title"] == "Savedlabel"
        assert self.sidebar("savedlabel") == []
        self.key("Escape")
        self.activate(tab)
        self.rename(tab, "Updatedlabel")
        self.activate(self.root)
        rows = self.sidebar("updatedlabel")
        assert [(r["tab"], r["url"]) for r in rows] == [(tab, url)]
        self.select(rows[0])
        self.call("tab.close", tab=tab)
        self.key("Enter")
        assert self.state()["content"]["tab"] == self.root
        assert self.sidebar("updatedlabel") == []

    def check_spaces(self):
        tab = self.page("ledger")
        self.rename(tab, "Localledger")
        shared = self.page("everywhere")
        self.call("tab.set_kind", tab=shared, kind="essential")
        self.activate(self.root)
        other = self.call("space.create", window=self.window, name="Other")["space"]
        self.call("space.activate", window=self.window, space=other)
        assert self.state()["active_space"] == other
        assert self.sidebar("localledger") == []
        assert [r["tab"] for r in self.sidebar("everywhere page")] == [shared]
        self.key("Escape")
        self.call("space.activate", window=self.window, space=self.space)
        self.activate(self.root)
        assert [r["tab"] for r in self.sidebar("localledger")] == [tab]
        self.key("Escape")
        self.call("pref.set", name="urlbar.suggest_openpage", value=False)
        assert self.sidebar("localledger") == []
        assert self.sidebar("everywhere page") == []

    def check_folders(self):
        parent = self.folder("Folio", self.page("parent"))
        child = self.folder("Folio archive notes", self.page("child"), parent)
        leaf = self.folder("Folio archive", self.page("leaf"), child)
        self.activate(self.root)
        for folder in (leaf, child, parent):
            self.call("folder.set_collapsed", folder=folder, collapsed=True)
        folders = (parent, child, leaf)
        assert all(find_folder_in_tree(self.tree(), f)["collapsed"] for f in folders)
        space = find_space(self.tree(), self.space)["name"]
        root_path = f"{space} / Folio"
        child_path = f"{root_path} / Folio archive notes"
        leaf_path = f"{child_path} / Folio archive"
        rows = self.query("folio")
        matches = [r for r in rows if r["type"] == "folder"]
        assert rows[1] == matches[0] and rows[0]["selected"], rows
        assert [(r["folder"], r["path"]) for r in matches] == [
            (parent, root_path), (leaf, leaf_path), (child, child_path)
        ], rows
        assert self.rendered("""Array.from(document.querySelectorAll('[kind=folder] [data-open=urlbar-detail]'),
            e => e.textContent)""") == [root_path, leaf_path, child_path]
        assert self.sidebar("folio missing") == []
        assert [r["folder"] for r in self.sidebar("notes folio")] == [child]
        rows = self.sidebar("archive folio")
        assert [r["folder"] for r in rows] == [leaf, child]
        self.select(rows[0])
        self.key("Enter")
        assert not self.bar()["open"] and self.state()["content"]["tab"] == self.root
        assert all(not find_folder_in_tree(self.tree(), f)["collapsed"] for f in folders)

    def check_reveal_space(self):
        folder = self.folder("TravelPlans", self.page("trip"))
        self.activate(self.root)
        self.call("folder.set_collapsed", folder=folder, collapsed=True)
        other = self.call("space.create", window=self.window, name="Other")["space"]
        self.call("space.activate", window=self.window, space=other)
        assert self.state()["active_space"] == other
        rows = self.sidebar("travelplans")
        assert [r["folder"] for r in rows] == [folder]
        self.select(rows[0])
        self.key("Enter")
        assert self.state()["active_space"] == self.space
        assert not find_folder_in_tree(self.tree(), folder)["collapsed"]

    def layout(self, layout):
        self.call("settings.open", pane="appearance")
        settings = self.call("settings.select_layout", layout=layout)
        assert settings["sidebar_expanded"] and settings["use_single_toolbar"] == (layout == "single"), settings
        self.call("settings.close")

    def click_page_input(self, page, expected):
        self.call("input.click", window=self.window,
                  target={"surface": "page", "tab": page, "selector": "#draft"})
        wait_until(lambda: not self.bar()["open"], timeout=4, what="address bar blur")
        assert self.bar()["query"] == expected, self.bar()
        wait_until(lambda: self.state()["focus"] == {"area": "page", "tab": page},
                   timeout=4, what="page focus")
        wait_until(lambda: self.call("page.eval", target={"tab": page},
                                     js="document.activeElement === document.querySelector('#draft')"),
                   timeout=4, what="page input focus")
        assert not self.bar()["open"] and self.bar()["query"] == expected, self.bar()

    def check_inline(self):
        page = self.page("inline")
        url = self.fixtures.url("p/inline").removeprefix("http://")
        for layout in ("single", "multiple"):
            self.layout(layout)
            self.call("input.click", window=self.window, target={"surface": "urlbar", "tab": page})
            bar = self.bar()
            assert bar["open"] and not bar["floating"] and bar["query"] == url, bar
            self.key("Accel+A")
            self.type("draft query")
            assert self.bar()["query"] == "draft query", self.bar()
            expected = url if layout == "single" else "draft query"
            self.click_page_input(page, expected)
            self.type(layout)
            value = self.call("page.eval", target={"tab": page}, js="document.querySelector('#draft').value")
            assert value == layout, value
            assert self.bar()["query"] == expected, self.bar()
            self.call("page.eval", target={"tab": page}, js="document.querySelector('#draft').value = ''")

    def check_dismissal(self):
        page = self.page("dismissal")
        url = self.fixtures.url("p/dismissal").removeprefix("http://")
        # Keep the click outside the centered result list even at its maximum height.
        self.call("page.eval", target={"tab": page}, js="""
            document.querySelector('#draft').style.cssText = 'position:fixed;right:10px;bottom:10px'
        """)
        for layout in ("single", "multiple"):
            self.layout(layout)
            self.query("floating draft")
            assert self.bar()["floating"]
            self.click_page_input(page, url if layout == "single" else "floating draft")

            self.key("Accel+L")
            self.key("Backspace")
            assert self.bar()["open"] and self.bar()["query"] == ""
            self.click_page_input(page, url)

        self.key("Accel+T")
        self.type("old draft")
        self.click_page_input(page, url)
        self.key("Accel+T")
        assert self.bar()["newtab"] and self.bar()["query"] == "old draft"
        self.activate(self.root)
        assert not self.bar()["open"] and self.state()["content"]["tab"] == self.root
        self.key("Accel+T")
        assert self.bar()["newtab"] and self.bar()["query"] == ""
        self.key("Accel+L")
        self.type("fresh draft")
        wait_until(lambda: self.rendered("document.querySelector('[data-open=urlbar-input]')?.value")
                   == "fresh draft", timeout=4, what="replacement editor rendered")
        assert self.bar()["query"] == "fresh draft" and not self.bar()["newtab"]
        assert self.state()["focus"]["area"] == "urlbar"
        self.key("Escape")
        assert not self.bar()["open"] and self.state()["focus"]["tab"] == self.root

    def check_blank_actions(self):
        empty = self.call("space.create", window=self.window, name="Empty")["space"]
        self.call("space.activate", window=self.window, space=empty)
        self.key("Accel+T")
        self.key("Tab")
        self.type("close tab")
        assert not any(r["action"] == "close-tab" for r in self.bar()["results"]), self.bar()
        self.key("Escape")
        assert self.state()["space_lock"]["blank"]
        self.call("space.activate", window=self.window, space=self.space)
        self.key("Accel+T")
        self.key("Tab")
        self.type("close tab")
        assert self.bar()["results"][0]["action"] == "close-tab"
        self.key("Escape")

    def check_native_split(self):
        self.call("tab.set_kind", tab=self.root, kind="essential")
        before = [t["id"] for t in flatten_tree_tabs(self.tree())]
        if sys.platform != "darwin":
            self.key("Alt+Shift+N")
        self.key("Accel+T")
        self.key("Tab")
        self.type("new split view")
        assert not any(r["action"] == "new-split-view" for r in self.bar()["results"])
        self.key("Escape")
        assert [t["id"] for t in flatten_tree_tabs(self.tree())] == before
        assert self.state()["split"] is None
        ordinary = self.page("split-partner")
        self.call("command.run", window=self.window, action="new-split-view")
        split = self.state()["split"]
        assert split and len(split["panes"]) == 2, split
        assert ordinary in {p["tab"] for p in split["panes"]}, split

    def check_blank_splits(self):
        empty = self.call("space.create", window=self.window, name="Empty")["space"]
        self.call("space.activate", window=self.window, space=empty)
        check_blank_split_shortcuts(self.call, self.window, empty, locked=False)
        self.call("space.activate", window=self.window, space=self.space)
        self.key("Accel+Shift+8")
        split = self.state()["split"]
        assert split and split["layout"] == "vsep" and len(split["panes"]) == 2, split
        assert {p["tab"] for p in split["panes"]} == {t["id"] for t in flatten_tree_tabs(self.tree())}
        assert any(p["tab"] == self.root for p in split["panes"]), split

    def check_split_from_kept_tabs(self):
        """A pinned tab and a tab in a folder split with a new tab next to them. An Essential splits its copy."""
        def split(tab):
            self.call("tab.activate", window=self.window, tab=tab)
            self.key("Accel+Alt+V")
            state = wait_until(self.state_split, timeout=5, what="split")
            panes = [p["tab"] for p in state["panes"]]
            assert state["layout"] == "vsep" and len(panes) == 2, state
            return panes, [self.call("tab.get", tab=t) for t in panes]

        for place in ("pinned", "folder"):
            tab = self.page(f"split-{place}")
            self.call("tab.set_kind", tab=tab, kind="pinned")
            folder = self.call("folder.create", tabs=[tab], name="Work")["folder"] if place == "folder" else None
            panes, tabs = split(tab)
            assert panes[0] == tab, (place, panes)
            assert [(t["kind"], t["folder"]) for t in tabs] == [("pinned", folder)] * 2, (place, tabs)
        essential = self.page("split-essential")
        self.call("tab.set_kind", tab=essential, kind="essential")
        panes, tabs = split(essential)
        assert essential not in panes and {t["kind"] for t in tabs} == {"normal"}, tabs
        original = self.call("tab.get", tab=essential)
        assert original["kind"] == "essential" and original["split"] is None, original

    def state_split(self):
        return self.state()["split"]

    def selection(self, newtab):
        def ready():
            state = self.call("page.eval", target={"surface": "sidebar", "window": self.window}, js="""({
                newtab: !!document.querySelector('[data-open=new-tab][in-urlbar]'),
                selected: document.querySelectorAll('[role=tab][selected]').length
            })""")
            return state == {"newtab": newtab, "selected": 0 if newtab else 1}

        wait_until(ready, timeout=4, what=f"sidebar New Tab selection {newtab}")

    def check_session(self):
        other = self.page("other")
        self.key("Accel+T")
        self.selection(True)
        draft = "  remember me  "
        self.type(draft)
        wait_until(lambda: self.rendered(
            "Array.from(document.querySelectorAll('[caret]')).filter("
            "e => e.checkVisibility() && e.getBoundingClientRect().height > 0).length") == 1,
            what="one visible insertion point in command bar")
        assert not self.bar()["native_cursor"], self.bar()
        assert self.state()["focus"]["area"] == "urlbar", self.state()["focus"]
        self.key("Escape")
        self.key("Accel+T")
        bar = self.bar()
        assert bar["newtab"] and bar["floating"] and bar["query"] == draft, bar
        self.key("Accel+T")
        assert not self.bar()["open"]
        self.selection(False)
        self.activate(self.root)
        self.key("Accel+T")
        assert self.bar()["query"] == ""
        self.key("Escape")
        self.call("pref.set", name="urlbar.wait_to_clear", value=100)
        self.key("Accel+T")
        self.type("expired")
        self.key("Escape")
        time.sleep(0.25)
        self.key("Accel+T")
        assert self.bar()["newtab"] and self.bar()["query"] == ""
        self.key("Escape")
        self.activate(other)
        self.key("Accel+L")
        url = self.fixtures.url("p/other")
        bar = self.bar()
        assert bar["floating"] and not bar["newtab"] and bar["query"] == url
        assert (bar["selection_start"], bar["selection_end"]) == (0, len(url)), bar

    def check_shortcuts(self):
        keyboard = self.page("keyboard")
        self.call("tab.close", tab=self.page("closed"))
        self.activate(keyboard)
        self.key("F6")
        assert self.bar()["floating"]
        self.key("Escape")
        self.key("Accel+T")
        self.key("Tab")
        self.key("Tab")
        assert self.bar()["search_mode"] is None
        self.type("close tab")
        assert any(r["action"] == "close-tab" for r in self.bar()["results"])
        self.key("Escape")
        self.call("pref.set", name="urlbar.quick_actions", value=False)
        assert not any(r["action"] for r in self.query("close tab"))
        self.key("Escape")
        self.key("Accel+T")
        self.key("Tab")
        self.type("close tab")
        rows = self.bar()["results"]
        assert rows[0]["selected"] and rows[0]["action"] == "close-tab", rows
        self.key("Ctrl+N")
        assert self.bar()["results"][1]["selected"]
        self.key("Ctrl+P")
        assert self.bar()["results"][0]["selected"]
        self.key("Enter")
        wait_until(lambda: self.state()["content"]["tab"] == self.root, timeout=5, what="Close Tab")

    def check_modes(self):
        other = self.call("space.create", window=self.window, name="Meridian")["space"]
        self.folder("Meridian", self.page("close"))
        self.key("Accel+T")
        self.key("Tab")
        assert self.bar()["search_mode"] == "commands"
        self.type("Meridian")
        assert [r["space"] for r in self.bar()["results"]] == [other]

    def click_popup(self, selector):
        def click():
            try:
                self.call("input.click", window=self.window, target={
                    "surface": "urlbar", "tab": self.state()["content"]["tab"], "selector": selector})
                return True
            except ProtocolError as error:
                if error.code not in ("not_visible", "no_such_element"):
                    raise
                return False

        wait_until(click, timeout=4, what=f"clickable {selector}")

    def results(self, ready, what):
        return wait_until(lambda: r if (r := self.bar()["results"]) and ready(r) else None,
                          timeout=5, what=what)

    def visit(self, url):
        # HistoryURLProvider requires two typed visits for a URL with a path.
        # Seed one and navigate away so Enter selects the URL, not Switch to Tab.
        for address in (url, self.fixtures.url("p/start")):
            self.call("tab.navigate", tab=self.root, url=address)
            self.browser.wait_for_load(self.root, expected_url=address)
        self.key("Accel+T")
        self.type(url)
        self.key("Enter")
        tab = wait_until(lambda: next((t["id"] for t in flatten_tree_tabs(self.tree()) if t["url"] == url), None),
                         timeout=10, what=f"tab for {url}")
        self.browser.wait_for_load(tab, expected_url=url)
        return tab

    def check_completion(self):
        host = self.fixtures.url("").removeprefix("http://").split(":")[0]
        self.visit(self.fixtures.url("p/typed"))
        self.activate(self.root)
        self.key("Accel+T")
        for letter in host[:3]:
            self.type(letter)
        bar = wait_until(lambda: b if len((b := self.bar())["text"]) > 3 else None, timeout=5, what="completion")
        assert bar["query"] == host[:3] and bar["text"].startswith(host), bar
        assert (bar["selection_start"], bar["selection_end"]) == (3, len(bar["text"])), bar
        assert bar["results"][0]["selected"] and host in bar["results"][0]["url"], bar
        # Backspace removes only the completion, and it does not come back.
        self.key("Backspace")
        time.sleep(0.5)
        bar = self.bar()
        assert bar["text"] == bar["query"] == host[:3], bar
        # The next letter completes again. The right arrow accepts.
        self.type(host[3])
        wait_until(lambda: len(self.bar()["text"]) > 4, timeout=5, what="second completion")
        self.key("ArrowRight")
        bar = self.bar()
        assert bar["query"] == bar["text"] and bar["selection_start"] == bar["selection_end"] == len(bar["text"]), bar
        self.key("Escape")
        # Negative control: pasted text and an unknown address stay as entered.
        self.key("Accel+L")
        self.type(host[:3])
        time.sleep(0.5)
        assert self.bar()["text"] == host[:3], self.bar()
        self.key("Escape")
        self.key("Accel+L")
        for letter in "zzqx":
            self.type(letter)
        time.sleep(0.5)
        assert self.bar()["text"] == "zzqx", self.bar()

    def check_site_search(self):
        self.key("Accel+T")
        self.type("wikipedia")
        wait_until(lambda: self.bar()["tab_site"] == "Wikipedia", timeout=5, what="Tab hint")
        hint = "document.querySelector('[data-open=urlbar-site-hint]')"
        wait_until(lambda: self.rendered(f"{hint}.checkVisibility() && {hint}.textContent") == "Search WikipediaTab",
                   timeout=4, what="rendered Tab hint")
        self.key("Tab")
        bar = self.bar()
        assert (bar["search_mode"], bar["search_site"], bar["query"]) == ("site", "Wikipedia", ""), bar
        self.type("Zebra & crossing")
        row = self.results(lambda r: r[0]["title"] == "Zebra & crossing", "site search row")[0]
        # SiteSearchUrl escapes spaces as %20 and the literal ampersand as %26.
        assert row["selected"], row
        assert row["url"] == "https://en.wikipedia.org/w/index.php?search=Zebra%20%26%20crossing", row
        # Backspace on an empty query leaves the site and gives the text back.
        self.key("Accel+A")
        self.key("Backspace")
        bar = self.bar()
        assert bar["search_mode"] == "site" and bar["query"] == "", bar
        self.key("Backspace")
        bar = self.bar()
        assert bar["search_mode"] is None and bar["query"] == "wikipedia", bar
        self.key("Escape")
        # Negative control: without a matching site, Tab moves to the next row.
        rows = self.query("zzqx wikipedia")
        assert self.bar()["tab_site"] == "" and rows[0]["selected"], rows
        self.key("Tab")
        assert self.bar()["search_mode"] is None, self.bar()

    def check_words(self):
        tab = self.page("wordpage")
        self.rename(tab, "Wordlabel")
        self.activate(self.root)
        rows = self.query("@t")
        assert (rows[0]["type"], rows[0]["detail"], rows[0]["selected"]) == ("search_word", "@tabs", True), rows
        self.key("Enter")
        bar = self.bar()
        assert bar["open"] and bar["search_mode"] == "tabs" and bar["query"] == "", bar
        self.type("wordl")
        rows = self.results(lambda r: len(r) == 1, "one tab")
        assert (rows[0]["type"], rows[0]["tab"]) == ("tab", tab), rows
        self.key("Escape")
        for word, mode in (("@history ", "history"), ("@bookmarks ", "bookmarks")):
            self.key("Accel+L")
            self.type(word)
            assert (self.bar()["search_mode"], self.bar()["query"]) == (mode, ""), self.bar()
            self.type("wordpage")
            if mode == "history":
                rows = self.results(lambda r: True, "history rows")
                assert {r["type"] for r in rows} == {"url"} and all("wordpage" in r["url"] for r in rows), rows
            else:
                wait_until(lambda: self.bar()["complete"], timeout=5, what="bookmark search")
                assert self.bar()["results"] == [], self.bar()
            self.key("Escape")
        # Negative control: another word is an ordinary query.
        self.query("@nothing here")
        assert self.bar()["search_mode"] is None

    def check_open_tabs(self):
        older, newer = self.page("older"), self.page("newer")
        self.activate(older)
        self.activate(newer)
        self.activate(self.root)
        count = len(flatten_tree_tabs(self.tree()))
        self.key("Accel+T")
        rows = self.bar()["results"]
        assert [(r["type"], r["tab"], r["hint"]) for r in rows[:2]] == [
            ("tab", newer, "Switch to Tab"), ("tab", older, "Switch to Tab")], rows
        assert self.root not in [r["tab"] for r in rows] and rows[0]["selected"], rows
        self.key("ArrowDown")
        self.key("Enter")
        assert self.state()["content"]["tab"] == older and not self.bar()["open"]
        assert len(flatten_tree_tabs(self.tree())) == count
        # An address that is open switches to its tab and appears once.
        url = self.fixtures.url("p/newer")
        rows = self.query(url)
        same = [r for r in rows if r["url"] and r["url"].rstrip("/") == url]
        assert [(r["type"], r["tab"]) for r in same] == [("tab", newer)] and rows[0] == same[0], rows
        self.key("Escape")
        # Negative control: the setting turns the list off.
        self.call("pref.set", name="urlbar.suggest_openpage", value=False)
        self.key("Accel+T")
        assert self.bar()["results"] == [], self.bar()

    def check_split_row(self):
        left, right = self.page("splitleft"), self.page("splitright")
        lone = self.page("splitlone")
        for tab, label in ((left, "Leftpane"), (right, "Rightpane"), (lone, "Lonepane")):
            self.rename(tab, label)
        self.call("split.create", tabs=[left, right], layout="vsep")
        self.activate(self.root)
        assert self.state()["split"] is None
        rows = [r for r in self.query("rightpane") if r["type"] in ("tab", "split")]
        assert [r["type"] for r in rows] == ["split"], rows
        assert "Leftpane" in rows[0]["title"] and "Rightpane" in rows[0]["title"], rows
        while not next(r for r in self.bar()["results"] if r["type"] == "split")["selected"]:
            self.key("ArrowDown")
        self.key("Enter")
        split = self.state()["split"]
        assert split and {p["tab"] for p in split["panes"]} == {left, right}, split
        # Negative control: a tab outside the split stays a tab row.
        self.activate(self.root)
        rows = [r for r in self.query("lonepane") if r["type"] in ("tab", "split")]
        assert [(r["type"], r["tab"]) for r in rows] == [("tab", lone)], rows

    def check_background(self):
        target = self.fixtures.url("p/behind")
        before = {t["id"] for t in flatten_tree_tabs(self.tree())}
        self.query(target)
        self.key("Accel+Enter")
        new = wait_until(lambda: {t["id"] for t in flatten_tree_tabs(self.tree())} - before,
                         timeout=5, what="background tab")
        assert len(new) == 1
        self.browser.wait_for_load(*new, expected_url=target)
        bar = self.bar()
        assert bar["open"] and self.state()["content"]["tab"] == self.root, bar
        assert (bar["selection_start"], bar["selection_end"]) == (0, len(target)), bar
        # Typing replaces the query, so the next address needs no other key.
        second = self.fixtures.url("p/behind2")
        self.type(second)
        assert self.bar()["query"] == second
        # Negative control: plain Enter opens here and closes the bar.
        self.key("Enter")
        self.browser.wait_for_load(self.root, expected_url=second)
        assert not self.bar()["open"] and self.state()["content"]["tab"] == self.root

    def check_toggle(self):
        self.page("toggle")
        self.key("Accel+L")
        assert self.bar()["open"] and not self.bar()["newtab"]
        self.key("Accel+L")
        assert not self.bar()["open"]
        wait_until(lambda: self.state()["focus"]["area"] == "page", timeout=4, what="page focus")
        # Negative control: the other chord changes the bar and keeps it open.
        self.key("Accel+L")
        self.key("Accel+T")
        assert self.bar()["open"] and self.bar()["newtab"]
        self.key("Accel+L")
        assert self.bar()["open"] and not self.bar()["newtab"]

    def check_click_through(self):
        tab = self.page("beside")
        self.activate(self.root)
        self.key("Accel+T")
        # Negative control: a click on the bar reaches the bar only.
        self.click_popup("[data-open=urlbar-input]")
        assert self.bar()["open"] and self.state()["content"]["tab"] == self.root
        # The rest of the window stays live. One click opens the sidebar row.
        self.call("input.click", window=self.window, target={"surface": "sidebar", "tab": tab})
        wait_until(lambda: self.state()["content"]["tab"] == tab, timeout=4, what="sidebar row")
        assert not self.bar()["open"], self.bar()

    def check_stable_rows(self):
        for name in ("steady one", "steady two", "steady three"):
            self.page(name.replace(" ", "-"))
        self.activate(self.root)
        self.key("Accel+L")
        self.type("steady")
        self.results(lambda r: len(r) > 1, "two rows")
        self.key("ArrowDown")
        kept = [r["title"] for r in self.bar()["results"][:2]]
        end = time.monotonic() + 1.5
        while time.monotonic() < end:
            rows = self.bar()["results"]
            assert [r["title"] for r in rows[:2]] == kept and rows[1]["selected"], (kept, rows)
            time.sleep(0.02)
        assert self.bar()["complete"]
        # Negative control: a new query starts at its own first row.
        self.type(" t")
        rows = self.results(lambda r: r[0]["selected"], "new query")
        assert [r["title"] for r in rows[:2]] != kept, rows

    def check_fast_enter(self):
        """Enter and Escape act on the typed text while the results still load."""
        for n in range(8):
            url = self.fixtures.url(f"p/fast{n}")
            self.key("Accel+L")
            self.type(url)
            self.key("Enter")
            self.browser.wait_for_load(self.root, expected_url=url)
            assert not self.bar()["open"] and self.state()["content"]["tab"] == self.root
        # A bar that opens while the last one fades stays and works.
        for chord, newtab in (("Accel+L", False), ("Accel+T", True)):
            self.key("Accel+L")
            self.key("Escape")
            self.key(chord)
            self.type("again")
            time.sleep(0.3)
            self.click_popup("[data-open=urlbar-input]")
            bar = self.bar()
            assert bar["open"] and bar["newtab"] == newtab and bar["query"] == "again", bar
            assert self.rendered("document.querySelector('[data-open=urlbar-input]').value") == "again"
            self.key("Escape")
        # Negative control: Escape opens nothing, also when the results arrive.
        self.key("Accel+L")
        self.type(self.fixtures.url("p/never"))
        self.key("Escape")
        time.sleep(0.5)
        assert not self.bar()["open"] and self.call("tab.get", tab=self.root)["url"] == url

    def check_tab_closes(self):
        """The bar ends with its tab while the results still load."""
        for n in range(5):
            tab = self.page(f"closing{n}")
            self.key("Accel+L")
            self.type("closing")
            assert self.bar()["open"]
            self.call("tab.close", tab=tab)
            wait_until(lambda: not self.bar()["open"], timeout=4, what="closed bar")
            assert self.state()["content"]["tab"] != tab
        # The last tab of a window takes the bar of that window with it.
        peer = self.call("window.new", synced=False)["window"]
        last = self.call("tab.open", window=peer, url=self.fixtures.url("p/last"))["tab"]
        self.browser.wait_for_load(last, expected_url=self.fixtures.url("p/last"))
        self.call("input.key", window=peer, chord="Accel+L")
        self.call("input.type", window=peer, text="closing")
        assert self.call("ui.state", window=peer)["urlbar"]["open"]
        self.call("tab.close", tab=last)

        def ended():
            try:
                return not self.call("ui.state", window=peer)["urlbar"]["open"]
            except ProtocolError as error:
                if error.code != "no_such_window":
                    raise
                return True

        wait_until(ended, timeout=5, what="end of the other bar")
        # Negative control: a tab that is not shown leaves the bar open.
        behind = self.page("behind")
        self.activate(self.root)
        self.query("closing")
        self.call("tab.close", tab=behind)
        time.sleep(0.5)
        assert self.bar()["open"] and self.bar()["query"] == "closing", self.bar()

    def check_window_closes(self):
        """A window closes with its bar open while the results still load."""
        self.page("survivor")
        for n in range(6):
            peer = self.call("window.new", synced=n % 2 == 0)["window"]
            self.call("input.key", window=peer, chord="Accel+T" if n % 3 else "Accel+L")
            self.call("input.type", window=peer, text="survivor")
            assert self.call("ui.state", window=peer)["urlbar"]["open"]
            self.call("window.close", window=peer)
            wait_until(lambda: peer not in [w["id"] for w in self.call("window.list")],
                       timeout=5, what="closed window")
        # The bar of the other window still works.
        self.activate(self.root)
        assert any("survivor" in (r["url"] or "") for r in self.query("survivor"))

    def check_delete_row(self):
        """Shift+Delete removes the row on the screen, and only that row."""
        gone, kept = self.fixtures.url("p/forget"), self.fixtures.url("p/remember")
        for url in (gone, kept):
            tab = self.visit(url)
            self.activate(self.root)
            self.call("tab.close", tab=tab)
        typed = gone.removeprefix("http://")[:-3]
        self.key("Accel+T")
        for letter in typed:
            self.type(letter)
        wait_until(lambda: self.bar()["text"].endswith("/p/forget"), timeout=5, what="completion")
        rows = self.bar()["results"]
        assert rows[0]["selected"] and rows[0]["url"] == gone, rows
        self.key("Shift+Delete")
        # The completed address goes with its row and does not come back.
        for _ in range(2):
            bar = self.bar()
            assert bar["open"] and bar["text"] == bar["query"] == typed, bar
            assert gone not in [r["url"] for r in bar["results"]], bar
            time.sleep(0.5)
        # Negative control: "Current Page" is not a history row.
        self.key("Escape")
        tab = self.page("remember")
        self.key("Accel+L")
        self.results(lambda r: r[0]["hint"] == "Current Page" and r[0]["selected"], "current page row")
        self.key("Shift+Delete")
        self.key("Escape")
        self.activate(self.root)
        self.call("tab.close", tab=tab)
        assert kept in [r["url"] for r in self.query("p/remember")]

    def check_connected_actions(self):
        self.page("actions")

        def run(text, action):
            rows = self.query(text)
            assert action in [r["action"] for r in rows], rows
            while next(r for r in self.bar()["results"] if r["selected"])["action"] != action:
                self.key("ArrowDown")
            self.key("Enter")

        side = self.state()["sidebar"]["side"]
        run("move sidebar", "tabs-right")
        wait_until(lambda: self.state()["sidebar"]["side"] != side, timeout=4, what="moved sidebar")
        run("move sidebar", "tabs-right")
        wait_until(lambda: self.state()["sidebar"]["side"] == side, timeout=4, what="sidebar back")
        run("new boost", "new-boost")
        wait_until(lambda: self.call("site_control.rendered", window=self.window, selector="#boost-editor"),
                   timeout=6, what="Boost editor")
        self.call("site_control.close", window=self.window)
        run("space routing", "space-routing")
        wait_until(lambda: (s := self.call("library.state", window=self.window))["open"] and
                   s["active_tab"] == "space-routing", timeout=6, what="Space Routing")
        self.call("library.toggle", window=self.window)
        # Negative control: an action that cannot run here is not a result.
        self.call("pref.set", name="library.enabled", value=False)
        assert "space-routing" not in [r["action"] for r in self.query("space routing")]

    def check_centered(self):
        # The visual harness records the first frame. This checks the last one.
        self.key("Accel+T")
        box = wait_until(lambda: self.rendered("""(bar => bar && bar.getAnimations().length === 0 &&
            (r => [r.x + r.width / 2, innerWidth / 2, r.y])(bar.getBoundingClientRect()))(
                document.querySelector('[data-open=urlbar]'))"""), timeout=4, what="settled bar")
        assert abs(box[0] - box[1]) <= 1 and box[2] >= 40, box
        self.key("Escape")

    def note(self):
        return self.rendered("(n => n && !n.hidden ? n.textContent : '')("
                             "document.querySelector('[data-open=urlbar-notification]'))")

    def check_explained(self):
        self.page("explained")
        self.query("explained")
        assert "About these results" in self.note(), self.note()
        assert "Got it" in self.note(), self.note()
        self.click_popup("[data-open=urlbar-notification-buttons] button:last-child")
        wait_until(lambda: not self.note(), timeout=4, what="message dismissed")
        assert self.bar()["open"] and self.bar()["query"] == "explained"
        # Negative control: the same results do not bring it back.
        self.query("explained")
        assert self.note() == ""
        self.key("Escape")

    def check_explained_settings(self):
        self.query("settings")
        assert "About these results" in self.note(), self.note()
        self.click_popup("[data-open=urlbar-notification-buttons] button:first-child")
        wait_until(lambda: (s := self.call("settings.state"))["open"] and s["pane"] == "search",
                   timeout=5, what="Search in Settings")
        wait_until(lambda: self.call("settings.rendered", selector="#search-results-info"),
                   timeout=5, what="results text in Settings")
        assert not self.bar()["open"], self.bar()
        self.call("settings.close")

    def check_notification(self):
        self.query("notification")
        self.call("urlbar.notify", window=self.window, title="Pin this tab?", description="Keep this page",
                  buttons=[{"label": "Pin", "action": "pin-tab"}])
        wait_until(lambda: "Pin this tab?" in self.note(), timeout=4, what="notification")
        self.click_popup("[data-open=urlbar-notification-buttons] button")
        wait_until(lambda: self.call("tab.get", tab=self.root)["kind"] == "pinned", timeout=4,
                   what="notification command")
        wait_until(lambda: self.rendered("document.querySelector('[data-open=urlbar-notification]').hidden"),
                   timeout=4, what="notification dismissed")
        self.type(" test")
        assert self.bar()["query"] == "notification test"

    def check_override(self):
        tab = self.page("switch")
        self.rename(tab, "Switchlabel")
        self.activate(self.root)
        for override in (False, True):
            self.call("pref.set", name="urlbar.enable_overrides", value=override)
            self.select(self.sidebar("switchlabel")[0])
            self.key("Shift+Enter")
            active = self.state()["content"]["tab"]
            assert active == (self.root if override else tab)
            self.browser.wait_for_load(active, expected_url=self.fixtures.url("p/switch"))
            self.activate(self.root)

    def check_private(self):
        self.page("privatetitle")
        self.activate(self.root)
        assert self.sidebar("page privatetitle") == []
        # A Private window cannot remember the first-time message.
        self.query("privatetitle")
        assert self.note() == ""

    def check_pinned(self):
        tab = self.page("pin")
        self.call("tab.set_kind", tab=tab, kind="pinned")
        self.call("pref.set", name="urlbar.open_pinned_in_new_tab", value=True)
        target = self.fixtures.url("p/destination").replace("fixture.test", "alt.test")
        self.key("Accel+L")
        self.type(target)
        self.key("Enter")
        new = self.state()["content"]["tab"]
        assert new != tab
        self.browser.wait_for_load(new, expected_url=target)
        assert self.call("tab.get", tab=tab)["url"] == self.fixtures.url("p/pin")


def main():
    flows = {key.removeprefix("check_"): fn for key, fn in vars(Flows).items() if key.startswith("check_")}
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--out-dir", type=Path, default=Path(".re/urlbar-flows"))
    parser.add_argument("flows", nargs="*", help=", ".join(flows))
    args = parser.parse_args()
    failed = False
    for name in args.flows or flows:
        flow = flows[name]
        fixtures = FixtureServer()
        browser = OpenBackend(
            args.open_binary, extra_args=["--headless", "--screen-info={3200x2000}"] +
            (["--incognito"] if name == "private" else []),
            fixture_origin=fixtures.origin, log_dir=args.out_dir / name,
        )
        try:
            browser.launch()
            flow(Flows(browser, fixtures))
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
