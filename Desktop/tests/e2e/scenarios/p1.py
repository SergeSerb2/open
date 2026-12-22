"""All 33 P1 parity scenarios (docs/desktop/scenarios/P1.md) for M4 full parity."""

from __future__ import annotations

import base64
import json
import os
import sqlite3
import sys
import tempfile
import time
from pathlib import Path
from dataclasses import dataclass
from typing import Any, Callable

from fixtures_server import FixtureServer
from protocol import (
    ProtocolError,
    ScenarioContext,
    ScenarioFailure,
    wait_until,
)
from scenarios.p0 import (
    bootstrap_start,
    find_folder_in_tree,
    find_space,
    flatten_nodes_tabs,
    flatten_tree_tabs,
    follow_link,
    wait_durable,
)


@dataclass(frozen=True)
class P1ScenarioSpec:
    id: str
    area: str
    title: str
    lane: str  # "loopback" | "network"
    fn: Callable[[Any, FixtureServer, ScenarioContext], None]
    neg_expected_step: str
    open_only: bool = False
    not_testable_on_zen: str | None = None
    startup_zen_prefs: tuple[tuple[str, Any], ...] = ()
    neg_startup_zen_prefs: tuple[tuple[str, Any], ...] = ()


def check_rendered(ctx: ScenarioContext, state: dict[str, Any]) -> None:
    ctx.assert_ne(state["rendered"], False, "surface control must not be missing or hidden")
    ctx.ref("rendered", state["rendered"])


_TINY_PNG = base64.b64decode(
    "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAADElEQVR4nGP4z8AAAAMBAQDJ/pLvAAAAAElFTkSuQmCC"
)


def lib_element(b: Any, window: int, selector: str, *, timeout: float = 6.0) -> dict[str, Any]:
    return wait_until(
        lambda: b.call("library.rendered", window=window, selector=selector),
        timeout=timeout,
        interval=0.1,
        what=f"Library element {selector}",
    )


def lib_click(b: Any, window: int, selector: str) -> None:
    lib_element(b, window, selector)
    b.call("input.click", window=window, target={"surface": "library", "selector": selector})


def set_element(b: Any, selector: str, *, timeout: float = 6.0) -> dict[str, Any]:
    return wait_until(
        lambda: b.call("settings.rendered", selector=selector),
        timeout=timeout,
        interval=0.1,
        what=f"Settings element {selector}",
    )


def set_click(b: Any, window: int, selector: str) -> None:
    set_element(b, selector)
    b.call("input.click", window=window, target={"surface": "settings", "selector": selector})


# =============================================================================
# Area 1: Library (P1-01 .. P1-02)
# =============================================================================


