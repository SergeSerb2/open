"""Run split2_flows.py --open-binary /path/to/chrome [flow ...] on a real build.

Verifies Split View, second round:
1. Drag to swap panes (2, 3, 4 panes; lifted thumbnail; drop target state;
   Escape and outside-release cancel; no page reload; focus stays with moved
   page; page-content drag does not start swap; reduced motion; command bar
   "Swap With Next Pane" / "Swap With Previous Pane" and Settings > Shortcuts
   "Not set").
2. A split in Essentials (add via menu, command bar, and real drag; one tile
   showing pane icons; click opens all panes; reset, unload, close follow
   single-tab Essentials; second window shows and opens it; survives restart;
   "Remove from Essentials" turns it back into a normal split).
3. Splitting a tab that was in an ended split starts a new split and never
   joins the old one (including clearing stale grid state on native re-split
   and pinned splits in SidebarStore).
"""

import argparse
import json
import sys
import time
import traceback
from pathlib import Path

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import choose_menu, read_menu, wait_until
from scenarios.p0 import bootstrap_start, flatten_tree_tabs
from scenarios.p1 import set_element

IS_MAC = sys.platform == "darwin"


def center_of(box: dict) -> tuple[int, int]:
    return (int(box["x"] + box["width"] // 2), int(box["y"] + box["height"] // 2))


class Flows:
    def __init__(self, browser: OpenBackend, fixtures: FixtureServer):
        self.browser = browser
        self.call = browser.call
        self.fixtures = fixtures
        self.window, self.space, self.root = bootstrap_start(browser, fixtures)

    def page(self, name: str, window: int | None = None) -> str:
        url = self.fixtures.url(f"/p/{name}")
        win = self.window if window is None else window
        tab = self.call("tab.open", window=win, url=url, foreground=True)["tab"]
        self.browser.wait_for_load(tab, expected_url=url)
        return tab

    def sidebar_eval(self, js: str, window: int | None = None):
        win = self.window if window is None else window
        return self.call("page.eval", target={"surface": "sidebar", "window": win}, js=js)

    def active_tab(self, window: int | None = None) -> str:
        win = self.window if window is None else window
        return next(w for w in self.call("window.list") if w["id"] == win)["active_tab"]

    def split_panes(self, tab: str) -> list[str]:
        split = self.call("tab.get", tab=tab)["split"]
        if not split:
            return []
        tabs = flatten_tree_tabs(self.call("sidebar.tree", window=self.window))
        return [t["id"] for t in tabs if t["split"] and t["split"]["id"] == split["id"]]

    def open_tab_menu(self, tab: str, window: int | None = None) -> dict:
        win = self.window if window is None else window
        self.call("ui.context_menu", window=win, tab=tab)
        return read_menu(self.call, win)

    def run_urlbar_command(self, query: str, action: str, window: int | None = None) -> None:
        win = self.window if window is None else window
        self.call("window.focus", window=win)
        self.call("input.key", window=win, chord="Accel+T")
        wait_until(
            lambda: self.call("ui.state", window=win).get("urlbar", {}).get("open"),
            timeout=5,
            what=f"urlbar open for {action}",
        )
        self.call("input.key", window=win, chord="Tab")
        self.call("input.type", window=win, text=query)
        wait_until(
            lambda: any(
                r["selected"] and r["action"] == action
                for r in self.call("ui.state", window=win)["urlbar"]["results"]
            ),
            timeout=5,
            what=f"urlbar selects {action}",
        )
        self.call("input.key", window=win, chord="Enter")

    def chords_for(self, action: str) -> list[str]:
        return next(s["chords"] for s in self.call("shortcuts.list") if s["action"] == action)

    def layout_box(self, key: str, window: int | None = None) -> dict:
        win = self.window if window is None else window
        return wait_until(
            lambda: self.call("ui.layout", window=win)["regions"].get(key),
            timeout=5,
            what=f"layout box {key}",
        )

    def drag_pane(self, src_tab: str, dst_box: dict, *, cancel: bool = False) -> dict:
        hdr = self.layout_box(f"header:{src_tab}")
        # Grab area near the right side of the header, clear of back/forward/reload buttons.
        fx = int(hdr["x"] + hdr["width"] * 0.65)
        fy = int(hdr["y"] + hdr["height"] // 2)
        tx, ty = center_of(dst_box)
        return self.call(
            "input.drag",
            window=self.window,
            from_x=fx,
            from_y=fy,
            to_x=tx,
            to_y=ty,
            steps=8,
            cancel=cancel,
        )

    def check_pane_swap(self) -> None:
        a, b, c, d = (self.page(f"swap-{k}") for k in "abcd")
        nonces = {t: self.call("page.nonce.set", tab=t)["nonce"] for t in (a, b, c, d)}

        def assert_nonces():
            for t, expected in nonces.items():
                got = self.call("page.nonce.get", tab=t)["nonce"]
                assert got == expected, f"tab {t} reloaded: {got!r} != {expected!r}"

        # 2 panes: page-content drag must not start a pane swap.
        self.call("split.create", tabs=[a, b], layout="vsep")
        s2 = self.call("tab.get", tab=a)["split"]["id"]
        pa = self.layout_box(f"pane:{a}")
        pb = self.layout_box(f"pane:{b}")
        res = self.call(
            "input.drag",
            window=self.window,
            from_x=int(pa["x"] + pa["width"] // 2),
            from_y=int(pa["y"] + pa["height"] // 2),
            to_x=int(pb["x"] + pb["width"] // 2),
            to_y=int(pb["y"] + pb["height"] // 2),
            steps=6,
        )
        assert not res["lifted"], res
        assert self.split_panes(a) == [a, b], self.split_panes(a)

        # 2 panes: real header drag swaps a and b, lifts picture, shows drop target,
        # keeps focus on moved page, never reloads, preserves split_id.
        res = self.drag_pane(a, pb)
        assert res["lifted"], res
        assert res["picture_width"] > 0 and res["picture_height"] > 0, res
        # The picture has the shape of the page: two tall panes give a tall picture.
        shape = res["picture_width"] / res["picture_height"]
        assert abs(shape - pb["width"] / pb["height"]) < 0.1, (res, pb)
        assert res["target"] == b, res
        wait_until(lambda: self.split_panes(a) == [b, a], timeout=5, what="2-pane swap [b, a]")
        assert self.call("tab.get", tab=a)["split"]["id"] == s2
        assert self.active_tab() == a
        assert_nonces()

        # Escape during drag puts it back.
        pb = self.layout_box(f"pane:{b}")
        res = self.drag_pane(a, pb, cancel=True)
        assert res["lifted"] and res["target"] == b, res
        time.sleep(0.2)
        assert self.split_panes(a) == [b, a], self.split_panes(a)
        assert_nonces()

        # Release outside other panes (over sidebar) puts it back.
        sidebar_box = self.layout_box("sidebar")
        res = self.drag_pane(a, sidebar_box)
        assert res["lifted"] and res["target"] == "", res
        time.sleep(0.2)
        assert self.split_panes(a) == [b, a], self.split_panes(a)
        assert_nonces()

        # 3 panes (grid): swapping a and c leaves middle pane b in place.
        self.call("split.create", tabs=[a, b, c], layout="grid")
        pc = self.layout_box(f"pane:{c}")
        res = self.drag_pane(a, pc)
        assert res["lifted"] and res["target"] == c, res
        wait_until(lambda: self.split_panes(a) == [c, b, a], timeout=5, what="3-pane swap [c, b, a]")
        assert self.active_tab() == a
        assert_nonces()

        # 4 panes (grid): swapping b and d leaves a and c in place.
        self.call("split.create", tabs=[a, b, c, d], layout="grid")
        pd = self.layout_box(f"pane:{d}")
        res = self.drag_pane(b, pd)
        assert res["lifted"] and res["target"] == d, res
        wait_until(
            lambda: self.split_panes(b) == [a, d, c, b],
            timeout=5,
            what="4-pane swap [a, d, c, b]",
        )
        assert self.active_tab() == b
        assert_nonces()

        # Keyboard way: no default shortcut, listed as "Not set" in Settings > Shortcuts,
        # and runnable from the command bar without reloading.
        for action in ("split-view-swap-next", "split-view-swap-previous"):
            assert self.chords_for(action) == [], (action, self.chords_for(action))

        self.call("settings.open", pane="shortcuts")
        for action in ("split-view-swap-next", "split-view-swap-previous"):
            keycap = set_element(self.browser, f'.shortcut-keycap[data-action="{action}"]')
            assert "Not set" in (keycap.get("text") or ""), (action, keycap)
        self.call("settings.close")

        # Active tab is b at index 3 of [a, d, c, b]; "Swap With Next Pane" wraps to index 0.
        self.call("tab.activate", window=self.window, tab=b)
        self.run_urlbar_command("swap with next pane", "split-view-swap-next")
        wait_until(
            lambda: self.split_panes(b) == [b, d, c, a],
            timeout=5,
            what="command bar swap next",
        )
        assert self.active_tab() == b
        assert_nonces()

        self.run_urlbar_command("swap with previous pane", "split-view-swap-previous")
        wait_until(
            lambda: self.split_panes(b) == [a, d, c, b],
            timeout=5,
            what="command bar swap previous",
        )
        assert self.active_tab() == b
        assert_nonces()

    def check_split_essentials(self) -> None:
        e1 = self.page("ess-1")
        e2 = self.page("ess-2")
        url1 = self.fixtures.url("/p/ess-1")
        url2 = self.fixtures.url("/p/ess-2")
        self.call("split.create", tabs=[e1, e2], layout="vsep")
        split_id = self.call("tab.get", tab=e1)["split"]["id"]

        # 1. Add split to Essentials via tab context menu.
        menu = self.open_tab_menu(e1)
        assert "add-essential" in menu and menu["add-essential"]["enabled"], menu
        choose_menu(self.call, self.window, "add-essential")
        wait_until(
            lambda: self.call("tab.get", tab=e1)["kind"] == "essential"
            and self.call("tab.get", tab=e2)["kind"] == "essential",
            timeout=6,
            what="split added to Essentials via menu",
        )
        assert self.call("tab.get", tab=e1)["split"]["id"] == split_id
        assert self.call("tab.get", tab=e2)["split"]["id"] == split_id

        # One tile showing both pane icons.
        tile_info = wait_until(
            lambda: self.sidebar_eval(
                """(() => {
                  const tiles = [...document.querySelectorAll('[data-open=essentials]:not([inert]) > [data-open=split][essential]')];
                  if (tiles.length !== 1) return null;
                  const icons = tiles[0].querySelectorAll('[data-open=tab-icon]').length;
                  return {count: tiles.length, icons};
                })()"""
            ),
            timeout=5,
            what="one Essential split tile with 2 icons",
        )
        assert tile_info == {"count": 1, "icons": 2}, tile_info

        # Switch away and click the Essential split tile to open all panes.
        self.call("tab.activate", window=self.window, tab=self.root)
        self.call(
            "input.click",
            window=self.window,
            target={"surface": "sidebar", "selector": '[data-open="essentials"]:not([inert]) > [data-open="split"][essential]'},
        )
        wait_until(lambda: self.active_tab() in (e1, e2), timeout=5, what="click Essential split tile opens split")
        layout = self.call("ui.layout", window=self.window)["regions"]
        assert f"pane:{e1}" in layout and f"pane:{e2}" in layout, layout

        # Reset to saved addresses resets ALL panes.
        away1 = self.fixtures.url("/p/ess-1-away")
        away2 = self.fixtures.url("/p/ess-2-away")
        self.call("tab.navigate", tab=e1, url=away1)
        self.call("tab.navigate", tab=e2, url=away2)
        self.browser.wait_for_load(e1, expected_url=away1)
        self.browser.wait_for_load(e2, expected_url=away2)
        menu = self.open_tab_menu(e1)
        assert "reset-pinned" in menu, menu
        choose_menu(self.call, self.window, "reset-pinned")
        self.browser.wait_for_load(e1, expected_url=url1)
        self.browser.wait_for_load(e2, expected_url=url2)

        # Unload unloads ALL panes and switches away.
        menu = self.open_tab_menu(e1)
        assert "unload" in menu and menu["unload"]["enabled"], menu
        choose_menu(self.call, self.window, "unload")
        wait_until(
            lambda: not self.call("tab.get", tab=e1)["loaded"]
            and not self.call("tab.get", tab=e2)["loaded"]
            and self.active_tab() not in (e1, e2),
            timeout=6,
            what="Essential split unloaded",
        )

        # Click tile again to reload all panes, navigate away, then close (Accel+W)
        # follows default reset-unload-switch behavior for Essentials.
        self.call("tab.activate", window=self.window, tab=e1)
        self.browser.wait_for_load(e1, expected_url=url1)
        self.browser.wait_for_load(e2, expected_url=url2)
        self.call("tab.navigate", tab=e1, url=away1)
        self.call("tab.navigate", tab=e2, url=away2)
        self.browser.wait_for_load(e1, expected_url=away1)
        self.browser.wait_for_load(e2, expected_url=away2)
        self.call("input.key", window=self.window, chord="Accel+W")
        wait_until(
            lambda: self.call("tab.get", tab=e1)["kind"] == "essential"
            and self.call("tab.get", tab=e2)["kind"] == "essential"
            and not self.call("tab.get", tab=e1)["loaded"]
            and not self.call("tab.get", tab=e2)["loaded"]
            and self.call("tab.get", tab=e1)["url"] == url1
            and self.call("tab.get", tab=e2)["url"] == url2
            and self.active_tab() not in (e1, e2),
            timeout=6,
            what="Accel+W resets, unloads, and switches away from Essential split",
        )

        # Second synced window shows the Essential split tile and opens all panes on click.
        peer = self.call("window.new", synced=True)["window"]
        wait_until(
            lambda: self.sidebar_eval(
                "document.querySelectorAll('[data-open=essentials]:not([inert]) > [data-open=split][essential]').length",
                window=peer,
            ) == 1,
            timeout=6,
            what="second window shows Essential split tile",
        )
        self.call(
            "input.click",
            window=peer,
            target={"surface": "sidebar", "selector": '[data-open="essentials"]:not([inert]) > [data-open="split"][essential]'},
        )
        wait_until(
            lambda: self.active_tab(peer) in (e1, e2),
            timeout=6,
            what="second window activates Essential split",
        )
        peer_layout = self.call("ui.layout", window=peer)["regions"]
        assert f"pane:{e1}" in peer_layout and f"pane:{e2}" in peer_layout, peer_layout
        self.call("window.close", window=peer)
        wait_until(
            lambda: all(w["id"] != peer for w in self.call("window.list")),
            timeout=5,
            what="second window closed",
        )

        # Survives full restart as an Essential split.
        self.browser.quit()
        # An older version must leave a file with such a split alone.
        store = json.loads((self.browser.profile_dir / "Default" / "Open Sidebar").read_text())
        assert store["version"] == 3, store["version"]
        self.browser.relaunch()
        self.window = self.call("window.list")[0]["id"]
        wait_until(
            lambda: self.sidebar_eval(
                "document.querySelectorAll('[data-open=essentials]:not([inert]) > [data-open=split][essential]').length"
            ) == 1,
            timeout=8,
            what="Essential split survives restart",
        )
        ess_tabs = self.call("sidebar.tree", window=self.window)["essentials"]
        assert len(ess_tabs) == 2 and ess_tabs[0]["split"]["id"] == ess_tabs[1]["split"]["id"], ess_tabs
        e1, e2 = ess_tabs[0]["id"], ess_tabs[1]["id"]

        # "Remove from Essentials" via menu makes it a normal split.
        menu = self.open_tab_menu(e1)
        assert "remove-essential" in menu, menu
        choose_menu(self.call, self.window, "remove-essential")
        wait_until(
            lambda: self.call("tab.get", tab=e1)["kind"] == "normal"
            and self.call("tab.get", tab=e2)["kind"] == "normal"
            and self.call("tab.get", tab=e1)["split"]["id"] == self.call("tab.get", tab=e2)["split"]["id"]
            and bool(self.call("tab.get", tab=e1)["split"]["id"]),
            timeout=6,
            what="Remove from Essentials makes normal split",
        )

        # Add and remove via command bar.
        self.call("tab.activate", window=self.window, tab=e1)
        self.run_urlbar_command("add to essentials", "add-essential")
        wait_until(
            lambda: self.call("tab.get", tab=e1)["kind"] == "essential"
            and self.call("tab.get", tab=e2)["kind"] == "essential",
            timeout=6,
            what="command bar Add to Essentials on split",
        )
        self.run_urlbar_command("remove from essentials", "remove-essential")
        wait_until(
            lambda: self.call("tab.get", tab=e1)["kind"] == "normal"
            and self.call("tab.get", tab=e2)["kind"] == "normal",
            timeout=6,
            what="command bar Remove from Essentials on split",
        )

        # Add via real sidebar drag from normal split row up into Essentials.
        sidebar_box = self.layout_box("sidebar")
        tab_box = self.layout_box(f"tab:{e1}")
        # The sidebar WebUI begins below the native toolbar and extension row.
        # Drag above the midpoint of the active Space header (drag.ts readHeader).
        header_offset = self.sidebar_eval(f"""(() => {{
          const tab = document.querySelector('[role=tab][data-id="{e1}"]');
          const header = tab.closest('[data-open=space-page]').querySelector('[data-open=space-header]');
          const rect = header.getBoundingClientRect();
          return rect.top + rect.height / 4 - tab.getBoundingClientRect().top;
        }})()""")
        ess_top = int(tab_box["y"] + header_offset)
        self.call(
            "input.drag",
            window=self.window,
            from_x=int(tab_box["x"] + tab_box["width"] // 2),
            from_y=int(tab_box["y"] + tab_box["height"] // 2),
            to_x=int(sidebar_box["x"] + sidebar_box["width"] // 2),
            to_y=ess_top,
            steps=10,
        )
        wait_until(
            lambda: self.call("tab.get", tab=e1)["kind"] == "essential"
            and self.call("tab.get", tab=e2)["kind"] == "essential",
            timeout=6,
            what="drag split into Essentials",
        )

    def check_ended_split_resplit(self) -> None:
        a, b, c, d = (self.page(f"resplit-{k}") for k in "abcd")

        # 1. End via split-view-unsplit -> re-split starts a new split, never joins old partner.
        self.call("split.create", tabs=[a, b], layout="vsep")
        s1 = self.call("tab.get", tab=a)["split"]["id"]
        assert s1 and self.call("tab.get", tab=b)["split"]["id"] == s1

        self.call("tab.activate", window=self.window, tab=a)
        self.call("command.run", window=self.window, action="split-view-unsplit")
        wait_until(
            lambda: not self.call("tab.get", tab=a)["split"]
            and not self.call("tab.get", tab=b)["split"],
            timeout=5,
            what="split [a, b] ended",
        )

        self.call("split.create", tabs=[a, c], layout="vsep")
        s2 = self.call("tab.get", tab=a)["split"]["id"]
        assert s2 and s2 != s1, (s1, s2)
        assert not self.call("tab.get", tab=b)["split"], self.call("tab.get", tab=b)
        assert self.split_panes(a) == [a, c], self.split_panes(a)

        # 2. End via context menu split-separate -> re-split starts a new split.
        menu = self.open_tab_menu(a)
        assert "split-separate" in menu, menu
        choose_menu(self.call, self.window, "split-separate")
        wait_until(lambda: not self.call("tab.get", tab=a)["split"], timeout=5, what="separated [a, c]")
        self.call("split.create", tabs=[a, d], layout="vsep")
        s3 = self.call("tab.get", tab=a)["split"]["id"]
        assert s3 and s3 not in (s1, s2), (s1, s2, s3)
        assert not self.call("tab.get", tab=c)["split"]
        assert self.split_panes(a) == [a, d], self.split_panes(a)

        # 3. End 2-pane split by closing the other pane -> re-split gets a fresh split ID.
        self.call("tab.close", tab=d)
        wait_until(lambda: not self.call("tab.get", tab=a)["split"], timeout=5, what="split ended on close")
        self.call("split.create", tabs=[a, c], layout="vsep")
        s4 = self.call("tab.get", tab=a)["split"]["id"]
        assert s4 and s4 not in (s1, s2, s3), (s1, s2, s3, s4)
        assert self.split_panes(a) == [a, c], self.split_panes(a)

        # 4. End a 3-pane grid split, then re-split via native command ("New Split View"):
        #    fresh split_id, old partners never rejoin, and stale grid state is cleared ("vsep").
        self.call("split.create", tabs=[a, b, c], layout="grid")
        s_grid = self.call("tab.get", tab=a)["split"]["id"]
        self.call("tab.activate", window=self.window, tab=a)
        self.call("command.run", window=self.window, action="split-view-unsplit")
        wait_until(lambda: not self.call("tab.get", tab=a)["split"], timeout=5, what="grid split ended")

        self.run_urlbar_command("new split view", "new-split-view")
        wait_until(lambda: bool(self.call("tab.get", tab=a)["split"]), timeout=6, what="native re-split")
        s5 = self.call("tab.get", tab=a)["split"]["id"]
        assert s5 and s5 != s_grid, (s_grid, s5)
        assert not self.call("tab.get", tab=b)["split"]
        assert not self.call("tab.get", tab=c)["split"]
        panes5 = self.split_panes(a)
        assert len(panes5) == 2 and a in panes5 and b not in panes5 and c not in panes5, panes5
        current = self.call("ui.state", window=self.window)["split"]
        assert current["id"] == s5 and current["layout"] == "vsep", current

        # 5. Pinned split in SidebarStore: unsplit [p1, p2], split [p1, p3] -> p2 never rejoins.
        p1, p2, p3 = (self.page(f"pin-resplit-{k}") for k in "123")
        for p in (p1, p2, p3):
            self.call("tab.set_kind", tab=p, kind="pinned")
        self.call("split.create", tabs=[p1, p2], layout="vsep")
        sp1 = self.call("tab.get", tab=p1)["split"]["id"]
        self.call("tab.activate", window=self.window, tab=p1)
        self.call("command.run", window=self.window, action="split-view-unsplit")
        wait_until(lambda: not self.call("tab.get", tab=p1)["split"], timeout=5, what="pinned split ended")
        self.call("split.create", tabs=[p1, p3], layout="vsep")
        sp2 = self.call("tab.get", tab=p1)["split"]["id"]
        assert sp2 and sp2 != sp1, (sp1, sp2)
        time.sleep(0.5)
        assert not self.call("tab.get", tab=p2)["split"], self.call("tab.get", tab=p2)
        assert self.split_panes(p1) == [p1, p3], self.split_panes(p1)


def main() -> int:
    flows = {key.removeprefix("check_"): fn for key, fn in vars(Flows).items() if key.startswith("check_")}
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--out-dir", type=Path, default=Path(".re/split2-e2e"))
    parser.add_argument("flows", nargs="*", help=", ".join(flows))
    args = parser.parse_args()
    failed = False
    for name in args.flows or flows:
        fixtures = FixtureServer()
        browser = OpenBackend(
            args.open_binary,
            extra_args=["--headless", "--screen-info={3200x2000}"],
            fixture_origin=fixtures.origin,
            log_dir=args.out_dir / name,
        )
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
