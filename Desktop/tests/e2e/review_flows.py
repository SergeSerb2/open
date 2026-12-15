"""Headless macOS socket regressions for Glance, split view, folders and extensions.

Run with review_flows.py --open-binary /path/to/Chromium [flow ...].
Each flow owns a fresh temporary profile and loopback fixture server.
Request store_cancel explicitly to include the networked store prompt.
"""

import argparse
import json
import traceback
import uuid
from pathlib import Path

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import PINNED_EXTENSION, ProtocolError, wait_until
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
        # Typed tabs enter at the start of the normal section. Glance stays
        # out of the sidebar, and quitting must preserve the visible order.
        before = flatten_tree_tabs(self.call("sidebar.tree", window=self.window))
        assert [t["id"] for t in before] == [parent, self.root], before
        self.restart()
        restored = flatten_tree_tabs(self.call("sidebar.tree", window=self.window))
        assert [t["id"] for t in restored] == [t["id"] for t in before], restored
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

    def check_folder_transfer(self):
        a, b = self.page("one"), self.page("two")
        peer = self.call("window.new", synced=True)["window"]
        folder = self.call("folder.create", tabs=[a, b], name="Together")["folder"]
        self.call("split.create", tabs=[a, b], layout="vsep")
        for target in (peer, self.window):
            self.call("tab.activate", tab=a, window=target)
            tree = self.call("sidebar.tree", window=target)
            group = find_folder_in_tree(tree, folder)
            assert group["name"] == "Together"
            assert [t["id"] for t in group["children"][0]["tabs"]] == [a, b]
            for tab in (a, b):
                info = self.call("tab.get", tab=tab, window=target)
                assert info["live_in_window"] == target and info["folder"] == folder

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
        preview_id = self.call("tab.get", tab=child)["chrome_tab_id"]
        for request in ({"q": "pin", "pinned": True}, {"q": "move", "index": 0}):
            try:
                self.fixtures.ext_query({**request, "id": preview_id})
            except RuntimeError as exc:
                assert "attached Glance preview" in str(exc), exc
            else:
                raise AssertionError(f"extension modified a preview: {request}")
        assert child not in [t["id"] for t in flatten_tree_tabs(self.call("sidebar.tree", window=self.window))]
        chrome_id = self.call("tab.get", tab=self.root)["chrome_tab_id"]
        self.fixtures.ext_query({"q": "activate", "id": chrome_id})
        assert self.state()["content"]["tab"] == child
        self.fixtures.ext_query({"q": "remove", "id": chrome_id})
        self.expect_error("no_such_tab", "tab.get", tab=child)
        assert self.state()["content"]["tab"] == other

    def check_extension_moves(self):
        query = self.fixtures.ext_query
        directory = self.fixtures.prepare_test_extension()
        extension = self.call("extensions.load_unpacked", path=str(directory))["id"]
        self.fixtures.wait_for_ext()
        self.expect_error("rejected", "extensions.open_popup", window=self.window, id=extension)
        self.call("tab.set_kind", tab=self.root, kind="essential")
        a, pin = self.page("a"), self.page("pin")
        self.call("tab.set_kind", tab=pin, kind="pinned")
        other = self.call("space.create", window=self.window, name="Other")["space"]
        self.call("space.activate", window=self.window, space=other)
        b, pin2 = self.page("b"), self.page("pin2")
        self.call("tab.set_kind", tab=pin2, kind="pinned")

        def cid(tab):
            return self.call("tab.get", tab=tab)["chrome_tab_id"]

        def order():
            tree = flatten_tree_tabs(self.call("sidebar.tree", window=self.window))
            tabs = query({"q": "tabs"})
            assert [t["id"] for t in tabs] == [t["chrome_tab_id"] for t in tree], (tabs, tree)
            assert [t["index"] for t in tabs] == list(range(len(tree)))
            return [t["id"] for t in tree]

        for tab, index, space in ((b, 0, self.space), (a, 2, other), (pin, -1, other)):
            moved = query({"q": "move", "id": cid(tab), "index": index})
            assert self.call("tab.get", tab=tab)["space"] == space
            assert order()[moved["index"]] == tab
        assert order()[:3] == [self.root, pin2, pin]
        for tab, pinned in ((b, True), (pin2, False)):
            query({"q": "events"})
            changed = query({"q": "pin", "id": cid(tab), "pinned": pinned})
            assert changed["pinned"] == pinned
            assert order()[changed["index"]] == tab
            events = self.fixtures.wait_for_ext_events(2)
            assert sorted(e["type"] for e in events) == ["onMoved", "onUpdated"], events
            assert all(e["tabId"] == changed["id"] for e in events), events

    def check_popup(self):
        directory = self.fixtures.prepare_test_extension()
        manifest = directory / "manifest.json"
        spec = json.loads(manifest.read_text())
        spec["action"] = {"default_popup": "one.html"}
        manifest.write_text(json.dumps(spec))
        for name in ("one", "two"):
            (directory / f"{name}.html").write_text(f"<!doctype html><title>{name}</title>{name}")
        extension = self.call("extensions.load_unpacked", path=str(directory))["id"]
        self.fixtures.wait_for_ext()
        self.expect_error("no_such_extension", "extensions.open_popup", window=self.window, id="a" * 32)
        popup = self.call("extensions.open_popup", window=self.window, id=extension)
        for value in ("NaN", "Infinity", "-0", "42n"):
            self.expect_error("rejected", "page.eval", target=popup, js=f"return {value}")
        assert self.call("page.eval", target=popup, js="return null") is None
        self.call("page.eval", target=popup, js="setTimeout(() => location.href = 'two.html', 50)")
        wait_until(
            lambda: self.call("page.eval", target=popup, js="return document.title") == "two",
            timeout=5,
            what="same popup after navigation",
        )

    def check_store_cancel(self):
        extension = PINNED_EXTENSION["chrome_store_id"]
        prompt = self.call("extensions.install_from_store", id=extension)["dialog"]
        dialogs = self.call("dialog.list", window=self.window)
        assert [(d["id"], d["kind"]) for d in dialogs] == [(prompt, "extension-install")], dialogs
        self.expect_error("invalid_args", "dialog.respond", dialog=prompt, button="other")
        self.call("dialog.respond", dialog=prompt, button="cancel")
        self.expect_error("no_such_dialog", "dialog.respond", dialog=prompt, button="accept")
        assert self.call("dialog.list") == []
        assert extension not in [item["id"] for item in self.call("extensions.list")]


def main():
    flows = {key.removeprefix("check_"): fn for key, fn in vars(Flows).items() if key.startswith("check_")}
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--out-dir", type=Path, default=Path(".re/review-flows"))
    parser.add_argument("flows", nargs="*", help=", ".join(flows))
    args = parser.parse_args()
    failed = False
    for name in args.flows or [key for key in flows if key != "store_cancel"]:
        flow = flows[name]
        fixtures = FixtureServer()
        flags = ["--headless", "--screen-info={3200x2000}"]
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
