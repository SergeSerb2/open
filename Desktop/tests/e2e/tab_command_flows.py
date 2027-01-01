"""Run tab_command_flows.py --open-binary /path/to/chrome [flow ...] on a real build.

Verifies:
1. Unified "Move Tab" submenu (Spaces with icon and name, separator, New Window,
   other windows, multi-selection "Move 3 Tabs", locked Spaces omitted).
2. "Pin to Folder" in the tab menu and command bar (current Space folders +
   "New Folder…") for both normal and pinned tabs.
3. "Rename Tab" command and unbound Settings shortcut slot starting inline rename.
4. Changed shortcuts update the macOS menu bar at once and the old key stops firing.
5. Settings > Search toggles ("Show search suggestions", "Search a site with Tab")
   and their effect on command-bar site search and saved preferences.

Menu contents are read through the automation socket, never with the system mouse.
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
from scenarios.p1 import set_click, set_element

IS_MAC = sys.platform == "darwin"


def pref_path(data: dict, dotted: str, default=None):
    cur = data
    for part in dotted.split("."):
        if not isinstance(cur, dict) or part not in cur:
            return default
        cur = cur[part]
    return cur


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

    def read_prefs_file(self) -> dict:
        prefs = self.browser.profile_dir / "Default" / "Preferences"
        return json.loads(prefs.read_text())

    def sidebar_eval(self, js: str, window: int | None = None):
        win = self.window if window is None else window
        return self.call("page.eval", target={"surface": "sidebar", "window": win}, js=js)

    def chords_for(self, action: str) -> list[str]:
        return next(s["chords"] for s in self.call("shortcuts.list") if s["action"] == action)

    def record_shortcut(self, action: str, chord: str) -> None:
        keycap = f'.shortcut-keycap[data-action="{action}"]'
        set_click(self.browser, self.window, keycap)
        set_element(self.browser, keycap + '[data-recording="true"]:focus')
        self.call("input.key", window=self.window, chord=chord, surface="settings")

    def open_tab_menu(self, tab: str, window: int | None = None) -> dict:
        win = self.window if window is None else window
        self.call("ui.context_menu", window=win, tab=tab)
        return read_menu(self.call, win)

    def close_menu(self, window: int | None = None) -> None:
        win = self.window if window is None else window
        self.call("ui.context_menu", window=win, action="close")
        wait_until(
            lambda: not self.call("ui.context_menu", window=win, action="read")["open"],
            timeout=5,
            what="closed context menu",
        )

    def select_tabs(self, tabs: list[str]) -> None:
        # Activate the first tab, then Cmd/Ctrl-click the others in the sidebar.
        self.call("tab.activate", window=self.window, tab=tabs[0])
        mod = "Meta" if IS_MAC else "Ctrl"
        for tid in tabs[1:]:
            self.call(
                "input.click",
                window=self.window,
                modifiers=[mod],
                target={"surface": "sidebar", "selector": f'[role=tab][data-id="{tid}"]'},
            )
        wait_until(
            lambda: all(
                self.sidebar_eval(
                    f'Boolean(document.querySelector(\'[role=tab][data-id="{t}"][multiselected]\'))'
                )
                for t in tabs
            ),
            timeout=5,
            what="multi-selected tabs",
        )

    def check_move_tab_menu(self) -> None:
        work = self.call("space.create", window=self.window, name="Work", icon="W")["space"]
        secret = self.call("space.create", window=self.window, name="Secret", icon="S")["space"]

        # Lock Secret Space when supported by the OS so we can prove locked Spaces are omitted.
        lock_supported = self.call("ui.state", window=self.window)["space_lock"]["supported"]
        if lock_supported:
            self.call("space.activate", window=self.window, space=secret)
            self.call(
                "input.click",
                window=self.window,
                button="right",
                target={"surface": "sidebar", "selector": '[data-open="space-header"]'},
            )
            choose_menu(self.call, self.window, "space-lock-toggle")
            wait_until(
                lambda: self.call("ui.state", window=self.window)["space_lock"]["enabled"],
                timeout=5,
                what="space lock enabled",
            )
            self.call(
                "input.click",
                window=self.window,
                button="right",
                target={"surface": "sidebar", "selector": '[data-open="space-header"]'},
            )
            choose_menu(self.call, self.window, "space-lock-now")
            wait_until(
                lambda: self.call("ui.state", window=self.window)["space_lock"]["locked"],
                timeout=5,
                what="space locked",
            )
            self.call("space.activate", window=self.window, space=self.space)

        other_win = self.call("window.new", synced=False)["window"]
        other_tab = self.page("other-window", window=other_win)
        self.call("window.focus", window=self.window)

        t1 = self.page("move-1")
        t2 = self.page("move-2")
        t3 = self.page("move-3")

        menu = self.open_tab_menu(t1)
        assert "move-start" not in menu and "move-end" not in menu, sorted(menu)
        assert "move-to-folder" not in menu, sorted(menu)
        move_entry = menu["move-tab"]
        assert move_entry["label"] == "Move Tab", move_entry
        sub_items = move_entry["items"]
        sub_ids = [item["id"] for item in sub_items]
        assert f"move-space:{work}" in sub_ids, sub_items
        assert f"move-space:{self.space}" not in sub_ids, sub_items
        if lock_supported:
            assert f"move-space:{secret}" not in sub_ids, sub_items
        work_item = next(i for i in sub_items if i["id"] == f"move-space:{work}")
        assert work_item["label"] == "W Work", work_item
        new_win_item = next(i for i in sub_items if i["id"] == "move-new-window")
        assert new_win_item["label"] == "New Window", new_win_item
        assert new_win_item["separator_before"] is True, new_win_item
        assert sub_ids.index(f"move-space:{work}") < sub_ids.index("move-new-window"), sub_ids
        assert f"move-window:{other_win}" in sub_ids, sub_items
        assert sub_ids.index("move-new-window") < sub_ids.index(f"move-window:{other_win}"), sub_ids

        # Move a single tab to the other window.
        choose_menu(self.call, self.window, f"move-window:{other_win}")
        wait_until(
            lambda: any(t["id"] == t1 for t in flatten_tree_tabs(self.call("sidebar.tree", window=other_win))),
            timeout=6,
            what="t1 moved to other window",
        )
        assert other_tab in {t["id"] for t in flatten_tree_tabs(self.call("sidebar.tree", window=other_win))}

        # Multi-select 3 tabs and verify "Move 3 Tabs" moves all 3 to Work Space.
        self.call("window.focus", window=self.window)
        t4 = self.page("move-4")
        self.select_tabs([t2, t3, t4])
        multi_menu = self.open_tab_menu(t2)
        assert multi_menu["move-tab"]["label"] == "Move 3 Tabs", multi_menu["move-tab"]
        choose_menu(self.call, self.window, f"move-space:{work}")
        wait_until(
            lambda: all(self.call("tab.get", tab=t)["space"] == work for t in (t2, t3, t4)),
            timeout=6,
            what="all 3 tabs moved to Work Space",
        )

        # Multi-select 3 tabs in Work and move all 3 to a new window.
        self.call("space.activate", window=self.window, space=work)
        self.select_tabs([t2, t3, t4])
        before_wins = {w["id"] for w in self.call("window.list")}
        multi_win_menu = self.open_tab_menu(t2)
        assert multi_win_menu["move-tab"]["label"] == "Move 3 Tabs", multi_win_menu["move-tab"]
        choose_menu(self.call, self.window, "move-new-window")
        created_win = wait_until(
            lambda: next((w["id"] for w in self.call("window.list") if w["id"] not in before_wins), None),
            timeout=8,
            what="new window created for 3 moved tabs",
        )
        wait_until(
            lambda: all(self.call("tab.get", tab=t)["window"] == created_win for t in (t2, t3, t4)),
            timeout=8,
            what="all 3 tabs moved to new window",
        )

    def check_pin_to_folder(self) -> None:
        other_space = self.call("space.create", window=self.window, name="Other")["space"]
        other_tab = self.call(
            "tab.open", window=self.window, url=self.fixtures.url("/p/other-sp"), space=other_space, foreground=False
        )["tab"]
        other_folder = self.call("folder.create", tabs=[other_tab], name="Foreign")["folder"]

        seed_a = self.page("seed-a")
        seed_b = self.page("seed-b")
        alpha = self.call("folder.create", tabs=[seed_a], name="Alpha")["folder"]
        beta = self.call("folder.create", tabs=[seed_b], name="Beta")["folder"]

        normal = self.page("normal-pin")
        menu = self.open_tab_menu(normal)
        pin_entry = menu["pin-to-folder"]
        assert pin_entry["label"] == "Pin to Folder", pin_entry
        sub_ids = [i["id"] for i in pin_entry["items"]]
        assert f"folder-move:{alpha}" in sub_ids and f"folder-move:{beta}" in sub_ids, sub_ids
        assert f"folder-move:{other_folder}" not in sub_ids, sub_ids
        new_folder_item = next(i for i in pin_entry["items"] if i["id"] == "folder-new")
        assert new_folder_item["label"] == "New Folder\u2026", new_folder_item
        assert new_folder_item["separator_before"] is True, new_folder_item

        # Normal tab -> Pin to Folder -> Alpha.
        choose_menu(self.call, self.window, f"folder-move:{alpha}")
        wait_until(
            lambda: (st := self.call("tab.get", tab=normal))["kind"] == "pinned" and st["folder"] == alpha,
            timeout=6,
            what="normal tab pinned to Alpha",
        )

        # Pinned tab -> Pin to Folder -> Beta.
        pinned_menu = self.open_tab_menu(normal)
        pinned_ids = [i["id"] for i in pinned_menu["pin-to-folder"]["items"]]
        assert f"folder-move:{alpha}" not in pinned_ids and f"folder-move:{beta}" in pinned_ids, pinned_ids
        choose_menu(self.call, self.window, f"folder-move:{beta}")
        wait_until(
            lambda: self.call("tab.get", tab=normal)["folder"] == beta,
            timeout=6,
            what="pinned tab moved to Beta",
        )

        # Command bar "Pin to Folder" for a pinned tab -> Alpha.
        self.call("tab.activate", window=self.window, tab=normal)
        self.call("command.run", window=self.window, action="focusURLBar")
        wait_until(lambda: self.call("ui.state", window=self.window).get("urlbar", {}).get("open"), timeout=5, what="urlbar open")
        self.call("input.type", window=self.window, text="pin to folder")
        def bar_rows():
            res = self.call("ui.state", window=self.window)["urlbar"]["results"]
            return res if any(x["action"] == f"pin-to-folder:{alpha}" for x in res) else None

        rows = wait_until(
            bar_rows,
            timeout=5,
            what="command bar lists Pin to Folder: Alpha",
        )
        actions = [r["action"] for r in rows]
        assert f"pin-to-folder:{alpha}" in actions, rows
        assert f"pin-to-folder:{beta}" not in actions, rows
        assert "pin-to-folder:new" in actions, rows
        assert f"pin-to-folder:{other_folder}" not in actions, rows
        self.call("input.key", window=self.window, chord="Escape")

        # Command bar "Pin to Folder" works for a normal tab too.
        normal2 = self.page("normal-bar")
        self.call("input.key", window=self.window, chord="Accel+T")
        wait_until(lambda: self.call("ui.state", window=self.window).get("urlbar", {}).get("open"), timeout=5, what="urlbar open 2")
        self.call("input.key", window=self.window, chord="Tab")
        self.call("input.type", window=self.window, text="pin to folder alpha")
        wait_until(
            lambda: any(
                r["selected"] and r["action"] == f"pin-to-folder:{alpha}"
                for r in self.call("ui.state", window=self.window)["urlbar"]["results"]
            ),
            timeout=5,
            what="Pin to Folder: Alpha selected",
        )
        self.call("input.key", window=self.window, chord="Enter")
        wait_until(
            lambda: (st := self.call("tab.get", tab=normal2))["kind"] == "pinned" and st["folder"] == alpha,
            timeout=6,
            what="normal tab pinned to Alpha from command bar",
        )

        # Command bar "Pin to Folder: New Folder…" opens the folder dialog.
        normal3 = self.page("normal-new-folder")
        self.call("input.key", window=self.window, chord="Accel+T")
        wait_until(lambda: self.call("ui.state", window=self.window).get("urlbar", {}).get("open"), timeout=5, what="urlbar open 3")
        self.call("input.key", window=self.window, chord="Tab")
        self.call("input.type", window=self.window, text="pin to folder new folder")
        wait_until(
            lambda: any(
                r["selected"] and r["action"] == "pin-to-folder:new"
                for r in self.call("ui.state", window=self.window)["urlbar"]["results"]
            ),
            timeout=5,
            what="Pin to Folder: New Folder selected",
        )
        self.call("input.key", window=self.window, chord="Enter")
        wait_until(
            lambda: bool(self.sidebar_eval("Boolean(document.querySelector('#folder-editor[open]'))")),
            timeout=5,
            what="new folder dialog opened from command bar",
        )
        self.call("input.key", window=self.window, chord="Escape")
        assert self.call("tab.get", tab=normal3)["kind"] == "normal"

    def check_rename_tab(self) -> None:
        tab = self.page("rename-target")
        assert self.chords_for("rename-tab") == [], self.chords_for("rename-tab")

        self.call("settings.open", pane="shortcuts")
        set_element(self.browser, '.shortcut-row[data-action="rename-tab"]')
        self.record_shortcut("rename-tab", "Accel+Shift+E")
        wait_until(
            lambda: self.chords_for("rename-tab") == ["Accel+Shift+E"],
            timeout=5,
            what="rename-tab bound to Accel+Shift+E",
        )
        self.call("settings.close")

        self.call("window.focus", window=self.window)
        self.call("tab.activate", window=self.window, tab=tab)
        self.call("input.key", window=self.window, chord="Accel+Shift+E")
        wait_until(
            lambda: bool(self.sidebar_eval("Boolean(document.querySelector('#tab-label-input'))")),
            timeout=5,
            what="inline rename input opened by shortcut",
        )
        self.call("input.type", window=self.window, text="Renamed By Key")
        self.call("input.key", window=self.window, chord="Enter")
        wait_until(
            lambda: self.call("tab.get", tab=tab)["title"] == "Renamed By Key",
            timeout=5,
            what="tab renamed inline",
        )

        # Also works via command bar / command.run.
        self.call("command.run", window=self.window, action="rename-tab")
        wait_until(
            lambda: bool(self.sidebar_eval("Boolean(document.querySelector('#tab-label-input'))")),
            timeout=5,
            what="inline rename input opened by command.run",
        )
        self.call("input.key", window=self.window, chord="Escape")

        # A narrow split pane has no room for its title, but it can be renamed.
        self.call("split.create", tabs=[self.page("rename-left"), tab], layout="vsep")
        self.call("tab.activate", window=self.window, tab=tab)
        self.call("command.run", window=self.window, action="rename-tab")
        wait_until(
            lambda: self.sidebar_eval("document.querySelector('#tab-label-input')?.clientWidth ?? 0") > 80,
            timeout=5,
            what="rename input across the split row",
        )
        self.call("input.key", window=self.window, chord="Escape")

    def check_mac_menu_bar_shortcuts(self) -> None:
        if not IS_MAC:
            return

        def menu_item(name: str) -> dict:
            entries = self.call("ui.menu_bar", window=self.window, item="list")
            return next(e for e in entries if e["item"] == name)

        tab = self.page("menu-shortcut")
        initial = menu_item("reload")
        assert initial["key_equivalent"].lower() == "r" and initial["modifiers"] == ["Cmd"], initial

        self.call("settings.open", pane="shortcuts")
        self.record_shortcut("key_reload", "Accel+Shift+Y")
        wait_until(
            lambda: self.chords_for("key_reload") == ["Accel+Shift+Y"],
            timeout=5,
            what="key_reload rebound",
        )
        updated = menu_item("reload")
        assert updated["key_equivalent"].lower() == "y" and sorted(updated["modifiers"]) == ["Cmd", "Shift"], updated
        self.call("settings.close")

        # Old key Cmd+R must not reload the tab via the macOS menu bar.
        self.call("window.focus", window=self.window)
        self.call("page.eval", target={"tab": tab}, js="window.__reloadSentinel = 42; true")
        self.call("input.key", window=self.window, chord="Accel+R")
        time.sleep(0.4)
        assert self.call("page.eval", target={"tab": tab}, js="window.__reloadSentinel") == 42

        # Do not evaluate in the outgoing frame while the shortcut replaces it.
        events = self.browser._event_client
        events.call("window.list")  # Read through any earlier load notifications.
        events.drain_events()
        self.call("input.key", window=self.window, chord="Accel+Shift+Y")
        loaded = events.wait_for_event("tab.load_finished", timeout=6)["data"]
        assert loaded["tab"] == tab, loaded
        assert self.call("page.eval", target={"tab": tab}, js="window.__reloadSentinel === undefined")

        # Clearing key_reload removes the key equivalent from the menu bar at once.
        self.call("settings.open", pane="shortcuts")
        self.record_shortcut("key_reload", "Backspace")
        wait_until(lambda: self.chords_for("key_reload") == [], timeout=5, what="key_reload cleared")
        cleared = menu_item("reload")
        assert cleared["key_equivalent"] == "" and cleared["modifiers"] == [], cleared

        # Reset restores Cmd+R in the menu bar immediately.
        set_click(self.browser, self.window, '.shortcut-row[data-action="key_reload"] .shortcut-reset')
        wait_until(lambda: self.chords_for("key_reload") == ["Accel+R"], timeout=5, what="key_reload reset")
        restored = menu_item("reload")
        assert restored["key_equivalent"].lower() == "r" and restored["modifiers"] == ["Cmd"], restored
        self.call("settings.close")

    def check_search_settings(self) -> None:
        self.call("settings.open", pane="search")
        assert set_element(self.browser, "#pref-search-suggest")["checked"] is False
        assert set_element(self.browser, "#pref-site-search")["checked"] is True
        st0 = self.call("settings.state")
        assert st0["search_suggest_enabled"] is False and st0["site_search_enabled"] is True, st0
        # Suggestions default off. Enable them before testing both switches off.
        set_click(self.browser, self.window, "#pref-search-suggest")
        wait_until(lambda: self.call("settings.state")["search_suggest_enabled"],
                   timeout=5, what="search suggestions enabled")
        assert set_element(self.browser, "#pref-search-suggest")["checked"] is True

        # With Site Search ON, typing "github" offers Tab site search.
        self.call("settings.close")
        self.call("window.focus", window=self.window)
        self.call("command.run", window=self.window, action="focusURLBar")
        wait_until(lambda: self.call("ui.state", window=self.window).get("urlbar", {}).get("open"), timeout=5, what="urlbar open")
        self.call("input.type", window=self.window, text="github")
        wait_until(
            lambda: self.call("ui.state", window=self.window)["urlbar"]["tab_site"] == "GitHub",
            timeout=5,
            what="site search hint shown when ON",
        )
        self.call("input.key", window=self.window, chord="Escape")

        # Turn both Search toggles OFF and verify site search stops and prefs persist.
        self.call("settings.open", pane="search")
        set_click(self.browser, self.window, "#pref-search-suggest")
        set_click(self.browser, self.window, "#pref-site-search")
        wait_until(
            lambda: (st := self.call("settings.state"))["search_suggest_enabled"] is False
            and st["site_search_enabled"] is False,
            timeout=5,
            what="both search prefs off",
        )
        self.call("settings.close")

        self.call("window.focus", window=self.window)
        self.call("command.run", window=self.window, action="focusURLBar")
        wait_until(lambda: self.call("ui.state", window=self.window).get("urlbar", {}).get("open"), timeout=5, what="urlbar open off")
        self.call("input.type", window=self.window, text="github")
        time.sleep(0.3)
        bar = self.call("ui.state", window=self.window)["urlbar"]
        assert bar["tab_site"] == "", bar
        self.call("input.key", window=self.window, chord="Tab")
        assert self.call("ui.state", window=self.window)["urlbar"]["search_mode"] != "site"
        self.call("input.key", window=self.window, chord="Escape")

        # Persist across full restart.
        self.browser.quit()
        saved = self.read_prefs_file()
        assert pref_path(saved, "search.suggest_enabled") is False, saved.get("search")
        assert pref_path(saved, "open.urlbar.site_search") is False, saved.get("open", {}).get("urlbar")
        self.browser.relaunch()
        self.window = self.call("window.list")[0]["id"]
        self.call("settings.open", pane="search")
        assert set_element(self.browser, "#pref-search-suggest")["checked"] is False
        assert set_element(self.browser, "#pref-site-search")["checked"] is False
        self.call("settings.close")

    def check_tab_selection(self) -> None:
        mod = "Meta" if IS_MAC else "Ctrl"

        def click_tab(tid: str, modifiers: list[str] | None = None) -> None:
            kwargs: dict = {
                "window": self.window,
                "target": {"surface": "sidebar", "selector": f'[role=tab][data-id="{tid}"]'},
            }
            if modifiers:
                kwargs["modifiers"] = modifiers
            self.call("input.click", **kwargs)

        def multiselected() -> list[str]:
            return self.sidebar_eval(
                'Array.from(document.querySelectorAll('
                '\'[data-open="space-page"]:not([inert]) [role=tab][multiselected], '
                '[data-open="essentials"]:not([inert]) [role=tab][multiselected]\'), '
                'el => el.dataset.id)'
            )

        def visible_ids() -> list[str]:
            return self.sidebar_eval(
                'Array.from(document.querySelectorAll(\'[data-open="space-pager"] [data-open="tab"]\'))'
                '.filter(el => !el.closest("[inert]")).map(el => el.dataset.id)'
            )

        p1 = self.page("sel-p1")
        f1 = self.page("sel-f1")
        p2 = self.page("sel-p2")
        n1 = self.page("sel-n1")
        n2 = self.page("sel-n2")
        n3 = self.page("sel-n3")
        n4 = self.page("sel-n4")
        n5 = self.page("sel-n5")

        self.call("tab.set_kind", tab=p1, kind="pinned")
        fold = self.call("folder.create", tabs=[f1], name="Hidden")["folder"]
        self.call("tab.set_kind", tab=p2, kind="pinned")
        self.call("tab.activate", window=self.window, tab=n1)
        self.call("folder.set_collapsed", folder=fold, collapsed=True)
        wait_until(
            lambda: f1 not in visible_ids(),
            timeout=5,
            what="collapsed folder hides f1",
        )

        # Put n2 to sleep via the tab menu so we can verify selection does not wake it.
        self.open_tab_menu(n2)
        choose_menu(self.call, self.window, "unload")
        wait_until(
            lambda: self.call("tab.get", tab=n2)["loaded"] is False,
            timeout=6,
            what="n2 unloaded",
        )
        assert self.call("tab.get", tab=n1)["active"] is True

        # 1. Cmd/Ctrl-click adds a sleeping tab without activating or loading it.
        click_tab(n2, [mod])
        wait_until(lambda: set(multiselected()) == {n1, n2}, timeout=5, what="Cmd-click selects n2")
        assert self.call("tab.get", tab=n1)["active"] is True
        assert self.call("tab.get", tab=n2)["active"] is False
        assert self.call("tab.get", tab=n2)["loaded"] is False

        # Cmd/Ctrl-click again removes it from selection while keeping n1 active and n2 asleep.
        click_tab(n2, [mod])
        wait_until(lambda: multiselected() == [], timeout=5, what="Cmd-click deselects n2")
        assert self.call("tab.get", tab=n1)["active"] is True
        assert self.call("tab.get", tab=n2)["loaded"] is False

        # Deselecting the active tab while another stays selected brings that other tab into view.
        click_tab(n3, [mod])
        wait_until(lambda: set(multiselected()) == {n1, n3}, timeout=5, what="Cmd-click selects n3")
        assert self.call("tab.get", tab=n1)["active"] is True
        click_tab(n1, [mod])
        wait_until(
            lambda: self.call("tab.get", tab=n3)["active"] is True and multiselected() == [],
            timeout=5,
            what="deselecting active tab activates n3",
        )

        # 2. Plain click clears selection and activates the clicked tab.
        click_tab(n1, [mod])
        wait_until(lambda: set(multiselected()) == {n3, n1}, timeout=5, what="n3 and n1 selected")
        click_tab(p1)
        wait_until(
            lambda: self.call("tab.get", tab=p1)["active"] is True and multiselected() == [],
            timeout=5,
            what="plain click activates p1 and clears selection",
        )

        # 3. Shift-click selects across the pinned/normal boundary, skips the collapsed folder,
        # keeps p1 active, keeps n2 sleeping, and does not select text.
        vis = visible_ids()
        assert p1 in vis and n2 in vis and f1 not in vis, (vis, p1, n2, f1)
        folder_between = self.sidebar_eval(
            f'(() => {{ const p = document.querySelector(\'[role=tab][data-id="{p1}"]\');'
            f' const f = document.querySelector(\'[data-open="folder"][data-id="{fold}"][collapsed]\');'
            f' const n = document.querySelector(\'[role=tab][data-id="{n2}"]\');'
            ' return Boolean(p && f && n && (p.compareDocumentPosition(f) & 4)'
            ' && (f.compareDocumentPosition(n) & 4)); })()'
        )
        assert folder_between, (vis, fold)
        expected_range = vis[vis.index(p1):vis.index(n2) + 1]
        assert p1 in expected_range and n1 in expected_range and n2 in expected_range
        assert f1 not in expected_range

        click_tab(n2, ["Shift"])
        wait_until(
            lambda: multiselected() == expected_range,
            timeout=5,
            what="Shift-click range across pinned/normal skipping collapsed folder",
        )
        assert self.call("tab.get", tab=p1)["active"] is True
        assert self.call("tab.get", tab=n2)["loaded"] is False
        assert self.sidebar_eval("window.getSelection()?.toString() || ''") == ""

        # Plain Shift-click replaces the earlier selection.
        shorter = vis[vis.index(p1):vis.index(n1) + 1]
        click_tab(n1, ["Shift"])
        wait_until(
            lambda: multiselected() == shorter,
            timeout=5,
            what="plain Shift-click replaces selection",
        )
        assert n2 not in multiselected()

        # 4. Cmd+Shift-click adds a new range from the last Cmd-clicked anchor.
        click_tab(n4, [mod])
        wait_until(
            lambda: set(multiselected()) == set(shorter) | {n4},
            timeout=5,
            what="Cmd-click adds n4 as new anchor",
        )
        added = vis[vis.index(n4):vis.index(n5) + 1]
        click_tab(n5, [mod, "Shift"])
        wait_until(
            lambda: set(multiselected()) == set(shorter) | set(added),
            timeout=5,
            what="Cmd+Shift-click adds range",
        )
        assert self.call("tab.get", tab=p1)["active"] is True
        assert n2 not in multiselected() and n3 not in multiselected()

        # 5. Tab menu "Close" on a selected tab closes exactly the selected tabs.
        click_tab(n3)
        wait_until(
            lambda: self.call("tab.get", tab=n3)["active"] is True and multiselected() == [],
            timeout=5,
            what="plain click activates n3",
        )
        close_targets = vis[vis.index(n3):vis.index(n4) + 1]
        assert set(close_targets) == {n3, n4}, close_targets
        click_tab(n4, ["Shift"])
        wait_until(
            lambda: multiselected() == close_targets,
            timeout=5,
            what="select n3..n4 for close",
        )
        before_tabs = {t["id"] for t in flatten_tree_tabs(self.call("sidebar.tree", window=self.window))}
        menu = self.open_tab_menu(n4)
        assert menu["close"]["label"] == f"Close {len(close_targets)} Tabs", menu["close"]
        choose_menu(self.call, self.window, "close")
        expected_remaining = before_tabs - set(close_targets)
        wait_until(
            lambda: {t["id"] for t in flatten_tree_tabs(self.call("sidebar.tree", window=self.window))}
            == expected_remaining,
            timeout=6,
            what="Close closes exactly the selection",
        )
        for kept in (p1, p2, f1, n1, n2, n5):
            assert kept in expected_remaining, kept


def main() -> int:
    flows = {key.removeprefix("check_"): fn for key, fn in vars(Flows).items() if key.startswith("check_")}
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--out-dir", type=Path, default=Path(".re/tab-commands-e2e"))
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
