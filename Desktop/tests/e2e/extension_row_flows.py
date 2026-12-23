"""Verify the native Views pinned extension row in the sidebar.

Run extension_row_flows.py --open-binary /path/to/chrome [flow ...].
"""

import argparse
import json
import time
import traceback
from pathlib import Path

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import wait_until
from scenarios.p0 import bootstrap_start


def make_test_extension(directory: Path, name: str, badge: str,
                        shortcut: str | None = None) -> Path:
    """Create a local MV3 unpacked test extension with a badge and a popup."""
    directory.mkdir(parents=True, exist_ok=True)
    manifest: dict = {
        "manifest_version": 3,
        "name": name,
        "version": "1.0",
        "permissions": ["tabs"],
        "background": {"service_worker": "bg.js"},
        "action": {
            "default_title": name,
            "default_popup": "popup.html",
        },
    }
    if shortcut:
        manifest["commands"] = {
            "_execute_action": {
                "suggested_key": {"default": shortcut},
                "description": f"Open {name} popup",
            }
        }
    (directory / "manifest.json").write_text(json.dumps(manifest, indent=2))
    (directory / "bg.js").write_text(
        f"const apply = () => chrome.action.setBadgeText({{text: {json.dumps(badge)}}});\n"
        "chrome.runtime.onInstalled.addListener(apply);\n"
        "chrome.runtime.onStartup.addListener(apply);\n"
        "apply();\n"
    )
    (directory / "popup.html").write_text(
        f"<!doctype html><title>{name}</title>"
        "<style>body{margin:0;width:220px;height:140px;font:13px sans-serif}</style>"
        f"<main id='out'>{name}</main><script src='popup.js'></script>"
    )
    (directory / "popup.js").write_text(
        "chrome.tabs.query({}).then(tabs => {\n"
        "  document.getElementById('out').dataset.count = String(tabs.length);\n"
        "});\n"
    )
    return directory


