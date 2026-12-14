"""Headless macOS socket regressions for Glance, split view and folders.

Run with review_flows.py --open-binary /path/to/Chromium [flow ...].
Each flow owns a fresh temporary profile and loopback fixture server.
"""

import argparse
import json
import traceback
import uuid
from pathlib import Path

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import ProtocolError, wait_until
from scenarios.p0 import bootstrap_start, find_folder_in_tree, flatten_tree_tabs, wait_durable


class Flows:
    def __init__(self, browser: OpenBackend, fixtures: FixtureServer):
        self.browser = browser
        self.fixtures = fixtures
        self.call = browser.call
        self.window, self.space, self.root = bootstrap_start(browser, fixtures)

    def expect_error(self, code, cmd, **args):
        try:
            self.call(cmd, **args)
        except ProtocolError as exc:
            assert exc.code == code, exc
        else:
            raise AssertionError(f"{cmd} accepted {args}")

    def page(self, name, foreground=True):
        url = self.fixtures.url(f"p/{name}")
        tab = self.call("tab.open", window=self.window, url=url, foreground=foreground)["tab"]
        self.browser.wait_for_load(tab, expected_url=url)
        return tab

    def state(self):
        return self.call("ui.state", window=self.window)

    def activate(self, tab):
        self.call("tab.activate", window=self.window, tab=tab)

    def preview(self, parent):
        self.activate(parent)
        self.call(
            "input.click",
            window=self.window,
            target={"surface": "page", "tab": parent, "selector": "#g"},
            modifiers=["Shift"],
        )
        shown = wait_until(lambda: self.state()["glance"], timeout=4, what="Glance opened")
        assert shown["parent"] == parent
        child = shown["tab"]
        self.browser.wait_for_load(child, expected_url=self.fixtures.url("p/glance-target"))
        return child

    def restart(self):
        self.browser.quit()
        self.browser.relaunch()
        self.window = self.call("window.list")[0]["id"]

    def check_input(self):
        for name in ("glance.activation_modifiers", "missing.preference"):
            self.expect_error("invalid_args", "pref.set", name=name, value="bogus")
        for i in range(4):
            tab = self.call(
                "tab.open", window=self.window, url=self.fixtures.url(f"p/new{i}"), foreground=False
            )["tab"]
            target = {"surface": "sidebar", "tab": tab}
            self.call("input.click", window=self.window, target=target)
            assert self.state()["content"]["tab"] == tab
        self.expect_error("not_implemented", "input.click", window=self.window, target=target, button="right")
        assert self.state()["content"]["tab"] == tab

    def check_close(self):
        parent = self.page("parent")
        child = self.preview(parent)
        self.expect_error("rejected", "split.create", tabs=[self.root, child], layout="vsep")
        self.expect_error("rejected", "tab.set_kind", tab=child, kind="pinned")
        self.expect_error("rejected", "folder.create", tabs=[child], name="hidden")
        self.expect_error(
            "not_visible", "input.click", window=self.window, target={"surface": "sidebar", "tab": child}
        )
        self.activate(self.root)
        self.call("tab.close", tab=parent)
        self.expect_error("no_such_tab", "tab.get", tab=child)
        assert self.state()["content"]["tab"] == self.root
        child = self.preview(self.page("second"))
        self.call("tab.close", tab=self.state()["glance"]["parent"])
        self.expect_error("no_such_tab", "tab.get", tab=child)
        assert self.state()["glance"] is None

    def check_space(self):
        parent = self.page("move")
        child = self.preview(parent)
        other = self.call("space.create", window=self.window, name="Other")["space"]
        self.call("tab.move", tab=parent, space=other)
        assert self.call("tab.get", tab=child)["space"] == other
        self.call("space.activate", window=self.window, space=other)
        assert self.state()["glance"]["tab"] == child
        assert self.state()["focus"]["tab"] == child
        self.call("space.activate", window=self.window, space=self.space)
        self.call("tab.set_kind", tab=self.root, kind="essential")
        self.call("space.activate", window=self.window, space=other)
        essential_child = self.preview(self.root)
        assert self.state()["active_space"] == other
        assert self.call("tab.get", tab=essential_child)["space"] == other

    def check_escape(self):
        child = self.preview(self.root)
        self.call("page.eval", target={"tab": child}, js="document.querySelector('#draft').focus(); true")
        self.call("input.key", window=self.window, chord="Escape")
        wait_until(lambda: self.state()["glance"]["confirming"], timeout=3, what="Escape confirmation")
        self.call("input.key", window=self.window, chord="Escape")
        wait_until(lambda: not self.state()["glance"], timeout=3, what="Escape dismissal")
        assert self.state()["content"]["tab"] == self.root

    def check_quit(self):
        parent = self.page("persist")
        child = self.preview(parent)
        wait_durable(self.browser, [parent], timeout=10)
        self.restart()
        restored = flatten_tree_tabs(self.call("sidebar.tree", window=self.window))
        assert [t["id"] for t in restored] == [self.root, parent], restored
        self.expect_error("no_such_tab", "tab.get", tab=child)
        assert not self.state()["glance"]

    def check_switch(self):
        a, c, d, e, f, g = [self.page(str(i)) for i in range(6)]
        self.call("split.create", tabs=[a, c], layout="hsep")
        self.call("split.create", tabs=[d, e, f, g], layout="grid")
        self.activate(a)
        regions = self.call("ui.layout", window=self.window)["regions"]
        assert {k[5:] for k, v in regions.items() if k.startswith("pane:") and v["visible"]} == {a, c}
        other = self.call("space.create", window=self.window, name="Other")["space"]
        self.call("space.activate", window=self.window, space=other)
        active = self.state()["content"]["tab"]
        for tab in (e, g):
            self.call("tab.close", tab=tab)
            assert self.state()["content"]["tab"] == active
        self.activate(d)
        assert self.state()["split"]["layout"] == "vsep", self.state()["split"]
        self.activate(a)
        wait_durable(self.browser, [a, c])
        self.restart()
        self.activate(a)
        assert self.state()["split"]["layout"] == "hsep", self.state()["split"]
        panes = self.call("ui.layout", window=self.window)["regions"]
        assert panes["pane:" + a]["y"] < panes["pane:" + c]["y"]

    def check_promote(self):
        other = self.page("other")
        self.call("split.create", tabs=[self.root, other], layout="vsep")
        child = self.preview(self.root)
        assert len(self.state()["split"]["panes"]) == 2
        self.call("command.run", window=self.window, action="glance-split")
        assert [p["tab"] for p in self.state()["split"]["panes"]] == [self.root, other, child]
        assert self.state()["glance"] is None

    def check_limit(self):
        panes = [self.root, self.page("b"), self.page("c"), self.page("d")]
        split = self.call("split.create", tabs=panes, layout="grid")["split"]
        child = self.preview(self.root)
        assert not self.state()["glance"]["parent_interactive"]
        self.expect_error("rejected", "command.run", window=self.window, action="glance-split")
        assert self.state()["glance"]["tab"] == child
        self.call("command.run", window=self.window, action="glance-expand")
        assert self.state()["glance"] is None
        assert self.state()["split"] is None
        assert self.state()["content"]["tab"] == child
        self.activate(self.root)
        assert self.state()["split"]["id"] == split
        assert [p["tab"] for p in self.state()["split"]["panes"]] == panes

    def check_peer(self):
        other = self.page("peer")
        self.call("split.create", tabs=[self.root, other], layout="vsep")
        peer = self.call("window.new", synced=True)["window"]
        added = self.call("space.create", window=peer, name="New")["space"]
        assert added in [s["id"] for s in self.call("sidebar.tree", window=self.window)["spaces"]]
        remote = self.call("tab.get", window=peer, tab=self.root)
        assert remote["window"] == peer and remote["live_in_window"] == self.window and (not remote["loaded"])
        self.call("tab.activate", window=peer, tab=self.root)
        assert self.call("tab.get", tab=self.root, window=self.window)["live_in_window"] == peer
        self.call("window.close", window=peer)
        wait_until(lambda: len(self.call("window.list")) == 1, timeout=5, what="peer closed")
        assert self.call("tab.get", tab=self.root, window=self.window)["live_in_window"] == self.window
        assert len(flatten_tree_tabs(self.call("sidebar.tree", window=self.window))) == 3

    def check_type(self):
        self.activate(self.root)
        for text in ("", "no target"):
            self.expect_error("not_visible", "input.type", window=self.window, text=text)
        self.call(
            "input.click",
            window=self.window,
            target={"surface": "page", "tab": self.root, "selector": "#draft"},
        )
        wait_until(
            lambda: (
                self.call("page.eval", target={"tab": self.root}, js="document.activeElement.id") == "draft"
            ),
            timeout=3,
            what="editable focus",
        )
        self.call("input.type", window=self.window, text="Socket text")
        assert (
            self.call("page.eval", target={"tab": self.root}, js="document.querySelector('#draft').value")
            == "Socket text"
        )
        shortcuts = {item["action"]: item["chords"] for item in self.call("shortcuts.list")}
        assert shortcuts["glance-split"] == []

    def check_folders(self):
        first, second = (self.page("one"), self.page("two"))
        self.activate(self.root)
        folder = self.call("folder.create", tabs=[first], name="  Work  ")["folder"]
        nested = self.call("folder.create", tabs=[second], name="  ", parent=folder)["folder"]
        tree = self.call("sidebar.tree", window=self.window)
        assert find_folder_in_tree(tree, folder)["name"] == "Work"
        assert find_folder_in_tree(tree, nested)["name"] == "Subfolder"
        for i in range(4):
            self.call("folder.set_collapsed", folder=folder, collapsed=True)
            self.call("folder.set_collapsed", folder=folder, collapsed=False)
            self.call("input.click", window=self.window, target={"surface": "sidebar", "tab": second})
            assert self.state()["content"]["tab"] == second
            self.activate(self.root)
        self.call("folder.set_collapsed", folder=folder, collapsed=True)
        wait_durable(self.browser, [first, second], timeout=10)
        self.browser.kill()
        self.browser.relaunch()
        self.window = self.call("window.list")[0]["id"]
        tree = self.call("sidebar.tree", window=self.window)
        assert find_folder_in_tree(tree, folder)["collapsed"]
        assert self.call("tab.get", tab=second)["folder"] == nested

    def check_invalid(self):
        first = self.page("folded")
        folder = self.call("folder.create", tabs=[first], name="Saved")["folder"]
        self.activate(self.root)
        wait_durable(self.browser, [first], timeout=10)
        self.browser.quit()
        prefs = self.browser.profile_dir / "Default" / "Preferences"
        data = json.loads(prefs.read_text())
        items = data["open"]["folders"][self.space]
        items[0]["parent"] = folder
        items.extend(
            [{}, {"id": str(uuid.uuid4()), "name": "Lost", "parent": str(uuid.uuid4()), "collapsed": False}]
        )
        prefs.write_text(json.dumps(data))
        self.browser.relaunch()
        assert self.call("tab.get", tab=first)["folder"] is None
        assert self.call("tab.get", tab=first)["kind"] == "pinned"

    def check_cycle(self):
        other = self.page("away")
        child = self.preview(self.root)
        self.call("input.key", window=self.window, chord="Ctrl+Tab")
        wait_until(lambda: self.state()["content"]["tab"] == other, timeout=3, what="Next real tab")
        self.call("input.key", window=self.window, chord="Ctrl+Tab")
        wait_until(lambda: self.state()["content"]["tab"] == child, timeout=3, what="Preview reactivated")
        self.activate(other)
        self.call("tab.close", tab=other)
        assert self.state()["content"]["tab"] == child

    def check_pinned(self):
        tab = self.page("folder-glance")
        folder = self.call("folder.create", tabs=[tab], name="Pair")["folder"]
        child = self.preview(tab)
        self.call("command.run", window=self.window, action="glance-split")
        assert self.call("tab.get", tab=child)["folder"] == folder
        assert [p["tab"] for p in self.state()["split"]["panes"]] == [tab, child]

    def check_extension(self):
        other = self.page("other")
        child = self.preview(self.root)
        self.activate(other)
        chrome_id = self.call("tab.get", tab=self.root)["chrome_tab_id"]
        self.fixtures.ext_query({"q": "activate", "id": chrome_id})
        assert self.state()["content"]["tab"] == child
        self.fixtures.ext_query({"q": "remove", "id": chrome_id})
        self.expect_error("no_such_tab", "tab.get", tab=child)
        assert self.state()["content"]["tab"] == other


def main():
    flows = {key.removeprefix("check_"): fn for key, fn in vars(Flows).items() if key.startswith("check_")}
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--out-dir", type=Path, default=Path(".re/review-flows"))
    parser.add_argument("flows", nargs="*", help=", ".join(flows))
    args = parser.parse_args()
    failed = False
    for name in args.flows or flows:
        flow = flows[name]
        fixtures = FixtureServer()
        flags = ["--headless"]
        if name == "extension":
            flags.append(f"--load-extension={fixtures.prepare_test_extension()}")
        browser = OpenBackend(
            args.open_binary, extra_args=flags, fixture_origin=fixtures.origin, log_dir=args.out_dir / name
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
