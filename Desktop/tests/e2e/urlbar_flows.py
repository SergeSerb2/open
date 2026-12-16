"""Exercise the real address bar through the Open Desktop automation socket.

Run urlbar_flows.py --open-binary /path/to/chrome [flow ...].
Each flow has a new profile and a loopback fixture server.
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
        assert self.rendered("""Array.from(document.querySelectorAll('[kind=folder] [data-open=urlbar-badge]'),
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
            self.key("Accel+L")
            self.type("` Space")
            assert self.bar()["search_mode"] == "spaces"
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
        self.key("Escape")
        self.key("Accel+L")
        self.type("` Meridian")
        bar = self.bar()
        assert bar["search_mode"] == "spaces" and bar["query"] == "Meridian", bar
        assert [r["space"] for r in bar["results"]] == [other]
        self.key("Enter")
        assert self.state()["active_space"] == other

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

    def check_options(self):
        self.call("space.create", window=self.window, name="Outpost")
        self.query("Outpost")
        shown = "document.querySelector('[data-open=urlbar-spaces]').checkVisibility()"
        assert not self.rendered(shown)
        assert self.rendered("!!document.querySelector('[data-open=urlbar][acrylic]')")
        self.key("Escape")
        self.call("pref.set", name="theme.acrylic_urlbar", value=False)
        self.call("pref.set", name="urlbar.hide_one_offs", value=False)
        self.query("Outpost")
        assert self.rendered(shown)
        assert not self.rendered("!!document.querySelector('[data-open=urlbar][acrylic]')")
        self.click_popup("[data-open=urlbar-spaces]")
        wait_until(lambda: self.bar()["search_mode"] == "spaces", timeout=4, what="Spaces shortcut")
        assert self.bar()["results"][0]["type"] == "space"
        self.key("Escape")
        self.call("pref.set", name="urlbar.shortcuts.spaces", value=False)
        self.query("` Outpost")
        assert not self.rendered(shown) and self.bar()["search_mode"] is None
        self.key("Escape")
        self.call("pref.set", name="urlbar.behavior", value="default")
        self.query("inline placement")
        assert not self.bar()["floating"]
        assert self.rendered("!!document.querySelector('[data-open=urlbar]:not([floating])')")
        self.key("Escape")
        self.call("pref.set", name="urlbar.behavior", value="float")
        self.call("input.click", window=self.window, target={"surface": "urlbar", "tab": self.root})
        wait_until(lambda: self.bar()["floating"], timeout=4, what="always float on click")

    def check_notification(self):
        self.query("notification")
        self.call("urlbar.notify", window=self.window, title="Pin this tab?", description="Keep this page",
                  buttons=[{"label": "Pin", "action": "pin-tab"}])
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

    def check_top_sites(self):
        tab = self.call("tab.open", window=self.window, url="chrome://new-tab-page/")["tab"]
        self.browser.wait_for_load(tab)
        url = self.fixtures.url("p/shortcut")

        def evaluate(expression):
            return self.call("page.eval", target={"tab": tab}, js=expression)

        tiles = "document.querySelector('ntp-app')?.shadowRoot?.querySelector('cr-most-visited')?.shadowRoot"
        wait_until(lambda: evaluate(f"{tiles}?.querySelector('#addShortcut')?.checkVisibility()"),
                   timeout=5, what="New Tab shortcut button")
        evaluate(f"{tiles}.querySelector('#addShortcut').click()")
        wait_until(lambda: evaluate(f"{tiles}?.querySelector('#dialogInputUrl')?.checkVisibility()"),
                   timeout=4, what="shortcut dialog")
        evaluate(f"""(() => {{
          const tiles = {tiles};
          for (const [selector, value] of [['#dialogInputName', 'Pinned shortcut'],
                                           ['#dialogInputUrl', {json.dumps(url)}]]) {{
            const input = tiles.querySelector(selector).shadowRoot.querySelector('input');
            input.value = value;
            input.dispatchEvent(new Event('input', {{bubbles: true, composed: true}}));
          }}
        }})()""")
        wait_until(lambda: evaluate(f"!!{tiles}.querySelector('.action-button:not([disabled])')"),
                   timeout=4, what="valid shortcut")
        evaluate(f"{tiles}.querySelector('.action-button').click()")
        wait_until(lambda: evaluate(f"!!{tiles}.querySelector('a[href={json.dumps(url)}]')"),
                   timeout=4, what="saved shortcut")
        self.activate(self.root)
        for pinned in (True, False, True):
            self.call("pref.set", name="urlbar.show_pinned", value=pinned)
            self.key("Accel+T")
            wait_until(lambda: self.bar()["complete"], timeout=4, what="Top Sites")
            rows = [r["url"] for r in self.bar()["results"] if r["type"] == "top-site"]
            assert rows.count(url) == int(pinned), rows
            self.key("Escape")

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
