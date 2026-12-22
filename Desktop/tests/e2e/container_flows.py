"""Run container_flows.py --open-binary /path/to/chrome [flow ...] on a real build."""

import argparse
import json
import sys
import traceback
import uuid
from pathlib import Path

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import wait_until
from scenarios.p0 import bootstrap_start, flatten_tree_tabs, wait_durable
from scenarios.p1 import set_click, set_element


class Flows:
    def __init__(self, browser: OpenBackend, fixtures: FixtureServer):
        self.browser = browser
        self.call = browser.call
        self.fixtures = fixtures
        self.window, self.space, self.root = bootstrap_start(browser, fixtures)

    def page(self, container, name, window=None):
        url = self.fixtures.url(f"p/{name}")
        tab = self.call("tab.open", window=window or self.window, url=url,
                        container=container, foreground=False)["tab"]
        assert self.browser.wait_for_load(tab, expected_url=url)["container"] == container
        return tab

    def click(self, selector):
        set_click(self.browser, self.window, selector)

    def prompt(self, impact, *, changed=False):
        def matches():
            message = self.call("settings.rendered", selector="#container-delete-msg")
            return (message and impact in message["text"]
                    and ("tabs changed" in message["text"]) == changed)

        wait_until(matches, timeout=6, what=f"delete prompt for {impact}, changed={changed}")
        assert not set_element(self.browser, "#container-delete-confirm")["disabled"]

    def deleted(self, selector):
        wait_until(lambda: self.call("settings.rendered", selector=selector) is None
                   and self.call("settings.rendered", selector="#container-delete-dialog") is None,
                   timeout=6, what="Container removed")
        assert self.call("settings.state")["pane"] == "containers"

    def check_membership(self):
        jar = self.call("container.create", name="Shared")["container"]
        row = f'.container-row[data-container-id="{jar}"]'
        peer = self.call("window.new", synced=False)["window"]
        first = self.page(jar, "first")
        old = self.page(jar, "peer", peer)
        self.call("settings.open", pane="containers")
        self.click(row + " .container-delete")
        self.prompt("2 open tabs")

        # Same count, URL and window, different tab identity.
        self.call("tab.close", tab=old)
        new = self.page(jar, "peer", peer)
        assert old != new
        self.click("#container-delete-confirm")
        self.prompt("2 open tabs", changed=True)
        for tab in (first, new):
            assert self.call("tab.get", tab=tab)["container"] == jar

        extra = self.page(jar, "extra", peer)
        self.click("#container-delete-confirm")
        self.prompt("3 open tabs", changed=True)
        self.click("#container-delete-cancel")
        for tab in (first, new, extra):
            assert self.call("tab.get", tab=tab)["container"] == jar
        self.click(row + " .container-delete")
        self.prompt("3 open tabs")
        self.click("#container-delete-confirm")
        self.deleted(row)
        # An empty Space shows the start page without a tab row (spec/start.md).
        for window, expected in ((self.window, [self.root]), (peer, [])):
            tabs = flatten_tree_tabs(self.call("sidebar.tree", window=window))
            assert [t["id"] for t in tabs] == expected, tabs
        assert self.call("ui.state", window=peer)["start_page"]["line"]
        self.browser.wait_for_load(self.root, expected_url=self.fixtures.url("p/start"))

    def mark(self, tab, value):
        assert self.call("page.eval", target={"tab": tab},
                         js=f"localStorage.jar = sessionStorage.jar = '{value}'") == value

    def storage(self, tab):
        return self.call("page.eval", target={"tab": tab},
                         js="[localStorage.getItem('jar'), sessionStorage.getItem('jar')]")

    def check_restore(self):
        jar = self.call("container.create", name="Retired")["container"]
        row = f'.container-row[data-container-id="{jar}"]'
        tab = self.page(jar, "initial")
        self.call("settings.open", pane="containers")
        self.click(row + " .container-delete")
        self.prompt("1 open tab")
        self.call("tab.close", tab=tab)
        self.click("#container-delete-confirm")
        self.prompt("No tabs will close", changed=True)
        # Restore the historical entry created by deletion itself.
        victim = self.page(jar, "retired")
        self.mark(self.root, "default")
        self.mark(victim, "retired")
        assert self.storage(victim) == ["retired", "retired"]
        self.click("#container-delete-confirm")
        self.prompt("1 open tab", changed=True)
        self.click("#container-delete-confirm")
        self.deleted(row)
        self.call("settings.close")

        url = self.fixtures.url("p/retired")
        self.call("library.toggle", window=self.window, tab="history")
        wait_until(lambda: any(item["url"] == url for item in self.call(
            "library.history_items", window=self.window, closed_tabs=True)), what="closed tab in Library")
        restored = self.call("library.history_restore", window=self.window, url=url)["tab"]
        assert self.browser.wait_for_load(restored, expected_url=url)["container"] == ""
        assert self.storage(restored) == ["default", None]

    def check_restart(self):
        # Keep a real session whose Container no longer exists in the profile.
        jar = self.call("container.create", name="Lost")["container"]
        lost = self.call("space.create", window=self.window, name="Lost", container=jar)["space"]
        work = str(uuid.uuid4())
        result = self.call("device_sync.apply", records=[{
            "id": work, "cleartext": {"kind": "space", "data": {
                "uuid": work, "name": "Work", "containerGuid": "builtin-2",
            }},
        }])
        assert result["failed"] == [], result
        stale = self.page(jar, "lost")
        valid = self.page("builtin-2", "work")
        self.mark(self.root, "default")
        self.mark(stale, "lost")
        self.mark(valid, "work")
        wait_durable(self.browser, [self.root, stale, valid])
        self.browser.quit()
        prefs = self.browser.profile_dir / "Default" / "Preferences"
        data = json.loads(prefs.read_text())
        removed = data["open"]["containers"].pop(jar)
        assert removed == "Lost"
        prefs.write_text(json.dumps(data))
        self.browser.relaunch()
        window = self.call("window.list")[0]["id"]
        spaces = {s["id"]: s["container"] for s in self.call("sidebar.tree", window=window)["spaces"]}
        assert spaces[lost] == "" and spaces[work] == "builtin-2", spaces
        for tab, name, container in ((stale, "lost", ""), (valid, "work", "builtin-2")):
            self.call("tab.activate", window=window, tab=tab)
            info = self.browser.wait_for_load(tab, expected_url=self.fixtures.url(f"p/{name}"))
            assert info["container"] == container, info
        assert self.storage(stale) == ["default", None]
        assert self.storage(valid) == ["work", "work"]

    def check_sync(self):
        self.call("settings.open", pane="general")
        self.click("#general-sync-btn")
        text = set_element(self.browser, "#sync-dialog")["text"]
        assert "only to device sync" in text and "does not affect Window sync" in text, text
        toggle = "#sync-normal-tabs-toggle"
        assert not set_element(self.browser, toggle)["checked"]
        for enabled in (True, False):
            self.click(toggle)
            wait_until(lambda: set_element(self.browser, toggle)["checked"] == enabled,
                       what=f"device sync normal tabs set to {enabled}")
            records = {item["id"] for item in self.call("device_sync.project")["records"]}
            assert self.space in records and (self.root in records) == enabled, records
            description = set_element(self.browser, "#general-sync-desc")["text"].lower()
            assert "device sync" in description and "syncing" not in description, description


def main():
    flows = {key.removeprefix("check_"): fn for key, fn in vars(Flows).items() if key.startswith("check_")}
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--out-dir", type=Path, default=Path(".re/container-flows"))
    parser.add_argument("flows", nargs="*", help=", ".join(flows))
    args = parser.parse_args()
    failed = False
    for name in args.flows or flows:
        fixtures = FixtureServer()
        flags = ["--headless", "--screen-info={3200x2000}"]
        if sys.platform == "darwin":
            # Keep Settings painting while the peer window covers it.
            flags.append("--disable-backgrounding-occluded-windows")
        browser = OpenBackend(args.open_binary, extra_args=flags,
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