def p1_01_library_toggle_and_customize(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    if ctx.negative:
        b.call("pref.set", name="library.enabled", value=False)

    ctx.step("after_1")
    res1 = b.call("library.toggle", window=w1)
    st1 = b.call("library.state", window=w1)
    ctx.assert_eq(res1["open"], True, "library opened")
    ctx.assert_eq(st1["open"], True, "library.state open is true")
    check_rendered(ctx, st1)
    ctx.assert_non_empty(st1["sections"], "library sections non-empty")
    ctx.ref("sections", st1["sections"])
    ctx.assert_eq(st1["sidebar_toggle_disabled"], True, "sidebar toggle disabled while Library open")

    ctx.step("after_2")
    r_dl = b.call("library.toggle", window=w1, tab="downloads")
    ctx.assert_eq(r_dl["active_tab"], "downloads", "switched to downloads section")
    r_hist = b.call("library.toggle", window=w1, tab="history")
    ctx.assert_eq(r_hist["active_tab"], "history", "switched to history section")

    ctx.step("after_3")
    c_on = b.call("library.customize", window=w1, enabled=True)
    ctx.assert_eq(c_on["customizing"], True, "entered customize mode")
    h1 = b.call("library.set_tab_hidden", window=w1, tab="boosts", hidden=True)
    ctx.assert_true("boosts" in h1["hidden_tabs"], "boosts hidden in rail", actual=h1)

    # Attempt to hide every remaining section; the last visible one must be rejected.
    rejected_last = False
    for sec in st1["sections"]:
        if sec == "boosts":
            continue
        try:
            b.call("library.set_tab_hidden", window=w1, tab=sec, hidden=True)
        except ProtocolError as pe:
            ctx.assert_eq(pe.code, "rejected", "hiding last visible tab returns rejected")
            rejected_last = True
            break
    ctx.assert_true(rejected_last, "must reject hiding the last remaining Library section")

    ctx.step("after_4")
    r_close = b.call("library.toggle", window=w1)
    st4 = b.call("library.state", window=w1)
    ctx.assert_eq(r_close["open"], False, "library closed")
    ctx.assert_eq(st4["open"], False, "library.state open is false")
    ctx.assert_eq(st4["rendered"], False, "closed drawer is not rendered")
    ctx.assert_eq(st4["customizing"], False, "customize mode exited on close")
    ctx.assert_eq(st4["sidebar_toggle_disabled"], False, "sidebar toggle re-enabled on close")

    if ctx.is_open() and not ctx.negative:
        ctx.step("open_library_sections_ui")
        # Restore boosts tab visibility so all 6 sections are exercised, and verify rail hide/show UI (L7).
        b.call("library.toggle", window=w1, tab="history")
        b.call("library.customize", window=w1, enabled=True)
        for sec in st1["sections"]:
            b.call("library.set_tab_hidden", window=w1, tab=sec, hidden=False)
        lib_click(b, w1, '.rail-tab[data-section="boosts"] .rail-tab-toggle')
        b.call("library.customize", window=w1, enabled=False)
        wait_until(
            lambda: b.call("library.rendered", window=w1, selector='.rail-tab[data-section="boosts"]') is None,
            timeout=5.0,
            interval=0.1,
            what="hidden section omitted from rail outside Customize mode",
        )
        b.call("library.customize", window=w1, enabled=True)
        lib_click(b, w1, '.rail-tab[data-section="boosts"] .rail-tab-toggle')
        b.call("library.customize", window=w1, enabled=False)
        lib_element(b, w1, '.rail-tab[data-section="boosts"]')
        b.call("library.toggle", window=w1)

        # 1) Spaces section: create Space S2, open Spaces section, click S2 card to activate.
        s2 = b.call("space.create", window=w1, name="Studio")["space"]
        b.call("library.toggle", window=w1, tab="spaces")
        lib_element(b, w1, f'.space-card[data-space-id="{s1}"]')
        lib_click(b, w1, f'.space-card[data-space-id="{s2}"] .space-card-title')
        wait_until(
            lambda: b.call("sidebar.tree", window=w1)["active_space"] == s2
            and not b.call("library.state", window=w1)["open"],
            timeout=6.0,
            interval=0.1,
            what="clicking Space card activated S2 and closed Library",
        )

        # 2) Space Routing section: add rule via real UI, verify real navigation routes to S2, then delete rule.
        b.call("space.activate", window=w1, space=s1)
        b.call("library.toggle", window=w1, tab="space-routing")
        lib_click(b, w1, "#routing-add-btn")
        lib_click(b, w1, "#routing-pattern")
        b.call("input.type", window=w1, text="alt.test")
        lib_click(b, w1, f'.routing-space-chip[data-space-id="{s2}"]')
        lib_click(b, w1, "#routing-save-btn")
        lib_element(b, w1, '.routing-rule[data-reference="alt.test"]')
        rules_now = b.call("space_routing.list_rules")["rules"]
        ctx.assert_true(
            any(r["reference"] == "alt.test" and r["open_in"] == s2 for r in rules_now),
            "routing rule persisted via Library UI",
            actual=rules_now,
        )
        b.call("library.toggle", window=w1)

        routed_url = f"{fx.alt_origin}/p/lib-routed"
        routed_tab = b.call("tab.open", window=w1, url=routed_url, foreground=True)["tab"]
        b.wait_for_load(routed_tab, expected_url=routed_url)
        wait_until(
            lambda: b.call("tab.get", tab=routed_tab, window=w1)["space"] == s2,
            timeout=5.0,
            interval=0.1,
            what="UI-created Space Routing rule routed navigation into S2",
        )
        b.call("library.toggle", window=w1, tab="space-routing")
        lib_click(b, w1, '.routing-rule[data-reference="alt.test"] .routing-delete')
        wait_until(
            lambda: not any(r["reference"] == "alt.test" for r in b.call("space_routing.list_rules")["rules"]),
            timeout=5.0,
            interval=0.1,
            what="routing rule deleted via Library UI",
        )
        b.call("library.toggle", window=w1)
        b.call("space.activate", window=w1, space=s1)

        # A removed Space must not leave hidden normal or pinned tabs in the strip.
        pin = b.call("tab.open", window=w1, url=fx.url("p/lib-pin"), space=s2, foreground=False)["tab"]
        b.wait_for_load(pin, expected_url=fx.url("p/lib-pin"))
        b.call("tab.set_kind", tab=pin, kind="pinned")
        b.call("library.toggle", window=w1, tab="spaces")
        lib_click(b, w1, f'.space-card[data-space-id="{s2}"] .space-delete')
        lib_click(b, w1, "#confirm-ok")
        wait_until(lambda: find_space(b.call("sidebar.tree", window=w1), s2) is None,
                   what="deleted Space disappeared")
        for victim in (pin, routed_tab):
            try:
                b.call("tab.get", tab=victim)
            except ProtocolError as exc:
                ctx.assert_eq(exc.code, "no_such_tab", "owned tab closed")
            else:
                raise AssertionError("deleted Space left its tab running")
        b.call("library.toggle", window=w1)

        # 3) Boosts section: create Boost, toggle via UI, open existing Site Control Boost editor via UI.
        b_url = fx.url("p/lib-boost")
        b_tab = b.call("tab.open", window=w1, url=b_url, space=s1, foreground=True)["tab"]
        b.wait_for_load(b_tab, expected_url=b_url)
        created_boost = b.call("boosts.create", domain="fixture.test", name="Bright", custom_css="body{color:green}")
        b.call("library.toggle", window=w1, tab="boosts")
        boost_row = f'.boost-row[data-id="{created_boost["id"]}"]'
        lib_element(b, w1, boost_row)
        lib_click(b, w1, f"{boost_row} .boost-toggle")
        wait_until(
            lambda: b.call("boosts.state", domain="fixture.test")["active_id"] != created_boost["id"],
            timeout=5.0,
            interval=0.1,
            what="Boost toggled inactive via Library UI",
        )
        lib_click(b, w1, f"{boost_row} .boost-toggle")
        wait_until(
            lambda: b.call("boosts.state", domain="fixture.test")["active_id"] == created_boost["id"],
            timeout=5.0,
            interval=0.1,
            what="Boost toggled active via Library UI",
        )
        lib_click(b, w1, f"{boost_row} .boost-edit")
        wait_until(
            lambda: b.call("site_control.state", window=w1).get("open") is True
            and b.call("site_control.rendered", window=w1, selector="#boost-editor") is not None,
            timeout=6.0,
            interval=0.1,
            what="Boost Edit in Library opened Site Control Boost editor",
        )
        b.call("site_control.close", window=w1)

        # 4) Media section: opt-in, skip dotfiles/symlinks, open lightbox, Escape closes lightbox only.
        with tempfile.TemporaryDirectory(prefix="open-lib-media-") as tmpdir:
            media_dir = Path(tmpdir)
            (media_dir / "photo.png").write_bytes(_TINY_PNG)
            (media_dir / ".secret.png").write_bytes(_TINY_PNG)
            symlink_path = media_dir / "link.png"
            os.symlink(media_dir / "photo.png", symlink_path)
            ctx.assert_true(symlink_path.is_symlink(), "media symlink fixture created")
            b.call("pref.set", name="library.media.folders", value=str(media_dir))
            b.call("pref.set", name="library.media.enabled", value=False)
            b.call("library.toggle", window=w1, tab="media")
            ctx.assert_true(media_dir.name in lib_element(b, w1, "#media-optin")["text"],
                            "opt-in identifies the configured folder")
            lib_click(b, w1, "#media-enable-btn")
            lib_element(b, w1, '.media-card[data-name="photo.png"]')
            ctx.assert_eq(
                b.call("library.rendered", window=w1, selector='.media-card[data-name=".secret.png"]'),
                None,
                "Media scanner skips hidden dotfiles",
            )
            ctx.assert_eq(
                b.call("library.rendered", window=w1, selector='.media-card[data-name="link.png"]'),
                None,
                "Media scanner skips symlinks",
            )
            lib_click(b, w1, '.media-card[data-name="photo.png"]')
            lib_element(b, w1, "#media-preview")
            lib_element(b, w1, "#media-preview img")

            def decoded_width():
                return panel_read(b, w1, "library", "document.querySelector('#media-preview img')?.naturalWidth")

            wait_until(lambda: decoded_width() == 1, what="preview decoded the original image")
            b.call("input.key", window=w1, chord="Escape", surface="library")
            wait_until(lambda: b.call("library.rendered", window=w1, selector="#media-preview") is None,
                       what="lightbox closed before refresh")
            (media_dir / "photo.png").write_bytes(base64.b64decode(
                "iVBORw0KGgoAAAANSUhEUgAAAAIAAAABCAIAAAB7QOjdAAAADUlEQVR4nGP4z8AARAAI/gH/xp559wAAAABJRU5ErkJggg=="
            ))
            lib_click(b, w1, "#media-refresh-btn")
            wait_until(lambda: panel_read(b, w1, "library",
                                          "document.querySelector('.media-card img')?.naturalWidth") == 2,
                       what="grid decoded the replacement image")
            lib_click(b, w1, '.media-card[data-name="photo.png"]')
            wait_until(lambda: decoded_width() == 2, what="preview decoded the replacement image")
            b.call("input.key", window=w1, chord="Escape", surface="library")
            wait_until(
                lambda: b.call("library.rendered", window=w1, selector="#media-preview") is None,
                timeout=5.0,
                interval=0.1,
                what="Escape closed media lightbox",
            )
            ctx.assert_eq(b.call("library.state", window=w1)["open"], True, "Library stayed open after lightbox Escape")
            b.call("input.key", window=w1, chord="Escape", surface="library")
            wait_until(
                lambda: b.call("library.state", window=w1)["open"] is False,
                timeout=5.0,
                interval=0.1,
                what="second Escape closed Library drawer",
            )

        # 5) Downloads section: live slow download -> Pause -> Cancel via real UI clicks.
        dl_url = fx.url("download-trigger")
        dl_tab = b.call("tab.open", window=w1, url=dl_url, space=s1, foreground=True)["tab"]
        b.wait_for_load(dl_tab, expected_url=dl_url)
        b.call("input.click", window=w1, target={"surface": "page", "tab": dl_tab, "selector": "#start-download"})
        b.call("library.toggle", window=w1, tab="downloads")
        lib_element(b, w1, '.download-row[data-state="in_progress"]', timeout=10.0)
        lib_click(b, w1, '.download-row[data-state="in_progress"] .dl-pause')
        lib_element(b, w1, '.download-row[data-state="paused"]', timeout=6.0)
        lib_click(b, w1, '.download-row[data-state="paused"] .dl-cancel')
        lib_element(b, w1, '.download-row[data-state="cancelled"]', timeout=6.0)
        b.call("library.toggle", window=w1)


def p1_02_library_history_closed_tabs(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("step_1")
    url_closed = fx.url("p/lib-closed")
    url_stay = fx.url("p/lib-stay")
    t1 = b.call("tab.open", window=w1, url=url_closed, space=s1, foreground=True)["tab"]
    t2 = b.call("tab.open", window=w1, url=url_stay, space=s1, foreground=True)["tab"]
    b.wait_for_load(t1, expected_url=url_closed)
    b.wait_for_load(t2, expected_url=url_stay)
    if not ctx.negative:
        b.call("tab.close", tab=t1)
        time.sleep(0.2)

    ctx.step("after_2")
    b.call("library.toggle", window=w1, tab="history")
    check_rendered(ctx, b.call("library.state", window=w1))
    items = b.call("library.history_items", window=w1, closed_tabs=True)
    ctx.assert_non_empty(items, "closed tabs list non-empty")
    urls = [it["url"] for it in items]
    ctx.assert_true(url_closed in urls, "closed tab URL listed in Library closed tabs", actual=urls)

    ctx.step("after_3")
    restored = b.call("library.history_restore", window=w1, url=url_closed)["tab"]
    b.wait_for_load(restored, expected_url=url_closed)
    tree3 = b.call("sidebar.tree", window=w1)
    ctx.assert_true(
        any(t["url"] == url_closed for t in flatten_tree_tabs(tree3)),
        "restored tab present in sidebar tree",
    )

    if ctx.is_open() and not ctx.negative:
        ctx.step("open_history_duplicate_restore_ui")
        duplicate = fx.url("p/history-shared")
        for name in ("older", "newer"):
            start = fx.url(f"p/history-{name}")
            tab = b.call("tab.open", window=w1, url=start, foreground=True)["tab"]
            b.wait_for_load(tab, expected_url=start)
            b.call("tab.navigate", tab=tab, url=duplicate)
            b.wait_for_load(tab, expected_url=duplicate)
            b.call("tab.close", tab=tab)
        before = active_tab_id(b, w1)
        if not b.call("library.state", window=w1)["open"]:
            b.call("library.toggle", window=w1, tab="history")
        lib_click(b, w1, "#history-mode-closed")
        def closed_ids():
            selector = f'.history-row[data-url="{duplicate}"]'
            ids = panel_read(b, w1, "library",
                             f"Array.from(document.querySelectorAll({json.dumps(selector)}), r => r.dataset.closedId)")
            return ids if len(ids) == 2 else None

        rows = wait_until(closed_ids, what="both closed tabs with the same URL")
        ctx.assert_true(rows[0] != rows[1], "closed tabs have distinct IDs")
        b.call("input.click", window=w1, modifiers=["Accel"],
               target={"surface": "library", "selector": f'.history-row[data-closed-id="{rows[1]}"] .row-main'})
        background = wait_until(lambda: next((t for t in flatten_tree_tabs(b.call("sidebar.tree", window=w1))
                                             if t["url"] == duplicate), None), what="older tab restored")
        ctx.assert_eq(active_tab_id(b, w1), before, "background restore preserved focus")
        history = b.call("tab.get", tab=background["id"], history=True)["history"]
        ctx.assert_eq([e["url"] for e in history["entries"]], [fx.url("p/history-older"), duplicate],
                      "older row restored its own Back history")
        lib_click(b, w1, f'.history-row[data-closed-id="{rows[0]}"] .row-main')
        wait_until(lambda: not b.call("library.state", window=w1)["open"], what="foreground restore dismissed drawer")
        history = b.call("tab.get", tab=active_tab_id(b, w1), history=True)["history"]
        ctx.assert_eq([e["url"] for e in history["entries"]], [fx.url("p/history-newer"), duplicate],
                      "foreground row restored its own Back history")

        ctx.step("open_history_sort_forget_clear_ui")
        url_alpha = fx.url("p/hist-alpha")
        url_alt1 = f"{fx.alt_origin}/p/hist-alt-1"
        url_alt2 = f"{fx.alt_origin}/p/hist-alt-2"
        ta = b.call("tab.open", window=w1, url=url_alpha, space=s1, foreground=True)["tab"]
        b.wait_for_load(ta, expected_url=url_alpha)
        tb = b.call("tab.open", window=w1, url=url_alt1, space=s1, foreground=True)["tab"]
        b.wait_for_load(tb, expected_url=url_alt1)
        b.call("tab.navigate", tab=tb, url=url_alt2)
        b.wait_for_load(tb, expected_url=url_alt2)

        if not b.call("library.state", window=w1)["open"]:
            b.call("library.toggle", window=w1, tab="history")
        lib_click(b, w1, "#history-mode-all")
        lib_element(b, w1, f'.history-row[data-url="{url_alpha}"]')
        lib_element(b, w1, f'.history-row[data-url="{url_alt2}"]')

        # Exercise sort controls via real UI clicks.
        lib_click(b, w1, '[data-history-sort="mostvisited"]')
        wait_until(lambda: panel_read(b, w1, "library",
                                     "document.querySelector('.history-row')?.dataset.url") == duplicate,
                   what="Most Visited puts the repeated URL before newer single visits")
        ctx.assert_eq(
            lib_element(b, w1, '[data-history-sort="mostvisited"]')["checked"],
            True,
            "Most Visited sort active",
        )
        lib_click(b, w1, '[data-history-sort="site"]')
        wait_until(lambda: panel_read(b, w1, "library",
                                     "document.querySelector('.group-heading')?.textContent") == "alt.test",
                   what="site grouping lists alt.test before fixture.test")
        ctx.assert_eq(
            lib_element(b, w1, '[data-history-sort="site"]')["checked"],
            True,
            "By Site sort active",
        )
        lib_click(b, w1, '[data-history-sort="date"]')

        # Forget single entry via UI and assert real history deletion.
        lib_click(b, w1, f'.history-row[data-url="{url_alpha}"] .history-forget-btn')
        wait_until(
            lambda: all(r["url"] != url_alpha for r in b.call("library.history_items", window=w1, closed_tabs=False)),
            timeout=6.0,
            interval=0.1,
            what="forgotten history URL removed from HistoryService",
        )

        # Forget This Site via UI (with confirmation) and assert all alt.test visits gone while control site stays.
        lib_click(b, w1, '.history-row[data-host="alt.test"] .history-forget-site-btn')
        lib_click(b, w1, "#confirm-ok")
        wait_until(
            lambda: all("alt.test" not in r["url"] for r in b.call("library.history_items", window=w1, closed_tabs=False))
            and any(url_stay == r["url"] for r in b.call("library.history_items", window=w1, closed_tabs=False)),
            timeout=6.0,
            interval=0.1,
            what="Forget This Site removed all alt.test visits while keeping unrelated control site",
        )

        # Clear History via UI and assert history is empty.
        lib_click(b, w1, "#history-clear-btn")
        lib_click(b, w1, '[data-clear-range="all"]')
        lib_click(b, w1, "#confirm-ok")
        wait_until(
            lambda: len(b.call("library.history_items", window=w1, closed_tabs=False)) == 0,
            timeout=6.0,
            interval=0.1,
            what="Clear History emptied real history",
        )
        b.call("library.toggle", window=w1)


# =============================================================================
# Area 2: Little Open (P1-03 .. P1-04)
# =============================================================================


def panel_read(b: Any, window: int, surface: str, expression: str) -> Any:
    return b.call("page.eval", target={"surface": surface, "window": window}, js=expression)


def active_tab_id(b: Any, window: int) -> str:
    return next(w["active_tab"] for w in b.call("window.list") if w["id"] == window)


def panel_click(b: Any, window: int, surface: str, selector: str) -> None:
    wait_until(lambda: panel_read(b, window, surface,
               f"!!document.querySelector({json.dumps(selector)})?.checkVisibility()"),
               timeout=6, interval=.05, what=f"visible {surface} {selector}")

    def click_when_drawn():
        # DOM layout can precede the next native input-region update.
        try:
            b.call("input.click", window=window, target={
                "surface": surface, "tab": active_tab_id(b, window), "selector": selector})
        except ProtocolError as error:
            if error.code == "not_visible":
                return False
            raise
        return True

    wait_until(click_when_drawn, timeout=6, interval=.05, what=f"hit-testable {surface} {selector}")


def p1_03_little_window_chrome_and_promote(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("step_1")
    s2 = b.call("space.create", window=w1, name="Work")["space"]
    n0 = len(flatten_tree_tabs(b.call("sidebar.tree", window=w1)))

    ctx.step("after_2")
    url1 = fx.url("p/little-1")
    if ctx.is_open() and not ctx.negative:
        container = b.call("container.create", name="Reading")["container"]
    if ctx.negative:
        wl = b.call("window.new", synced=False)["window"]
    else:
        wl = b.call("little_window.open", url=url1)["window"]
    st2 = b.call("little_window.state", window=wl)
    ctx.assert_eq(st2["is_little"], True, "window is Little Open")
    ctx.assert_eq(st2["urlbar_only"], False, "full Little Open is not urlbar-only")
    ctx.assert_eq(st2["sidebar_visible"], False, "Little Open hides sidebar")
    ctx.assert_eq(st2["open_in_space_visible"], True, "Open in Space button visible")
    check_rendered(ctx, st2)
    wins = b.call("window.list")
    wl_meta = next(w for w in wins if w["id"] == wl)
    ctx.assert_eq(wl_meta["kind"], "little", "window.list kind is little")
    ctx.assert_eq(wl_meta["synced"], False, "Little Open is unsynced")
    ctx.ref("default_width", st2["width"], compare_tol=40.0)
    ctx.ref("default_height", st2["height"], compare_tol=40.0)

    ctx.step("after_3")
    if ctx.is_open():
        first = active_tab_id(b, wl)
        b.wait_for_load(first, expected_url=url1)
        ctx.assert_true("Little Open" in b.call("little_window.state", window=wl)["window_title"],
                        "Little Open title suffix")
        panel_click(b, wl, "little", ".intro button")
        wait_until(lambda: panel_read(b, wl, "little", "!document.querySelector('.intro')"),
                   what="introduction dismissed")
        b.call("input.click", window=wl,
               target={"surface": "page", "tab": first, "selector": "#save"})
        wait_until(lambda: panel_read(b, wl, "little", """(() => {
            const card = document.querySelector('.download');
            return card?.innerText.includes('receipt.txt') &&
                   card.innerText.includes('Complete') && card.innerText.includes('fixture.test');
        })()"""), timeout=10, what="completed download card with name and host")
        receipt = b.profile_dir / "Default" / "Downloads" / "receipt.txt"
        ctx.assert_true("Page receipt" in receipt.read_text(), "real downloaded document")
        panel_click(b, wl, "little", '[aria-label="Dismiss download"]')
        wait_until(lambda: panel_read(b, wl, "little", "!document.querySelector('.download')"),
                   what="download card dismissed")
        ctx.assert_true(receipt.exists(), "dismissing a completed download keeps the file")
        panel_click(b, wl, "little", ".container")
        panel_click(b, wl, "little", f'.containers:popover-open [data-id="container:{container}"]')
        switched = wait_until(lambda: t if (t := active_tab_id(b, wl)) != first else None,
                              what="reopened in selected container")
        b.wait_for_load(switched, expected_url=url1)
        ctx.assert_eq(b.call("tab.get", tab=switched)["container"], container, "container changed")
    url2 = fx.url("p/little-2")
    t_l2 = b.call("tab.open", window=wl, url=url2, foreground=True)["tab"]
    b.wait_for_load(t_l2, expected_url=url2)
    ctx.assert_eq(
        len(flatten_tree_tabs(b.call("sidebar.tree", window=w1))),
        n0,
        "regular window W1 tab count unchanged while browsing in Little Open",
    )

    ctx.step("after_4")
    if ctx.is_open():
        panel_click(b, wl, "little", '[aria-label="Choose Space"]')
        panel_click(b, wl, "little", f'.picker:popover-open [data-space="{s2}"]')
    else:
        b.call("little_window.open_in_space", window=wl, space=s2)
    wait_until(
        lambda: all(w["id"] != wl for w in b.call("window.list")),
        timeout=10.0,
        interval=0.1,
        what="Little Open closed after promote",
    )
    tree4 = b.call("sidebar.tree", window=w1)
    ctx.assert_eq(tree4["active_space"], s2, "W1 switched to target Space S2")
    sp2 = find_space(tree4, s2)
    assert sp2 is not None
    sp2_urls = [t["url"] for t in flatten_nodes_tabs(sp2["tabs"])]
    ctx.assert_true(url1 in sp2_urls, "url1 promoted into S2", actual=sp2_urls)
    ctx.assert_true(url2 in sp2_urls, "url2 promoted into S2", actual=sp2_urls)
    ctx.assert_true(sp2_urls.index(url1) < sp2_urls.index(url2), "promotion preserves tab order")

    ctx.step("after_5")
    closed_url = fx.url("p/regular-closed")
    closed = b.call("tab.open", window=w1, url=closed_url, foreground=True)["tab"]
    b.wait_for_load(closed, expected_url=closed_url)
    b.call("tab.close", tab=closed)
    before = b.call("library.state", window=w1)["closed_window_count"]
    little_url = fx.url("p/little-excluded")
    child = b.call("little_window.open", url=little_url)["window"]
    if ctx.is_open():
        ctx.assert_true(panel_read(b, child, "little", "!document.querySelector('.intro')"),
                        "intro dismissal survives closing the window")
    extra_url = fx.url("p/little-closed")
    extra = b.call("tab.open", window=child, url=extra_url, foreground=True)["tab"]
    b.wait_for_load(extra, expected_url=extra_url)
    keep_url = fx.url("p/regular-saved")
    keep = b.call("tab.open", window=w1, url=keep_url, foreground=True)["tab"]
    b.wait_for_load(keep, expected_url=keep_url)
    wait_durable(b, [keep])
    ctx.assert_eq(b.call("session.status", tab=extra)["saved"], None, "Little Open omitted from live session")
    b.call("tab.close", tab=extra)
    b.call("window.close", window=child)
    wait_until(lambda: all(w["id"] != child for w in b.call("window.list")),
               timeout=10, interval=0.1, what="Little Open closed without promotion")
    b.call("library.toggle", window=w1, tab="history")
    state = b.call("library.state", window=w1)
    ctx.assert_eq(state["closed_window_count"], before, "no Little Open in closed windows")
    recent = [row["url"] for row in b.call("library.history_items", window=w1, closed_tabs=True)]
    ctx.assert_true(closed_url in recent, "regular closed tab recorded", actual=recent)
    ctx.assert_true(not {extra_url, little_url}.intersection(recent), "no Little Open in closed tabs")
    b.quit()
    b.relaunch()
    windows = b.call("window.list")
    ctx.assert_eq(len(windows), 1, "only regular window restored")
    restored = flatten_tree_tabs(b.call("sidebar.tree", window=windows[0]["id"]))
    urls = [tab["url"] for tab in restored]
    ctx.assert_true(keep_url in urls, "regular tab restored", actual=urls)
    ctx.assert_true(not {extra_url, little_url}.intersection(urls), "Little Open absent after restore")
    ctx.ref("restored_window_count", len(windows))


def p1_04_little_window_urlbar_only(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)
    n0 = len(flatten_tree_tabs(b.call("sidebar.tree", window=w1)))

    ctx.step("after_2")
    if ctx.negative:
        wl = b.call("little_window.open", url=fx.url("p/little-not-compact"))["window"]
    else:
        wl = b.call("little_window.open")["window"]
    st2 = b.call("little_window.state", window=wl)
    ctx.assert_eq(st2["is_little"], True, "window is Little Open")
    ctx.assert_eq(st2["urlbar_only"], True, "Little Open without URL starts urlbar-only")
    check_rendered(ctx, st2)
    ctx.assert_eq(st2["sidebar_visible"], False, "sidebar hidden")
    ctx.ref("urlbar_only_width", st2["width"], compare_tol=40.0)

    ctx.step("after_3")
    b.call("input.key", window=wl, chord="Escape")
    wait_until(
        lambda: all(w["id"] != wl for w in b.call("window.list")),
        timeout=8.0,
        interval=0.1,
        what="urlbar-only Little Open dismissed on Escape",
    )
    ctx.assert_eq(
        len(flatten_tree_tabs(b.call("sidebar.tree", window=w1))),
        n0,
        "W1 tab count unchanged after Escape dismiss",
    )

    if ctx.is_open():
        address = fx.url("p/expanded")
        field = b.call("little_window.open")["window"]
        b.call("input.type", window=field, text=address)
        b.call("input.key", window=field, chord="Enter")
        def expanded():
            for win in b.call("window.list"):
                if win["kind"] == "little" and not b.call("little_window.state", window=win["id"])["urlbar_only"]:
                    return win
        full = wait_until(expanded, timeout=10, interval=.1, what="Little Open expanded")
        b.wait_for_load(full["active_tab"], expected_url=address)
        state = b.call("little_window.state", window=full["id"])
        ctx.assert_true(state["height"] > st2["height"], "window grew on navigation")
        ctx.assert_true(state["open_in_space_visible"], "promotion is available")
        panel_click(b, full["id"], "little", ".promote")
        wait_until(lambda: len(b.call("window.list")) == 1, what="promoted window closed")
        ctx.assert_eq(b.call("tab.get", tab=active_tab_id(b, w1))["url"], address,
                      "navigation survived promotion")


# =============================================================================
# Area 3: Space routing (P1-05 .. P1-06)
# =============================================================================


def p1_05_space_routing_rules_and_containers(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("step_1_2")
    c2 = b.call("container.create", name="WorkC")["container"]
    c3 = b.call("container.create", name="CustomC")["container"]
    s2 = b.call("space.create", window=w1, name="Work", container=c2)["space"]

    rules = [
        {"reference": "https://www.Example.com/", "open_in": s2, "match_type": "equal-to"},
        {"reference": r"^https://sub[0-9]+\.test\.org", "open_in": s2, "match_type": "regex"},
        {"reference": "[unclosed", "open_in": s2, "match_type": "regex"},
    ]
    if not ctx.negative:
        rules.insert(0, {"reference": "alt.test", "open_in": s2, "match_type": "contains"})
    res = b.call("space_routing.set_rules", rules=rules, default_external="little-window")
    ctx.assert_true(res["count"] >= 3, "rules persisted")

    ctx.step("after_3")
    ctx.assert_eq(
        b.call("space_routing.match", url="http://example.com")["target"],
        s2,
        "equal-to matches http://example.com ignoring scheme/www/slash",
    )
    ctx.assert_eq(
        b.call("space_routing.match", url="https://example.com/sub")["target"],
        "most-recent-space",
        "equal-to rejects subpath",
    )
    ctx.assert_eq(
        b.call("space_routing.match", url="https://SUB42.test.org/x")["target"],
        s2,
        "regex matches case-insensitively",
    )
    ctx.assert_eq(
        b.call("space_routing.match", url="https://unmatched.invalid/", from_external=True)["target"],
        "little-window",
        "unmatched external link defaults to little-window",
    )

    ctx.step("after_4")
    alt_url1 = f"{fx.alt_origin}/p/routed-1"
    t1 = b.call("tab.open", window=w1, url=alt_url1, foreground=True)["tab"]
    b.wait_for_load(t1, expected_url=alt_url1)
    wait_until(
        lambda: b.call("tab.get", tab=t1, window=w1)["space"] == s2,
        timeout=5.0,
        interval=0.1,
        what="T1 routed to Space S2",
    ) if not ctx.negative else time.sleep(0.4)
    t1_info = b.call("tab.get", tab=t1, window=w1)
    ctx.assert_eq(t1_info["space"], s2, "T1 routed to Space S2")
    ctx.assert_eq(t1_info["container"], c2, "T1 inherited S2 container C2")
    ctx.assert_eq(b.call("sidebar.tree", window=w1)["active_space"], s2, "W1 switched to S2")

    ctx.step("after_5")
    b.call("space.activate", window=w1, space=s1)
    alt_url2 = f"{fx.alt_origin}/p/routed-explicit"
    t2 = b.call("tab.open", window=w1, url=alt_url2, container=c3, foreground=True)["tab"]
    b.wait_for_load(t2, expected_url=alt_url2)
    wait_until(
        lambda: b.call("tab.get", tab=t2, window=w1)["space"] == s2,
        timeout=5.0,
        interval=0.1,
        what="T2 routed to Space S2",
    )
    t2_info = b.call("tab.get", tab=t2, window=w1)
    ctx.assert_eq(t2_info["space"], s2, "T2 routed to Space S2")
    ctx.assert_eq(t2_info["container"], c3, "T2 preserved explicit container C3")


def p1_06_space_routing_in_place_redirect(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("step_1_2")
    s2 = b.call("space.create", window=w1, name="Work")["space"]
    target_space = s1 if ctx.negative else s2
    b.call(
        "space_routing.set_rules",
        rules=[{"reference": "alt.test", "open_in": target_space, "match_type": "contains"}],
    )
    origin_url = fx.url("route-origin")
    t1 = b.call("tab.open", window=w1, url=origin_url, space=s1, foreground=True)["tab"]
    b.wait_for_load(t1, expected_url=origin_url)

    ctx.step("after_3")
    dest_url = f"{fx.alt_origin}/p/route-dest"
    b.call("input.click", window=w1, target={"surface": "page", "tab": t1, "selector": "a#ext-alt"})
    if not ctx.negative:
        wait_until(
            lambda: any(
                t["url"] == dest_url and t["space"] == s2
                for t in flatten_tree_tabs(b.call("sidebar.tree", window=w1))
            ),
            timeout=8.0,
            interval=0.15,
            what="routed tab opened in S2",
        )
    else:
        time.sleep(0.8)
    tree3 = b.call("sidebar.tree", window=w1)
    sp2 = find_space(tree3, s2)
    assert sp2 is not None
    sp2_urls = [t["url"] for t in flatten_nodes_tabs(sp2["tabs"])]
    ctx.assert_true(dest_url in sp2_urls, "routed destination opened as new tab in S2", actual=sp2_urls)
    t1_after = b.call("tab.get", tab=t1, window=w1)
    ctx.assert_eq(t1_after["space"], s1, "origin tab stayed in S1")
    ctx.assert_eq(t1_after["url"], origin_url, "origin tab preserved original page")
    ctx.assert_eq(tree3["active_space"], s2, "window switched to S2")

    if ctx.is_open():
        ctx.step("open_post_routing")
        b.call("tab.activate", window=w1, tab=t1)
        post_url = f"{fx.alt_origin}/route-post"
        b.call("page.eval", target={"tab": t1}, js=f"""(() => {{
            const form = document.createElement('form');
            form.method = 'POST';
            form.action = {json.dumps(post_url)};
            form.innerHTML = '<input name="payload" value="still here">';
            document.body.append(form);
            setTimeout(() => form.submit(), 0);
            return true;
        }})()""")
        b.wait_for_load(t1, expected_url=post_url)
        body = b.call("page.eval", target={"tab": t1}, js="document.querySelector('#received').textContent")
        ctx.assert_eq(body, "payload=still+here", "routed POST keeps the original form body")
        ctx.assert_eq(b.call("tab.get", tab=t1)["space"], s1, "POST stays in its original Space")
        explicit = b.call("tab.open", window=w1, space=s1, url=dest_url, foreground=False)["tab"]
        b.wait_for_load(explicit, expected_url=dest_url)
        ctx.assert_eq(b.call("tab.get", tab=explicit)["space"], s1, "explicit Space bypasses the throttle")
        routed = b.call("tab.open", window=w1, url=dest_url, foreground=False)["tab"]
        b.wait_for_load(routed, expected_url=dest_url)
        ctx.assert_eq(b.call("tab.get", tab=routed)["space"], s2, "background navigation routes to S2")
        ctx.assert_eq(b.call("sidebar.tree", window=w1)["active_space"], s1, "background routing preserves focus")

        ctx.step("open_background_throttle")
        override = b.call("container.create", name="Route override")["container"]
        b.call("space_routing.set_rules", rules=[
            {"reference": "alt.test", "match_type": "contains", "open_in": s2, "container": override}
        ])
        ctx.assert_eq(b.call("space_routing.list_rules")["rules"][0]["container"], override,
                      "routing rule preserved its Container")
        direct = b.call("tab.open", window=w1, url=dest_url, foreground=False)["tab"]
        b.wait_for_load(direct, expected_url=dest_url)
        ctx.assert_eq(b.call("tab.get", tab=direct)["container"], override, "new tab used rule Container")
        source = b.call("tab.open", window=w1, space=s1, url=origin_url, foreground=False)["tab"]
        b.wait_for_load(source, expected_url=origin_url)
        background_url = f"{fx.alt_origin}/p/background-in-place"
        b.call("page.eval", target={"tab": source}, js=f"location.href={json.dumps(background_url)}; true")
        opened = wait_until(
            lambda: next((tab for tab in flatten_tree_tabs(b.call("sidebar.tree", window=w1))
                          if tab["url"] == background_url and tab["space"] == s2), None),
            timeout=8, interval=.1, what="background in-place request reopened in Work")
        ctx.assert_eq(opened["active"], False, "throttle creates a background tab")
        ctx.assert_eq(opened["container"], override, "same-tab navigation used rule Container")
        ctx.assert_eq(b.call("tab.get", tab=source)["url"], origin_url, "background source survives")
        ctx.assert_eq(b.call("tab.get", tab=t1)["active"], True, "foreground tab retains focus")

        ctx.step("open_redirect_chain")
        b.call("space_routing.set_rules", rules=[
            {"reference": "a.test", "open_in": s2, "match_type": "contains"},
            {"reference": "b.test", "open_in": s1, "match_type": "contains"},
        ])
        before = len(flatten_tree_tabs(b.call("sidebar.tree", window=w1)))
        chain = b.call("tab.open", window=w1, url=f"http://a.test:{fx.port}/route-start", foreground=False)["tab"]
        b.wait_for_load(chain, expected_url=f"http://a.test:{fx.port}/p/route-end")
        ctx.assert_eq(b.call("tab.get", tab=chain)["space"], s2, "first rule owns a.test → b.test → a.test")
        ctx.assert_eq(len(flatten_tree_tabs(b.call("sidebar.tree", window=w1))), before + 1,
                      "redirects keep the original routed tab")
        ctx.assert_eq(b.call("tab.get", tab=t1)["active"], True, "redirects preserve focus")


# =============================================================================
# Area 4: Boosts (P1-07 .. P1-08)
# =============================================================================


def site_element(b: Any, window: int, selector: str) -> dict[str, Any]:
    """Require a visible, hit-testable box in the hosted WebUI."""
    return wait_until(lambda: b.call("site_control.rendered", window=window, selector=selector),
                      timeout=8, interval=.08, what=f"rendered Site Control element {selector}")


def site_click(b: Any, window: int, tab: str, selector: str) -> None:
    site_element(b, window, selector)
    b.call("input.click", window=window, target={"surface": "site", "tab": tab, "selector": selector})


def open_site(b: Any, window: int, tab: str) -> dict[str, Any]:
    b.call("input.click", window=window, target={"surface": "site-button", "tab": tab})
    return site_element(b, window, "#site-control")


def new_editor(b: Any, ctx: ScenarioContext, window: int, tab: str) -> None:
    panel = open_site(b, window, tab)
    ctx.assert_eq(panel["width"], 220, "Site Control width at the sliders button")
    site_click(b, window, tab, "#boost")
    editor = site_element(b, window, "#boost-editor")
    ctx.assert_eq(editor["width"], 184, "Boost editor measured width")
    ctx.assert_eq(site_element(b, window, "#wheel")["height"], 152, "accent picker rendered")
    ctx.assert_eq(site_element(b, window, "#font-19")["text"], "Aa", "last font choice rendered")


def p1_07_boosts_live_css_and_domain_scope(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("step_1")
    url1 = fx.url("p/boost-target")
    url2 = fx.url("p/boost-target-2")
    t = b.call("tab.open", window=w1, url=url1, space=s1, foreground=True)["tab"]
    b.wait_for_load(t, expected_url=url1)
    base_indent = b.call("page.eval", target={"tab": t}, js="getComputedStyle(document.body).textIndent")
    ctx.assert_eq(base_indent, "0px", "baseline textIndent is 0px")

    ctx.step("after_3")
    created = b.call(
        "boosts.create",
        domain="fixture.test",
        name="Fixture Boost",
        custom_css="body { text-indent: 13px !important; }",
        enable_color_boost=True,
        smart_invert=True,
        active=not ctx.negative,
    )
    if not ctx.negative:
        wait_until(
            lambda: b.call("page.eval", target={"tab": t}, js="getComputedStyle(document.body).textIndent") == "13px",
            timeout=5.0,
            interval=0.1,
            what="boost CSS applied live",
        )
    indent3 = b.call("page.eval", target={"tab": t}, js="getComputedStyle(document.body).textIndent")
    ctx.assert_eq(indent3, "13px", "boost custom CSS applied live without reload")
    bst = b.call("boosts.state", domain="fixture.test")
    ctx.assert_eq(bst["enabled"], True, "boosts enabled")
    ctx.assert_eq(bst["active_id"], created["id"], "active boost ID matches")
    if ctx.is_open():
        sheets = b.call("page.eval", target={"tab": t}, js="document.adoptedStyleSheets.length")
        ctx.assert_eq(sheets, 0, "the page cannot inspect the Boost sheet")

    ctx.step("after_4")
    follow_link(b, w1, t, url2)
    indent4 = b.call("page.eval", target={"tab": t}, js="getComputedStyle(document.body).textIndent")
    ctx.assert_eq(indent4, "13px", "same-site navigation keeps boost active")

    ctx.step("after_5")
    alt_url = f"{fx.alt_origin}/p/boost-other"
    b.call("tab.navigate", tab=t, url=alt_url)
    b.wait_for_load(t, expected_url=alt_url)
    indent5 = b.call("page.eval", target={"tab": t}, js="getComputedStyle(document.body).textIndent")
    ctx.assert_eq(indent5, "0px", "cross-domain navigation clears boost")

    if ctx.is_open():
        from concurrent.futures import ThreadPoolExecutor

        ctx.step("open_same_site_zoom")
        original_scale = b.call("page.eval", target={"tab": t}, js="devicePixelRatio")
        b.call("boosts.update", domain="fixture.test", id=created["id"], size_override=1.25)
        b.call("tab.navigate", tab=t, url=url1)
        b.wait_for_load(t, expected_url=url1)
        wait_until(lambda: b.call("page.eval", target={"tab": t}, js="devicePixelRatio") == original_scale * 1.25,
                   timeout=5, interval=.1, what="temporary zoom applied")
        sibling = url1.replace("fixture.test", "sub.fixture.test")
        b.call("page.eval", target={"tab": t}, js=f"location.href={json.dumps(sibling)}; true")
        b.wait_for_load(t, expected_url=sibling)
        ctx.assert_eq(b.call("page.eval", target={"tab": t}, js="devicePixelRatio"), original_scale,
                      "same-site navigation to an unboosted host clears temporary zoom")
        b.call("boosts.update", domain="fixture.test", id=created["id"], size_override=1)

        ctx.step("open_close_during_boost")
        closing = b.call("tab.open", window=w1, url=url2, space=s1, foreground=True)["tab"]
        b.wait_for_load(closing, expected_url=url2)
        # Keep this renderer busy while a second connection submits the change.
        client = b._event_client
        assert client is not None
        with ThreadPoolExecutor(max_workers=1) as executor:
            b.call("page.eval", target={"tab": closing}, js="""(() => {
                setTimeout(() => { const end = performance.now() + 800;
                    while (performance.now() < end) {} }, 0);
                return true;
            })()""")
            future = executor.submit(client.call, "boosts.create", _timeout=8, domain="fixture.test",
                                     name="Closing tab", custom_css="body { color: teal }")
            wait_until(lambda: b.call("boosts.state", domain="fixture.test")["active_id"] != created["id"],
                       timeout=5, interval=0.01, what="Boost saved before closing tab")
            ctx.assert_true(not future.done(), "Boost reply still pending at close")
            b.call("tab.close", tab=closing)
            reply = future.result(timeout=8)
            ctx.assert_true(bool(reply["id"]), "boosts.create replied despite tab closure")
        b.call("boosts.update", domain="fixture.test", id=created["id"], active=True)

    ctx.step("after_6")
    b.call("tab.navigate", tab=t, url=url1)
    b.wait_for_load(t, expected_url=url1)
    if ctx.is_open():
        ctx.step("open_visible_css_editor")
        new_editor(b, ctx, w1, t)
        site_click(b, w1, t, "#font-0")
        wait_until(lambda: b.call("page.eval", target={"tab": t},
                                  js="getComputedStyle(document.querySelector('h1')).fontFamily") == "system-ui",
                   timeout=5, interval=.08, what="System font keyword applied in the page")
        site_element(b, w1, "#font-5:not([title=undefined])")
        site_click(b, w1, t, "#case")
        wait_until(lambda: b.call("page.eval", target={"tab": t},
                                  js="getComputedStyle(document.querySelector('h1')).textTransform") == "uppercase",
                   timeout=5, interval=.08, what="text case from editor applied in the page")
        site_click(b, w1, t, "#code")
        ctx.assert_eq(site_element(b, w1, "#code-editor")["width"], 450, "expanded code editor")
        site_click(b, w1, t, "#css")
        site_element(b, w1, "#css:focus")
        b.call("input.type", window=w1, text="body { text-indent: 21px !important; }")
        wait_until(lambda: b.call("page.eval", target={"tab": t},
                                  js="getComputedStyle(document.body).textIndent") == "21px",
                   timeout=5, interval=.08, what="typed CSS painted without reloading")
        site_click(b, w1, t, "#back")
        site_click(b, w1, t, "#close")
        wait_until(lambda: not b.call("site_control.state", window=w1)["open"],
                   timeout=5, interval=.08, what="editor closed")
        open_site(b, w1, t)
        active = b.call("boosts.state", domain="fixture.test")["active_id"]
        site_click(b, w1, t, f"#toggle-{active}[state=enabled]")
        site_element(b, w1, f"#toggle-{active}[state=disabled]")
        wait_until(lambda: b.call("page.eval", target={"tab": t},
                                  js="getComputedStyle(document.body).textIndent") == "0px",
                   timeout=5, interval=.08, what="visible Boost switch removed CSS")
        site_click(b, w1, t, f"#toggle-{active}")
        site_element(b, w1, f"#toggle-{active}[state=enabled]")
        wait_until(lambda: b.call("page.eval", target={"tab": t},
                                  js="getComputedStyle(document.body).textIndent") == "21px",
                   timeout=5, interval=.08, what="visible Boost switch restored CSS")

        ctx.step("open_visible_boost_transfer")
        site_click(b, w1, t, f"#edit-{active}")
        site_click(b, w1, t, "#boost-share")
        ctx.assert_eq(site_element(b, w1, "#transfer-submit")["text"], "Copy Boost",
                      "share form exposes a local transfer")
        site_click(b, w1, t, "#transfer-submit")
        copied = wait_until(lambda: b.call("site_control.copied_boost", window=w1, id=active),
                            timeout=5, interval=.08, what="Boost JSON on the clipboard")
        ctx.assert_eq(copied, {"domain": "fixture.test", "version": "1",
                               "custom_css": "body { text-indent: 21px !important; }"},
                      "Copy Boost wrote the edited style")
        site_click(b, w1, t, "#boost-name")
        site_click(b, w1, t, "#rename")
        site_element(b, w1, "#rename-input:focus")
        b.call("input.key", window=w1, chord="Escape")
        site_element(b, w1, "#boost-name")
        b.call("page.eval", target={"tab": t}, js="history.pushState(null, '', '#edit'); true")
        site_click(b, w1, t, "#boost-name")
        site_click(b, w1, t, "#reset")
        wait_until(lambda: b.call("page.eval", target={"tab": t},
                                  js="getComputedStyle(document.body).textIndent") == "0px",
                   timeout=5, interval=.08, what="reset cleared the custom style")
        site_click(b, w1, t, "#boost-name")
        site_click(b, w1, t, "#receive")
        site_click(b, w1, t, "#received")
        site_element(b, w1, "#received:focus")
        b.call("input.type", window=w1, text=json.dumps({
            "domain": "fixture.test", "name": "Shared", "zap_selectors": [],
            "custom_css": "body { text-indent: 17px !important; }",
        }))
        site_click(b, w1, t, "#transfer-submit")
        wait_until(lambda: b.call("page.eval", target={"tab": t},
                                  js="getComputedStyle(document.body).textIndent") == "17px",
                   timeout=5, interval=.08, what="received style applied to the real page")
        site_click(b, w1, t, "#close")
        wait_until(lambda: not b.call("site_control.state", window=w1)["open"],
                   timeout=5, interval=.08, what="received Boost editor closed")

        ctx.step("after_6")
    b.call("pref.set", name="boosts.enabled", value=False)
    wait_until(
        lambda: b.call("page.eval", target={"tab": t}, js="getComputedStyle(document.body).textIndent") == "0px",
        timeout=5.0,
        interval=0.1,
        what="boost stripped when boosts.enabled=false",
    )
    ctx.assert_eq(
        b.call("page.eval", target={"tab": t}, js="getComputedStyle(document.body).textIndent"),
        "0px",
        "disabling boosts.enabled removes boost live",
    )


def p1_08_boosts_zap_and_import_sanitization(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("step_1")
    url_zap = fx.url("boost-zap")
    t = b.call("tab.open", window=w1, url=url_zap, space=s1, foreground=True)["tab"]
    b.wait_for_load(t, expected_url=url_zap)
    disp1 = b.call(
        "page.eval",
        target={"tab": t},
        js="getComputedStyle(document.getElementById('ad-banner')).display",
    )
    ctx.assert_ne(disp1, "none", "banner initially visible")

    ctx.step("after_2")
    zaps = [] if ctx.negative else ["#ad-banner"]
    created = b.call("boosts.create", domain="fixture.test", name="Zap Boost", zap_selectors=zaps, active=True)
    if not ctx.negative:
        wait_until(
            lambda: b.call(
                "page.eval",
                target={"tab": t},
                js="getComputedStyle(document.getElementById('ad-banner')).display",
            )
            == "none",
            timeout=5.0,
            interval=0.1,
            what="zapped element hidden",
        )
    disp2 = b.call(
        "page.eval",
        target={"tab": t},
        js="getComputedStyle(document.getElementById('ad-banner')).display",
    )
    keep2 = b.call(
        "page.eval",
        target={"tab": t},
        js="getComputedStyle(document.getElementById('keep-me')).display",
    )
    ctx.assert_eq(disp2, "none", "zapped element has display:none")
    ctx.assert_ne(keep2, "none", "non-zapped content stays visible")

    ctx.step("after_3")
    b.call("boosts.update", domain="fixture.test", id=created["id"], zap_selectors=[])
    wait_until(
        lambda: b.call(
            "page.eval",
            target={"tab": t},
            js="getComputedStyle(document.getElementById('ad-banner')).display",
        )
        != "none",
        timeout=5.0,
        interval=0.1,
        what="un-zapped element visible again",
    )

    if ctx.is_open():
        ctx.step("open_visible_zap")
        new_editor(b, ctx, w1, t)
        site_click(b, w1, t, "#zap")
        site_element(b, w1, "#zap-bar")
        site_element(b, w1, "#selection")
        b.call("input.click", window=w1, target={"surface": "page", "tab": t, "selector": "#ad-banner"})
        site_click(b, w1, t, "#zap-this")
        display = "getComputedStyle(document.getElementById('ad-banner')).display"
        wait_until(lambda: b.call("page.eval", target={"tab": t}, js=display) == "none",
                   timeout=5, interval=.08, what="picked banner hidden in the page")
        # A secondary press enters the button without activating Unhide.
        site_element(b, w1, "#unhide-0")
        b.call("input.click", window=w1, button="right",
               target={"surface": "site", "tab": t, "selector": "#unhide-0"})
        preview = "document.getElementById('ad-banner').hasAttribute('open-zap-unhide')"
        wait_until(lambda: b.call("page.eval", target={"tab": t}, js=preview),
                   timeout=5, interval=.08, what="hover temporarily revealed the banner")
        active = b.call("boosts.state", domain="fixture.test")["active_id"]
        b.call("site_control.close", window=w1)
        wait_until(lambda: not b.call("page.eval", target={"tab": t}, js=preview),
                   timeout=5, interval=.08, what="closing the editor removed the preview")
        ctx.assert_eq(b.call("page.eval", target={"tab": t}, js=display), "none",
                      "the saved Zap still applies")
        open_site(b, w1, t)
        # The Edit affordance appears when the pointer enters its row.
        site_click(b, w1, t, f"#toggle-{active}[state=enabled]")
        site_click(b, w1, t, f"#toggle-{active}[state=disabled]")
        site_click(b, w1, t, f"#edit-{active}")
        site_click(b, w1, t, "#zap")
        site_click(b, w1, t, "#unhide-0")
        wait_until(lambda: b.call("page.eval", target={"tab": t}, js=display) == disp1,
                   timeout=5, interval=.08, what="numbered Zap control restored banner")
        site_click(b, w1, t, "#done")
        site_click(b, w1, t, "#focus")
        site_element(b, w1, "#selection")
        b.call("input.click", window=w1, target={"surface": "page", "tab": t, "selector": "#keep-me"})
        wait_until(lambda: b.call("page.eval", target={"tab": t}, js=display) == "none",
                   timeout=5, interval=.08, what="Focus hides sibling")
        ctx.assert_ne(b.call("page.eval", target={"tab": t},
                             js="getComputedStyle(document.getElementById('keep-me')).display"),
                      "none", "Focus keeps chosen element visible")
        site_click(b, w1, t, "#focus")
        wait_until(lambda: b.call("page.eval", target={"tab": t}, js=display) == disp1,
                   timeout=5, interval=.08, what="Focus restores siblings")
        site_click(b, w1, t, "#close")

    ctx.step("after_4")
    css = "@import url(https://evil.test/x.css); body { background: url(https://evil.test/a.png); color: green; }"
    selectors = ["#ad-banner", "#bad { color: red }"]
    if ctx.is_open():
        def reject(**args):
            try:
                b.call("boosts.import_shared", custom_css=css, **args)
            except ProtocolError as error:
                ctx.assert_eq(error.code, "invalid_args", "invalid Boost returns a protocol error")
            else:
                ctx.assert_true(False, "invalid shared Boost accepted", actual=args)

        reject(domain="fixture.test", zap_selectors=selectors)
        reject(domain="fixture.test", zap_selectors=["#" + "a" * 4096])
        for invalid in ["a), html :is(b", "body, .ad", "a[", ":is(b", "[title='x]", "a[(])"]:
            reject(domain="fixture.test", zap_selectors=[invalid])
        for invalid in [".", "..", "---", "-bad.example", "bad-.example", "a..b", "[::g]"]:
            reject(domain=invalid)
        selectors = ["#ad-banner", ':is(.ad, [title="x,y"])']
        imported = b.call("boosts.import_shared", domain="[0:0:0:0:0:0:0:1]", custom_css=css, zap_selectors=selectors)
        ctx.assert_eq(imported["zap_selectors"], selectors, "nested commas and IPv6 are valid")
    san = b.call("boosts.import_shared", domain="fixture.test", custom_css=css, zap_selectors=selectors)
    ctx.assert_true("@import" not in san["sanitized_css"].lower(), "@import stripped", actual=san["sanitized_css"])
    ctx.assert_true("url(" not in san["sanitized_css"].lower(), "url() stripped", actual=san["sanitized_css"])
    ctx.assert_true(
        all("{" not in s and "}" not in s for s in san["zap_selectors"]),
        "braces stripped from shared zap selectors",
        actual=san["zap_selectors"],
    )


# =============================================================================
# Area 5: Live Folders (P1-09 .. P1-10)
# =============================================================================


def p1_09_live_folder_rss_and_dismiss(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("after_2")
    feed_url = fx.url("rss-error") if ctx.negative else fx.url("rss.xml")
    fid = b.call("live_folder.create", window=w1, type="rss", url=feed_url, name="News")["folder"]
    if not ctx.negative:
        lf2 = wait_until(
            lambda: st if (st := b.call("live_folder.get", folder=fid))["item_count"] == 3 else None,
            timeout=10.0,
            interval=0.2,
            what="RSS live folder fetched 3 valid items",
        )
    else:
        time.sleep(1.0)
        lf2 = b.call("live_folder.get", folder=fid)
    ctx.assert_eq(lf2["collapsed"], True, "Live Folder created collapsed")
    ctx.assert_eq(lf2["error"], None, "no fetch error on valid RSS")
    ctx.assert_eq(lf2["item_count"], 3, "3 valid HTTP items fetched (javascript: dropped)")
    ctx.assert_true(
        all(not it["loaded"] for it in lf2["items"]),
        "all fetched Live Folder tabs are lazy/unloaded",
        actual=lf2["items"],
    )
    ctx.assert_true(
        all(it["url"].startswith("http://") for it in lf2["items"]),
        "only http(s) URLs added",
        actual=lf2["items"],
    )

    if ctx.is_open() and not ctx.negative:
        ctx.step("open_live_folder_visible_ui")
        sb_eval = lambda js: b.call("page.eval", target={"surface": "sidebar", "window": w1}, js=js)

        # Verify the rendered folder row for fid in the sidebar DOM.
        row_info = wait_until(
            lambda: info if (info := sb_eval(f"""(() => {{
                const f = document.querySelector('[data-open="folder"][data-id={json.dumps(fid)}]');
                if (!f) return null;
                const r = f.getBoundingClientRect();
                const name = f.querySelector('[data-open="folder-name"]')?.textContent || '';
                const rss = f.querySelector('g.live-rss-glyph');
                return {{
                    visible: r.width > 0 && r.height > 0 && f.checkVisibility(),
                    width: r.width, height: r.height,
                    live: f.hasAttribute('live-folder'),
                    collapsed: f.hasAttribute('collapsed'),
                    name,
                    rssVisible: rss ? getComputedStyle(rss).display !== 'none' : false,
                }};
            }})()""")) and info["visible"] else None,
            timeout=5.0,
            interval=0.1,
            what="rendered Live Folder row in sidebar",
        )
        ctx.assert_eq(row_info["live"], True, "rendered folder has live-folder attribute")
        ctx.assert_eq(row_info["collapsed"], True, "rendered live folder starts collapsed")
        ctx.assert_eq(row_info["name"], "News", "rendered live folder displays name")
        ctx.assert_eq(row_info["rssVisible"], True, "rendered live folder displays fallback RSS icon")

        # Drive creation from the visible sidebar context menu (RSS URL dialog).
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": '[data-open="space-scroll"]'}, button="right")
        wait_until(
            lambda: sb_eval("Boolean(document.querySelector('#tab-menu:popover-open [data-open=\"menu-new-rss-live-folder\"]'))"),
            timeout=4.0,
            interval=0.1,
            what="sidebar context menu shows Live Folder RSS Feed option",
        )
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": '#tab-menu [data-open="menu-new-rss-live-folder"]'})
        wait_until(
            lambda: sb_eval("Boolean(document.querySelector('#live-folder-editor[open]'))"),
            timeout=4.0,
            interval=0.1,
            what="RSS URL dialog opened",
        )
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": '#live-folder-editor input[name="url"]'})
        b.call("input.type", window=w1, text=fx.url("rss-rich.xml"))
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": '#live-folder-editor button[value="save"]'})

        rich_fid = wait_until(
            lambda: sb_eval("""(() => {
                for (const f of document.querySelectorAll('[data-open="folder"][live-folder]')) {
                    const name = f.querySelector('[data-open="folder-name"]')?.textContent || '';
                    if (name === 'Rich Desk Feed') return f.dataset.id;
                }
                return null;
            })()"""),
            timeout=10.0,
            interval=0.2,
            what="UI-created RSS Live Folder fetched feed title",
        )
        # Wait for feed favicon and all 6 items to arrive.
        rich_meta = wait_until(
            lambda: st if (st := b.call("live_folder.get", folder=rich_fid))["item_count"] == 6 and st.get("icon") else None,
            timeout=8.0,
            interval=0.2,
            what="Rich Desk Feed fetched 6 items and feed favicon",
        )
        ctx.assert_true(str(rich_meta["icon"]).startswith("data:image/svg+xml;base64,"),
                        "feed favicon fetched as data URI", actual=rich_meta["icon"])
        icon_href = wait_until(
            lambda: sb_eval(f"""document.querySelector('[data-open="folder"][data-id={json.dumps(rich_fid)}] g.icon > image')?.getAttribute('href') || ''"""),
            timeout=5.0,
            interval=0.1,
            what="rendered folder icon displays fetched feed favicon",
        )
        ctx.assert_true(icon_href.startswith("data:image/svg+xml;base64,"),
                        "rendered SVG image href uses fetched feed favicon", actual=icon_href)

        # Click rendered folder label to expand and verify item sublabel DOM.
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": f'[data-open="folder"][data-id="{rich_fid}"] > [data-open="folder-label"]'})
        sub_info = wait_until(
            lambda: info if (info := sb_eval(f"""(() => {{
                const f = document.querySelector('[data-open="folder"][data-id={json.dumps(rich_fid)}]');
                const tabs = f ? Array.from(f.querySelectorAll('[data-open="folder-items"] [data-open="tab"]')) : [];
                if (tabs.length < 6) return null;
                const first = tabs[0];
                const sub = first.querySelector('[data-open="tab-sublabel"]');
                const r = first.getBoundingClientRect();
                return {{
                    count: tabs.length,
                    collapsed: f.hasAttribute('collapsed'),
                    visible: r.width > 0 && r.height > 0 && first.checkVisibility(),
                    showSublabel: first.hasAttribute('show-sublabel'),
                    sublabelText: sub?.textContent || '',
                }};
            }})()""")) and info["visible"] else None,
            timeout=5.0,
            interval=0.1,
            what="expanded Live Folder renders child rows with sublabels",
        )
        ctx.assert_eq(sub_info["collapsed"], False, "clicking folder label expanded Live Folder")
        ctx.assert_eq(sub_info["showSublabel"], True, "managed Live Folder item sets show-sublabel")
        ctx.assert_eq(sub_info["sublabelText"], "Reporter A", "managed item renders author sublabel")

        # Open Live Folder context menu via real right-click and verify options.
        rich_label_sel = f'[data-open="folder"][data-id="{rich_fid}"] > [data-open="folder-label"]'
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": rich_label_sel}, button="right")
        menu_items = wait_until(
            lambda: sb_eval("""(() => {
                const m = document.querySelector('#tab-menu:popover-open');
                if (!m) return null;
                return {
                    status: Boolean(m.querySelector('[data-open="lf-status"]')),
                    refresh: Boolean(m.querySelector('[data-open="lf-refresh"]')),
                    interval: Boolean(m.querySelector('[data-open="lf-interval-menu"]')),
                    editUrl: Boolean(m.querySelector('[data-open="lf-edit-url"]')),
                    limit: Boolean(m.querySelector('[data-open="lf-limit-menu"]')),
                    range: Boolean(m.querySelector('[data-open="lf-range-menu"]')),
                    deleteBtn: Boolean(m.querySelector('[data-open="folder-menu-delete"]')),
                    subfolder: Boolean(m.querySelector('[data-open="folder-menu-subfolder"]')),
                };
            })()"""),
            timeout=4.0,
            interval=0.1,
            what="Live Folder context menu rendered all Zen options",
        )
        ctx.assert_eq(menu_items["status"], True, "context menu has last-fetched status")
        ctx.assert_eq(menu_items["refresh"], True, "context menu has Refresh")
        ctx.assert_eq(menu_items["interval"], True, "context menu has Fetch Interval")
        ctx.assert_eq(menu_items["editUrl"], True, "context menu has Feed URL")
        ctx.assert_eq(menu_items["limit"], True, "context menu has Item Limit")
        ctx.assert_eq(menu_items["range"], True, "context menu has Time Range")
        ctx.assert_eq(menu_items["deleteBtn"], True, "context menu has Delete Folder")
        ctx.assert_eq(menu_items["subfolder"], False, "Live Folder hides New Subfolder")

        # Set Item Limit to 5 via real clicks in the context menu, then restore 10.
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": '#tab-menu [data-open="lf-limit-menu"] > summary'})
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": '#tab-menu [data-open="lf-max-items"][data-value="5"]'})
        wait_until(
            lambda: (st := b.call("live_folder.get", folder=rich_fid))["max_items"] == 5 and st["item_count"] == 5,
            timeout=6.0,
            interval=0.15,
            what="Item Limit 5 pruned items from 6 to 5",
        )
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": rich_label_sel}, button="right")
        wait_until(lambda: sb_eval("Boolean(document.querySelector('#tab-menu:popover-open [data-open=\"lf-limit-menu\"]'))"), timeout=4.0, interval=0.1, what="limit menu visible")
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": '#tab-menu [data-open="lf-limit-menu"] > summary'})
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": '#tab-menu [data-open="lf-max-items"][data-value="10"]'})
        wait_until(
            lambda: (st := b.call("live_folder.get", folder=rich_fid))["max_items"] == 10 and st["item_count"] == 6,
            timeout=6.0,
            interval=0.15,
            what="Item Limit 10 restored all 6 items",
        )

        # Set Time Range to Last hour (3600000ms) -> filters out 2h-old Old Story 6.
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": rich_label_sel}, button="right")
        wait_until(lambda: sb_eval("Boolean(document.querySelector('#tab-menu:popover-open [data-open=\"lf-range-menu\"]'))"), timeout=4.0, interval=0.1, what="range menu visible")
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": '#tab-menu [data-open="lf-range-menu"] > summary'})
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": '#tab-menu [data-open="lf-time-range"][data-value="3600000"]'})
        tr_meta = wait_until(
            lambda: st if (st := b.call("live_folder.get", folder=rich_fid))["time_range_ms"] == 3600000 and st["item_count"] == 5 else None,
            timeout=6.0,
            interval=0.15,
            what="Time Range 1h filtered out Old Story 6",
        )
        ctx.assert_true(
            all(not it["url"].endswith("/p/rich-old") for it in tr_meta["items"]),
            "Old Story 6 filtered by Time Range",
            actual=tr_meta["items"],
        )

        # Click Refresh menu entry -> updates last_fetched_ms.
        prev_fetched = tr_meta["last_fetched_ms"]
        time.sleep(0.05)
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": rich_label_sel}, button="right")
        wait_until(lambda: sb_eval("Boolean(document.querySelector('#tab-menu:popover-open [data-open=\"lf-refresh\"]'))"), timeout=4.0, interval=0.1, what="refresh menu item visible")
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": '#tab-menu [data-open="lf-refresh"]'})
        wait_until(
            lambda: b.call("live_folder.get", folder=rich_fid)["last_fetched_ms"] > prev_fetched,
            timeout=6.0,
            interval=0.15,
            what="Refresh menu item fetched and updated last_fetched_ms",
        )

        # Set Fetch Interval to 15 minutes via real clicks in the context menu.
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": rich_label_sel}, button="right")
        wait_until(lambda: sb_eval("Boolean(document.querySelector('#tab-menu:popover-open [data-open=\"lf-interval-menu\"]'))"), timeout=4.0, interval=0.1, what="interval menu visible")
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": '#tab-menu [data-open="lf-interval-menu"] > summary'})
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": '#tab-menu [data-open="lf-interval"][data-value="900000"]'})
        wait_until(
            lambda: b.call("live_folder.get", folder=rich_fid)["interval_ms"] == 900000,
            timeout=5.0,
            interval=0.1,
            what="Fetch Interval updated to 15 minutes",
        )

        # Rename Folder via context menu -> updates folder name in model and DOM.
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": rich_label_sel}, button="right")
        wait_until(lambda: sb_eval("Boolean(document.querySelector('#tab-menu:popover-open [data-open=\"folder-menu-rename\"]'))"), timeout=4.0, interval=0.1, what="rename menu item visible")
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": '#tab-menu [data-open="folder-menu-rename"]'})
        wait_until(lambda: sb_eval("Boolean(document.querySelector('#folder-editor[open]'))"), timeout=4.0, interval=0.1, what="folder rename dialog opened")
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": '#folder-editor input[name="name"]'})
        b.call("input.key", window=w1, chord="Accel+A")
        b.call("input.type", window=w1, text="Renamed Desk")
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": '#folder-editor button[value="save"]'})
        wait_until(
            lambda: b.call("live_folder.get", folder=rich_fid)["name"] == "Renamed Desk",
            timeout=5.0,
            interval=0.1,
            what="Rename Folder updated name",
        )

        # Unload All Tabs via context menu -> unloads a loaded child tab.
        sample_tab = b.call("live_folder.get", folder=rich_fid)["items"][0]
        b.call("tab.activate", window=w1, tab=sample_tab["tab"])
        b.wait_for_load(sample_tab["tab"], expected_url=sample_tab["url"])
        b.call("tab.activate", window=w1, tab=l0)
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": rich_label_sel}, button="right")
        wait_until(lambda: sb_eval("Boolean(document.querySelector('#tab-menu:popover-open [data-open=\"folder-menu-unload\"]'))"), timeout=4.0, interval=0.1, what="unload menu item visible")
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": '#tab-menu [data-open="folder-menu-unload"]'})
        wait_until(
            lambda: b.call("tab.get", tab=sample_tab["tab"])["loaded"] is False,
            timeout=5.0,
            interval=0.1,
            what="Unload All Tabs unloaded managed tab",
        )

        # Edit Feed URL to a slow feed, then immediately edit again to rss-alt.xml while in flight:
        # verifies URL edit fetches new feed AND cancels/ignores stale in-flight response.
        def _edit_feed_url(new_url: str) -> None:
            b.call("input.click", window=w1, target={"surface": "sidebar", "selector": rich_label_sel}, button="right")
            wait_until(lambda: sb_eval("Boolean(document.querySelector('#tab-menu:popover-open [data-open=\"lf-edit-url\"]'))"), timeout=4.0, interval=0.1, what="edit URL menu item visible")
            b.call("input.click", window=w1, target={"surface": "sidebar", "selector": '#tab-menu [data-open="lf-edit-url"]'})
            wait_until(lambda: sb_eval("Boolean(document.querySelector('#live-folder-editor[open]'))"), timeout=4.0, interval=0.1, what="edit URL dialog opened")
            b.call("input.click", window=w1, target={"surface": "sidebar", "selector": '#live-folder-editor input[name="url"]'})
            b.call("input.key", window=w1, chord="Accel+A")
            b.call("input.type", window=w1, text=new_url)
            b.call("input.click", window=w1, target={"surface": "sidebar", "selector": '#live-folder-editor button[value="save"]'})

        _edit_feed_url(fx.url("rss-slow.xml?delay=1200"))
        wait_until(
            lambda: b.call("live_folder.get", folder=rich_fid)["loading"] is True,
            timeout=4.0,
            interval=0.05,
            what="slow feed refresh started in flight",
        )
        _edit_feed_url(fx.url("rss-alt.xml"))
        alt_meta = wait_until(
            lambda: st if (st := b.call("live_folder.get", folder=rich_fid))["url"] == fx.url("rss-alt.xml")
            and sorted(it["url"] for it in st["items"]) == [fx.url("p/alt-1"), fx.url("p/alt-2")] else None,
            timeout=6.0,
            interval=0.1,
            what="URL edit fetched rss-alt.xml immediately",
        )
        time.sleep(1.5)
        after_slow = b.call("live_folder.get", folder=rich_fid)
        ctx.assert_eq(
            sorted(it["url"] for it in after_slow["items"]),
            [fx.url("p/alt-1"), fx.url("p/alt-2")],
            "stale in-flight slow feed response did not overwrite edited URL items",
        )
        ctx.assert_eq(alt_meta["url"], fx.url("rss-alt.xml"), "edited feed URL persisted")

        # Delete UI-created Live Folder via context menu before continuing.
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": rich_label_sel}, button="right")
        wait_until(lambda: sb_eval("Boolean(document.querySelector('#tab-menu:popover-open [data-open=\"folder-menu-delete\"]'))"), timeout=4.0, interval=0.1, what="delete menu item visible")
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": '#tab-menu [data-open="folder-menu-delete"]'})
        wait_until(
            lambda: sb_eval(f"!document.querySelector('[data-open=\"folder\"][data-id={json.dumps(rich_fid)}]')"),
            timeout=5.0,
            interval=0.1,
            what="UI-created Live Folder removed from DOM on delete",
        )
        try:
            b.call("live_folder.get", folder=rich_fid)
        except ProtocolError as pe:
            ctx.assert_eq(pe.code, "no_such_folder", "deleted Live Folder removed from C++ service")
        else:
            raise ScenarioFailure(ctx.current_step, "assert", "deleted Live Folder still returned by live_folder.get")

    ctx.step("after_3")
    item1 = next(it for it in lf2["items"] if it["url"].endswith("/p/rss-1"))
    b.call("tab.close", tab=item1["tab"])
    b.call("live_folder.refresh", folder=fid)
    lf3 = b.call("live_folder.get", folder=fid)
    ctx.assert_eq(lf3["item_count"], 2, "dismissed item not re-added on refresh")
    ctx.assert_true(
        all(not it["url"].endswith("/p/rss-1") for it in lf3["items"]),
        "rss-1 stayed dismissed",
    )

    ctx.step("after_4")
    fx.rss_drop_ids.add("rss-3")
    b.call("live_folder.refresh", folder=fid)
    lf4 = b.call("live_folder.get", folder=fid)
    ctx.assert_eq(lf4["item_count"], 1, "removed feed item pruned from folder")
    ctx.assert_true(lf4["items"][0]["url"].endswith("/p/rss-2"), "only rss-2 remains", actual=lf4["items"])

    if ctx.is_open():
        ctx.step("open_window_close_and_restart")
        item = lf4["items"][0]
        w2 = b.call("window.new", synced=True)["window"]
        b.call("window.focus", window=w2)
        b.call("tab.activate", window=w2, tab=item["tab"])
        b.wait_for_load(item["tab"], expected_url=item["url"])
        ctx.assert_eq(b.call("live_folder.get", folder=fid)["item_count"], 1, "peer still lists live item")
        b.call("window.close", window=w2)
        wait_until(lambda: b.call("tab.get", tab=item["tab"], window=w1)["live_in_window"] == w1,
                   timeout=10, interval=0.1, what="live item returned from closed window")
        wait_durable(b, [item["tab"]])
        b.quit()
        b.relaunch()
        b.call("live_folder.refresh", folder=fid)
        restored = b.call("live_folder.get", folder=fid)
        ctx.assert_eq([it["url"] for it in restored["items"]], [item["url"]],
                      "window close and quit preserve live items and explicit dismissals")
        # Force a fresh insertion so a restored tab cannot conceal a dismissal.
        fx.rss_drop_ids.update({"rss-1", "rss-2"})
        b.call("live_folder.refresh", folder=fid)
        ctx.assert_eq(b.call("live_folder.get", folder=fid)["item_count"], 0, "empty feed pruned")
        fx.rss_drop_ids.difference_update({"rss-1", "rss-2"})
        b.call("live_folder.refresh", folder=fid)
        fresh = b.call("live_folder.get", folder=fid)
        ctx.assert_eq([it["url"] for it in fresh["items"]], [item["url"]], "live item can return after restart")
        restored_window = b.call("window.list")[0]["id"]
        restored_tab = fresh["items"][0]["tab"]
        b.call("tab.activate", tab=restored_tab, window=restored_window)
        b.wait_for_load(restored_tab, expected_url=item["url"])
        b.call("input.key", window=restored_window, chord="Accel+W")
        b.call("live_folder.refresh", folder=fid)
        ctx.assert_eq(b.call("live_folder.get", folder=fid)["item_count"], 0, "Accel+W dismisses the item")


def p1_10_live_folder_http_error_preserves_tabs(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("step_1")
    fid = b.call("live_folder.create", window=w1, type="rss", url=fx.url("rss-flaky"), name="Flaky")["folder"]
    wait_until(
        lambda: b.call("live_folder.get", folder=fid)["item_count"] == 2,
        timeout=10.0,
        interval=0.2,
        what="flaky feed initial 2 items",
    )

    ctx.step("after_3")
    if not ctx.negative:
        fx.rss_flaky_fail = True
    b.call("live_folder.refresh", folder=fid)
    lf3 = b.call("live_folder.get", folder=fid)
    ctx.assert_eq(lf3["error"], "failed-fetch", "HTTP 503 enters failed-fetch error state")
    ctx.assert_eq(lf3["item_count"], 2, "existing managed tabs preserved during fetch error")

    if ctx.is_open() and not ctx.negative:
        ctx.step("open_live_folder_error_ui_and_retry")
        sb_eval = lambda js: b.call("page.eval", target={"surface": "sidebar", "window": w1}, js=js)
        btn_sel = f'[data-open="folder"][data-id="{fid}"] > [data-open="folder-reset"][live-folder-action="{fid}"]'
        err_btn = wait_until(
            lambda: info if (info := sb_eval(f"""(() => {{
                const btn = document.querySelector({json.dumps(btn_sel)});
                if (!btn) return null;
                const r = btn.getBoundingClientRect();
                const svg = btn.querySelector('.live-folder-error-icon');
                return {{
                    visible: r.width > 0 && r.height > 0 && btn.checkVisibility(),
                    error: btn.getAttribute('data-error'),
                    iconVisible: svg ? getComputedStyle(svg).display !== 'none' : false,
                }};
            }})()""")) and info["visible"] else None,
            timeout=5.0,
            interval=0.1,
            what="visible Live Folder error indicator button",
        )
        ctx.assert_eq(err_btn["error"], "failed-fetch", "error button reflects failed-fetch state")
        ctx.assert_eq(err_btn["iconVisible"], True, "error warning SVG is visible")

        # Recover feed and click the visible error retry button with real input.click.
        fx.rss_flaky_fail = False
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": btn_sel})
        wait_until(
            lambda: b.call("live_folder.get", folder=fid)["error"] is None,
            timeout=8.0,
            interval=0.15,
            what="clicking error indicator retried fetch and cleared error",
        )
        wait_until(
            lambda: sb_eval(f"!document.querySelector({json.dumps(btn_sel)})"),
            timeout=5.0,
            interval=0.1,
            what="error indicator cleared from sidebar DOM after retry",
        )

        # Failed first fetch with empty name must keep name empty (no hostname fallback),
        # then populate real feed title once a retry succeeds.
        fx.rss_flaky_fail = True
        unnamed_fid = b.call("live_folder.create", window=w1, type="rss", url=fx.url("rss-flaky"), name="")["folder"]
        unnamed_err = wait_until(
            lambda: st if (st := b.call("live_folder.get", folder=unnamed_fid))["error"] == "failed-fetch" and not st["loading"] else None,
            timeout=6.0,
            interval=0.1,
            what="unnamed Live Folder failed first fetch",
        )
        ctx.assert_eq(unnamed_err["name"], "", "failed first fetch does not invent hostname as folder name")
        fx.rss_flaky_fail = False
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": f'[data-open="folder"][data-id="{unnamed_fid}"] > [data-open="folder-reset"][live-folder-action="{unnamed_fid}"]'})
        unnamed_ok = wait_until(
            lambda: st if (st := b.call("live_folder.get", folder=unnamed_fid))["error"] is None and st["name"] == "Flaky Feed" else None,
            timeout=6.0,
            interval=0.1,
            what="retry populated real feed title on previously unnamed Live Folder",
        )
        ctx.assert_eq(unnamed_ok["name"], "Flaky Feed", "successful fetch populated feed title")


# =============================================================================
# Area 6: Site Control (P1-11 .. P1-12)
# =============================================================================


def p1_11_site_control_panel_and_addons(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("step_1")
    ext_dir = fx.prepare_test_extension()
    ext_id = b.call("extensions.load_unpacked", path=str(ext_dir))["id"]
    url = "about:blank" if ctx.negative else fx.url("p/site-ctrl")
    t = b.call("tab.open", window=w1, url=url, space=s1, foreground=True)["tab"]
    if not ctx.negative:
        b.wait_for_load(t, expected_url=url)
    else:
        time.sleep(0.3)

    ctx.step("after_2")
    b.call("site_control.open", window=w1)
    st2 = b.call("site_control.state", window=w1)
    ctx.assert_eq(st2["open"], True, "Site Control panel open")
    ctx.assert_eq(st2["share_enabled"], True, "Share enabled on HTTP page")
    ctx.assert_eq(st2["boost_enabled"], True, "Boost enabled on HTTP page")
    ctx.ref("http_security_identity", st2["security_identity"])
    ctx.assert_non_empty(st2["addons"], "installed addons listed in Site Control")
    ctx.assert_true(
        any(a["id"] == ext_id for a in st2["addons"]),
        "loaded test extension appears in Site Control",
        actual=st2["addons"],
    )

    if ctx.is_open():
        ctx.step("open_visible_extensions")
        b.call("site_control.close", window=w1)
        panel = open_site(b, w1, t)
        ctx.assert_eq(panel["width"], 220, "Site Control width")
        tile = site_element(b, w1, "#addon-" + ext_id)
        ctx.assert_eq([tile["width"], tile["height"]], [44, 32], "installed extension tile geometry")
        ctx.assert_eq(site_element(b, w1, "#security")["text"], "Not Secure", "HTTP identity rendered")
        cookies = "#permission-site-protection[state={}]"
        ctx.assert_eq(site_element(b, w1, cookies.format("block") + " small")["text"], "Allowed on all sites",
                      "third-party cookies are allowed by default")
        site_click(b, w1, t, cookies.format("block"))
        wait_until(lambda: any(tab["url"] == "chrome://settings/cookies"
                               for tab in flatten_tree_tabs(b.call("sidebar.tree", window=w1))),
                   timeout=8, interval=.08, what="cookie row opened the setting for all sites")
        b.call("tab.activate", window=w1, tab=t)
        b.call("pref.set", name="privacy.block_third_party_cookies", value=True)
        open_site(b, w1, t)
        ctx.assert_eq(site_element(b, w1, cookies.format("allow") + " small")["text"], "Blocked",
                      "row follows the setting for all sites")
        site_click(b, w1, t, cookies.format("allow"))
        ctx.assert_eq(site_element(b, w1, cookies.format("block") + " small")["text"], "Allowed on this site",
                      "row allows only this site")
        site_click(b, w1, t, cookies.format("block"))
        site_element(b, w1, cookies.format("allow"))
        b.call("pref.set", name="privacy.block_third_party_cookies", value=False)
        fx.ext_query({"q": "events"})
        site_click(b, w1, t, "#addon-" + ext_id)
        wait_until(lambda: {"type": "action", "url": url} in fx.ext_query({"q": "events"}),
                   timeout=5, interval=.08, what="extension received action.onClicked for this tab")
        open_site(b, w1, t)
        site_click(b, w1, t, "#actions")
        site_element(b, w1, "#menu-manage")
        b.call("input.key", window=w1, chord="Escape")
        site_element(b, w1, "#site-control")
        wait_until(lambda: not b.call("site_control.rendered", window=w1, selector="#actions-menu"),
                   timeout=5, interval=.08, what="Escape dismissed only the menu")
        b.call("input.key", window=w1, chord="Accel+T")
        ctx.assert_eq(b.call("ui.state", window=w1)["urlbar"]["open"], True, "URL bar opened")
        ctx.assert_eq(b.call("site_control.state", window=w1)["open"], False,
                      "floating URL bar closed Site Control")
        b.call("input.key", window=w1, chord="Escape")
        open_site(b, w1, t)
        site_click(b, w1, t, "#actions")
        site_click(b, w1, t, "#menu-manage")
        wait_until(lambda: any(tab["url"].startswith("chrome://extensions")
                               for tab in flatten_tree_tabs(b.call("sidebar.tree", window=w1))),
                   timeout=8, interval=.08, what="Manage Extensions opened Chromium's extension manager")
        b.call("tab.activate", window=w1, tab=t)

    ctx.step("after_3")
    b.call("site_control.close", window=w1)
    b.call("tab.navigate", tab=t, url="about:blank")
    time.sleep(0.3)
    b.call("site_control.open", window=w1)
    st3 = b.call("site_control.state", window=w1)
    ctx.assert_eq(st3["share_enabled"], False, "Share disabled on about:blank")
    ctx.assert_eq(st3["boost_enabled"], False, "Boost disabled on about:blank")
    b.call("site_control.close", window=w1)


def p1_12_site_control_permission_toggle(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("step_1")
    url = fx.url("p/site-perm")
    t = b.call("tab.open", window=w1, url=url, space=s1, foreground=True)["tab"]
    b.wait_for_load(t, expected_url=url)
    if not ctx.negative:
        b.call("site_control.set_permission", tab=t, permission="geo", state="allow")

    ctx.step("after_2")
    b.call("site_control.open", window=w1)
    st2 = b.call("site_control.state", window=w1)
    geo2 = next((p for p in st2["permissions"] if p["id"] == "geo"), None)
    ctx.assert_true(geo2 is not None, "geo permission row listed", actual=st2["permissions"])
    assert geo2 is not None
    ctx.assert_eq(geo2["state"], "allow", "geo initially allow")

    ctx.step("after_3")
    toggled = b.call("site_control.toggle_permission", window=w1, permission="geo")
    ctx.assert_eq(toggled["state"], "block", "geo toggled to block immediately")
    b.call("site_control.close", window=w1)
    b.call("site_control.open", window=w1)
    st3 = b.call("site_control.state", window=w1)
    geo3 = next((p for p in st3["permissions"] if p["id"] == "geo"), None)
    ctx.assert_true(geo3 is not None and geo3["state"] == "block", "geo block persisted on reopen", actual=geo3)
    b.call("site_control.close", window=w1)

    if ctx.is_open():
        ctx.step("open_permission_container_boundary")
        a = b.call("container.create", name="Container A")["container"]
        other = b.call("container.create", name="Container B")["container"]
        ta = b.call("tab.open", window=w1, url=url, container=a, foreground=True)["tab"]
        b.wait_for_load(ta, expected_url=url)
        b.call("site_control.set_permission", tab=ta, permission="geo", state="allow")
        b.call("site_control.open", window=w1)
        granted = b.call("site_control.state", window=w1)["permissions"]
        ctx.assert_true({"id": "geo", "state": "allow"} in granted, "A has an explicit geo grant", actual=granted)
        tb = b.call("tab.open", window=w1, url=url, container=other, foreground=True)["tab"]
        b.wait_for_load(tb, expected_url=url)
        ctx.assert_eq(b.call("site_control.state", window=w1)["open"], False, "switch closes Site Control")
        b.call("site_control.open", window=w1)
        separate = b.call("site_control.state", window=w1)["permissions"]
        ctx.assert_true(all(p["id"] != "geo" for p in separate),
                        "B sees neither A's grant nor the default container block", actual=separate)
        dest = fx.url("p/site-perm-next")
        b.call("tab.navigate", tab=tb, url=dest)
        b.wait_for_load(tb, expected_url=dest)
        ctx.assert_eq(b.call("site_control.state", window=w1)["open"], False, "navigation closes Site Control")

        # Loopback is a secure context on both platforms. Probe the page APIs
        # without a simulated gesture or a browser-wide permission override.
        secure = f"http://127.0.0.1:{fx.port}/media"

        def evaluate(tab, js):
            return b.call("page.eval", target={"tab": tab}, js=js)

        def result(tab, key):
            return wait_until(lambda: evaluate(tab, f"document.body.dataset.{key}"),
                              timeout=6, interval=.08, what=f"page result for {key}")

        def choose(tab, permission, state):
            b.call("site_control.set_permission", tab=tab, permission=permission, state=state)

        def query(tab):
            evaluate(tab, """delete document.body.dataset.status;
                navigator.permissions.query({name:'geolocation'}).then(s => {
                    window.geoStatus = s;
                    s.onchange = () => { document.body.dataset.changed = s.state };
                    document.body.dataset.status = s.state;
                }); true""")
            return result(tab, "status")

        ctx.step("open_permission_runtime")
        for tab in (t, ta, tb):
            b.call("tab.navigate", tab=tab, url=secure)
            b.wait_for_load(tab, expected_url=secure)
        choose(t, "geo", "block")
        choose(ta, "geo", "block")
        ctx.assert_eq(query(ta), "denied", "A explicitly denies geolocation")
        ctx.assert_eq(query(tb), "prompt", "B inherits neither block")
        choose(ta, "geo", "default")
        ctx.assert_eq(result(ta, "changed"), "prompt", "PermissionStatus changes in A")
        ctx.assert_eq(query(tb), "prompt", "B remains undecided")
        ctx.assert_eq(evaluate(tb, "document.body.dataset.changed || 'none'"), "none", "no event in B")
        ctx.assert_eq(query(ta), "prompt", "reset clears only A")
        ctx.assert_eq(query(t), "denied", "default container keeps its block")

        ctx.step("open_visible_permission_enforcement")
        b.call("tab.activate", window=w1, tab=ta)
        choose(ta, "geo", "allow")
        choose(ta, "desktop-notification", "allow")
        # An OS location prompt is independent of the browser's site grant.
        # Notifications expose both ends of the grant directly to this page.
        ctx.assert_eq(evaluate(ta, "Notification.permission"), "granted", "A has a real grant")
        open_site(b, w1, ta)

        def toolbar_height():
            return b.call("site_control.state", window=w1)["developer_toolbar_height"]

        ctx.assert_eq(toolbar_height(), 40, "local pane shows the Developer Toolbar")
        page_height = evaluate(ta, "window.innerHeight")
        site_click(b, w1, ta, "#permission-developer-mode[state=allow]")
        site_element(b, w1, "#permission-developer-mode[state=block]")
        ctx.assert_eq(toolbar_height(), 0, "Developer Toolbar removed from pane")
        wait_until(lambda: evaluate(ta, "window.innerHeight") == page_height + 40,
                   timeout=5, interval=.08, what="page gained the toolbar's 40 pixels")
        site_click(b, w1, ta, "#permission-developer-mode[state=block]")
        site_element(b, w1, "#permission-developer-mode[state=allow]")
        ctx.assert_eq(toolbar_height(), 40, "Developer Toolbar restored to pane")
        wait_until(lambda: evaluate(ta, "window.innerHeight") == page_height,
                   timeout=5, interval=.08, what="page returned to its original height")
        site_click(b, w1, ta, "#permission-geo[state=allow]")
        row = site_element(b, w1, "#permission-geo[state=block]")
        ctx.assert_eq(row["height"], 34, "permission control has a full badge hit target")
        ctx.assert_eq(query(ta), "denied", "visible row blocks geolocation in A")
        ctx.assert_eq(query(tb), "prompt", "visible row does not change B")
        site_click(b, w1, ta, "#permission-geo[state=block]")
        site_element(b, w1, "#permission-geo[state=allow]")
        ctx.assert_true({"id": "geo", "state": "allow"} in b.call("site_control.state", window=w1)["permissions"],
                        "visible row restores the site grant")
        site_click(b, w1, ta, "#permission-desktop-notification[state=allow]")
        site_element(b, w1, "#permission-desktop-notification[state=block]")
        ctx.assert_eq(evaluate(ta, "Notification.permission"), "denied", "visible control revokes A's grant")
        ctx.assert_eq(evaluate(tb, "Notification.permission"), "default", "B remains undecided")
        site_click(b, w1, ta, "#permission-desktop-notification[state=block]")
        site_element(b, w1, "#permission-desktop-notification[state=allow]")
        ctx.assert_eq(evaluate(ta, "Notification.permission"), "granted", "visible control restores A's grant")
        b.call("site_control.close", window=w1)
        choose(ta, "geo", "default")
        b.call("tab.activate", window=w1, tab=tb)

        ctx.step("open_third_party_cookies")
        # Both hosts are trustworthy loopback origins, but they are different
        # sites. Seed an unpartitioned SameSite=None cookie as first party.
        seed = f"http://localhost:{fx.port}/cookie-seed"
        for tab in (t, ta, tb):
            b.call("tab.navigate", tab=tab, url=seed)
            b.wait_for_load(tab, expected_url=seed)
            ctx.assert_eq(evaluate(tab, "document.cookie"), "probe=present",
                          "first-party cookies work")
            b.call("tab.navigate", tab=tab, url=secure)
            b.wait_for_load(tab, expected_url=secure)

        def cookie_header(tab):
            evaluate(tab, f"""(() => {{
              delete document.body.dataset.cookieProbe;
              const frame = document.createElement('iframe');
              window.addEventListener('message', function receive(event) {{
                if (event.source !== frame.contentWindow) return;
                window.removeEventListener('message', receive);
                document.body.dataset.cookieProbe = event.data;
                frame.remove();
              }});
              frame.src = 'http://localhost:{fx.port}/cookie-probe';
              document.body.append(frame);
            }})(); true""")
            return result(tab, "cookieProbe")

        def probe(tab, expected):
            ctx.assert_eq(cookie_header(tab), expected, "cross-site Cookie header")

        def block_everywhere(value, expected):
            b.call("pref.set", name="privacy.block_third_party_cookies", value=value)
            for tab in (t, ta, tb):
                wait_until(lambda: cookie_header(tab) == expected, timeout=6, interval=.2,
                           what=f"cross-site cookie {expected} after the setting changed to {value}")

        for tab in (t, ta, tb):
            probe(tab, "received")
        block_everywhere(True, "absent")
        for tab, isolated in ((ta, (t, tb)), (t, (ta, tb))):
            b.call("tab.activate", window=w1, tab=tab)
            open_site(b, w1, tab)
            site_click(b, w1, tab, "#permission-site-protection[state=allow]")
            site_element(b, w1, "#permission-site-protection[state=block]")
            probe(tab, "received")
            for other_tab in isolated:
                probe(other_tab, "absent")
            site_click(b, w1, tab, "#permission-site-protection[state=block]")
            site_element(b, w1, "#permission-site-protection[state=allow]")
            probe(tab, "absent")
            b.call("site_control.close", window=w1)
        block_everywhere(False, "received")
        b.call("tab.activate", window=w1, tab=tb)

        ctx.step("open_permission_embedding")
        choose(ta, "desktop-notification", "allow")
        for tab, expected in ((ta, "granted"), (tb, "prompt")):
            evaluate(tab, """navigator.permissions.query({name:'notifications'}).then(s => {
                    document.body.dataset.notifications = s.state;
                }); true""")
            ctx.assert_eq(result(tab, "notifications"), expected, "only A has a notification grant")
            if tab == tb:
                choose(tb, "desktop-notification", "block")
            evaluate(tab, "document.dispatchEvent(new Event('check-worker'))")
            ctx.assert_eq(result(tab, "worker"), "granted" if tab == ta else "denied",
                          "service worker uses its own partition")
            choose(tab, "sensors", "allow" if tab == ta else "block")
            evaluate(tab, """navigator.permissions.query({name:'accelerometer'}).then(s => {
                    document.body.dataset.sensors = s.state;
                }); true""")
            ctx.assert_eq(result(tab, "sensors"), "granted" if tab == ta else "denied",
                          "sensor access follows the container rule")
        parent_url = f"http://localhost:{fx.port}/p/parent"
        parent = b.call("tab.open", window=w1, url=parent_url, container=a, foreground=True)["tab"]
        b.wait_for_load(parent, expected_url=parent_url)
        evaluate(parent, f"""(() => {{
            const frame = document.createElement('iframe');
            addEventListener('message', e => {{
                if (e.source === frame.contentWindow && e.origin === 'http://127.0.0.1:{fx.port}')
                    document.body.dataset.embedded = e.data;
            }});
            frame.src = 'http://127.0.0.1:{fx.port}/permission-frame';
            document.body.append(frame);
            return true;
        }})()""")
        ctx.assert_eq(result(parent, "embedded"), "denied", "grant does not cross embedding origins")

        ctx.step("open_popup_runtime")
        choose(ta, "popup", "allow")
        choose(tb, "popup", "block")
        for tab, expected in ((ta, True), (tb, False)):
            b.call("tab.activate", window=w1, tab=tab)
            allowed = evaluate(tab, """(() => {
                const popup = window.open('about:blank');
                if (popup) popup.close();
                return !!popup;
            })()""")
            ctx.assert_eq(allowed, expected, "window.open respects the container popup rule")

        ctx.step("open_media_runtime")
        for tab, state in ((ta, "allow"), (tb, "block")):
            b.call("tab.activate", window=w1, tab=tab)
            choose(tab, "autoplay", state)
            choose(tab, "sound", state)
            evaluate(tab, """document.querySelector('audio').play().then(
                () => { document.body.dataset.play = 'playing' },
                e => { document.body.dataset.play = e.name }); true""")
            ctx.assert_eq(result(tab, "play"), "playing" if tab == ta else "NotAllowedError",
                          "unprompted audio playback follows autoplay")
            if tab == tb:
                b.call("input.click", window=w1, target={"surface": "page", "tab": tab, "selector": "#play"})
            card = wait_until(lambda: next((c for c in b.call("media.state", window=w1)["cards"]
                                           if c["tab"] == tab and c["playing"]), None),
                              timeout=6, interval=.1, what="playing audio session")
            ctx.assert_eq(card["muted"], tab == tb, "sound rule controls actual WebContents mute")
        cards = b.call("media.state", window=w1)["cards"]
        ctx.assert_eq(next(c["muted"] for c in cards if c["tab"] == ta), False,
                      "B's sound block leaves A playing unmuted")

        ctx.step("open_developer_mode_unlocked")
        b.call("tab.activate", window=w1, tab=t)
        b.call("tab.navigate", tab=t, url=url)
        b.wait_for_load(t, expected_url=url)
        open_site(b, w1, t)
        ctx.assert_eq(toolbar_height(), 0, "a non-local site defaults to disabled")
        site_click(b, w1, t, "#permission-developer-mode[state=block]")
        site_element(b, w1, "#permission-developer-mode[state=allow]")
        ctx.assert_eq(toolbar_height(), 40, "visiting a local host unlocked the switch elsewhere")


# =============================================================================
# Area 7: Media (P1-13 .. P1-14)
# =============================================================================


def p1_13_media_card_metadata_and_visibility(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("step_1")
    url_a = fx.url("media?title=Track+One&artist=Tester")
    url_b = fx.url("p/media-other")
    a = b.call("tab.open", window=w1, url=url_a, space=s1, foreground=True)["tab"]
    b_tab = b.call("tab.open", window=w1, url=url_b, space=s1, foreground=False)["tab"]
    b.wait_for_load(a, expected_url=url_a)
    b.wait_for_load(b_tab, expected_url=url_b)
    b.call("tab.activate", tab=a, window=w1)
    b.call("input.click", window=w1, target={"surface": "page", "tab": a, "selector": "#play"})
    time.sleep(0.4)

    ctx.step("after_2")
    b.call("tab.activate", tab=b_tab, window=w1)
    if not ctx.negative:
        ms2 = wait_until(
            lambda: st if (st := b.call("media.state", window=w1))["bar_visible"] and any(c["visible"] for c in st["cards"]) else None,
            timeout=6.0,
            interval=0.2,
            what="media card visible for background tab A",
        )
    else:
        time.sleep(1.8)
        ms2 = b.call("media.state", window=w1)
    ctx.assert_eq(ms2["bar_visible"], True, "media control bar visible")
    vis_cards = [c for c in ms2["cards"] if c["visible"]]
    ctx.assert_non_empty(vis_cards, "at least one visible media card")
    c0 = vis_cards[0]
    ctx.assert_eq(c0["title"], "Track One", "media card displays MediaSession title")
    ctx.assert_eq(c0["artist"], "Tester", "media card displays MediaSession artist")
    ctx.assert_eq(c0["playing"], True, "media card playing")

    if ctx.is_open() and not ctx.negative:
        ctx.step("open_media_bar_visible_ui")
        sb_eval = lambda js: b.call("page.eval", target={"surface": "sidebar", "window": w1}, js=js)
        card_sel = f'[data-open="media-card"][data-tab-id="{a}"]'
        dom_card = wait_until(
            lambda: info if (info := sb_eval(f"""(() => {{
                const bar = document.querySelector('[data-open="media-controls"]');
                const card = document.querySelector({json.dumps(card_sel)});
                if (!bar || bar.hidden || !card) return null;
                const br = bar.getBoundingClientRect();
                const cr = card.getBoundingClientRect();
                return {{
                    barVisible: br.width > 0 && br.height > 0 && bar.checkVisibility(),
                    cardVisible: cr.width > 0 && cr.height > 0 && card.checkVisibility(),
                    barWidth: br.width, barHeight: br.height,
                    title: card.querySelector('[data-open="media-title"]')?.textContent || '',
                    artist: card.querySelector('[data-open="media-artist"]')?.textContent || '',
                    playing: card.classList.contains('playing'),
                    muted: card.hasAttribute('muted'),
                    playDisabled: card.querySelector('[data-open="media-playpause"]')?.disabled,
                    nextDisabled: card.querySelector('[data-open="media-next"]')?.disabled,
                    prevDisabled: card.querySelector('[data-open="media-prev"]')?.disabled,
                }};
            }})()""")) and info["barVisible"] and info["cardVisible"] else None,
            timeout=5.0,
            interval=0.1,
            what="rendered media bar and card in sidebar DOM",
        )
        ctx.assert_true(dom_card["barWidth"] > 100 and dom_card["barHeight"] >= 28,
                        "media bar has non-trivial rendered geometry", actual=dom_card)
        ctx.assert_eq(dom_card["title"], "Track One", "rendered media card title matches")
        ctx.assert_eq(dom_card["artist"], "Tester", "rendered media card artist matches")
        ctx.assert_eq(dom_card["playing"], True, "rendered media card has playing state")
        ctx.assert_eq(dom_card["playDisabled"], False, "play/pause button enabled")
        ctx.assert_eq(dom_card["nextDisabled"], False, "nexttrack button enabled")
        ctx.assert_eq(dom_card["prevDisabled"], False, "previoustrack button enabled")

        layout = b.call("ui.layout", window=w1)
        mc_region = layout["regions"].get("media_controls")
        ctx.assert_true(mc_region is not None and mc_region["visible"] and mc_region["height"] >= 28,
                        "ui.layout reports visible media_controls region", actual=mc_region)

        # Click rendered nexttrack button via real input.click and verify page handler fired.
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": f'{card_sel} [data-open="media-next"]'})
        wait_until(
            lambda: b.call("page.eval", target={"tab": a}, js="document.getElementById('next-count').textContent") == "1",
            timeout=5.0,
            interval=0.1,
            what="real click on media-next triggered MediaSession nexttrack handler",
        )

        # Click rendered mute button via real input.click -> mutes, click again -> unmutes.
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": f'{card_sel} [data-open="media-mute"]'})
        wait_until(
            lambda: sb_eval(f"document.querySelector({json.dumps(card_sel)})?.hasAttribute('muted') === true"),
            timeout=5.0,
            interval=0.1,
            what="rendered mute click set muted attribute",
        )
        ctx.assert_eq(next(c for c in b.call("media.state", window=w1)["cards"] if c["tab"] == a)["muted"], True,
                      "C++ model agrees mute toggled on via visible button")
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": f'{card_sel} [data-open="media-mute"]'})
        wait_until(
            lambda: sb_eval(f"document.querySelector({json.dumps(card_sel)})?.hasAttribute('muted') === false"),
            timeout=5.0,
            interval=0.1,
            what="second mute click unmuted card",
        )

        # Verify playing tab row shows Zen's speaker audio indicator and click toggles mute without switching tabs.
        tab_audio_sel = f'[data-open="tab"][data-id="{a}"] [data-open="tab-audio"]'
        audio_btn = wait_until(
            lambda: info if (info := sb_eval(f"""(() => {{
                const row = document.querySelector('[data-open="tab"][data-id={json.dumps(a)}]');
                const btn = row?.querySelector('[data-open="tab-audio"]');
                if (!row || !btn) return null;
                const r = btn.getBoundingClientRect();
                const playingIcon = btn.querySelector('.icon-playing');
                const mutedIcon = btn.querySelector('.icon-muted');
                return {{
                    audible: row.hasAttribute('audible'),
                    muted: row.hasAttribute('muted'),
                    visible: r.width > 0 && r.height > 0 && btn.checkVisibility(),
                    playingShown: playingIcon ? getComputedStyle(playingIcon).display !== 'none' : false,
                    mutedShown: mutedIcon ? getComputedStyle(mutedIcon).display !== 'none' : false,
                }};
            }})()""")) and info["audible"] and info["visible"] else None,
            timeout=5.0,
            interval=0.1,
            what="playing tab row displays speaker audio button",
        )
        ctx.assert_eq(audio_btn["playingShown"], True, "tab audio button displays playing speaker icon")
        ctx.assert_eq(audio_btn["mutedShown"], False, "tab audio button hides muted icon while unmuted")
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": tab_audio_sel})
        wait_until(
            lambda: sb_eval(f"""(() => {{
                const row = document.querySelector('[data-open="tab"][data-id={json.dumps(a)}]');
                const mutedIcon = row?.querySelector('[data-open="tab-audio"] .icon-muted');
                return Boolean(row?.hasAttribute('muted')) && mutedIcon && getComputedStyle(mutedIcon).display !== 'none';
            }})()"""),
            timeout=5.0,
            interval=0.1,
            what="clicking tab audio button muted tab and switched to muted speaker icon",
        )
        ctx.assert_eq(b.call("ui.state", window=w1)["content"]["tab"], b_tab,
                      "clicking tab audio button did not switch active tab")
        ctx.assert_eq(next(c for c in b.call("media.state", window=w1)["cards"] if c["tab"] == a)["muted"], True,
                      "tab audio button click updated C++ mute state")
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": tab_audio_sel})
        wait_until(
            lambda: sb_eval(f"document.querySelector('[data-open=\"tab\"][data-id={json.dumps(a)}]')?.hasAttribute('muted') === false"),
            timeout=5.0,
            interval=0.1,
            what="second tab audio button click unmuted tab",
        )

        # Click rendered play/pause button via real input.click -> assert real fixture <audio>.paused transitions.
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": f'{card_sel} [data-open="media-playpause"]'})
        wait_until(
            lambda: sb_eval(f"document.querySelector({json.dumps(card_sel)})?.classList.contains('playing') === false")
            and b.call("page.eval", target={"tab": a}, js="document.getElementById('player').paused") is True,
            timeout=5.0,
            interval=0.1,
            what="rendered play/pause click paused fixture audio element",
        )
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": f'{card_sel} [data-open="media-playpause"]'})
        wait_until(
            lambda: sb_eval(f"document.querySelector({json.dumps(card_sel)})?.classList.contains('playing') === true")
            and b.call("page.eval", target={"tab": a}, js="document.getElementById('player').paused") is False,
            timeout=5.0,
            interval=0.1,
            what="second play/pause click resumed fixture audio element",
        )

        # Pause tab A temporarily to isolate seek, PiP hide, and disabled-actions checks.
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": f'{card_sel} [data-open="media-playpause"]'})
        wait_until(
            lambda: b.call("page.eval", target={"tab": a}, js="document.getElementById('player').paused") is True,
            timeout=5.0,
            interval=0.1,
            what="tab A paused before seek/PiP checks",
        )
        b.call("media.action", window=w1, tab=a, action="close")

        # Seekable + PiP tab: verify real seek updates audio.currentTime and PiP hides the media bar.
        seek_url = fx.url("media?title=Seekable&artist=DJ&seek=1&pip=1")
        seek_tab = b.call("tab.open", window=w1, url=seek_url, space=s1, foreground=True)["tab"]
        b.wait_for_load(seek_tab, expected_url=seek_url)
        b.call("input.click", window=w1, target={"surface": "page", "tab": seek_tab, "selector": "#play"})
        time.sleep(0.3)
        b.call("tab.activate", tab=b_tab, window=w1)
        seek_card_sel = f'[data-open="media-card"][data-tab-id="{seek_tab}"]'
        wait_until(
            lambda: sb_eval(f"Boolean(document.querySelector({json.dumps(seek_card_sel)})?.checkVisibility())"),
            timeout=6.0,
            interval=0.1,
            what="seekable media card visible",
        )
        # Focus within card to reveal progress bar, click center (50% of 5s = 2.5s), verify audio.currentTime moved.
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": f'{seek_card_sel} [data-open="media-mute"]'})
        wait_until(
            lambda: sb_eval(f"""(() => {{
                const bar = document.querySelector({json.dumps(seek_card_sel + ' [data-open="media-progress-bar"]')});
                const soh = bar?.closest('.show-on-hover');
                if (!bar || !soh || bar.disabled) return false;
                const r = bar.getBoundingClientRect();
                return r.width > 20 && r.height > 0 && bar.checkVisibility() && parseFloat(getComputedStyle(soh).opacity) >= 0.99;
            }})()"""),
            timeout=4.0,
            interval=0.1,
            what="seek progress bar revealed and enabled",
        )
        b.call("page.eval", target={"tab": seek_tab}, js="document.getElementById('player').currentTime = 0.05; true")
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": f'{seek_card_sel} [data-open="media-progress-bar"]'})
        seeked_time = wait_until(
            lambda: t if (t := b.call("page.eval", target={"tab": seek_tab}, js="document.getElementById('player').currentTime")) >= 2.0 else None,
            timeout=5.0,
            interval=0.1,
            what="clicking media-progress-bar moved fixture audio.currentTime",
        )
        ctx.assert_true(2.0 <= seeked_time <= 4.9, "seek updated audio.currentTime near midpoint", actual=seeked_time)

        # Enter Picture-in-Picture on seek_tab -> backgrounding it must hide the media bar; exiting PiP restores it.
        b.call("tab.activate", tab=seek_tab, window=w1)
        b.call("input.click", window=w1, target={"surface": "page", "tab": seek_tab, "selector": "#enter-pip"})
        wait_until(
            lambda: b.call("page.eval", target={"tab": seek_tab}, js="Boolean(document.pictureInPictureElement)") is True,
            timeout=5.0,
            interval=0.1,
            what="seek_tab entered Picture-in-Picture",
        )
        b.call("tab.activate", tab=b_tab, window=w1)
        time.sleep(0.8)
        ctx.assert_eq(b.call("media.state", window=w1)["bar_visible"], False,
                      "PiP hides media bar even when tab is backgrounded")
        ctx.assert_eq(sb_eval("Boolean(document.querySelector('[data-open=\"media-controls\"]')?.hidden)"), True,
                      "media bar stays hidden in DOM while tab is in PiP")
        b.call("page.eval", target={"tab": seek_tab}, js="document.exitPictureInPicture(); true")
        wait_until(
            lambda: b.call("media.state", window=w1)["bar_visible"] is True
            and sb_eval(f"Boolean(document.querySelector({json.dumps(seek_card_sel)})?.checkVisibility())"),
            timeout=5.0,
            interval=0.1,
            what="exiting PiP restored media bar for background playing tab",
        )
        b.call("tab.close", tab=seek_tab)

        # Minimal MediaSession tab (no next/prev/seek handlers): unsupported actions must be disabled.
        min_url = fx.url("media?title=Minimal&artist=Solo&minimal=1")
        min_tab = b.call("tab.open", window=w1, url=min_url, space=s1, foreground=True)["tab"]
        b.wait_for_load(min_tab, expected_url=min_url)
        b.call("input.click", window=w1, target={"surface": "page", "tab": min_tab, "selector": "#play"})
        time.sleep(0.3)
        b.call("tab.activate", tab=b_tab, window=w1)
        min_card_sel = f'[data-open="media-card"][data-tab-id="{min_tab}"]'
        min_btns = wait_until(
            lambda: info if (info := sb_eval(f"""(() => {{
                const c = document.querySelector({json.dumps(min_card_sel)});
                if (!c || !c.checkVisibility()) return null;
                return {{
                    playDisabled: Boolean(c.querySelector('[data-open="media-playpause"]')?.disabled),
                    nextDisabled: Boolean(c.querySelector('[data-open="media-next"]')?.disabled),
                    prevDisabled: Boolean(c.querySelector('[data-open="media-prev"]')?.disabled),
                    seekDisabled: Boolean(c.querySelector('[data-open="media-progress-bar"]')?.disabled),
                    posHidden: c.hasAttribute('media-position-hidden'),
                }};
            }})()""")) else None,
            timeout=6.0,
            interval=0.1,
            what="minimal media card rendered",
        )
        ctx.assert_eq(min_btns["playDisabled"], False, "supported play/pause stays enabled")
        ctx.assert_eq(min_btns["nextDisabled"], True, "unsupported nexttrack button is disabled")
        ctx.assert_eq(min_btns["prevDisabled"], True, "unsupported previoustrack button is disabled")
        ctx.assert_eq(min_btns["seekDisabled"], True, "unsupported seek progress bar is disabled")
        b.call("tab.close", tab=min_tab)

        # Resume tab A so the remainder of P1-13 proceeds with tab A playing in background.
        b.call("tab.activate", tab=a, window=w1)
        b.call("input.click", window=w1, target={"surface": "page", "tab": a, "selector": "#play"})
        time.sleep(0.3)
        b.call("tab.activate", tab=b_tab, window=w1)
        wait_until(
            lambda: any(c["tab"] == a and c["visible"] for c in b.call("media.state", window=w1)["cards"]),
            timeout=6.0,
            interval=0.15,
            what="tab A media card visible again for after_3",
        )

    ctx.step("after_3")
    b.call("media.action", window=w1, tab=a, action="mute")
    ms3 = b.call("media.state", window=w1)
    c0_3 = next(c for c in ms3["cards"] if c["visible"])
    ctx.assert_eq(c0_3["muted"], True, "media card muted toggled on")

    ctx.step("after_4")
    b.call("tab.activate", tab=a, window=w1)
    wait_until(
        lambda: not any(c["visible"] for c in b.call("media.state", window=w1)["cards"]),
        timeout=5.0,
        interval=0.15,
        what="media card hidden when playing tab becomes active",
    )
    if ctx.is_open() and not ctx.negative:
        sb_eval = lambda js: b.call("page.eval", target={"surface": "sidebar", "window": w1}, js=js)
        wait_until(
            lambda: sb_eval("Boolean(document.querySelector('[data-open=\"media-controls\"]')?.hidden)"),
            timeout=5.0,
            interval=0.1,
            what="rendered media bar hidden in sidebar DOM when playing tab is active",
        )
        # Switch away again and click card body (media-info) to focus playing tab A.
        b.call("tab.activate", tab=b_tab, window=w1)
        card_sel = f'[data-open="media-card"][data-tab-id="{a}"]'
        wait_until(
            lambda: sb_eval(f"Boolean(document.querySelector({json.dumps(card_sel)})?.checkVisibility())"),
            timeout=5.0,
            interval=0.1,
            what="media card reappeared after switching away",
        )
        # Focus within media bar via mute button so show-on-hover media-info reveals, then click card body.
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": f'{card_sel} [data-open="media-mute"]'})
        wait_until(
            lambda: sb_eval(f"""(() => {{
                const info = document.querySelector({json.dumps(card_sel + ' [data-open="media-info"]')});
                const soh = info?.closest('.show-on-hover');
                if (!info || !soh) return false;
                const r = info.getBoundingClientRect();
                return r.width > 0 && r.height > 10 && info.checkVisibility() && parseFloat(getComputedStyle(soh).opacity) >= 0.99;
            }})()"""),
            timeout=4.0,
            interval=0.1,
            what="media info area revealed on focus-within",
        )
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": f'{card_sel} [data-open="media-info"]'})
        wait_until(
            lambda: b.call("ui.state", window=w1)["content"]["tab"] == a,
            timeout=5.0,
            interval=0.1,
            what="clicking media card body activated playing tab A",
        )
        # Switch away again and verify keyboard Enter on role=button media-info activates tab A.
        b.call("tab.activate", tab=b_tab, window=w1)
        wait_until(
            lambda: sb_eval(f"Boolean(document.querySelector({json.dumps(card_sel)})?.checkVisibility())"),
            timeout=5.0,
            interval=0.1,
            what="media card reappeared for keyboard test",
        )
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": f'{card_sel} [data-open="media-mute"]'})
        wait_until(
            lambda: sb_eval(f"""(() => {{
                const info = document.querySelector({json.dumps(card_sel + ' [data-open="media-info"]')});
                if (!info) return false;
                info.focus();
                return document.activeElement === info;
            }})()"""),
            timeout=4.0,
            interval=0.1,
            what="focused media-info role=button",
        )
        b.call("input.key", window=w1, chord="Enter")
        wait_until(
            lambda: b.call("ui.state", window=w1)["content"]["tab"] == a,
            timeout=5.0,
            interval=0.1,
            what="Enter on media-info role=button activated playing tab A",
        )


def p1_14_media_stack_and_tab_close(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("step_1_2")
    url_a = fx.url("media?title=First&artist=One")
    url_b = fx.url("media?title=Second&artist=Two")
    url_c = fx.url("p/media-c")
    a = b.call("tab.open", window=w1, url=url_a, space=s1, foreground=True)["tab"]
    b_tab = b.call("tab.open", window=w1, url=url_b, space=s1, foreground=False)["tab"]
    c = b.call("tab.open", window=w1, url=url_c, space=s1, foreground=False)["tab"]
    b.wait_for_load(a, expected_url=url_a)
    b.wait_for_load(b_tab, expected_url=url_b)
    b.wait_for_load(c, expected_url=url_c)

    b.call("tab.activate", tab=a, window=w1)
    b.call("input.click", window=w1, target={"surface": "page", "tab": a, "selector": "#play"})
    time.sleep(0.4)
    b.call("tab.activate", tab=b_tab, window=w1)
    if not ctx.negative:
        b.call("input.click", window=w1, target={"surface": "page", "tab": b_tab, "selector": "#play"})
        time.sleep(0.4)
    b.call("tab.activate", tab=c, window=w1)

    ctx.step("after_3")
    if not ctx.negative:
        def _two_cards() -> dict[str, Any] | None:
            st = b.call("media.state", window=w1)
            return st if len([x for x in st["cards"] if x["visible"]]) == 2 else None

        ms3 = wait_until(_two_cards, timeout=6.0, interval=0.2, what="2 stacked media cards visible")
    else:
        time.sleep(1.8)
        ms3 = b.call("media.state", window=w1)
    vis = [x for x in ms3["cards"] if x["visible"]]
    ctx.assert_eq(len(vis), 2, "2 media cards stacked")
    ctx.ref("front_title", vis[0]["title"])
    ctx.ref("back_title", vis[1]["title"])

    if ctx.is_open() and not ctx.negative:
        ctx.step("open_media_stack_dom")
        sb_eval = lambda js: b.call("page.eval", target={"surface": "sidebar", "window": w1}, js=js)
        stack = wait_until(
            lambda: info if (info := sb_eval("""(() => {
                const bar = document.querySelector('[data-open="media-controls"]');
                if (!bar || bar.hidden) return null;
                const cards = Array.from(bar.querySelectorAll('[data-open="media-card"]'));
                if (cards.length !== 2) return null;
                return {
                    behind: bar.style.getPropertyValue('--open-media-stack-behind'),
                    cards: cards.map(c => ({
                        tabId: c.dataset.tabId,
                        title: c.querySelector('[data-open="media-title"]')?.textContent || '',
                        stackedBehind: c.hasAttribute('stacked-behind'),
                        zIndex: Number(c.style.zIndex),
                        peekLevel: c.style.getPropertyValue('--open-media-card-peek-level'),
                    })),
                };
            })()""")) else None,
            timeout=5.0,
            interval=0.1,
            what="2 stacked media cards rendered in sidebar DOM",
        )
        ctx.assert_eq(stack["behind"], "1", "toolbar sets --open-media-stack-behind=1 for 2 cards")
        ctx.assert_eq(stack["cards"][0]["title"], "Second", "front DOM card is newest session")
        ctx.assert_eq(stack["cards"][0]["stackedBehind"], False, "front DOM card is not stacked-behind")
        ctx.assert_eq(stack["cards"][1]["title"], "First", "back DOM card is older session")
        ctx.assert_eq(stack["cards"][1]["stackedBehind"], True, "back DOM card has stacked-behind")
        ctx.assert_true(stack["cards"][0]["zIndex"] > stack["cards"][1]["zIndex"],
                        "front DOM card z-index exceeds back card", actual=stack["cards"])

        # Covered back card click must fail hit-test with protocol error and never hit front tab B.
        front_sel = f'[data-open="media-card"][data-tab-id="{b_tab}"]'
        back_sel = f'[data-open="media-card"][data-tab-id="{a}"]'
        try:
            b.call("input.click", window=w1, target={"surface": "sidebar", "selector": f'{back_sel} [data-open="media-playpause"]'})
        except ProtocolError as pe:
            ctx.assert_eq(pe.code, "not_visible", "covered back card click rejected as obscured")
        else:
            raise ScenarioFailure(ctx.current_step, "assert", "covered back card click unexpectedly succeeded")
        ctx.assert_eq(
            b.call("page.eval", target={"tab": b_tab}, js="document.getElementById('player').paused"),
            False,
            "rejected back card click did not pause front tab B",
        )

        # Expand stack via front card click: front card pauses B only; then back card pauses A only.
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": f'{front_sel} [data-open="media-playpause"]'})
        wait_until(
            lambda: b.call("page.eval", target={"tab": b_tab}, js="document.getElementById('player').paused") is True,
            timeout=5.0,
            interval=0.1,
            what="front card paused tab B player",
        )
        ctx.assert_eq(
            b.call("page.eval", target={"tab": a}, js="document.getElementById('player').paused"),
            False,
            "front card click left tab A playing",
        )
        # Focus-within expands the stack so back card A is now topmost at its own button center.
        wait_until(
            lambda: sb_eval(f"""(() => {{
                const btn = document.querySelector({json.dumps(back_sel + ' [data-open="media-playpause"]')});
                if (!btn) return false;
                const r = btn.getBoundingClientRect();
                const hit = document.elementFromPoint(Math.floor(r.x + r.width / 2), Math.floor(r.y + r.height / 2));
                return Boolean(hit && (hit === btn || btn.contains(hit)));
            }})()"""),
            timeout=4.0,
            interval=0.1,
            what="expanded stack uncovered back card play/pause button",
        )
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": f'{back_sel} [data-open="media-playpause"]'})
        wait_until(
            lambda: b.call("page.eval", target={"tab": a}, js="document.getElementById('player').paused") is True,
            timeout=5.0,
            interval=0.1,
            what="back card paused its own tab A player",
        )
        # Resume B via front card -> A stays paused; then resume A via back card.
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": f'{front_sel} [data-open="media-playpause"]'})
        wait_until(
            lambda: b.call("page.eval", target={"tab": b_tab}, js="document.getElementById('player').paused") is False,
            timeout=5.0,
            interval=0.1,
            what="front card resumed tab B player",
        )
        ctx.assert_eq(
            b.call("page.eval", target={"tab": a}, js="document.getElementById('player').paused"),
            True,
            "front card resume left tab A paused",
        )
        b.call("input.click", window=w1, target={"surface": "sidebar", "selector": f'{back_sel} [data-open="media-playpause"]'})
        wait_until(
            lambda: b.call("page.eval", target={"tab": a}, js="document.getElementById('player').paused") is False,
            timeout=5.0,
            interval=0.1,
            what="back card resumed tab A player",
        )

    ctx.step("after_4")
    b.call("tab.close", tab=b_tab)

    def _one_card() -> dict[str, Any] | None:
        st = b.call("media.state", window=w1)
        return st if len([x for x in st["cards"] if x["visible"]]) == 1 else None

    ms4 = wait_until(_one_card, timeout=5.0, interval=0.15, what="1 media card left after closing tab B")
    vis4 = [x for x in ms4["cards"] if x["visible"]]
    ctx.assert_eq(vis4[0]["title"], "First", "only First card remains after closing B")

    if ctx.is_open():
        ctx.step("open_resume_and_transfer")
        def card(window, playing):
            return wait_until(lambda: next((item for item in b.call("media.state", window=window)["cards"]
                                           if item["tab"] == a and item["playing"] == playing), None),
                              timeout=5, interval=.05, what="media session playback state")

        for playing in (False, True, False, True):
            b.call("media.action", window=w1, tab=a, action="toggle")
            ctx.assert_eq(card(w1, playing)["visible"], True, "quick pause and resume retain the card")
        peer = b.call("window.new", synced=True)["window"]
        b.call("tab.activate", window=peer, tab=a)
        ctx.assert_eq(b.call("tab.get", tab=a)["live_in_window"], peer, "playing tab moved")
        b.call("tab.activate", window=peer, tab=c)
        wait_until(lambda: card(peer, True)["visible"], timeout=6, interval=.1, what="card in destination window")
        ctx.assert_eq(card(peer, True)["title"], "First", "moved session retains its metadata")

        # Verify clicking rendered close button dismisses card in both DOM and C++.
        peer_eval = lambda js: b.call("page.eval", target={"surface": "sidebar", "window": peer}, js=js)
        peer_card = f'[data-open="media-card"][data-tab-id="{a}"]'
        wait_until(
            lambda: peer_eval(f"Boolean(document.querySelector({json.dumps(peer_card)})?.checkVisibility())"),
            timeout=5.0,
            interval=0.1,
            what="rendered media card visible in destination window",
        )
        # Click mute first to focus within media-controls and reveal show-on-hover close button.
        b.call("input.click", window=peer, target={"surface": "sidebar", "selector": f'{peer_card} [data-open="media-mute"]'})
        wait_until(
            lambda: peer_eval(f"""(() => {{
                const btn = document.querySelector({json.dumps(peer_card + ' [data-open="media-close"]')});
                const soh = btn?.closest('.show-on-hover');
                if (!btn || !soh) return false;
                const r = btn.getBoundingClientRect();
                return r.width > 0 && r.height > 0 && btn.checkVisibility() && parseFloat(getComputedStyle(soh).opacity) >= 0.99;
            }})()"""),
            timeout=4.0,
            interval=0.1,
            what="media close button revealed on focus-within",
        )
        b.call("input.click", window=peer, target={"surface": "sidebar", "selector": f'{peer_card} [data-open="media-close"]'})
        wait_until(
            lambda: peer_eval("Boolean(document.querySelector('[data-open=\"media-controls\"]')?.hidden)"),
            timeout=5.0,
            interval=0.1,
            what="clicking media-close hid media bar in DOM",
        )
        ctx.assert_eq(b.call("media.state", window=peer)["bar_visible"], False,
                      "clicking media-close dismissed card in C++ model")


# =============================================================================
# Area 8: Welcome (P1-15)
# =============================================================================


def p1_15_welcome_onboarding_flow(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    wins = b.call("window.list")
    w1 = wins[0]["id"]

    ctx.step("after_1")
    if not ctx.negative:
        st1 = wait_until(
            lambda: st if (st := b.call("welcome.state", window=w1))["active"] and st["stage"] in ("splash", "pages") else None,
            timeout=8.0,
            interval=0.2,
            what="welcome stage active",
        )
    else:
        time.sleep(0.5)
        st1 = b.call("welcome.state", window=w1)
    ctx.assert_eq(st1["active"], True, "welcome onboarding active on unseen profile")
    check_rendered(ctx, st1)
    ctx.assert_eq(st1["chrome_hidden"], True, "main browser chrome hidden during welcome")
    ctx.assert_eq(st1["seen_pref"], True, "welcome.seen marked true on launch")
    ctx.check_open(
        lambda: "zen" not in st1["title_text"].lower(),
        "welcome title contains no banned Zen branding",
    )

    ctx.step("after_2")
    pages_seen: list[str] = []
    if ctx.is_open():
        ctx.assert_eq(st1["stage"], "splash", "first launch starts with the introduction")
    if st1["stage"] == "splash":
        if ctx.is_open():
            ctx.assert_true(panel_read(b, w1, "welcome", "!!document.querySelector('.dawn .sun')"),
                            "splash artwork rendered")
            panel_click(b, w1, "welcome", ".primary")
        else:
            b.call("welcome.advance", window=w1)
        st2 = wait_until(
            lambda: st if (st := b.call("welcome.state", window=w1))["stage"] == "pages" else None,
            timeout=6.0,
            interval=0.2,
            what="welcome entered pages stage",
        )
    else:
        st2 = st1
    ctx.assert_eq(st2["stage"], "pages", "welcome entered paged wizard")
    ctx.assert_eq(st2["back_enabled"], False, "back button disabled on first page")

    ctx.step("after_3")
    cur = st2
    for _ in range(12):
        if not cur["active"]:
            break
        if cur["page_id"]:
            pages_seen.append(cur["page_id"])
        sel = [0, 1] if cur["page_id"] and "essential" in cur["page_id"].lower() else None
        if ctx.is_zen():
            b.call("welcome.advance", window=w1, select_essentials=sel)
            cur = b.call("welcome.state", window=w1)
            continue

        def click(selector: str) -> None:
            panel_click(b, w1, "welcome", selector)

        def change(selector: str, old_page: str) -> dict:
            click(selector)
            return wait_until(lambda: state if (state := b.call("welcome.state", window=w1))["page_id"]
                              != old_page else None, timeout=8, interval=.05, what=f"left {old_page}")

        page = cur["page_id"]
        if page == "import":
            ctx.assert_true(panel_read(b, w1, "welcome", """document.querySelector(
                '[data-source="Start fresh"]').ariaPressed === 'true'"""), "import starts opt-in")
            broken = ["Firefox"]
            if sys.platform == "darwin":
                broken.append("Safari")
            for browser in broken:
                click(f'[data-source="Import from {browser}"]:enabled')
                click(".primary:enabled")
                wait_until(lambda: panel_read(b, w1, "welcome", """document.querySelector(
                    '.import [role=status]')?.textContent.startsWith('Could not import this profile.')"""),
                    what=f"visible {browser} import error")
                ctx.assert_eq(b.call("welcome.state", window=w1)["page_id"], "import",
                              "failed import stays on source selection")
            click('[data-source="Import from Chrome"]:enabled')
            click('[data-profile="Work"]')
            cur = change(".primary", page)
            urls = [tab["url"] for tab in flatten_tree_tabs(b.call("sidebar.tree", window=w1))]
            ctx.assert_true(fx.url("p/import-Work") in urls, "selected Chrome bookmark imported", actual=urls)
            ctx.assert_true(fx.url("p/import-Default") not in urls, "other profile untouched")
            continue
        if page == "colors":
            ctx.assert_true(panel_read(b, w1, "welcome",
                            "!!document.querySelector('.steps[aria-label]')"), "setup progress rendered")
            click('[aria-label="Sky"]')
            # Native input dispatch can return before the renderer handles the click.
            wait_until(lambda: panel_read(b, w1, "welcome", """document.querySelector(
                '[aria-label="Sky"]').ariaPressed === 'true' && getComputedStyle(document.querySelector(
                '.space-preview')).getPropertyValue('--space-color').trim() === '#556aac'"""),
                       what="chosen color reaches the preview")
            state = wait_until(lambda: st if (st := b.call("welcome.state", window=w1)).get("user_color")
                               == 0x556AAC else None, what="theme service applied color")
            ctx.assert_eq(json.loads(state["space_theme"])["gradientColors"][0]["c"], [85, 106, 172],
                          "Space stores the chosen color")
        if page == "search":
            provider = panel_read(b, w1, "welcome", """document.querySelector(
                '.search .choice[aria-pressed=false]').dataset.id""")
            ctx.assert_ne(provider, cur["search_provider"], "choose a different provider")
            click(f'.search [data-id="{provider}"]')
            wait_until(lambda: b.call("welcome.state", window=w1)["search_provider"] == provider,
                       what="browser search service changed default")
        if page == "essentials":
            click('.choice[data-id="2"]')
            wait_until(lambda: panel_read(b, w1, "welcome",
                       """document.querySelector('.choice[data-id="2"]').ariaPressed === 'true'"""),
                       what="Essential selected before Skip")
            ctx.assert_eq(panel_read(b, w1, "welcome", "document.querySelectorAll('.mini-pins span').length"),
                          1, "preview adds the chosen Essential")
            skipped = change("aside button:nth-last-child(2)", page)
            ctx.assert_eq(skipped["page_id"], "default-browser", "Skip advances past Essentials")
            change("aside button:first-child", "default-browser")
            ctx.assert_eq(panel_read(b, w1, "welcome",
                          "document.querySelectorAll('.essentials [aria-pressed=true]').length"),
                          0, "Skip clears the previous selection")
            for index in (0, 1):
                click(f'.choice[data-id="{index}"]')
        if page == "finish":
            ctx.assert_eq(panel_read(b, w1, "welcome", "document.querySelectorAll('.mini-pins span').length"),
                          2, "final preview reflects changes after Back")
            click(".primary")
            # The final click destroys the panel and its Mojo channel. Observe
            # completion through the browser before asking for the closed state.
            wait_until(lambda: len(b.call("sidebar.tree", window=w1)["essentials"]) == 2,
                       what="selected Essentials created")
            cur = b.call("welcome.state", window=w1)
            continue
        cur = change(".primary", page)
        if page == "search":
            # The reference skips this optional page when the add-on is unavailable.
            # Exercise both choices in Open before rejoining the common sequence.
            ctx.assert_eq(cur["page_id"], "block-ads", "ad choice shown")
            ctx.assert_true(panel_read(b, w1, "welcome", """document.querySelector(
                '[data-id="block"]').ariaPressed === 'true'"""), "blocking is preselected")
            click('[data-id="allow"]')
            allowed = change(".primary", "block-ads")
            ctx.assert_eq(allowed["ads_blocked"], False, "allow applied in the browser")
            change("aside button:first-child", "essentials")
            click('[data-id="block"]')
            cur = change(".primary", "block-ads")
            ctx.assert_eq(cur["ads_blocked"], True, "blocking enabled in the browser")
    ctx.assert_eq(cur["active"], False, "welcome wizard finished")
    ctx.assert_eq(cur["rendered"], False, "wizard no longer rendered")
    ctx.assert_eq(cur["chrome_hidden"], False, "main browser chrome restored after welcome")
    ctx.assert_non_empty(pages_seen, "walked through welcome pages")
    if ctx.is_open():
        ctx.assert_eq(pages_seen, ["import", "colors", "search", "essentials", "default-browser", "finish"],
                      "all common pages visited in order")
        tree = b.call("sidebar.tree", window=w1)
        ctx.assert_eq(sorted(tab["url"] for tab in tree["essentials"]),
                      ["https://discord.com/", "https://obsidian.md/"], "two real Essentials")
        ctx.assert_true(any(node.get("name") == "Open basics" for space in tree["spaces"]
                            for node in space["pinned"]), "starter folder created")
        ctx.assert_eq(cur["search_provider"], provider, "selected search provider survives completion")
        for tab in tree["essentials"]:
            prefix, encoded = tab["icon"].split(",", 1)
            ctx.assert_eq(prefix, "data:image/svg+xml;base64", "Essential has a local SVG favicon")
            ctx.assert_true(base64.b64decode(encoded, validate=True).startswith(b"<svg "),
                            "favicon contains SVG artwork")
        # Quit to flush the history backend before reading this disposable profile.
        b.quit()
        history = (b.profile_dir / "Default" / "History").as_uri() + "?mode=ro"
        with sqlite3.connect(history, uri=True) as db:
            for tab in tree["essentials"]:
                visits = db.execute("SELECT visits.transition & 255 FROM visits "
                                    "JOIN urls ON visits.url=urls.id WHERE urls.url=?", (tab["url"],))
                ctx.assert_eq(visits.fetchall(), [(1,)], "one typed history visit per Essential")
    ctx.ref("pages_count", len(pages_seen))


# =============================================================================
# Area 9: Settings (P1-16 .. P1-17)
# =============================================================================


def p1_16_settings_singleton_and_filter(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("after_1")
    r1 = b.call("settings.open")
    st1 = b.call("settings.state")
    ctx.assert_eq(r1["open"], True, "Settings opened")
    ctx.assert_eq(st1["window_count"], 1, "singleton Settings window count == 1")
    ctx.assert_eq(st1["pane"], "general", "default pane is general")
    check_rendered(ctx, st1)
    ctx.ref("width", st1["width"], compare_tol=20.0)
    ctx.ref("height", st1["height"], compare_tol=20.0)

    ctx.step("after_2")
    r2 = b.call("settings.open", pane="links")
    ctx.assert_eq(r2["window_count"], 1, "second open reuses singleton Settings window")
    ctx.assert_eq(r2["pane"], "links", "switched to links pane")

    ctx.step("after_3")
    query = "zzzznotasetting999" if ctx.negative else "compact"
    f3 = b.call("settings.filter", query=query)
    ctx.assert_eq(f3["filtering"], True, "filtering mode active")
    ctx.assert_true(f3["visible_rows"] > 0, "matching settings rows visible", actual=f3)
    ctx.assert_eq(f3["shortcuts_in_filter"], False, "Shortcuts pane excluded from global filter")

    ctx.step("after_4")
    f4 = b.call("settings.filter", query="")
    ctx.assert_eq(f4["filtering"], False, "filter cleared")
    b.call("settings.close")

    if ctx.is_open() and not ctx.negative:
        ctx.step("open_settings_panes_and_shortcuts_ui")
        # 1) General pane toggle via real click.
        b.call("settings.open", pane="general")
        before_prompt = set_element(b, "#pref-download-prompt")["checked"]
        set_click(b, w1, "#pref-download-prompt")
        wait_until(
            lambda: (el := b.call("settings.rendered", selector="#pref-download-prompt")) is not None
            and el["checked"] != before_prompt,
            timeout=5.0,
            interval=0.1,
            what="download prompt toggle flipped via click",
        )
        set_click(b, w1, "#pref-download-prompt")

        b.call("pref.set", name="containers.enabled", value=False)
        wait_until(lambda: b.call("settings.rendered", selector='.cat-btn[data-pane="containers"]') is None,
                   what="disabled Containers pane hidden")
        b.call("pref.set", name="containers.enabled", value=True)

        # 2) Containers pane: create with color/icon, reorder via Alt+ArrowUp, delete with open-tab confirm.
        set_click(b, w1, '.cat-btn[data-pane="containers"]')
        set_click(b, w1, "#containers-add-btn")
        set_click(b, w1, "#container-name")
        b.call("input.type", window=w1, text="AlphaBox", surface="settings")
        set_click(b, w1, '.color-swatch[data-color="red"]')
        set_click(b, w1, '.icon-choice[data-icon="briefcase"]')
        set_click(b, w1, "#container-save-btn")
        set_element(b, '.container-row[data-container-name="AlphaBox"][data-color="red"][data-icon="briefcase"]')

        # Create a second container so Alt+ArrowUp has an earlier row to move above.
        set_click(b, w1, "#containers-add-btn")
        set_click(b, w1, "#container-name")
        b.call("input.type", window=w1, text="BetaBox", surface="settings")
        set_click(b, w1, "#container-save-btn")
        set_element(b, '.container-row[data-container-name="BetaBox"]')

        # Reorder BetaBox above AlphaBox with Alt+ArrowUp and verify vertical y decreased.
        y_before = set_element(b, '.container-row[data-container-name="BetaBox"]')["y"]
        set_click(b, w1, '.container-row[data-container-name="BetaBox"]')
        b.call("input.key", window=w1, chord="Alt+ArrowUp", surface="settings")
        wait_until(
            lambda: (row := b.call("settings.rendered", selector='.container-row[data-container-name="BetaBox"]')) is not None
            and row["y"] < y_before,
            timeout=5.0,
            interval=0.1,
            what="Alt+ArrowUp moved container row upward",
        )
        set_click(b, w1, '.container-row[data-container-name="BetaBox"] .container-delete')
        wait_until(
            lambda: b.call("settings.rendered", selector='.container-row[data-container-name="BetaBox"]') is None,
            timeout=5.0,
            interval=0.1,
            what="empty BetaBox container deleted without confirmation",
        )
        set_click(b, w1, '.container-row[data-container-name="AlphaBox"] .container-delete')
        wait_until(
            lambda: b.call("settings.rendered", selector='.container-row[data-container-name="AlphaBox"]') is None,
            timeout=5.0,
            interval=0.1,
            what="empty AlphaBox container deleted without confirmation",
        )

        # Open a tab inside a new container, then delete via UI -> must confirm and close the open tab.
        c_open = b.call("container.create", name="OpenTabBox")["container"]
        w2 = b.call("window.new", synced=False)["window"]
        assignment = b.call("space.create", window=w2, name="Assigned", container=c_open)["space"]
        b.call("space_routing.set_rules", rules=[
            {"reference": "alt.test", "match_type": "contains", "open_in": assignment, "container": c_open}
        ])
        c_tab_url = fx.url("p/container-open-tab")
        c_tab = b.call("tab.open", window=w1, url=c_tab_url, space=s1, container=c_open, foreground=False)["tab"]
        b.wait_for_load(c_tab, expected_url=c_tab_url)
        peer = b.call("tab.open", window=w2, url=c_tab_url, space=assignment, foreground=False)["tab"]
        b.wait_for_load(peer, expected_url=c_tab_url)
        ctx.assert_eq(b.call("tab.get", tab=peer)["container"], c_open, "second window inherited Container")
        wait_until(lambda: "2 open tabs" in set_element(b, '.container-row[data-container-name="OpenTabBox"]')["text"],
                   what="Settings counted a window created after it opened")
        set_click(b, w1, '.container-row[data-container-name="OpenTabBox"] .container-delete')
        set_element(b, "#container-delete-confirm")
        set_click(b, w1, "#container-delete-confirm")
        wait_until(
            lambda: b.call("settings.rendered", selector='.container-row[data-container-name="OpenTabBox"]') is None
            and all(t["id"] != c_tab for t in flatten_tree_tabs(b.call("sidebar.tree", window=w1))),
            timeout=6.0,
            interval=0.1,
            what="confirmed container delete removed container and closed its open tab",
        )

        ctx.assert_true(all(t["id"] != peer for t in flatten_tree_tabs(b.call("sidebar.tree", window=w2))),
                        "confirmed deletion closed the second window's tab")
        ctx.assert_eq(b.call("space_routing.list_rules")["rules"][0]["container"], "",
                      "deleted Container cleared from routing rule")
        after = b.call("tab.open", window=w2, url=c_tab_url, space=assignment, foreground=False)["tab"]
        b.wait_for_load(after, expected_url=c_tab_url)
        ctx.assert_eq(b.call("tab.get", tab=after)["container"], "", "new tab uses default storage after deletion")
        b.call("window.close", window=w2)
        # 3) Links pane: toggle Little Open external route (little-window <-> most-recent-space) and verify real external routing.
        set_click(b, w1, '.cat-btn[data-pane="links"]')
        ctx.assert_eq(
            b.call("space_routing.list_rules")["default_external"],
            "little-window",
            "default external route starts as little-window",
        )
        set_click(b, w1, "#pref-little-external")
        wait_until(
            lambda: b.call("space_routing.list_rules")["default_external"] == "most-recent-space",
            timeout=5.0,
            interval=0.1,
            what="Links Little Open toggle switched default_external to most-recent-space",
        )
        ext_cur = b.call("space_routing.open_external", window=w1, url=fx.url("p/ext-current"))
        ctx.assert_eq(ext_cur["little"], False, "external link stayed in normal window when most-recent-space")
        ctx.assert_eq(ext_cur["window"], w1, "external link opened in current window")
        set_click(b, w1, "#pref-little-external")
        wait_until(
            lambda: b.call("space_routing.list_rules")["default_external"] == "little-window",
            timeout=5.0,
            interval=0.1,
            what="Links Little Open toggle switched default_external back to little-window",
        )
        ext_little = b.call("space_routing.open_external", window=w1, url=fx.url("p/ext-little"))
        ctx.assert_eq(ext_little["little"], True, "external link opened in Little Open window when little-window")
        b.call("window.close", window=ext_little["window"])
        destination = b.call("space.create", window=w1, name="External")["space"]
        b.call("space.activate", window=w1, space=s1)
        b.call("space_routing.set_rules", rules=[], default_external=destination)
        named = b.call("space_routing.open_external", window=w1, url=fx.url("p/ext-named"))
        ctx.assert_eq(named["space"], destination, "external link used the selected Space")
        b.call("space_routing.set_rules", rules=[], default_external="little-window")

        set_click(b, w1, '[data-glance-mod="ctrl"]')
        wait_until(
            lambda: (el := b.call("settings.rendered", selector='[data-glance-mod="ctrl"]')) is not None
            and el["checked"] is True,
            timeout=5.0,
            interval=0.1,
            what="Glance modifier pill switched to ctrl",
        )

        # 4) Shortcuts pane. Give Find Next's two defaults to different actions.
        ctx.step("open_shortcut_conflicts")
        set_click(b, w1, '.cat-btn[data-pane="shortcuts"]')

        def chords_for(action: str) -> list[str]:
            return next(s["chords"] for s in b.call("shortcuts.list") if s["action"] == action)

        def record(action: str, chord: str) -> None:
            keycap = f'.shortcut-keycap[data-action="{action}"]'
            set_click(b, w1, keycap)
            # The click replaces the keycap and clears the last conflict alert.
            set_element(b, keycap + '[data-recording="true"]:focus')
            b.call("input.key", window=w1, chord=chord, surface="settings")

        prompt = "#shortcut-conflict-dialog[open] #shortcut-conflict-msg"
        reset_find = '.shortcut-row[data-action="key_findAgain"] .shortcut-reset'
        find_defaults = chords_for("key_findAgain")
        ctx.assert_eq(find_defaults, ["Accel+G", "F3"], "Find Next starts with both defaults")

        def reassign_f3() -> None:
            record("library-toggle", "F3")
            ctx.assert_true("Find Next" in set_element(b, prompt)["text"], "F3 identifies Find Next")
            set_click(b, w1, "#conflict-reassign-btn")
            wait_until(lambda: chords_for("library-toggle") == ["F3"] and not chords_for("key_findAgain"),
                       what="Library owns F3 after confirmed reassignment")

        # Even when the primary is free, recording it restores the alternate too.
        reassign_f3()
        record("key_findAgain", "Accel+g")
        conflict = set_element(b, prompt)
        ctx.assert_true("Library Toggle" in conflict["text"], "alternate conflict identifies Library", actual=conflict)
        set_click(b, w1, "#conflict-reassign-btn")
        wait_until(lambda: chords_for("key_findAgain") == find_defaults and not chords_for("library-toggle"),
                   what="confirmed primary default restored both Find Next chords exclusively")

        reassign_f3()
        record("duplicate-tab", "Accel+g")
        wait_until(lambda: chords_for("duplicate-tab") == ["Accel+G"], what="Duplicate Tab owns Accel+G")

        def check_prompt() -> None:
            msg = set_element(b, prompt)["text"]
            for label in ("Find Next", "Duplicate Tab", "Library Toggle", "F3", "+G"):
                ctx.assert_true(label in msg, f"confirmation identifies {label}", actual=msg)

        def check_unchanged() -> None:
            wait_until(lambda: b.call("settings.rendered", selector=prompt) is None,
                       what="shortcut confirmation closed")
            ctx.assert_eq(chords_for("key_findAgain"), [], "Find Next stayed disabled")
            ctx.assert_eq(chords_for("library-toggle"), ["F3"], "Library kept F3")
            ctx.assert_eq(chords_for("duplicate-tab"), ["Accel+G"], "Duplicate Tab kept Accel+G")

        set_click(b, w1, reset_find)
        check_prompt()
        set_click(b, w1, "#conflict-cancel-btn")
        check_unchanged()
        record("key_findAgain", "Accel+g")
        check_prompt()
        b.call("input.key", window=w1, chord="Escape", surface="settings")
        check_unchanged()

        # Change an owner's shortcut policy through the socket while the modal is open.
        set_click(b, w1, reset_find)
        check_prompt()
        b.call("pref.set", name="shortcuts.conflict.library-toggle", value="browser")
        set_click(b, w1, "#conflict-reassign-btn")
        stale = set_element(b, "#shortcuts-alert")
        ctx.assert_true("Shortcuts changed" in stale["text"], "stale confirmation rejected", actual=stale)
        check_unchanged()
        b.call("pref.set", name="shortcuts.conflict.library-toggle", value="website")

        set_click(b, w1, reset_find)
        check_prompt()
        set_click(b, w1, "#conflict-reassign-btn")
        wait_until(lambda: chords_for("key_findAgain") == find_defaults
                   and not chords_for("library-toggle") and not chords_for("duplicate-tab"),
                   what="confirmed reset restored both chords and cleared both owners")
        set_click(b, w1, "#shortcuts-reset-all")
        set_click(b, w1, "#reset-all-confirm-btn")
        wait_until(lambda: bool(chords_for("library-toggle")), what="Library default restored")

        ctx.step("open_reserved_and_rebound_shortcuts")
        # A reset updates the backend before the panel paints the default
        # binding and removes the reset button. Wait for that layout first.
        set_element(b, '.shortcut-row[data-action="library-toggle"]:not(:has(.shortcut-reset))')
        set_click(b, w1, "#shortcuts-search")
        set_element(b, "#shortcuts-search:focus")
        b.call("input.type", window=w1, text="Library", surface="settings")
        set_element(b, '.shortcut-keycap[data-action="library-toggle"]')

        defaults = chords_for("library-toggle")
        ctx.assert_non_empty(defaults, "Library has a default shortcut")
        set_click(b, w1, '.shortcut-keycap[data-action="library-toggle"]')
        set_element(b, '.shortcut-keycap[data-action="library-toggle"][data-recording="true"]')
        set_click(b, w1, "#settings-filter")
        b.call("input.key", window=w1, chord="Backspace", surface="settings")
        set_element(b, '.shortcut-keycap[data-action="library-toggle"][data-recording="false"]')
        ctx.assert_eq(chords_for("library-toggle"), defaults, "Backspace outside the recorder kept the binding")
        address_keys = ["F6"]
        if sys.platform == "darwin":
            address_keys.append("Accel+k")
        reserved = {"Accel+w": "Close Tab", "Alt+f": "Application Menu"}
        reserved.update(dict.fromkeys(address_keys, "Focus Address Bar"))
        for chord, owner in reserved.items():
            record("library-toggle", chord)
            alert = set_element(b, "#shortcuts-alert:not([hidden])")
            ctx.assert_true("reserved" in alert["text"] and owner in alert["text"],
                            f"{chord} reserved by {owner}", actual=alert)
            ctx.assert_eq(chords_for("library-toggle"), defaults, f"{chord} left Library unchanged")

        # Shift alone cannot bind a printable key. Keep recording so that
        # the next valid chord works without another click.
        record("library-toggle", "Shift+x")
        set_element(b, '.shortcut-keycap[data-action="library-toggle"][data-recording="true"]')
        ctx.assert_eq(chords_for("library-toggle"), defaults, "Shift alone left Library unchanged")
        b.call("input.key", window=w1, chord="Accel+Shift+/", surface="settings")
        wait_until(lambda: chords_for("library-toggle") == ["Accel+Shift+/"],
                   what="record shifted punctuation after an invalid chord")

        # A modified F6 and non-Mac Ctrl+K remain editable.
        record("library-toggle", "Shift+F6")
        wait_until(lambda: chords_for("library-toggle") == ["Shift+F6"], what="Shift+F6 is editable")
        if sys.platform != "darwin":
            record("library-toggle", "Accel+k")
            wait_until(lambda: chords_for("library-toggle") == ["Accel+K"], what="Ctrl+K is editable")

        record("library-toggle", "Accel+Shift+y")
        wait_until(
            lambda: any(
                s["action"] == "library-toggle" and any("Y" in ch for ch in s["chords"])
                for s in b.call("shortcuts.list")
            ),
            timeout=5.0,
            interval=0.1,
            what="shortcuts.list reflects rebound library-toggle chord",
        )
        b.call("settings.close")
        ctx.assert_eq(b.call("library.state", window=w1)["open"], False, "Library closed before rebound chord")
        b.call("window.focus", window=w1)
        b.call("input.key", window=w1, chord="Accel+T")
        b.call("input.key", window=w1, chord="Tab")
        b.call("input.type", window=w1, text="open library")
        expected = "Cmd+Shift+Y" if sys.platform == "darwin" else "Ctrl+Shift+Y"
        wait_until(lambda: b.call("page.eval", target={"surface": "urlbar", "window": w1},
                                  js="""document.querySelector('[data-open=urlbar-row][data-id="library"] [data-open=urlbar-shortcut]')?.textContent""")
                   == expected, what="command palette shows the rebound Library shortcut")
        b.call("input.key", window=w1, chord="Escape")
        for chord in address_keys:
            ctx.assert_eq(b.call("ui.state", window=w1)["urlbar"]["open"], False, "address bar starts closed")
            b.call("input.key", window=w1, chord=chord)
            wait_until(lambda: b.call("ui.state", window=w1)["urlbar"]["open"],
                       what=f"{chord} opened the address bar")
            b.call("input.key", window=w1, chord="Escape")
            wait_until(lambda: not b.call("ui.state", window=w1)["urlbar"]["open"],
                       what="Escape closed the address bar")
        b.call("input.key", window=w1, chord="Accel+Shift+y")
        wait_until(
            lambda: b.call("library.state", window=w1)["open"] is True,
            timeout=6.0,
            interval=0.1,
            what="rebound Accel+Shift+y chord opened Library in live browser",
        )
        b.call("library.toggle", window=w1)
        b.call("settings.open", pane="shortcuts")
        set_click(b, w1, "#shortcuts-reset-all")
        set_click(b, w1, "#reset-all-confirm-btn")
        wait_until(
            lambda: any(
                s["action"] == "library-toggle"
                and s["chords"] == defaults
                and len(s["chords"]) > 0
                and all("Y" not in ch for ch in s["chords"])
                for s in b.call("shortcuts.list")
            ),
            timeout=5.0,
            interval=0.1,
            what="confirmed Reset All restored non-empty default library-toggle shortcut",
        )
        set_click(b, w1, "#settings-close-btn")
        wait_until(
            lambda: not b.call("settings.state")["open"],
            timeout=5.0,
            interval=0.1,
            what="Settings visible close button closed Settings window",
        )
        b.call("window.focus", window=w1)
        b.call("input.key", window=w1, chord="Alt+Shift+l")
        wait_until(lambda: b.call("library.state", window=w1)["open"],
                   what="restored default shortcut opened Library")
        b.call("library.toggle", window=w1)


def p1_17_settings_appearance_and_advanced(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("after_1")
    b.call("settings.open", pane="appearance")
    check_rendered(ctx, b.call("settings.state"))
    r_mult = b.call("settings.select_layout", layout="multiple")
    ctx.assert_eq(
        (r_mult["sidebar_expanded"], r_mult["use_single_toolbar"]),
        (True, False),
        "multiple layout sets expanded=true, single_toolbar=false",
    )
    col_choice = "single" if ctx.negative else "collapsed"
    r_col = b.call("settings.select_layout", layout=col_choice)
    ctx.assert_eq(
        (r_col["sidebar_expanded"], r_col["use_single_toolbar"]),
        (False, False),
        "collapsed layout sets expanded=false, single_toolbar=false",
    )
    r_single = b.call("settings.select_layout", layout="single")
    ctx.assert_eq(
        (r_single["sidebar_expanded"], r_single["use_single_toolbar"]),
        (True, True),
        "single layout sets expanded=true, single_toolbar=true",
    )

    ctx.step("after_2")
    b.call("settings.open", pane="advanced")
    p_off = b.call("settings.set_recommended_perf", enabled=False)
    ctx.assert_eq(p_off["recommended_perf"], False, "recommended perf turned off")
    ctx.assert_eq(p_off["hw_accel_visible"], True, "hardware acceleration row revealed")
    p_on = b.call("settings.set_recommended_perf", enabled=True)
    ctx.assert_eq(p_on["recommended_perf"], True, "recommended perf turned back on")
    ctx.assert_eq(p_on["hw_accel_visible"], False, "hardware acceleration row hidden again")
    b.call("settings.close")

    if ctx.is_open() and not ctx.negative:
        ctx.step("open_appearance_and_advanced_ui")
        b.call("settings.open", pane="appearance")
        set_click(b, w1, '.layout-option[data-layout="multiple"]')
        wait_until(
            lambda: (st := b.call("settings.state"))["sidebar_expanded"] is True
            and st["use_single_toolbar"] is False,
            timeout=5.0,
            interval=0.1,
            what="clicking multiple layout card set separate layout prefs",
        )
        set_click(b, w1, '.layout-option[data-layout="collapsed"]')
        wait_until(
            lambda: (st := b.call("settings.state"))["sidebar_expanded"] is False
            and st["use_single_toolbar"] is False,
            timeout=5.0,
            interval=0.1,
            what="clicking collapsed layout card set separate layout prefs",
        )
        set_click(b, w1, '.layout-option[data-layout="single"]')
        wait_until(
            lambda: (st := b.call("settings.state"))["sidebar_expanded"] is True
            and st["use_single_toolbar"] is True,
            timeout=5.0,
            interval=0.1,
            what="clicking single layout card restored separate layout prefs",
        )

        set_click(b, w1, '.cat-btn[data-pane="advanced"]')
        set_click(b, w1, "#pref-recommended-perf")
        set_element(b, "#pref-hw-accel")
        ctx.assert_eq(b.call("settings.state")["hw_accel_visible"], True, "HW accel revealed via UI click")
        set_click(b, w1, "#pref-recommended-perf")
        wait_until(
            lambda: b.call("settings.rendered", selector="#pref-hw-accel") is None,
            timeout=5.0,
            interval=0.1,
            what="HW accel hidden again via UI click",
        )
        b.call("settings.close")


# =============================================================================
# Area 10: Migration (P1-18 .. P1-19)
# =============================================================================


def p1_18_migration_bookmarks_to_folders(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("step_1_2")
    b.call("pref.set", name="migration.bookmarks_as_pinned_folders", value=not ctx.negative)
    b.call("pref.set", name="migration.bookmarks_max_tabs", value=2)
    tree_in = [
        {"title": "Loose Link", "url": fx.url("p/bm-loose")},
        {"title": "EmptyFolder", "children": []},
        {
            "title": "Reading",
            "children": [
                {"title": "BM 1", "url": fx.url("p/bm-1")},
                {"title": "Bad JS", "url": "javascript:alert(1)"},
                {
                    "title": "Deeper",
                    "children": [
                        {"title": "BM 2", "url": fx.url("p/bm-2")},
                        {"title": "BM 3", "url": fx.url("p/bm-3")},
                    ],
                },
            ],
        },
    ]
    res = b.call("migration.import_bookmarks", window=w1, tree=tree_in)

    ctx.step("after_3")
    tree3 = b.call("sidebar.tree", window=w1)
    sp1 = find_space(tree3, s1)
    assert sp1 is not None
    reading = next((n for n in sp1["pinned"] if n.get("type") == "folder" and n["name"] == "Reading"), None)
    ctx.assert_true(reading is not None, "Reading folder created in pinned section", actual=sp1["pinned"])
    assert reading is not None
    ctx.assert_eq(reading["collapsed"], True, "imported bookmark folder starts collapsed")
    empty_f = next((n for n in sp1["pinned"] if n.get("type") == "folder" and n["name"] == "EmptyFolder"), None)
    ctx.assert_eq(empty_f, None, "empty bookmark folder skipped")
    imported_tabs = flatten_nodes_tabs([reading])
    ctx.assert_eq(len(imported_tabs), 2, "imported pinned tabs capped at max_tabs=2")
    ctx.assert_true(
        all(not t["loaded"] for t in imported_tabs),
        "all imported bookmark tabs are unloaded",
        actual=imported_tabs,
    )
    ctx.ref("tabs_created", res["tabs_created"])


def p1_19_migration_arc_sidebar_json(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("step_1_2")
    fav_url = fx.url("p/arc-fav")
    pin_url = fx.url("p/arc-pin")
    doc_url = fx.url("p/arc-doc")
    work_url = fx.url("p/arc-work")

    if ctx.negative:
        sidebar_json: dict[str, Any] = {"sidebar": {"containers": [{"global": {}}, {"items": []}]}}
    else:
        sidebar_json = {
            "sidebar": {
                "containers": [
                    {"global": {}},
                    {
                        "topAppsContainerIDs": [
                            {"default": True},
                            "top-apps-default",
                        ],
                        "spaces": [
                            "sp-personal",
                            {
                                "id": "sp-personal",
                                "title": "Personal",
                                "containerIDs": ["pinned", "c-personal-pinned"],
                                "profile": {"default": True},
                            },
                            "sp-work",
                            {
                                "id": "sp-work",
                                "title": "  WorkSpace  ",
                                "customInfo": {"iconType": {"emoji_v2": "🌿"}},
                                "containerIDs": ["pinned", "c-work-pinned"],
                                "profile": {"custom": {"_0": {"directoryBasename": "Profile 1"}}},
                            },
                        ],
                        "items": [
                            "top-apps-default",
                            {"id": "top-apps-default", "childrenIds": ["it-fav"]},
                            "it-fav",
                            {
                                "id": "it-fav",
                                "data": {"tab": {"savedURL": fav_url, "savedTitle": "Fav App"}},
                            },
                            "c-personal-pinned",
                            {"id": "c-personal-pinned", "childrenIds": ["it-pin", "it-folder", "it-js"]},
                            "it-pin",
                            {
                                "id": "it-pin",
                                "title": "Renamed Pin",
                                "data": {"tab": {"savedURL": pin_url, "savedTitle": "Orig Title"}},
                            },
                            "it-folder",
                            {"id": "it-folder", "title": "Docs", "data": {"list": {}}, "childrenIds": ["it-doc"]},
                            "it-doc",
                            {
                                "id": "it-doc",
                                "data": {"tab": {"savedURL": doc_url, "savedTitle": "Doc Page"}},
                            },
                            "it-js",
                            {
                                "id": "it-js",
                                "data": {"tab": {"savedURL": "javascript:alert(1)", "savedTitle": "Unsafe"}},
                            },
                            "c-work-pinned",
                            {"id": "c-work-pinned", "childrenIds": ["it-work"]},
                            "it-work",
                            {
                                "id": "it-work",
                                "data": {"tab": {"savedURL": work_url, "savedTitle": "Work Tab"}},
                            },
                        ],
                    },
                    {"littleBrowser": {}},
                    {"items": []},
                ]
            }
        }
    res = b.call("migration.import_arc_sidebar", window=w1, sidebar_json=sidebar_json, profile_id="")

    ctx.step("after_3")
    tree3 = b.call("sidebar.tree", window=w1)
    ess_urls = [t["pinned_url"] or t["url"] for t in tree3["essentials"]]
    ctx.assert_true(fav_url in ess_urls, "Arc favorite imported into Essentials", actual=ess_urls)
    work_sp = next((sp for sp in tree3["spaces"] if sp["name"] == "WorkSpace"), None)
    ctx.assert_true(work_sp is not None, "WorkSpace imported", actual=[s["name"] for s in tree3["spaces"]])
    assert work_sp is not None
    ctx.assert_eq(work_sp["icon"], "🌿", "trimmed WorkSpace keeps its custom emoji")
    ctx.ref("space_icon", work_sp["icon"])
    ctx.assert_ne(work_sp["container"], "", "non-Default Arc profile got a dedicated Container")
    docs_folder = None
    for sp in tree3["spaces"]:
        for n in sp["pinned"]:
            if n.get("type") == "folder" and n["name"] == "Docs":
                docs_folder = n
    ctx.assert_true(docs_folder is not None and docs_folder["collapsed"], "Docs folder imported collapsed")
    all_tabs = flatten_tree_tabs(tree3)
    pin_tab = next((t for t in all_tabs if (t["pinned_url"] or t["url"]) == pin_url), None)
    ctx.assert_true(pin_tab is not None, "renamed pin imported")
    assert pin_tab is not None
    ctx.assert_eq(pin_tab["title"], "Renamed Pin", "renamed Arc tab preserved static title")
    ctx.assert_eq(pin_tab["loaded"], False, "imported Arc pin is unloaded")
    ctx.assert_true(all(not (t["url"] or "").startswith("javascript:") for t in all_tabs), "javascript: skipped")
    ctx.ref("spaces_imported", res["spaces_imported"])


# =============================================================================
# Area 11: Share (P1-20 .. P1-21)
# =============================================================================


def p1_20_share_serialize_parse_and_scheme_guard(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("step_1_2")
    base_pref = fx.alt_origin if ctx.negative else fx.origin
    b.call("pref.set", name="share.base_url", value=base_pref)
    s2 = b.call("space.create", window=w1, name="SharedSpace")["space"]
    t1 = b.call("tab.open", window=w1, url=fx.url("p/sh-1"), space=s2, foreground=True)["tab"]
    t2 = b.call("tab.open", window=w1, url=fx.url("p/sh-2"), space=s2, foreground=False)["tab"]
    t3 = b.call("tab.open", window=w1, url=fx.url("p/sh-3"), space=s2, foreground=False)["tab"]
    b.wait_for_load(t1, expected_url=fx.url("p/sh-1"))
    b.wait_for_load(t2, expected_url=fx.url("p/sh-2"))
    b.wait_for_load(t3, expected_url=fx.url("p/sh-3"))
    b.call("tab.set_kind", tab=t1, kind="pinned")
    b.call("folder.create", tabs=[t2], name="Sub")
    b.call("tab.open", window=w1, url="about:blank", space=s2, foreground=False)

    ser = b.call("share.serialize_space", window=w1, space=s2)
    ctx.assert_eq(ser["valid"], True, "serialized space passes share schema")
    doc = ser["document"]
    ctx.assert_eq(doc["shared"]["type"], "space", "shared type is space")
    ctx.assert_eq(doc["shared"]["name"], "SharedSpace", "shared name matches")
    raw_json = json.dumps(doc)
    ctx.assert_true("about:blank" not in raw_json, "about:blank excluded from share")
    ctx.assert_true("p/sh-1" in raw_json and "p/sh-2" in raw_json and "p/sh-3" in raw_json, "HTTP tabs included")

    ctx.step("after_3")
    p_space = b.call("share.parse_url", url=f"{fx.origin}/space/abcd-1234-ef56-7890")
    ctx.assert_eq(p_space, {"type": "space", "id": "ABCD-1234-EF56-7890"}, "space URL parsed & uppercased")
    credentials = fx.origin.replace("://", "://user@")
    rejected = b.call("share.parse_url", url=f"{credentials}/space/abcd-1234-ef56-7890")
    ctx.assert_eq(rejected, None, "share URL with userinfo rejected")
    ctx.ref("userinfo_rejected", rejected is None)
    p_split = b.call("share.parse_url", url=f"{fx.origin}/split/abcd-1234-ef56-7890?utm=1#top")
    ctx.assert_eq(p_split, {"type": "split-view", "id": "ABCD-1234-EF56-7890"}, "split normalized to split-view")
    ctx.assert_eq(b.call("share.parse_url", url="https://other.invalid/space/ABCD-1234-EF56-7890"), None, "foreign origin rejected")
    ctx.assert_eq(b.call("share.parse_url", url=f"{fx.origin}/space/ABCD-1234-EF56"), None, "12-char legacy ID rejected")
    ctx.assert_eq(b.call("share.parse_url", url=f"{fx.origin}/space/ABCD-1234-EF56-7890/extra"), None, "extra segment rejected")

    ctx.step("after_4")
    bad_doc = {
        "version": "1",
        "shared": {
            "type": "space",
            "name": "Bad",
            "items": [{"type": "tab", "url": "javascript:alert(1)", "label": "XSS"}],
        },
    }
    ctx.assert_eq(b.call("share.validate_document", document=bad_doc)["valid"], False, "javascript: scheme rejected")


def p1_21_share_import_overlay(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("step_1_2")
    share_id = "AAAA-BBBB-CCCC-DDDD"
    fx.share_store[share_id] = {
        "id": share_id,
        "name": "Tester",
        "createdAt": "2026-12-14T00:00:00Z",
        "expiresAt": "2027-12-14T00:00:00Z",
        "size": 256,
        "data": {
            "version": "1",
            "shared": {
                "type": "space",
                "name": "Imported Space",
                "items": [
                    {
                        "type": "folder",
                        "name": "Pack",
                        "items": [{"type": "tab", "url": fx.url("p/imp-1"), "label": "Imp 1", "isPinned": True}],
                    },
                    {"type": "tab", "url": fx.url("p/imp-2"), "label": "Imp 2", "isPinned": False},
                    {"type": "splitView", "tabs": [
                        {"type": "tab", "url": fx.url("p/imp-left"), "isPinned": True},
                        {"type": "tab", "url": fx.url("p/imp-right"), "isPinned": True},
                    ]},
                ],
            },
        },
    }
    b.call("pref.set", name="share.base_url", value=fx.alt_origin if ctx.negative else fx.origin)
    share_tab = b.call("tab.open", window=w1, url=fx.url(f"space/{share_id}"), space=s1, foreground=True)["tab"]

    ctx.step("after_3")
    if not ctx.negative:
        ov3 = wait_until(
            lambda: st if (st := b.call("share.overlay_state", tab=share_tab))["visible"] else None,
            timeout=8.0,
            interval=0.2,
            what="share import overlay visible",
        )
    else:
        time.sleep(1.0)
        ov3 = b.call("share.overlay_state", tab=share_tab)
    ctx.assert_eq(ov3["visible"], True, "share import overlay shown")
    ctx.assert_eq(ov3["title"], "Imported Space", "overlay shows shared Space title")
    ctx.assert_true(ov3["item_count"] > 0, "overlay renders preview items", actual=ov3)

    ctx.step("after_4")
    b.call("share.overlay_accept", tab=share_tab)

    def _imported_space() -> dict[str, Any] | None:
        tr = b.call("sidebar.tree", window=w1)
        return tr if any(sp["name"] == "Imported Space" for sp in tr["spaces"]) else None

    tree4 = wait_until(_imported_space, timeout=8.0, interval=0.2, what="Imported Space added to sidebar")
    imp_sp = next(sp for sp in tree4["spaces"] if sp["name"] == "Imported Space")
    ctx.assert_true(
        any(n.get("type") == "folder" and n["name"] == "Pack" for n in imp_sp["pinned"]),
        "Pack folder imported into Imported Space",
        actual=imp_sp["pinned"],
    )
    ctx.step("imported_split")
    panes = [t["loaded"] for t in flatten_tree_tabs(tree4)
             if (t["pinned_url"] or t["url"]) in (fx.url("p/imp-left"), fx.url("p/imp-right"))]
    ctx.assert_eq(panes, [False, False], "nested shared split stays unloaded")
    ctx.ref("shared_split_loaded", panes)
    ctx.assert_true(all(t["id"] != share_tab for t in flatten_tree_tabs(tree4)), "share tab closed")


# =============================================================================
# Area 12: Popover (P1-22)
# =============================================================================


def p1_22_popover_compact_pin_and_alignment(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("step_1")
    b.call("input.key", window=w1, chord="Accel+S")
    wait_until(
        lambda: b.call("ui.state", window=w1)["compact"]["enabled"],
        timeout=5.0,
        interval=0.1,
        what="Compact Mode enabled",
    )
    if not ctx.negative:
        b.call("popover.open", window=w1, kind="site-control")

    ctx.step("after_2")
    st2 = b.call("popover.state", window=w1)
    ctx.assert_eq(st2["open"], True, "popover is open")
    check_rendered(ctx, st2)
    ctx.assert_eq(st2["sidebar_pinned"], True, "Compact Mode sidebar pinned open by popover")
    left_anchor = st2["anchor_position"]
    ctx.ref("left_anchor_position", left_anchor)

    ctx.step("after_3")
    b.call("site_control.close", window=w1)
    st3 = b.call("popover.state", window=w1)
    ctx.assert_eq(st3["open"], False, "popover closed")
    ctx.assert_eq(st3["rendered"], False, "closed popover is not rendered")
    ctx.assert_eq(st3["anchor_position"], None, "no anchor when closed")

    ctx.step("after_4")
    b.call("input.key", window=w1, chord="Accel+S")
    b.call("pref.set", name="sidebar.on_right", value=True)
    b.call("popover.open", window=w1, kind="site-control")
    st4 = b.call("popover.state", window=w1)
    ctx.assert_eq(st4["rendered"], True, "right-side popover rendered")
    ctx.ref("right_anchor_position", st4["anchor_position"])
    ctx.assert_ne(st4["anchor_position"], left_anchor, "popover anchor position flips when sidebar moves right")

    if ctx.is_open():
        b.call("site_control.close", window=w1)
        for layout, right, expected in (("single", True, "bottomright topright"),
                                        ("single", False, "bottomleft topleft"),
                                        ("multiple", True, "topleft topleft")):
            if layout == "multiple":
                b.call("settings.open")
                b.call("settings.select_layout", layout=layout)
                b.call("settings.close")
            b.call("pref.set", name="sidebar.on_right", value=right)
            b.call("input.key", window=w1, chord="Alt+F")
            menu = wait_until(lambda: st if (st := b.call("popover.state", window=w1))["open"]
                              else None, what="App Menu shown")
            ctx.assert_eq(menu["anchor_position"], expected, "menu aligns toward content")
            ctx.assert_true(panel_read(b, w1, "app-menu", """(() => {
                const m = document.querySelector('main');
                const r = m.getBoundingClientRect();
                const reserve = m.dataset.platform === 'mac' ? 26 : 0;
                return r.top >= 0 && r.bottom <= innerHeight &&
                    parseFloat(getComputedStyle(m).getPropertyValue('--available')) === screen.availHeight - reserve &&
                    getComputedStyle(m).overflowY === 'auto';
            })()"""), "menu fits work area and scrolls")
            if layout == "multiple":
                ctx.assert_true(panel_read(b, w1, "app-menu", """(() => {
                    const r = document.querySelector('main').getBoundingClientRect();
                    return r.top === 8 && r.left === 8;
                })()"""), "multiple toolbar menu uses the top left corner")
            panel_click(b, w1, "app-menu", '[data-id="about"]')
            wait_until(lambda: b.call("about.state")["rendered"], what="menu opened About")
            b.call("about.close")
            ctx.assert_eq(b.call("popover.state", window=w1)["open"], False, "menu released after click")

        # Keep the same menu and constrain its real display work area.
        b.quit()
        b.extra_args = [arg for arg in b.extra_args if not arg.startswith("--screen-info=")]
        b.extra_args.append("--screen-info={1440x130}")
        b.relaunch()
        small = b.call("window.list")[0]["id"]
        b.call("popover.open", window=small, kind="app-menu")
        ctx.assert_true(panel_read(b, small, "app-menu", """(() => {
            const m = document.querySelector('main');
            const reserve = m.dataset.platform === 'mac' ? 26 : 0;
            const max = Math.min(screen.availHeight - reserve, innerHeight - 16);
            if (m.offsetHeight !== max || m.scrollHeight <= m.clientHeight) return false;
            m.scrollTop = m.scrollHeight;
            return m.scrollTop > 0 && m.lastElementChild.getBoundingClientRect().bottom <=
                m.getBoundingClientRect().bottom;
        })()"""), "constrained menu clamps and scrolls to its last command")


# =============================================================================
# Area 13: About (P1-23)
# =============================================================================


def p1_23_about_dialog_singleton_and_copy(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("after_1")
    if not ctx.negative:
        if ctx.is_open() and sys.platform != "darwin":
            b.call("about.stage_update")
        b.call("about.open")
    st1 = b.call("about.state")
    ctx.assert_eq(st1["open"], True, "About dialog open")
    check_rendered(ctx, st1)
    ctx.assert_eq(st1["window_count"], 1, "single About dialog window")
    ctx.assert_non_empty(st1["version"], "version text non-empty")
    ctx.assert_non_empty(st1["engine_version"], "engine version non-empty")
    ctx.ref("width", st1["width"], compare_tol=20.0)
    ctx.check_open(
        lambda: "zen" not in st1["app_name"].lower() and "firefox" not in st1["engine_version"].lower(),
        "About dialog contains no Zen or Firefox brand strings",
    )

    ctx.step("after_2")
    r2 = b.call("about.open")
    ctx.assert_eq(r2["window_count"], 1, "re-opening About keeps singleton window")

    ctx.step("after_3")
    cp = b.call("about.copy_info")
    ctx.assert_eq(cp["copied_hint_visible"], True, "Copied hint shown after clicking version")
    lines = [ln for ln in cp["clipboard_text"].splitlines() if ln.strip()]
    ctx.assert_eq(len(lines), 4, "copied build info has 4 lines", )

    if ctx.is_open():
        ctx.assert_eq(panel_read(b, w1, "about", "document.querySelectorAll('footer a[href]').length"),
                      7, "all About links rendered")
        ctx.assert_eq(panel_read(b, w1, "about", "document.querySelector('[data-id=privacy]').href"),
                      "https://github.com/SergeSerb2/open/blob/main/docs/privacy.md",
                      "About points to the Open privacy policy")
        before = active_tab_id(b, w1)
        panel_click(b, w1, "about", '[data-id="license"]')
        opened = wait_until(lambda: t if (t := active_tab_id(b, w1)) != before else None,
                            what="license opened in browser tab")
        b.wait_for_load(opened, expected_url="chrome://credits/")
        ctx.assert_true(b.call("about.state")["rendered"], "link preserved dialog")
        update = wait_until(lambda: panel_read(b, w1, "about", """(() => {
            const state = document.querySelector('main').dataset.page;
            const update = document.querySelector('.update');
            if (!state || update?.dataset.state !== state || !update.textContent) return null;
            return [state, update.firstChild.textContent, update.querySelector('button')?.textContent ?? ''];
        })()"""), timeout=12, what="platform updater returned a visible state")
        if sys.platform == "darwin":
            labels = {"checking": "Checking for updates…", "up-to-date": "Open Desktop is up to date",
                      "ready": "Update ready", "blocked": "Updates blocked by policy",
                      "failed": "Update failed", "available": "Update available",
                      "applying": "Applying update…"}
            if update[0] == "downloading":
                ctx.assert_true(update[1].startswith("Downloading update · ") and update[1].endswith("%"),
                                "updater shows download progress", actual=update)
            else:
                ctx.assert_eq(update[1], labels[update[0]], "platform updater status text")
            if update[0] == "failed":
                ctx.assert_eq(update[2], "Try again", "failed Mac check offers retry")
        else:
            ctx.assert_eq(update, ["ready", "Update ready", "Restart to update"],
                          "installed update reaches About through the platform updater")

    ctx.step("after_4")
    cl = b.call("about.close")
    ctx.assert_eq(cl["open"], False, "About dialog closed on Escape")
    ctx.assert_eq(cl["window_count"], 0, "zero About windows open")
    ctx.assert_eq(b.call("about.state")["rendered"], False, "About no longer rendered")


# =============================================================================
# Area 14: Window dragging (P1-24)
# =============================================================================


def p1_24_window_drag_from_content(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    if ctx.negative:
        b.call("pref.set", name="window_drag.enabled", value=False)

    ctx.step("step_1")
    url = fx.url("window-drag")
    t = b.call("tab.open", window=w1, url=url, space=s1, foreground=True)["tab"]
    b.wait_for_load(t, expected_url=url)

    ctx.step("after_2")
    r2 = b.call("window_drag.drag_content", window=w1, tab=t, x=60, y=10, dx=25, dy=12)
    ctx.assert_eq(r2["drag_started"], True, "dragging empty top strip initiates window drag")

    ctx.step("after_3")
    r3 = b.call("window_drag.drag_content", window=w1, tab=t, x=340, y=12, dx=25, dy=12)
    ctx.assert_eq(r3["drag_started"], False, "dragging over link in top strip does not initiate window drag")

    ctx.step("after_4")
    r4 = b.call("window_drag.drag_content", window=w1, tab=t, x=60, y=240, dx=25, dy=12)
    ctx.assert_eq(r4["drag_started"], False, "dragging below top 5% strip does not initiate window drag")

    ctx.step("after_4a")
    plain = fx.url("window-drag-plain")
    t_plain = b.call("tab.open", window=w1, url=plain, space=s1, foreground=True)["tab"]
    b.wait_for_load(t_plain, expected_url=plain)
    for x, expected, key in [
        (60, True, "empty"), (340, False, "text"), (140, False, "button_role"), (230, False, "prevented")
    ]:
        result = b.call("window_drag.drag_content", window=w1, tab=t_plain, x=x, y=10, dx=25, dy=12)
        ctx.assert_eq(result["drag_started"], expected, f"default user-select, {key}")
        ctx.ref(f"default_selection_{key}", result["drag_started"])

    ctx.step("after_5")
    b.call("pref.set", name="window_drag.enabled", value=False)
    t2 = b.call("tab.open", window=w1, url=fx.url("window-drag?off=1"), space=s1, foreground=True)["tab"]
    b.wait_for_load(t2, expected_url=fx.url("window-drag?off=1"))
    r5 = b.call("window_drag.drag_content", window=w1, tab=t2, x=60, y=10, dx=25, dy=12)
    ctx.assert_eq(r5["drag_started"], False, "disabling window_drag.enabled prevents content drag")


# =============================================================================
# Area 15: Device sync (P1-25 .. P1-26)
# =============================================================================


def p1_25_device_sync_projection_and_normal_tabs(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    if ctx.negative:
        b.call("pref.set", name="device_sync.normal_tabs", value=True)

    ctx.step("step_1")
    s2 = b.call("space.create", window=w1, name="SyncWork")["space"]
    p1 = b.call("tab.open", window=w1, url=fx.url("p/ds-pin"), space=s2, foreground=True)["tab"]
    f1 = b.call("tab.open", window=w1, url=fx.url("p/ds-f1"), space=s2, foreground=False)["tab"]
    e1 = b.call("tab.open", window=w1, url=fx.url("p/ds-ess"), space=s1, foreground=False)["tab"]
    n1 = b.call("tab.open", window=w1, url=fx.url("p/ds-norm"), space=s2, foreground=False)["tab"]
    sp1 = b.call("tab.open", window=w1, url=fx.url("p/ds-sp1"), space=s2, foreground=False)["tab"]
    sp2 = b.call("tab.open", window=w1, url=fx.url("p/ds-sp2"), space=s2, foreground=False)["tab"]
    for tid, p in [
        (p1, "p/ds-pin"),
        (f1, "p/ds-f1"),
        (e1, "p/ds-ess"),
        (n1, "p/ds-norm"),
        (sp1, "p/ds-sp1"),
        (sp2, "p/ds-sp2"),
    ]:
        b.wait_for_load(tid, expected_url=fx.url(p))
    b.call("tab.set_kind", tab=p1, kind="pinned")
    b.call("folder.create", tabs=[f1], name="SyncBox")
    b.call("tab.set_kind", tab=e1, kind="essential")
    b.call("tab.set_kind", tab=sp1, kind="pinned")
    b.call("tab.set_kind", tab=sp2, kind="pinned")
    b.call("split.create", tabs=[sp1, sp2], layout="vsep")

    ctx.step("after_2")
    proj2 = b.call("device_sync.project")["records"]
    ctx.assert_non_empty(proj2, "sync projections non-empty")
    kinds2 = {r["kind"] for r in proj2}
    for req_kind in ("space", "tab", "folder", "split", "layout"):
        ctx.assert_true(req_kind in kinds2, f"projection contains kind {req_kind}", actual=sorted(kinds2))
    ctx.assert_true(all(bool(r["digest"]) for r in proj2), "every record has non-empty SHA-256 digest")
    raw2 = json.dumps(proj2)
    ctx.assert_true("p/ds-pin" in raw2 and "p/ds-ess" in raw2, "pinned and essential tabs projected")
    ctx.assert_true("p/ds-norm" not in raw2, "normal tab excluded when device_sync.normal_tabs=false")
    ctx.ref("default_kinds", sorted(kinds2))

    ctx.step("after_3")
    b.call("pref.set", name="device_sync.normal_tabs", value=True)
    proj3 = b.call("device_sync.project")["records"]
    norm_recs = [r for r in proj3 if r["kind"] == "tab" and "p/ds-norm" in json.dumps(r["data"])]
    ctx.assert_non_empty(norm_recs, "normal tab projected when device_sync.normal_tabs=true")
    ctx.assert_eq(norm_recs[0]["data"].get("pinned"), False, "normal tab record has pinned=false")


def p1_26_device_sync_apply_and_tombstone(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("after_2")
    sp_id = "11111111-2222-4333-8444-555555555555"
    fd_id = "22222222-3333-4444-8555-666666666666"
    tb_id = "33333333-4444-4555-8666-777777777777"
    remote_url = fx.url("p/ds-remote")

    records: list[dict[str, Any]] = [
        {"id": "unknown-rec-1", "cleartext": {"kind": "future-widget", "data": {"hello": 1}}},
    ]
    if not ctx.negative:
        records = [
            {
                "id": sp_id,
                "cleartext": {
                    "kind": "space",
                    "data": {
                        "uuid": sp_id,
                        "name": "RemoteSpace",
                        "icon": None,
                        "containerGuid": "builtin-2",
                    },
                },
            },
            {
                "id": fd_id,
                "cleartext": {
                    "kind": "folder",
                    "data": {
                        "name": "RemoteFolder",
                        "workspaceUuid": sp_id,
                        "parentFolderId": None,
                        "collapsed": True,
                    },
                },
            },
            {
                "id": tb_id,
                "cleartext": {
                    "kind": "tab",
                    "data": {
                        "url": remote_url,
                        "title": "Remote Tab",
                        "workspaceUuid": sp_id,
                        "folderId": fd_id,
                        "pinned": True,
                        "essential": False,
                        "containerGuid": "builtin-2",
                    },
                },
            },
            *records,
        ]
    applied = b.call("device_sync.apply", records=records)
    ctx.assert_eq(applied["failed"], [], "batch applied with zero failed IDs")

    tree2 = b.call("sidebar.tree", window=w1)
    rem_sp = next((sp for sp in tree2["spaces"] if sp["name"] == "RemoteSpace"), None)
    ctx.assert_true(rem_sp is not None, "RemoteSpace materialized", actual=[s["name"] for s in tree2["spaces"]])
    assert rem_sp is not None
    ctx.assert_ne(rem_sp["container"], "", "builtin-2 container synthesized for RemoteSpace")
    rem_fd = find_folder_in_tree(tree2, fd_id)
    ctx.assert_true(rem_fd is not None, "RemoteFolder materialized")
    rem_tab = next((t for t in flatten_tree_tabs(tree2) if (t["pinned_url"] or t["url"]) == remote_url), None)
    ctx.assert_true(rem_tab is not None, "Remote tab materialized")
    assert rem_tab is not None
    ctx.assert_eq(rem_tab["loaded"], False, "synced tab materialized unloaded")

    ctx.step("remote_split")
    other_id = "44444444-5555-4666-8777-888888888888"
    split_id = "55555555-6666-4777-8888-999999999999"
    other_url = fx.url("p/ds-other")
    other = {**records[2]["cleartext"]["data"], "url": other_url, "title": "Other"}
    split = {"splitId": split_id, "workspaceUuid": sp_id, "folderId": fd_id,
             "pinned": True, "tabs": [tb_id, other_id], "gridType": "vsep"}
    result = b.call("device_sync.apply", records=[
        {"id": split_id, "cleartext": {"kind": "split", "data": split}},
        {"id": other_id, "cleartext": {"kind": "tab", "data": other}},
    ])
    ctx.assert_eq(result["failed"], [], "remote split accepted before its second tab")
    remote_tree = b.call("sidebar.tree", window=w1)
    ctx.assert_eq(remote_tree["active_space"], s1, "sync leaves active Space unchanged")
    loaded = [t["loaded"] for t in flatten_tree_tabs(remote_tree)
              if (t["pinned_url"] or t["url"]) in (remote_url, other_url)]
    ctx.assert_eq(loaded, [False, False], "both synced split panes stay unloaded")
    projected = b.call("device_sync.project")["records"]
    group = next(r for r in projected if r["kind"] == "split" and r["id"] == split_id)
    reapplied = b.call("device_sync.apply", records=[{"id": group["id"], "cleartext": {
        "kind": "split", "data": group["data"]}}])
    ctx.assert_eq(reapplied["failed"], [], "projected split can be reapplied")
    ctx.ref("remote_split_loaded", loaded)

    ctx.step("after_3")
    del_res = b.call("device_sync.apply", records=[{"id": fd_id, "deleted": True}, {"id": tb_id, "deleted": True},
                                                {"id": other_id, "deleted": True}, {"id": split_id, "deleted": True}])
    ctx.assert_eq(del_res["failed"], [], "folder tombstone applied cleanly")
    tree3 = b.call("sidebar.tree", window=w1)
    ctx.assert_eq(find_folder_in_tree(tree3, fd_id), None, "RemoteFolder deleted by tombstone")


# =============================================================================
# Area 16: Container-specific Essentials (P1-27)
# =============================================================================


def p1_27_container_specific_essentials(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("step_1_2")
    c1 = b.call("container.create", name="WorkC")["container"]
    s2 = b.call("space.create", window=w1, name="Work", container=c1)["space"]

    e0 = b.call("tab.open", window=w1, url=fx.url("p/ce-0"), space=s1, foreground=True)["tab"]
    b.wait_for_load(e0, expected_url=fx.url("p/ce-0"))
    b.call("tab.set_kind", tab=e0, kind="essential")

    ctx.step("after_3")
    b.call("space.activate", window=w1, space=s2)
    e1 = b.call("tab.open", window=w1, url=fx.url("p/ce-1"), space=s2, container=c1, foreground=True)["tab"]
    b.wait_for_load(e1, expected_url=fx.url("p/ce-1"))
    b.call("tab.set_kind", tab=e1, kind="essential")

    el3 = b.call("essentials.list", window=w1)
    ctx.assert_true(e1 in el3["visible"], "E1 visible in S2", actual=el3)
    ctx.assert_true(e0 not in el3["visible"], "E0 hidden in S2 when separate essentials enabled", actual=el3)

    ctx.step("after_4")
    b.call("space.activate", window=w1, space=s1)
    el4 = b.call("essentials.list", window=w1)
    ctx.assert_true(e0 in el4["visible"], "E0 visible in S1", actual=el4)
    ctx.assert_true(e1 not in el4["visible"], "E1 hidden in S1", actual=el4)

    ctx.step("after_5")
    b.call("tab.activate", tab=e1, window=w1)
    ctx.assert_eq(b.call("sidebar.tree", window=w1)["active_space"], s2, "activating E1 auto-switched Space to S2")


# =============================================================================
# Area 17: Browser UI (P1-28 .. P1-29)
# =============================================================================


def p1_28_ui_tab_renamer(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    if ctx.negative:
        b.call("pref.set", name="tabs.rename_tabs", value=False)

    ctx.step("step_1")
    url1 = fx.url("p/rename-me")
    url2 = fx.url("p/rename-me-2")
    t = b.call("tab.open", window=w1, url=url1, space=s1, foreground=True)["tab"]
    b.wait_for_load(t, expected_url=url1)

    ctx.step("after_2")
    r2 = b.call("ui.rename_tab", window=w1, tab=t, text="My Custom Tab", commit=True)
    ctx.assert_eq(r2["title"], "My Custom Tab", "tab renamed to custom title")
    ctx.assert_eq(r2["static_label"], True, "static label flag set")
    follow_link(b, w1, t, url2)
    ctx.assert_eq(b.call("tab.get", tab=t, window=w1)["title"], "My Custom Tab", "custom title persists across navigation")

    ctx.step("after_3")
    r3 = b.call("ui.rename_tab", window=w1, tab=t, text="Discarded", commit=False)
    ctx.assert_eq(r3["title"], "My Custom Tab", "Escape cancels rename")

    ctx.step("after_4")
    r4 = b.call("ui.rename_tab", window=w1, tab=t, text="", commit=True)
    ctx.assert_eq(r4["static_label"], False, "empty rename clears static label")
    ctx.assert_eq(r4["title"], "Page rename-me-2", "title reverts to page title")

    ctx.step("after_5")
    unchanged = b.call("ui.rename_tab", window=w1, tab=t, text=r4["title"], commit=True)
    ctx.assert_eq(unchanged["static_label"], False, "unchanged title stays dynamic")
    ctx.ref("unchanged_static", unchanged["static_label"])


def p1_29_ui_loading_indicator_and_toasts(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    if ctx.negative:
        b.call("pref.set", name="view.enable_loading_indicator", value=False)

    ctx.step("after_2")
    slow_url = fx.url("slow?ms=3600")
    t = b.call("tab.open", window=w1, url=slow_url, space=s1, foreground=True)["tab"]
    if not ctx.negative:
        st2 = wait_until(
            lambda: st if (st := b.call("ui.loading_indicator", window=w1))["visible"] else None,
            timeout=2.0,
            interval=0.1,
            what="loading indicator visible",
        )
    else:
        time.sleep(0.6)
        st2 = b.call("ui.loading_indicator", window=w1)
    ctx.assert_eq(st2["visible"], True, "loading indicator visible during slow load")
    ctx.assert_eq(st2["long_load"], False, "long_load initially false (< 3000ms)")

    ctx.step("after_3")
    st3 = wait_until(
        lambda: st if (st := b.call("ui.loading_indicator", window=w1))["long_load"] else None,
        timeout=3.8,
        interval=0.1,
        what="loading indicator enters long_load after 3000ms",
    )
    ctx.assert_eq(st3["long_load"], True, "long_load becomes true after 3000ms")

    ctx.step("after_4")
    b.wait_for_load(t, expected_url=slow_url, timeout=8.0)
    wait_until(
        lambda: not b.call("ui.loading_indicator", window=w1)["visible"],
        timeout=4.0,
        interval=0.1,
        what="loading indicator hidden after load complete",
    )

    ctx.step("after_5")
    b.call("ui.show_toast", window=w1, kind="zen-tabs-renamed")
    t_res = b.call("ui.show_toast", window=w1, kind="zen-tabs-renamed")
    ctx.assert_eq(t_res["count"], 1, "re-showing toast deduplicates in place")


# =============================================================================
# Area 18: Integrations (P1-30)
# =============================================================================


def p1_30_integrations_opt_in_prompt_and_pill(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("step_2")
    cal_url = "https://calendar.google.com/calendar/u/0/r"
    cal = b.call("tab.open", window=w1, url=cal_url, space=s1, foreground=False)["tab"]
    b.call("tab.set_kind", tab=cal, kind="essential")

    ctx.step("after_3")
    r3 = b.call("integrations.show_panel", window=w1, tab=cal)
    st3 = b.call("integrations.panel_state", window=w1)
    ctx.assert_eq(r3["open"], True, "integration panel opened")
    ctx.assert_eq(st3["state"], "prompt", "panel opens in opt-in prompt state without fetching")
    ctx.assert_eq(st3["kind"], "events", "Google Calendar integration kind is events")
    ctx.assert_eq(st3["prompted"], False, "not yet prompted")

    ctx.step("after_4")
    p_off = b.call("integrations.set_pill", tab=cal, enabled=False)
    ctx.assert_eq(p_off["pill_enabled"], False, "Essential countdown pill disabled")
    p_on = b.call("integrations.set_pill", tab=cal, enabled=True)
    ctx.assert_eq(p_on["pill_enabled"], True, "Essential countdown pill re-enabled")

    closed = b.call("integrations.panel_action", window=w1, action="close")
    ctx.assert_eq(closed["pill_enabled"], True, "closing the panel preserves the countdown setting")
    b.call("integrations.show_panel", window=w1, tab=cal)

    ctx.step("after_5")
    r5 = b.call("integrations.panel_action", window=w1, action="dismiss")
    ctx.assert_eq(r5["open"], False, "panel closed on dismiss")
    ctx.assert_eq(r5["prompted"], True, "provider marked prompted")
    ctx.assert_eq(r5["provider_enabled"], False, "provider disabled on dismiss")


# =============================================================================
# Area 19: Performance (P1-31 .. P1-32)
# =============================================================================


def p1_31_perf_unload_all_other_spaces(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("step_1")
    s2 = b.call("space.create", window=w1, name="Other")["space"]
    a1 = b.call("tab.open", window=w1, url=fx.url("p/ua1"), space=s1, foreground=True)["tab"]
    a2 = b.call("tab.open", window=w1, url=fx.url("p/ua2"), space=s1, foreground=False)["tab"]
    e1 = b.call("tab.open", window=w1, url=fx.url("p/ue1"), space=s1, foreground=False)["tab"]
    b1 = b.call("tab.open", window=w1, url=fx.url("p/ub1"), space=s2, foreground=False)["tab"]
    b2 = b.call("tab.open", window=w1, url=fx.url("p/ub2"), space=s2, foreground=False)["tab"]
    for tid, p in [(a1, "p/ua1"), (a2, "p/ua2"), (e1, "p/ue1"), (b1, "p/ub1"), (b2, "p/ub2")]:
        b.wait_for_load(tid, expected_url=fx.url(p))
    b.call("tab.set_kind", tab=e1, kind="essential")

    if ctx.negative:
        b.call("space.activate", window=w1, space=s2)
    else:
        b.call("space.activate", window=w1, space=s1)
        b.call("tab.activate", tab=a1, window=w1)

    ctx.step("after_3")
    b.call("command.run", window=w1, action="unload-all-other-spaces")
    time.sleep(0.4)
    ctx.assert_eq(b.call("tab.get", tab=b1, window=w1)["loaded"], False, "inactive Space tab B1 unloaded")
    ctx.assert_eq(b.call("tab.get", tab=b2, window=w1)["loaded"], False, "inactive Space tab B2 unloaded")
    ctx.assert_eq(b.call("tab.get", tab=a1, window=w1)["loaded"], True, "active Space tab A1 kept loaded")
    ctx.assert_eq(b.call("tab.get", tab=a2, window=w1)["loaded"], True, "active Space tab A2 kept loaded")
    ctx.assert_eq(b.call("tab.get", tab=e1, window=w1)["loaded"], True, "Essential E1 kept loaded")


def p1_32_perf_idle_vsync(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("step_1_2")
    a = b.call("tab.open", window=w1, url=fx.url("anim"), space=s1, foreground=True)["tab"]
    b_tab = b.call("tab.open", window=w1, url=fx.url("p/idle"), space=s1, foreground=False)["tab"]
    b.wait_for_load(a, expected_url=fx.url("anim"))
    b.wait_for_load(b_tab, expected_url=fx.url("p/idle"))
    if not ctx.negative:
        b.call("tab.activate", tab=b_tab, window=w1)
    else:
        b.call("tab.activate", tab=a, window=w1)

    ctx.step("after_3")
    deadline = time.monotonic() + (2.0 if ctx.negative else 6.0)
    last_vsync = True
    while time.monotonic() < deadline:
        last_vsync = b.call("perf.idle_state", window=w1)["vsync_enabled"]
        if not last_vsync:
            break
        time.sleep(0.2)
    ctx.assert_eq(last_vsync, False, "vsync settles to disabled when animated tab is hidden")


# =============================================================================
# Area 20: Security (P1-33)
# =============================================================================


def p1_33_security_gpc_and_privacy_defaults(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    if ctx.negative:
        b.call("pref.set", name="privacy.global_privacy_control", value=False)

    ctx.step("after_1")
    url1 = fx.url("headers")
    t = b.call("tab.open", window=w1, url=url1, space=s1, foreground=True)["tab"]
    b.wait_for_load(t, expected_url=url1)
    hdrs1 = json.loads(b.call("page.eval", target={"tab": t}, js="document.documentElement.dataset.headers"))
    gpc1 = b.call("page.eval", target={"tab": t}, js="document.documentElement.dataset.gpc")
    ctx.assert_eq(hdrs1.get("sec-gpc"), "1", "Sec-GPC: 1 header sent by default")
    ctx.assert_eq(gpc1, "true", "navigator.globalPrivacyControl is true by default")

    ctx.step("after_2")
    sec = b.call("security.defaults")
    ctx.assert_eq(sec["telemetry_enabled"], False, "telemetry disabled by default")
    ctx.assert_eq(sec["ai_chat_enabled"], False, "AI chat disabled by default")
    ctx.assert_eq(sec["gpc_enabled"], True, "GPC pref enabled by default")
    ctx.assert_non_empty(sec["engine_env_version"], "engine env version non-empty")
    ctx.assert_ne(sec["engine_env_version"], sec["marketing_version"], "engine version reported instead of marketing version")
    if ctx.is_open():
        # Open-only: the engine is the pinned Chromium, so compare with Desktop/VERSIONS, not Zen's Firefox version.
        versions = dict(
            line.split("=", 1)
            for line in (Path(__file__).resolve().parents[3] / "VERSIONS").read_text(encoding="utf-8").splitlines()
            if line.startswith(("CHROMIUM_TAG=", "OPEN_DESKTOP_VERSION="))
        )
        pinned = versions["CHROMIUM_TAG"]
        ctx.assert_eq(sec["marketing_version"], versions["OPEN_DESKTOP_VERSION"], "[open] product version")
        ctx.assert_eq(sec["engine_env_version"], pinned, "[open] engine env version is the pinned Chromium tag")
    else:
        ctx.ref("engine_env_version", sec["engine_env_version"])

    ctx.step("after_3")
    b.call("pref.set", name="privacy.global_privacy_control", value=False)
    url2 = fx.url("headers?off=1")
    b.call("tab.navigate", tab=t, url=url2)
    b.wait_for_load(t, expected_url=url2)
    hdrs3 = json.loads(b.call("page.eval", target={"tab": t}, js="document.documentElement.dataset.headers"))
    gpc3 = b.call("page.eval", target={"tab": t}, js="document.documentElement.dataset.gpc")
    ctx.assert_eq(hdrs3.get("sec-gpc"), None, "Sec-GPC header omitted when disabled")
    ctx.assert_eq(gpc3, "false", "navigator.globalPrivacyControl is false when disabled")


# =============================================================================
# Registry
# =============================================================================

P1_SCENARIOS: list[P1ScenarioSpec] = [
    P1ScenarioSpec("P1-01", "library", "Library drawer toggle, sections, customize rail", "loopback", p1_01_library_toggle_and_customize, "after_1"),
    P1ScenarioSpec("P1-02", "library", "Library History closed tabs list and restore", "loopback", p1_02_library_history_closed_tabs, "after_2"),
    P1ScenarioSpec("P1-03", "little_window", "Little Open minimal chrome, new tabs, promote to Space", "loopback", p1_03_little_window_chrome_and_promote, "after_2"),
    P1ScenarioSpec("P1-04", "little_window", "URL-bar-only Little Open compact mode and Escape dismiss", "loopback", p1_04_little_window_urlbar_only, "after_2"),
    P1ScenarioSpec("P1-05", "space_routing", "Space routing rules, matching, container inheritance", "loopback", p1_05_space_routing_rules_and_containers, "after_4"),
    P1ScenarioSpec("P1-06", "space_routing", "Space routing in-place navigation redirect", "loopback", p1_06_space_routing_in_place_redirect, "after_3"),
    P1ScenarioSpec("P1-07", "boosts", "Boosts live CSS/color injection and domain scoping", "loopback", p1_07_boosts_live_css_and_domain_scope, "after_3"),
    P1ScenarioSpec("P1-08", "boosts", "Boosts zap hide/unhide and shared CSS sanitization", "loopback", p1_08_boosts_zap_and_import_sanitization, "after_2"),
    P1ScenarioSpec("P1-09", "live-folders", "RSS Live Folder lazy tabs, scheme guard, dismissal", "loopback", p1_09_live_folder_rss_and_dismiss, "after_2"),
    P1ScenarioSpec("P1-10", "live-folders", "Live Folder preserves tabs on HTTP 503 error", "loopback", p1_10_live_folder_http_error_preserves_tabs, "after_3"),
    P1ScenarioSpec("P1-11", "site_control", "Site Control security state, actions, installed addons", "loopback", p1_11_site_control_panel_and_addons, "after_2"),
    P1ScenarioSpec("P1-12", "site_control", "Site Control permission allow/block toggle", "loopback", p1_12_site_control_permission_toggle, "after_2"),
    P1ScenarioSpec("P1-13", "media", "Media card background metadata, mute, active-tab hide", "loopback", p1_13_media_card_metadata_and_visibility, "after_2", neg_startup_zen_prefs=(("zen.mediacontrols.enabled", False),)),
    P1ScenarioSpec("P1-14", "media", "Media stack ordering and tab-close cleanup", "loopback", p1_14_media_stack_and_tab_close, "after_3"),
    P1ScenarioSpec("P1-15", "welcome", "Welcome onboarding flow and chrome restoration", "loopback", p1_15_welcome_onboarding_flow, "after_1", startup_zen_prefs=(("zen.welcome-screen.seen", False),), neg_startup_zen_prefs=(("zen.welcome-screen.seen", True),)),
    P1ScenarioSpec("P1-16", "settings", "Settings singleton window, pane switch, filter", "loopback", p1_16_settings_singleton_and_filter, "after_3"),
    P1ScenarioSpec("P1-17", "settings", "Settings Appearance layout cards and Advanced perf toggle", "loopback", p1_17_settings_appearance_and_advanced, "after_1"),
    P1ScenarioSpec("P1-18", "migration", "Bookmark folders import as collapsed pinned Folders", "loopback", p1_18_migration_bookmarks_to_folders, "after_3"),
    P1ScenarioSpec("P1-19", "migration", "Arc sidebar JSON import into Essentials, Spaces, Folders", "loopback", p1_19_migration_arc_sidebar_json, "after_3"),
    P1ScenarioSpec("P1-20", "share", "Share serialization, URL parsing, scheme security guard", "loopback", p1_20_share_serialize_parse_and_scheme_guard, "after_3"),
    P1ScenarioSpec("P1-21", "share", "Share Space import overlay and confirmation", "loopback", p1_21_share_import_overlay, "after_3"),
    P1ScenarioSpec("P1-22", "popover", "Popover pins Compact Mode sidebar and flips alignment", "loopback", p1_22_popover_compact_pin_and_alignment, "after_2"),
    P1ScenarioSpec("P1-23", "about", "About dialog singleton, build info copy, Escape close", "loopback", p1_23_about_dialog_singleton_and_copy, "after_1"),
    P1ScenarioSpec("P1-24", "window_drag", "Window drag from top content strip with interactive exclusions", "loopback", p1_24_window_drag_from_content, "after_2"),
    P1ScenarioSpec("P1-25", "device_sync", "Device sync canonical projections and normal-tabs opt-in", "loopback", p1_25_device_sync_projection_and_normal_tabs, "after_2"),
    P1ScenarioSpec("P1-26", "device_sync", "Device sync apply with builtin container synthesis and tombstones", "loopback", p1_26_device_sync_apply_and_tombstone, "after_2"),
    P1ScenarioSpec("P1-27", "container_essentials", "Container-specific Essentials filtering and Space auto-switch", "loopback", p1_27_container_specific_essentials, "after_3", neg_startup_zen_prefs=(("zen.workspaces.separate-essentials", False),)),
    P1ScenarioSpec("P1-28", "ui", "Inline tab renamer persist, cancel, clear", "loopback", p1_28_ui_tab_renamer, "after_2"),
    P1ScenarioSpec("P1-29", "ui", "Loading indicator long-load transition and toast deduplication", "loopback", p1_29_ui_loading_indicator_and_toasts, "after_2"),
    P1ScenarioSpec(
        "P1-30",
        "integrations",
        "Integrations opt-in prompt, dismiss, and Essential pill",
        "loopback",
        p1_30_integrations_opt_in_prompt_and_pill,
        "after_3",
        not_testable_on_zen="Zen 1.26b Linux release binary (BuildID 20261210081844, SourceStamp e5d2b101) omits modules/zen/integrations/ (present only in zen-src commit a9b6d24f / Twilight)",
        startup_zen_prefs=(("zen.integrations.enabled", True), ("zen.integrations.google-calendar.enabled", True), ("zen.integrations.google-calendar.prompted", False)),
        neg_startup_zen_prefs=(("zen.integrations.enabled", False),),
    ),
    P1ScenarioSpec("P1-31", "performance", "Unload All Other Spaces preserves active Space and Essentials", "loopback", p1_31_perf_unload_all_other_spaces, "after_3"),
    P1ScenarioSpec("P1-32", "performance", "Idle browser reaches zero active vsync with animated background tab", "loopback", p1_32_perf_idle_vsync, "after_3"),
    P1ScenarioSpec("P1-33", "security", "Global Privacy Control header and privacy/telemetry defaults", "loopback", p1_33_security_gpc_and_privacy_defaults, "after_1"),
]

P1_SCENARIOS_BY_ID: dict[str, P1ScenarioSpec] = {s.id: s for s in P1_SCENARIOS}
