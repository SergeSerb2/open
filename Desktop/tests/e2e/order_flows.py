"""Exercise Library drag and drop, window sync and device sync on Open Desktop.

Run order_flows.py --open-binary /path/to/chrome [spaces folder peers].
"""

import argparse
import json
import traceback
from pathlib import Path

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import wait_until
from scenarios.p0 import bootstrap_start, find_folder_in_tree, find_space, flatten_tree_tabs
from scenarios.p1 import active_tab_id, lib_element, panel_read


class Orders:
    def __init__(self, browser, fixtures):
        self.browser = browser
        self.call = browser.call
        self.fixtures = fixtures
        self.window, self.space, self.root = bootstrap_start(browser, fixtures)
        self.call("pref.set", name="device_sync.normal_tabs", value=True)
        self.peer = self.call("window.new", synced=True)["window"]
        self.remote = active_tab_id(browser, self.peer)
        url = fixtures.url("p/peer")
        self.call("tab.navigate", tab=self.remote, url=url)
        browser.wait_for_load(self.remote, expected_url=url)
        self.call("window.focus", window=self.window)

    def project(self):
        return {r["id"]: r["data"] for r in self.call("device_sync.project")["records"]}

    def apply(self, kind, key, **changes):
        data = {**self.project()[key], **changes}
        record = {"id": key, "cleartext": {"kind": kind, "data": data}}
        result = self.call("device_sync.apply", records=[record])
        assert result["failed"] == [], result

    def selection(self):
        return {w["id"]: (w["active_space"], w["active_tab"]) for w in self.call("window.list")}

    def open_library(self):
        self.selected = self.selection()
        tree = self.call("sidebar.tree", window=self.window)
        self.owners = {t["id"]: t["live_in_window"] for t in flatten_tree_tabs(tree)}
        assert self.owners[self.root] == self.window and self.owners[self.remote] == self.peer
        self.nonces = {tab: self.call("page.nonce.set", tab=tab)["nonce"] for tab in self.owners}
        self.call("library.toggle", window=self.window, tab="spaces")
        lib_element(self.browser, self.window, f'.space-card[data-space-id="{self.space}"]')

    def drag(self, source, target, *, before, spaces=False):
        # Exercise the real WebUI listeners, including their hit test and Mojo command.
        selector = '.space-card[data-space-id="{}"]' if spaces else '.space-tab-row[data-tab-id="{}"]'
        script = f"""(() => {{
          const src = document.querySelector({json.dumps(selector.format(source))});
          const dst = document.querySelector({json.dumps(selector.format(target))});
          if (!src?.checkVisibility() || !dst?.checkVisibility()) return false;
          const box = dst.getBoundingClientRect();
          const fraction = {0.25 if before else 0.75};
          const init = {{bubbles: true, cancelable: true, dataTransfer: new DataTransfer(),
                        clientX: box.left + box.width * fraction,
                        clientY: box.top + box.height * fraction}};
          src.dispatchEvent(new DragEvent('dragstart', init));
          dst.dispatchEvent(new DragEvent('dragover', init));
          const accepted = !dst.dispatchEvent(new DragEvent('drop', init));
          src.dispatchEvent(new DragEvent('dragend', init));
          return accepted;
        }})()"""
        assert panel_read(self.browser, self.window, "library", script), (source, target)

    def check(self, expected, *, folder=None, spaces=False):
        if spaces:
            selector = ".space-card"
            key, field = "layout", "spaces"
        elif folder:
            selector = f'.space-folder[data-folder-id="{folder}"] > .space-folder-children > *'
            key, field = folder, "children"
        else:
            selector = f'.space-card[data-space-id="{self.space}"] .space-card-body > .space-tab-row'
            key, field = self.space, "children"
        script = f"""Array.from(document.querySelectorAll({json.dumps(selector)}),
                          el => el.dataset.tabId || el.dataset.folderId || el.dataset.spaceId)"""
        wait_until(
            lambda: panel_read(self.browser, self.window, "library", script) == expected,
            timeout=6, what=f"Library {selector} order {expected}",
        )
        for window in (self.window, self.peer):
            tree = self.call("sidebar.tree", window=window)
            owners = {t["id"]: t["live_in_window"] for t in flatten_tree_tabs(tree)}
            assert owners == self.owners, (window, owners, self.owners)
            if spaces:
                actual = [s["id"] for s in tree["spaces"]]
            else:
                nodes = (find_folder_in_tree(tree, folder)["children"] if folder
                         else find_space(tree, self.space)["tabs"])
                actual = [n["id"] if n["type"] == "folder" else n["tab"]["id"] for n in nodes]
            assert actual == expected, (window, actual, expected)
        projected = self.project()[key][field]
        assert projected == expected, (projected, expected)
        assert self.selection() == self.selected, self.selection()
        for tab, nonce in self.nonces.items():
            assert self.call("page.nonce.get", tab=tab)["nonce"] == nonce

    def spaces(self):
        second, third = [
            self.call("space.create", window=self.window, name=name)["space"]
            for name in ("Second", "Third")
        ]
        self.apply("layout", "layout", spaces=[second, third, self.space])
        self.open_library()
        self.check([second, third, self.space], spaces=True)
        self.drag(third, second, before=True, spaces=True)
        expected = [third, second, self.space]
        self.check(expected, spaces=True)
        # An incoming children list supplies positions but no Space order.
        self.apply("space", self.space, children=[self.remote, self.root])
        assert self.project()[self.space]["children"] == [self.remote, self.root]
        self.check(expected, spaces=True)

    def folder(self):
        def page(name):
            url = self.fixtures.url(f"p/{name}")
            tab = self.call("tab.open", window=self.window, url=url, foreground=False)["tab"]
            self.browser.wait_for_load(tab, expected_url=url)
            return tab

        a, b, c = (page(name) for name in ("one", "two", "three"))
        folder = self.call("folder.create", tabs=[a, b, c], name="Work")["folder"]
        child = self.call("folder.create", tabs=[], name="Nested", parent=folder)["folder"]
        self.apply("folder", folder, children=[a, child, b, c])
        self.open_library()
        self.check([a, child, b, c], folder=folder)
        self.drag(c, a, before=True)
        self.check([c, a, child, b], folder=folder)
        self.drag(c, b, before=False)
        self.check([a, child, b, c], folder=folder)
        self.drag(self.remote, b, before=True)
        self.check([a, child, self.remote, b, c], folder=folder)
        self.drag(a, self.remote, before=False)
        self.check([child, self.remote, a, b, c], folder=folder)

    def peers(self):
        self.open_library()
        self.check([self.root, self.remote])
        self.drag(self.root, self.remote, before=False)
        self.check([self.remote, self.root])
        self.drag(self.root, self.remote, before=True)
        self.check([self.root, self.remote])


def main():
    flows = {"spaces": Orders.spaces, "folder": Orders.folder, "peers": Orders.peers}
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--out-dir", type=Path, default=Path(".re/order-flows"))
    parser.add_argument("flows", nargs="*", help=", ".join(flows))
    args = parser.parse_args()
    if not __debug__:
        parser.error("assertions must be enabled")
    failed = False
    for name in args.flows or flows:
        flow = flows[name]
        fixtures = FixtureServer()
        browser = OpenBackend(
            args.open_binary, fixture_origin=fixtures.origin, log_dir=args.out_dir / name,
            extra_args=["--headless", "--screen-info={3200x2000}"],
        )
        try:
            browser.launch()
            flow(Orders(browser, fixtures))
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
