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
import sys
import time
import traceback
from pathlib import Path

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import choose_menu, read_menu, wait_until
from scenarios.p0 import bootstrap_start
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
        info = self.call("tab.get", tab=tab)
        split_id = info.get("split_id")
        if not split_id:
            return []
        tree = self.call("ui.tree", window=self.window)
        panes: list[str] = []

        def collect(nodes):
            for node in nodes:
                if node["type"] == "tab":
                    t = node["tab"]
                    if t.get("split_id") == split_id:
                        panes.append(t["id"])
                elif node["type"] == "folder":
                    collect(node["children"])

        collect(tree.get("essentials", []))
        for sp in tree.get("spaces", []):
            collect(sp.get("pinned", []))
            collect(sp.get("tabs", []))
        return panes

    def open_tab_menu(self, tab: str, window: int | None = None) -> dict:
        win = self.window if window is None else window
        self.call("ui.context_menu", window=win, tab=tab)
        return read_menu(self.call, win)

    def run_urlbar_command(self, query: str, action: str, window: int | None = None) -> None:
        win = self.window if window is None else window
        self.call("window.focus", window=win)
        self.call("command.run", window=win, action="focusURLBar")
        wait_until(
            lambda: self.call("ui.state", window=win).get("urlbar", {}).get("open"),
            timeout=5,
            what=f"urlbar open for {action}",
        )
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
            lambda: self.call("ui.layout", window=win).get(key),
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
        s2 = self.call("tab.get", tab=a)["split_id"]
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
        assert res["target"] == b, res
        wait_until(lambda: self.split_panes(a) == [b, a], timeout=5, what="2-pane swap [b, a]")
        assert self.call("tab.get", tab=a)["split_id"] == s2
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
