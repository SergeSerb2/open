"""Run address bar and staged Split View flows on a real Open Desktop binary.

Each flow uses a fresh profile, loopback pages and the browser's automation socket.
"""

import argparse
import traceback
from pathlib import Path

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import wait_until
from scenarios.p0 import find_folder_in_tree, find_space, flatten_tree_tabs
from urlbar_flows import Flows as AddressFlows


class Flows(AddressFlows):
    check_top_sites = AddressFlows.check_top_sites
    check_stale_label = AddressFlows.check_stale

    def regions(self):
        return self.call("ui.layout", window=self.window)["regions"]

    def tabs(self):
        return sorted(t["id"] for t in flatten_tree_tabs(self.tree()))

    def focused(self, tab):
        def ready():
            state = self.state()
            return (state["content"]["tab"] == tab and not state["urlbar"]["open"]
                    and state["focus"] == {"area": "page", "tab": tab})

        wait_until(ready, timeout=5, what=f"page focus on {tab}")
        assert "empty_pane" not in self.regions()

    def results(self, text):
        def ready():
            state = self.state()
            bar = state["urlbar"]
            if not (bar["open"] and bar["complete"] and bar["query"] == text and bar["results"]):
                return None
            assert state["focus"]["area"] == "urlbar", state
            view = self.rendered("""({
              value: document.querySelector('[data-open=urlbar-input]')?.value,
              titles: Array.from(document.querySelectorAll('[data-open=urlbar-title]'), e => e.textContent)
            })""")
            if view == {"value": text, "titles": [r["title"] for r in bar["results"]]}:
                return bar["results"]

        return wait_until(ready, timeout=10, what=f"focused, rendered results for {text!r}")

    def stage(self, order, shortcut=False):
        before = self.tabs()
        original = self.state()
        if shortcut:
            self.key("Accel+Shift+8")
        else:
            self.call("command.run", window=self.window, action="new-empty-split-view")
        state = self.state()
        bar = state["urlbar"]
        assert bar["open"] and bar["newtab"] and bar["floating"] and bar["query"] == "", bar
        assert state["focus"]["area"] == "urlbar" and bar["split_index"] == order.index(None), state
        assert state["split"] == original["split"] and self.tabs() == before
        assert state["content"]["tab"] == order[order.index(None) - 1]
        self.selection(True)
        regions = self.regions()
        frames = [regions["empty_pane" if tab is None else f"pane:{tab}"] for tab in order]
        assert all(f["visible"] and f["width"] > 0 and f["height"] > 0 for f in frames), frames
        assert all(a["x"] + a["width"] <= b["x"] for a, b in zip(frames, frames[1:])), frames
        assert max(f["width"] for f in frames) - min(f["width"] for f in frames) <= 1, frames
        return bar["session"]

    def dismiss(self, session, expected):
        result = self.call("urlbar.dismiss", window=self.window, session=session)
        assert result == {"closed": expected}, result

    def committed(self, order, active):
        self.focused(active)
        split = self.state()["split"]
        assert split["layout"] == "vsep", split
        assert split["panes"] == [{"tab": t, "active": t == active} for t in order], split
        for i, tab in enumerate(order):
            assert self.call("tab.get", tab=tab)["split"] == {"id": split["id"], "index": i}
        regions = self.regions()
        visible = {k[5:] for k, v in regions.items() if k.startswith("pane:") and v["visible"]}
        assert visible == set(order), regions
        assert sorted(order, key=lambda t: regions[f"pane:{t}"]["x"]) == order

    def check_selection_blur(self):
        tab = self.page("selection")
        url = self.fixtures.url("p/selection")
        for layout in ("multiple", "single"):
            self.call("settings.open", pane="appearance")
            self.call("settings.select_layout", layout=layout)
            self.call("settings.close")
            self.call("input.click", window=self.window, target={"surface": "urlbar", "tab": tab})
            bar = self.bar()
            assert bar["open"] and not bar["floating"], bar
            self.key("Accel+A")
            self.key("ArrowRight")
            self.key("Shift+ArrowLeft")
            partial = self.bar()
            assert 0 < partial["selection_start"] < partial["selection_end"], partial
            assert partial["query"][partial["selection_start"]:partial["selection_end"]] == "n", partial
            if layout == "multiple":
                assert partial["query"] == url, partial
            self.key("Accel+L")
            bar = self.bar()
            assert bar["floating"] and bar["query"] == url, bar
            assert (bar["selection_start"], bar["selection_end"]) == (0, len(url)), bar
            self.type("keep this draft")
            self.results("keep this draft")
            self.call("input.click", window=self.window,
                      target={"surface": "page", "tab": tab, "selector": "#draft"})
            wait_until(lambda: not self.bar()["open"], timeout=5, what=f"{layout} blur")
            expected = "keep this draft" if layout == "multiple" else url.removeprefix("http://")
            assert self.bar()["query"] == expected, self.bar()

    def check_search(self):
        label = "Quarterly Marigold Summary"
        tab = self.page("local")
        self.rename(tab, label)
        assert not self.sidebar("marigold quarterly")
        self.key("Escape")
        parent = self.folder("Ledger", self.page("parent"))
        child = self.folder("Ledger invoices", self.page("child"), parent)
        peer = self.call("space.create", window=self.window, name="Remote")["space"]
        self.call("space.activate", window=self.window, space=peer)
        self.rename(self.page("elsewhere"), label)
        remote = self.folder("Ledger invoices backlog", self.page("backlog"))
        self.activate(self.root)
        for folder in (child, parent):
            self.call("folder.set_collapsed", folder=folder, collapsed=True)
            assert find_folder_in_tree(self.tree(), folder)["collapsed"]
        assert not self.sidebar("marigold missing")
        matches = self.sidebar("SUMMARY  mari quart")
        assert [(r["tab"], r["title"]) for r in matches] == [(tab, label)], matches
        self.select(matches[0])
        self.key("Enter")
        self.focused(tab)
        rows = self.query("ledger")
        folders = [r for r in rows if r["folder"]]
        home = find_space(self.tree(), self.space)["name"]
        assert rows[0]["selected"] and rows[1] == folders[0], rows
        assert [(r["folder"], r["path"]) for r in folders] == [
            (parent, f"{home} / Ledger"), (child, f"{home} / Ledger / Ledger invoices"),
            (remote, "Remote / Ledger invoices backlog"),
        ], rows
        assert self.rendered("""Array.from(document.querySelectorAll('[kind=folder] [data-open=urlbar-badge]'),
            e => e.textContent)""") == [r["path"] for r in folders]
        self.select(folders[1])
        self.key("Enter")
        self.focused(tab)
        assert all(not find_folder_in_tree(self.tree(), f)["collapsed"] for f in (parent, child))
        selector = f'[data-open=folder][data-id="{child}"] > [aria-expanded=true]'
        wait_until(lambda: self.call("page.eval", target={"surface": "sidebar", "window": self.window},
                   js=f"!!document.querySelector('{selector}')?.checkVisibility()"),
                   timeout=5, what="revealed nested Folder")

    def check_actions(self):
        current = self.page("stay")
        self.call("tab.close", tab=self.page("closed"))
        self.activate(current)
        self.key("Accel+T")
        self.key("Tab")
        actions = [r for r in self.results("") if r["action"]]
        assert len(actions) > 5 and any(r["title"] == "Reopen Closed Tab" for r in actions), actions
        for action in actions:
            rows = self.query(action["title"])
            assert any(r["action"] == action["action"] for r in rows[:2]), (action, rows)
        rows = self.query("Close Tab")
        matches = [r for r in rows if r["action"]]
        assert matches[0] == rows[1] and matches[0]["action"] == "close-tab", rows
        assert any(r["title"] == "Reopen Closed Tab" for r in matches[1:]), matches
        self.select(matches[0])
        self.key("Enter")
        self.focused(self.root)
        assert self.tabs() == [self.root]

    def check_spaces(self):
        space = self.call("space.create", window=self.window, name="Meridian")["space"]
        self.folder("Meridian", self.page("named"))
        self.call("pref.set", name="urlbar.hide_one_offs", value=False)
        shown = "document.querySelector('[data-open=urlbar-spaces]').checkVisibility()"
        for enabled in (False, True):
            self.call("pref.set", name="urlbar.shortcuts.spaces", value=enabled)
            self.query("Meridian")
            assert self.rendered(shown) == enabled
            if enabled:
                self.click_popup("[data-open=urlbar-spaces]")
                wait_until(lambda: self.bar()["search_mode"] == "spaces", what="Space shortcut")
                assert [r["space"] for r in self.results("Meridian")] == [space]
            self.key("Escape")
        self.key("Accel+L")
        self.type("` Meridian")
        assert [r["space"] for r in self.results("Meridian")] == [space]
        assert self.bar()["search_mode"] == "spaces"
        self.key("Enter")
        assert self.state()["active_space"] == space and not self.bar()["open"]

    def check_cancel(self):
        original = self.regions()[f"pane:{self.root}"]
        self.key("Accel+T")
        self.type("old draft")
        old = self.bar()["session"]
        session = self.stage([self.root, None], shortcut=True)
        assert session != old
        self.type("keep focus")
        self.dismiss(old, False)
        self.expect_error("rejected", "command.run", window=self.window, action="new-empty-split-view")
        self.type(" here")
        self.results("keep focus here")
        assert self.bar()["session"] == session
        self.key("Escape")
        self.focused(self.root)
        self.selection(False)
        assert self.tabs() == [self.root] and self.state()["split"] is None
        assert self.regions()[f"pane:{self.root}"] == original
        retry = self.stage([self.root, None])
        assert retry != session
        self.dismiss(session, False)
        self.dismiss(retry, True)
        self.focused(self.root)
        self.key("Accel+T")
        assert self.bar()["query"] == ""
        self.dismiss(retry, False)
        self.type("new owner")
        self.results("new owner")

    def check_accept(self):
        chosen = self.page("chosen")
        self.rename(chosen, "Marigold Journal")
        self.activate(self.root)
        self.key("Accel+T")
        previous = self.bar()["session"]
        cancelled = self.stage([self.root, None], shortcut=True)
        self.key("Escape")
        self.focused(self.root)
        self.stage([self.root, None])
        self.dismiss(previous, False)
        self.dismiss(cancelled, False)
        self.type("journal mari")
        rows = [r for r in self.results("journal mari") if r["tab"]]
        assert [r["tab"] for r in rows] == [chosen], rows
        self.select(rows[0])
        self.key("Enter")
        self.committed([self.root, chosen], chosen)
        assert self.tabs() == sorted([self.root, chosen])

    def check_close(self):
        candidate = self.page("candidate")
        self.rename(candidate, "Vanishing Journal")
        self.activate(self.root)
        self.stage([self.root, None])
        self.type("vanishing")
        self.select(next(r for r in self.results("vanishing") if r["tab"] == candidate))
        self.call("tab.close", tab=candidate)
        self.key("Enter")
        if self.bar()["open"]:
            assert not any(r["selected"] for r in self.bar()["results"])
            self.key("Escape")
        self.focused(self.root)
        assert self.tabs() == [self.root] and self.state()["split"] is None
        sibling = self.page("sibling")
        self.call("split.create", tabs=[self.root, sibling], layout="vsep")
        self.activate(self.root)
        self.stage([self.root, None, sibling])
        self.call("tab.close", tab=sibling)
        self.focused(self.root)
        assert self.tabs() == [self.root] and self.state()["split"] is None

    def check_insert(self):
        second = self.page("second")
        self.call("split.create", tabs=[self.root, second], layout="vsep")
        self.activate(self.root)
        original = self.state()["split"]
        self.stage([self.root, None, second])
        self.key("Escape")
        self.committed([self.root, second], self.root)
        assert self.state()["split"] == original
        self.stage([self.root, None, second])
        url = self.fixtures.url("p/picked")
        self.type(url)
        first = self.results(url)[0]
        assert first["selected"] and first["url"] == url, first
        self.click_popup("[data-open=urlbar-row][selected]")
        wait_until(lambda: not self.bar()["open"], timeout=5, what="URL accepted")
        picked = self.state()["content"]["tab"]
        assert picked not in (self.root, second)
        self.browser.wait_for_load(picked, expected_url=url)
        self.committed([self.root, picked, second], picked)
        assert self.tabs() == sorted([self.root, picked, second])

    def check_switch(self):
        other = self.page("other")
        self.activate(self.root)
        rows = self.query("New Split View")
        old = self.bar()["session"]
        self.select(next(r for r in rows if r["action"] == "new-split-view"))
        self.key("Enter")
        assert self.bar()["split_index"] == 1 and self.regions()["empty_pane"]["visible"]
        self.dismiss(old, False)
        self.type("other")
        self.results("other")
        self.activate(other)
        self.focused(other)
        assert self.tabs() == sorted([self.root, other])
        assert self.call("tab.get", tab=self.root)["split"] is None
        self.stage([other, None])
        self.key("Accel+L")
        assert self.bar()["query"] == self.fixtures.url("p/other") and "empty_pane" not in self.regions()
        self.key("Escape")
        self.focused(other)
        panes = [other, self.root, self.page("third"), self.page("fourth")]
        self.call("split.create", tabs=panes, layout="vsep")
        self.activate(other)
        self.expect_error("rejected", "command.run", window=self.window, action="new-empty-split-view")
        assert any(t["kind"] == "split-limit" for t in self.state()["toasts"])
        self.committed(panes, other)
        assert self.tabs() == sorted(panes)


def main():
    flows = {key.removeprefix("check_"): fn for key, fn in vars(Flows).items() if key.startswith("check_")}
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--out-dir", type=Path, default=Path(".re/split-search-flows"))
    parser.add_argument("flows", nargs="*", help=", ".join(flows))
    args = parser.parse_args()
    if not args.open_binary.is_file():
        parser.error(f"missing Open Desktop binary {args.open_binary}")
    if unknown := set(args.flows) - flows.keys():
        parser.error(f"unknown flows {sorted(unknown)}")
    failed = False
    for name in args.flows or flows:
        fixtures = FixtureServer()
        browser = OpenBackend(args.open_binary, extra_args=["--headless", "--screen-info={3200x2000}"],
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