class Flows:
    def __init__(self, browser: OpenBackend, fixtures: FixtureServer, out_dir: Path):
        self.browser = browser
        self.call = browser.call
        self.fixtures = fixtures
        self.out_dir = out_dir
        self.window, self.space, self.tab = bootstrap_start(browser, fixtures)
        self.url = self.fixtures.url("p/ext-row")
        self.call("tab.open", window=self.window, space=self.space, url=self.url, foreground=True)
        active = self.call("ui.state", window=self.window)["content"]["tab"]
        self.browser.wait_for_load(active, expected_url=self.url)

    def row(self, window: int | None = None) -> dict:
        return self.call("extensions.row_state", window=window or self.window)

    def layout(self, window: int | None = None) -> dict:
        return self.call("ui.layout", window=window or self.window)

    def load_ext(self, slug: str, badge: str, shortcut: str | None = None) -> str:
        ext_dir = make_test_extension(self.out_dir / f"ext-{slug}", f"Ext {slug}", badge, shortcut)
        ext_id = self.call("extensions.load_unpacked", path=str(ext_dir))["id"]
        wait_until(
            lambda: any(e["id"] == ext_id for e in self.call("extensions.list")),
            timeout=10,
            what=f"extension {slug} loaded",
        )
        return ext_id

    def verify_popup_tabs_query(self, popup: dict) -> list[dict]:
        tabs = self.call(
            "page.eval",
            target=popup,
            js="return await chrome.tabs.query({});",
        )
        assert isinstance(tabs, list) and len(tabs) >= 1, tabs
        assert any("fixture.test" in (t.get("url") or "") for t in tabs), tabs
        return tabs

    def check_pin_unpin_geometry_badge_popup(self):
        """New extensions start unpinned; pinning shows 28px row under address pill with 2px gap, badge, and working popup."""
        ext_a = self.load_ext("alpha", "42")
        listed = {e["id"]: e for e in self.call("extensions.list")}
        assert listed[ext_a]["pinned"] is False, listed[ext_a]

        # Zero empty space when nothing is pinned.
        r0 = self.row()
        assert r0["pinned_ids"] == [] and r0["height"] == 0 and not r0["visible"], r0
        l0 = self.layout()["regions"]
        assert not l0["extensions_row"]["visible"], l0["extensions_row"]

        # Pin A: row appears directly under the address pill, aligned to text inset (+10 DIP).
        self.call("extensions.pin", id=ext_a, pinned=True)
        r1 = wait_until(
            lambda: (s := self.row())["visible"] and s["height"] == 34 and s["icons"] and s["icons"][0]["badge"] == "42" and s,
            timeout=10,
            what="pinned extension A visible with badge 42",
        )
        l1 = self.layout()["regions"]
        urlbar = l1["urlbar"]
        ext_row = l1["extensions_row"]
        icon_a = l1[f"extension:{ext_a}"]
        assert ext_row["visible"] and icon_a["visible"], (ext_row, icon_a)
        assert ext_row["y"] >= urlbar["y"] + urlbar["height"], (ext_row, urlbar)
        assert abs(ext_row["x"] - (urlbar["x"] + 10)) <= 1, (ext_row, urlbar)
        assert icon_a["width"] == 28 and icon_a["height"] == 28, icon_a
        assert r1["icons"][0]["badge"] == "42", r1

        # Open popup for pinned A and verify anchor, screen containment, and chrome.tabs.query.
        popup = self.call("extensions.open_popup", window=self.window, id=ext_a)
        st = wait_until(lambda: (s := self.row()).get("popup") and s, timeout=10, what="popup visible")
        assert st["popup"]["anchor_kind"] == f"icon:{ext_a}", st["popup"]
        assert st["popup"]["inside_screen"] is True, st["popup"]
        self.verify_popup_tabs_query(popup)
        self.call("extensions.close_popup", window=self.window)
        wait_until(lambda: "popup" not in self.row(), timeout=5, what="popup closed")

        # Pin B: verify 2 px gap between 28 px buttons.
        ext_b = self.load_ext("beta", "7")
        self.call("extensions.pin", id=ext_b, pinned=True)
        wait_until(
            lambda: len([i for i in self.row()["icons"] if i["visible"]]) == 2,
            timeout=10,
            what="two pinned icons visible",
        )
        l2 = self.layout()["regions"]
        ia, ib = l2[f"extension:{ext_a}"], l2[f"extension:{ext_b}"]
        assert ib["width"] == 28 and ib["height"] == 28, ib
        assert ib["x"] - (ia["x"] + ia["width"]) == 2, (ia, ib)

        # Unpin both: row collapses with zero empty space.
        self.call("extensions.pin", id=ext_a, pinned=False)
        self.call("extensions.pin", id=ext_b, pinned=False)
        wait_until(
            lambda: (s := self.row())["height"] == 0 and not s["visible"],
            timeout=10,
            what="row collapsed after unpinning all",
        )

    def check_reorder_and_restart(self):
        """Reordering pinned extensions updates visual order and survives a full restart."""
        ext_a = self.load_ext("ord-a", "1")
        ext_b = self.load_ext("ord-b", "2")
        ext_c = self.load_ext("ord-c", "3")
        for eid in (ext_a, ext_b, ext_c):
            self.call("extensions.pin", id=eid, pinned=True)
        wait_until(
            lambda: self.row()["pinned_ids"] == [ext_a, ext_b, ext_c],
            timeout=10,
            what="initial pinned order A,B,C",
        )

        # Move C to index 0 -> [C, A, B].
        self.call("extensions.move_pinned", id=ext_c, index=0)
        wait_until(
            lambda: self.row()["pinned_ids"] == [ext_c, ext_a, ext_b],
            timeout=10,
            what="reordered C,A,B",
        )
        l_reordered = self.layout()["regions"]
        assert (
            l_reordered[f"extension:{ext_c}"]["x"]
            < l_reordered[f"extension:{ext_a}"]["x"]
            < l_reordered[f"extension:{ext_b}"]["x"]
        ), l_reordered

        # Restart browser with the same profile directory and verify order persists.
        self.browser.quit()
        self.browser.relaunch()
        self.window = wait_until(
            lambda: (ws := self.call("window.list")) and ws[0]["id"],
            timeout=15,
            what="window after restart",
        )
        wait_until(
            lambda: self.row()["pinned_ids"] == [ext_c, ext_a, ext_b],
            timeout=15,
            what="pinned order persisted after restart",
        )
        l_after = self.layout()["regions"]
        assert (
            l_after[f"extension:{ext_c}"]["x"]
            < l_after[f"extension:{ext_a}"]["x"]
            < l_after[f"extension:{ext_b}"]["x"]
        ), l_after

    def check_compact_mode_popup_hold(self):
        """In Compact Mode, opening a popup keeps the floating sidebar open until the popup closes."""
        ext_a = self.load_ext("compact", "9")
        self.call("extensions.pin", id=ext_a, pinned=True)
        wait_until(lambda: self.row()["visible"], timeout=10, what="row visible")

        self.call("command.run", window=self.window, action="compact-mode-toggle")
        wait_until(
            lambda: self.call("ui.state", window=self.window)["sidebar"]["reveal"]["state"] == "hidden",
            timeout=10,
            what="compact sidebar hidden",
        )

        # Reveal floating sidebar and open popup.
        self.call("command.run", window=self.window, action="compact-mode-show-sidebar")
        wait_until(
            lambda: self.call("ui.state", window=self.window)["sidebar"]["reveal"]["state"] == "shown",
            timeout=10,
            what="floating sidebar shown",
        )
        popup = self.call("extensions.open_popup", window=self.window, id=ext_a)
        st = wait_until(lambda: (s := self.row()).get("popup") and s, timeout=10, what="compact popup visible")
        assert st["popup"]["anchor_kind"] == f"icon:{ext_a}", st["popup"]
        assert st["popup"]["inside_screen"] is True, st["popup"]
        self.verify_popup_tabs_query(popup)

        # Dismiss user-show and move pointer away: sidebar must stay open while popup is open.
        self.call("command.run", window=self.window, action="compact-mode-show-sidebar")
        self.call("input.sidebar_move", window=self.window, x=900, y=500)
        compact_state = self.call("ui.state", window=self.window)["sidebar"]["reveal"]
        assert compact_state["state"] == "shown" and compact_state["takes_input"], compact_state
        assert "popup" in compact_state["holds"] or "bubble" in compact_state["holds"], compact_state

        # Closing popup releases the hold so the floating sidebar can hide.
        self.call("extensions.close_popup", window=self.window)
        wait_until(
            lambda: self.call("ui.state", window=self.window)["sidebar"]["reveal"]["state"] == "hidden",
            timeout=10,
            what="floating sidebar hidden after popup close",
        )
        self.call("command.run", window=self.window, action="compact-mode-toggle")

    def check_layouts_and_site_button_anchors(self):
        """API openPopup, unpinned commands, and narrow rail anchor to site button; multi-toolbar keeps horizontal icons."""
        ext_pinned = self.load_ext("pinned", "1")
        ext_unpinned = self.load_ext("unpinned", "2", shortcut="Alt+Shift+E")
        self.call("extensions.pin", id=ext_pinned, pinned=True)
        wait_until(lambda: self.row()["pinned_ids"] == [ext_pinned], timeout=10, what="pinned ready")

        # chrome.action.openPopup (API) anchors to the site button even for a pinned extension.
        api_popup = self.call("extensions.open_popup_api", window=self.window, id=ext_pinned)
        st_api = wait_until(lambda: (s := self.row()).get("popup") and s, timeout=10, what="API popup visible")
        assert st_api["popup"]["anchor_kind"] == "site_button", st_api["popup"]
        assert st_api["popup"]["inside_screen"] is True, st_api["popup"]
        self.verify_popup_tabs_query(api_popup)
        self.call("extensions.close_popup", window=self.window)
        wait_until(lambda: "popup" not in self.row(), timeout=5, what="API popup closed")

        # Unpinned extension action/command anchors to site button without popping out into row.
        unpinned_popup = self.call("extensions.open_popup", window=self.window, id=ext_unpinned)
        st_unp = wait_until(lambda: (s := self.row()).get("popup") and s, timeout=10, what="unpinned popup visible")
        assert st_unp["popup"]["anchor_kind"] == "site_button", st_unp["popup"]
        assert st_unp["pinned_ids"] == [ext_pinned], st_unp
        self.verify_popup_tabs_query(unpinned_popup)
        self.call("extensions.close_popup", window=self.window)
        wait_until(lambda: "popup" not in self.row(), timeout=5, what="unpinned popup closed")

        # Narrow rail layout hides the row and anchors popups to the site button.
        self.call("pref.set", name="view.sidebar_expanded", value=False)
        wait_until(
            lambda: (s := self.row())["height"] == 0 and not s["visible"],
            timeout=10,
            what="row hidden in narrow rail",
        )
        rail_popup = self.call("extensions.open_popup", window=self.window, id=ext_pinned)
        st_rail = wait_until(lambda: (s := self.row()).get("popup") and s, timeout=10, what="rail popup visible")
        assert st_rail["popup"]["anchor_kind"] == "site_button", st_rail["popup"]
        self.verify_popup_tabs_query(rail_popup)
        self.call("extensions.close_popup", window=self.window)
        wait_until(lambda: "popup" not in self.row(), timeout=5, what="rail popup closed")

        # Multi-toolbar layout keeps icons in the horizontal toolbar beside the address pill.
        self.call("pref.set", name="view.sidebar_expanded", value=True)
        self.call("pref.set", name="view.use_single_toolbar", value=False)
        wait_until(
            lambda: (s := self.row())["visible"] and not s["sidebar_row"],
            timeout=10,
            what="multi-toolbar icons visible",
        )
        lm = self.layout()["regions"]
        assert lm["extensions_row"]["y"] < lm["urlbar"]["y"] + lm["urlbar"]["height"], lm
        self.call("pref.set", name="view.use_single_toolbar", value=True)

    def check_private_window(self):
        """Private windows show only pinned extensions explicitly allowed in Private windows."""
        ext_allowed = self.load_ext("priv-ok", "OK")
        ext_blocked = self.load_ext("priv-no", "NO")
        self.call("extensions.pin", id=ext_allowed, pinned=True)
        self.call("extensions.pin", id=ext_blocked, pinned=True)
        wait_until(
            lambda: self.row()["pinned_ids"] == [ext_allowed, ext_blocked],
            timeout=10,
            what="both pinned in normal window",
        )

        before = {w["id"] for w in self.call("window.list")}
        self.call("command.run", window=self.window, action="key_privatebrowsing")
        private = wait_until(
            lambda: {w["id"] for w in self.call("window.list")} - before,
            timeout=10,
            what="Private window opened",
        ).pop()
        tab = self.call("tab.open", window=private, url=self.fixtures.url("p/private-ext"))["tab"]
        self.browser.wait_for_load(tab)

        # Neither extension is allowed in Private yet -> row must be absent.
        priv0 = self.row(private)
        assert priv0["pinned_ids"] == [] and priv0["height"] == 0 and not priv0["visible"], priv0

        # Allow ext_allowed in Private windows -> only ext_allowed appears in the Private row.
        self.call("extensions.set_incognito", id=ext_allowed, allowed=True)
        wait_until(
            lambda: (s := self.row(private))["pinned_ids"] == [ext_allowed] and s["visible"] and s["height"] == 34,
            timeout=10,
            what="only incognito-allowed extension in Private row",
        )
        assert ext_blocked not in self.row(private)["pinned_ids"]

        # Popup of allowed extension in Private window works and can query tabs.
        priv_popup = self.call("extensions.open_popup", window=private, id=ext_allowed)
        st_priv = wait_until(lambda: (s := self.row(private)).get("popup") and s, timeout=10, what="Private popup visible")
        assert st_priv["popup"]["anchor_kind"] == f"icon:{ext_allowed}", st_priv["popup"]
        self.verify_popup_tabs_query(priv_popup)
        self.call("extensions.close_popup", window=private)
        self.call("window.close", window=private)

    def check_windows_without_sidebar(self):
        """Popups and web app windows have no sidebar, so they show no extension row."""
        ext = self.load_ext("plain", "7")
        self.call("extensions.pin", id=ext, pinned=True)
        wait_until(lambda: self.row()["visible"] and self.row()["height"] == 34, timeout=10, what="row in the main window")

        def expect_plain(window: int, what: str) -> None:
            info = next(w for w in self.call("window.list") if w["id"] == window)
            assert info["kind"] == "popup", info
            state = self.row(window)
            assert not state["sidebar_row"] and state["height"] == 0, (what, state)
            assert not state["visible"], (what, state)
            time.sleep(1)
            assert not self.call("perf.idle_state", window=window)["vsync_enabled"], f"{what} keeps drawing"

        before = {w["id"] for w in self.call("window.list")}
        active = self.call("ui.state", window=self.window)["content"]["tab"]
        self.call("page.eval", target={"tab": active},
                  js=f"""document.body.innerHTML = '<button id="open-popup">Open popup</button>';
                      document.querySelector('#open-popup').onclick = () =>
                          window.open('{self.fixtures.url("p/small")}', '', 'popup,width=500,height=400');
                      true""")
        self.call("input.click", window=self.window,
                  target={"surface": "page", "tab": active, "selector": "#open-popup"})
        popup = wait_until(lambda: {w["id"] for w in self.call("window.list")} - before, timeout=10, what="popup").pop()
        expect_plain(popup, "popup")
        self.call("window.close", window=popup)

        self.browser.extra_args.append(f"--app={self.fixtures.url('p/web-app')}")
        self.browser.quit()
        self.browser.relaunch()
        app = wait_until(lambda: [w["id"] for w in self.call("window.list") if w["kind"] == "popup"],
                         timeout=15, what="web app window")[0]
        assert ext in [e["id"] for e in self.call("extensions.list")]
        expect_plain(app, "web app window")

    def check_import_page_is_idle(self):
        """A pinned extension must not start an endless layout below the Import page."""
        ext = self.load_ext("idle", "1")
        self.call("extensions.pin", id=ext, pinned=True)
        wait_until(lambda: self.row()["visible"], timeout=10, what="row before Import")
        self.call("welcome.import", window=self.window)
        # The panel opens before profile discovery and the decoded backdrop.
        # A quiet interval during either is not the final idle state.
        def import_ready():
            state = self.call("welcome.state", window=self.window)
            return (state["active"] and state["page_id"] == "import" and not state["busy"]
                    and self.call("page.eval", target={"surface": "welcome", "window": self.window},
                                  js="""Boolean(document.querySelector('.only .scene img')?.naturalWidth) &&
                                        document.fonts.status === 'loaded' && !document.getAnimations().length"""))

        wait_until(import_ready, timeout=10, what="Import choices and still picture ready")
        # The window can submit late startup frames even without extensions.
        # Require four seconds of quiet (16 consecutive 250 ms samples) before
        # checking that Import stays idle.
        quiet = 0

        def at_rest():
            nonlocal quiet
            active = self.call("perf.idle_state", window=self.window)["vsync_enabled"]
            quiet = 0 if active else quiet + 1
            return quiet >= 16

        wait_until(at_rest, timeout=15, interval=0, what="Import page at rest")
        for _ in range(4):
            time.sleep(0.5)
            assert not self.call("perf.idle_state", window=self.window)["vsync_enabled"], "Import page keeps drawing"
        assert not self.row()["visible"], "extension row under the Import page"


def main():
    flows = {k.removeprefix("check_"): fn for k, fn in vars(Flows).items()
             if k.startswith("check_")}
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--out-dir", type=Path, default=Path(".re/extension-row-flows"))
    parser.add_argument("flows", nargs="*", help=", ".join(flows))
    args = parser.parse_args()
    args.out_dir.mkdir(parents=True, exist_ok=True)
    failed = False
    for name in args.flows or flows:
        flow = flows[name]
        fixtures = FixtureServer()
        browser = OpenBackend(
            args.open_binary,
            extra_args=["--headless", "--screen-info={1440x900}"],
            fixture_origin=fixtures.origin,
            log_dir=args.out_dir / name,
        )
        try:
            browser.launch()
            flow(Flows(browser, fixtures, args.out_dir / name))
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
