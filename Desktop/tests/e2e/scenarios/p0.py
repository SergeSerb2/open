"""All 26 P0 parity scenarios (docs/desktop/scenarios/P0.md) using Protocol v1 only."""

from __future__ import annotations

import platform
import sys
import time
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Callable

from fixtures_server import FixtureServer
from protocol import (
    PINNED_EXTENSION,
    ProtocolError,
    ScenarioContext,
    ScenarioFailure,
    ScenarioInconclusive,
    ScenarioSkip,
    wait_until,
)

# =============================================================================
# Helpers
# =============================================================================

IS_MAC = sys.platform == "darwin"

BACK_CHORD = "Accel+[" if IS_MAC else "Alt+ArrowLeft"
FORWARD_CHORD = "Accel+]" if IS_MAC else "Alt+ArrowRight"
NEXT_SPACE_CHORD = "Accel+Alt+ArrowRight" if IS_MAC else "Ctrl+Alt+ArrowRight"
PREV_SPACE_CHORD = "Accel+Alt+ArrowLeft" if IS_MAC else "Ctrl+Alt+ArrowLeft"


def space_chord(n: int) -> str:
    digit = "0" if n == 10 else str(n)
    return f"Ctrl+{digit}" if IS_MAC else f"Alt+{digit}"


def flatten_nodes_tabs(nodes: list[dict[str, Any]]) -> list[dict[str, Any]]:
    out: list[dict[str, Any]] = []
    for n in nodes:
        t = n.get("type")
        if t == "tab":
            out.append(n["tab"])
        elif t == "folder":
            out.extend(flatten_nodes_tabs(n.get("children") or []))
        elif t == "split":
            out.extend(n.get("tabs") or [])
    return out


def flatten_tree_tabs(tree: dict[str, Any]) -> list[dict[str, Any]]:
    out: list[dict[str, Any]] = list(tree.get("essentials") or [])
    # ZenSpaceManager.mjs:3585-3622 groups all pins before normal tabs.
    # Open exposes every Space, in stable sidebar order within each section.
    for section in ("pinned", "tabs"):
        for sp in tree.get("spaces") or []:
            out.extend(flatten_nodes_tabs(sp.get(section) or []))
    return out


def find_space(tree: dict[str, Any], space_id: str) -> dict[str, Any] | None:
    for sp in tree.get("spaces") or []:
        if sp["id"] == space_id:
            return sp
    return None


def find_folder_in_nodes(nodes: list[dict[str, Any]], folder_id: str) -> dict[str, Any] | None:
    for n in nodes:
        if n.get("type") == "folder":
            if n["id"] == folder_id:
                return n
            sub = find_folder_in_nodes(n.get("children") or [], folder_id)
            if sub is not None:
                return sub
    return None


def find_folder_in_tree(tree: dict[str, Any], folder_id: str) -> dict[str, Any] | None:
    for sp in tree.get("spaces") or []:
        f = find_folder_in_nodes(sp.get("pinned") or [], folder_id)
        if f is not None:
            return f
    return None


def find_tab_node_in_nodes(nodes: list[dict[str, Any]], tab_id: str) -> dict[str, Any] | None:
    for n in nodes:
        if n.get("type") == "tab" and n["tab"]["id"] == tab_id:
            return n
        if n.get("type") == "folder":
            sub = find_tab_node_in_nodes(n.get("children") or [], tab_id)
            if sub is not None:
                return sub
    return None


def find_split_in_tree(tree: dict[str, Any], split_id: str) -> dict[str, Any] | None:
    for sp in tree.get("spaces") or []:
        for sec in (sp.get("pinned") or [], sp.get("tabs") or []):
            for n in sec:
                if n.get("type") == "split" and n["id"] == split_id:
                    return n
                if n.get("type") == "folder":
                    for cn in n.get("children") or []:
                        if cn.get("type") == "split" and cn["id"] == split_id:
                            return cn
    return None


def bootstrap_start(b: Any, fx: FixtureServer) -> tuple[int, str, str]:
    """Ensure start state (P0.md §3.3): W1, default Space S1, and L0 at F/p/start."""
    wins = b.call("window.list")
    if len(wins) != 1:
        raise RuntimeError(f"Expected 1 initial window, got {len(wins)}")
    w1 = wins[0]["id"]
    tree = b.call("sidebar.tree", window=w1)
    s1 = tree["active_space"]
    start_url = fx.url("p/start")
    tabs = flatten_tree_tabs(tree)
    if len(tabs) == 0:
        l0 = b.call("tab.open", window=w1, url=start_url, space=s1, foreground=True)["tab"]
    else:
        l0 = tabs[0]["id"]
        b.call("tab.navigate", tab=l0, url=start_url)
    b.wait_for_load(l0, expected_url=start_url)
    return w1, s1, l0


def follow_link(
    b: Any,
    win_id: int,
    tab_id: str,
    expected_url: str,
    *,
    selector: str = "a#next",
    timeout: float = 15.0,
) -> dict[str, Any]:
    b.call("input.click", window=win_id, target={"surface": "page", "tab": tab_id, "selector": selector})
    return b.wait_for_load(tab_id, expected_url=expected_url, timeout=timeout)


def wait_durable(b: Any, tabs: list[str], *, timeout: float = 75.0) -> float:
    """Wait until session.status reports saved == live history for every tab (PROTOCOL §7.8)."""
    start = time.monotonic()
    expected: dict[str, tuple[list[str], int]] = {}
    for tid in tabs:
        info = b.call("tab.get", tab=tid, history=True)
        hist = info["history"]
        expected[tid] = ([e["url"] for e in hist["entries"]], hist["index"])

    def _ready() -> bool:
        for tid, (exp_urls, exp_idx) in expected.items():
            st = b.call("session.status", tab=tid)
            saved = st.get("saved")
            if not saved:
                return False
            saved_urls = [e["url"] for e in saved.get("entries") or []]
            if saved_urls != exp_urls or saved.get("index") != exp_idx:
                return False
        return True

    wait_until(_ready, timeout=timeout, interval=1.0, what="durable session save")
    return round(time.monotonic() - start, 2)


def rebind_after_restart(
    b: Any,
    ctx: ScenarioContext,
    *,
    tab_urls: dict[str, str],
    old_tab_ids: dict[str, str],
    space_names: dict[str, str] | None = None,
    old_space_ids: dict[str, str] | None = None,
    folder_names: dict[str, str] | None = None,
    old_folder_ids: dict[str, str] | None = None,
) -> tuple[int, dict[str, str], dict[str, str], dict[str, str], dict[str, Any]]:
    """Re-bind W1, tabs (by fixture URL / pinned_url), spaces and folders (by name)."""
    wins = b.call("window.list")
    ctx.assert_eq(len(wins), 1, "single restored window W1")
    w1 = wins[0]["id"]
    tree = b.call("sidebar.tree", window=w1)
    all_tabs = flatten_tree_tabs(tree)

    new_tabs: dict[str, str] = {}
    for alias, url in tab_urls.items():
        match = None
        for t in all_tabs:
            if t.get("pinned_url") == url or t.get("url") == url:
                match = t
                break
        if match is not None:
            new_tabs[alias] = match["id"]
            old_id = old_tab_ids.get(alias)
            if old_id is not None:
                ctx.check_open(
                    lambda m=match, o=old_id: m["id"] == o,
                    f"tab {alias} kept OpenTabId across restart",
                )

    new_spaces: dict[str, str] = {}
    for alias, name in (space_names or {}).items():
        for sp in tree.get("spaces") or []:
            if sp["name"] == name:
                new_spaces[alias] = sp["id"]
                if old_space_ids and alias in old_space_ids:
                    ctx.check_open(
                        lambda s=sp, o=old_space_ids[alias]: s["id"] == o,
                        f"space {alias} kept SpaceId across restart",
                    )
                break

    def _collect_folders(nodes: list[dict[str, Any]], out: dict[str, dict[str, Any]]) -> None:
        for n in nodes:
            if n.get("type") == "folder":
                out[n["name"]] = n
                _collect_folders(n.get("children") or [], out)

    by_fname: dict[str, dict[str, Any]] = {}
    for sp in tree.get("spaces") or []:
        _collect_folders(sp.get("pinned") or [], by_fname)

    new_folders: dict[str, str] = {}
    for alias, name in (folder_names or {}).items():
        if name in by_fname:
            new_folders[alias] = by_fname[name]["id"]
            if old_folder_ids and alias in old_folder_ids:
                ctx.check_open(
                    lambda f=by_fname[name], o=old_folder_ids[alias]: f["id"] == o,
                    f"folder {alias} kept FolderId across restart",
                )

    return w1, new_tabs, new_spaces, new_folders, tree


def _active_tab_url_in_window(b: Any, w: int) -> str:
    wins = b.call("window.list")
    win = next(x for x in wins if x["id"] == w)
    tid = win["active_tab"]
    if not tid:
        return ""
    return b.call("tab.get", tab=tid, window=w)["url"]


# =============================================================================
# Scenarios P0-01 .. P0-26
# =============================================================================


def p0_01_pinned_close(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    if ctx.negative:
        b.call("pref.set", name="pinned.close_behavior", value="close")

    ctx.step("step_1")
    url_o = fx.url("p/other")
    url_a = fx.url("p/pin")
    url_a2 = fx.url("p/pin-2")
    o = b.call("tab.open", window=w1, url=url_o, space=s1, foreground=False)["tab"]
    a = b.call("tab.open", window=w1, url=url_a, space=s1, foreground=True)["tab"]
    b.wait_for_load(o, expected_url=url_o)
    b.wait_for_load(a, expected_url=url_a)
    b.call("tab.activate", tab=a, window=w1)

    ctx.step("after_2")
    b.call("tab.set_kind", tab=a, kind="pinned")
    tree2 = b.call("sidebar.tree", window=w1)
    sp1 = find_space(tree2, s1)
    assert sp1 is not None
    pinned_ids = [t["id"] for t in flatten_nodes_tabs(sp1["pinned"])]
    ctx.assert_true(a in pinned_ids, "A is in S1 pinned section")
    a_info2 = b.call("tab.get", tab=a, window=w1)
    ctx.assert_eq(a_info2["pinned_url"], url_a, "A pinned_url")

    ctx.step("after_3")
    follow_link(b, w1, a, url_a2)
    b.call("page.nonce.set", tab=a)
    a_info3 = b.call("tab.get", tab=a, window=w1)
    ctx.assert_eq(a_info3["pinned_changed"], True, "A pinned_changed after navigating")

    ctx.step("after_4")
    count_before = len(flatten_tree_tabs(b.call("sidebar.tree", window=w1)))
    b.call("input.key", window=w1, chord="Accel+W")

    tree4 = b.call("sidebar.tree", window=w1)
    sp1_4 = find_space(tree4, s1)
    assert sp1_4 is not None
    pinned4 = flatten_nodes_tabs(sp1_4["pinned"])
    ctx.assert_true(any(t["id"] == a for t in pinned4), "A present in S1 pinned section")
    ctx.check_open(lambda: any(t["id"] == a for t in pinned4), "A kept same ID")

    a_info4 = b.call("tab.get", tab=a, window=w1, history=True)
    ctx.assert_eq(a_info4["loaded"], False, "A unloaded after Accel+W")
    ctx.assert_eq(a_info4["url"], url_a, "A url reset to pinned URL")
    ctx.assert_eq(len(a_info4["history"]["entries"]), 1, "A history reset to 1 entry")
    ctx.assert_eq(a_info4["pinned_changed"], False, "A pinned_changed reset to false")

    w1_state = next(w for w in b.call("window.list") if w["id"] == w1)
    ctx.assert_ne(w1_state["active_tab"], a, "W1 active tab switched away from A")
    active_after_4 = b.call("tab.get", tab=w1_state["active_tab"], window=w1)["url"]
    ctx.ref("active_tab_after_close", active_after_4)

    ctx.assert_eq(len(flatten_tree_tabs(tree4)), count_before, "tree tab count unchanged")
    ctx.assert_eq(b.call("dialog.list", window=w1), [], "dialog.list empty")

    got_not_loaded = False
    try:
        b.call("page.nonce.get", tab=a)
    except ProtocolError as e:
        ctx.assert_eq(e.code, "not_loaded", "page.nonce.get on unloaded pin error code")
        got_not_loaded = True
    ctx.assert_true(got_not_loaded, "page.nonce.get on unloaded pin must return not_loaded")

    ctx.step("after_5")
    b.call("tab.activate", tab=a, window=w1)
    b.wait_for_load(a, expected_url=url_a)
    a_info5 = b.call("tab.get", tab=a, window=w1)
    ctx.assert_eq(a_info5["url"], url_a, "A reloaded at pinned URL")
    ctx.assert_eq(b.call("page.nonce.get", tab=a), None, "A has a fresh document (no old nonce)")


def withhold_open_session(b: Any) -> None:
    """Simulate missing restore data in the stopped, disposable Open profile."""
    # Chromium can write both stores and restore from the encrypted copy.
    for name in ("Sessions", "Sessions_Encrypted"):
        sessions = b.profile_dir / "Default" / name
        if sessions.exists():
            sessions.rename(b.profile_dir / name)


def _run_history_restart(
    b: Any, fx: FixtureServer, ctx: ScenarioContext, *, kill: bool
) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("step_1_to_4")
    h = b.call("tab.open", window=w1, url=fx.url("h/1"), space=s1, foreground=True)["tab"]
    b.wait_for_load(h, expected_url=fx.url("h/1"))
    for n in range(2, 13):
        follow_link(b, w1, h, fx.url(f"h/{n}"))

    b.call("input.key", window=w1, chord=BACK_CHORD)
    b.wait_for_load(h, expected_url=fx.url("h/11"))
    b.call("input.key", window=w1, chord=BACK_CHORD)
    b.wait_for_load(h, expected_url=fx.url("h/10"))

    live_hist = b.call("tab.get", tab=h, window=w1, history=True)["history"]
    ctx.assert_eq(len(live_hist["entries"]), 12, "setup: 12 history entries")
    ctx.assert_eq(live_hist["index"], 9, "setup: history index 9")

    if kill:
        ctx.step("step_5_wait_durable")
        elapsed = wait_durable(b, [h], timeout=75.0)
        ctx.info["time_to_durable_s"] = elapsed
        ctx.step("after_6")
        b.kill()
        if ctx.negative and not ctx.is_zen():
            withhold_open_session(b)
    else:
        ctx.step("after_5")
        if ctx.negative and not ctx.is_zen():
            # Chromium lacks max_serialize_back. Branch the real history at
            # its first entry so only one back entry survives for h/10.
            b.call("page.eval", target={"tab": h}, js="history.go(-9)")
            b.wait_for_load(h, expected_url=fx.url("h/1"))
            b.call("tab.navigate", tab=h, url=fx.url("h/10"))
            b.wait_for_load(h, expected_url=fx.url("h/10"))
            for n in (11, 12):
                follow_link(b, w1, h, fx.url(f"h/{n}"))
            for n in (11, 10):
                b.call("input.key", window=w1, chord=BACK_CHORD)
                b.wait_for_load(h, expected_url=fx.url(f"h/{n}"))
        b.quit()

    b.relaunch()
    w1, tabs, _, _, tree = rebind_after_restart(
        b,
        ctx,
        tab_urls={"L0": fx.url("p/start"), "H": fx.url("h/10")},
        old_tab_ids={"L0": l0, "H": h},
    )
    ctx.assert_true("H" in tabs, "H exists after restart")
    h = tabs["H"]

    h_after = b.call("tab.get", tab=h, window=w1, history=True)
    entry_urls = [e["url"] for e in h_after["history"]["entries"]]
    hist_idx = h_after["history"]["index"]

    if ctx.is_zen() and not ctx.negative:
        # Self-check (P0-02): must keep > 6 back entries so stock Chromium limit is caught.
        if hist_idx <= 6:
            raise ScenarioInconclusive(
                ctx.current_step,
                f"Zen kept only {hist_idx} back entries; need > 6 to catch stock Chromium limit",
            )

    ctx.ref("history_entries", entry_urls)
    ctx.ref("history_index", hist_idx)

    ctx.step("after_7" if kill else "after_6")
    b.call("tab.activate", tab=h, window=w1)
    b.wait_for_load(h, expected_url=fx.url("h/10"))

    b.call("input.key", window=w1, chord=BACK_CHORD)
    b.wait_for_load(h, expected_url=fx.url("h/9"))
    ctx.ref("after_back_url", b.call("tab.get", tab=h, window=w1)["url"])

    fwd_urls = []
    for target_n in (10, 11, 12):
        b.call("input.key", window=w1, chord=FORWARD_CHORD)
        b.wait_for_load(h, expected_url=fx.url(f"h/{target_n}"))
        fwd_urls.append(b.call("tab.get", tab=h, window=w1)["url"])
    ctx.ref("after_forwards_urls", fwd_urls)


def p0_02_back_history_quit(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    _run_history_restart(b, fx, ctx, kill=False)


def p0_03_back_history_kill(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    _run_history_restart(b, fx, ctx, kill=True)


def p0_04_essentials_and_split_selection(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    if ctx.negative and ctx.is_zen():
        b.set_perturbation("reject_essential_and_split_activation", True)

    ctx.step("step_1")
    a = b.call("tab.open", window=w1, url=fx.url("p/sel-a"), space=s1, foreground=True)["tab"]
    tb = b.call("tab.open", window=w1, url=fx.url("p/sel-b"), space=s1, foreground=True)["tab"]
    e = b.call("tab.open", window=w1, url=fx.url("p/sel-e"), space=s1, foreground=True)["tab"]
    b.wait_for_load(a, expected_url=fx.url("p/sel-a"))
    b.wait_for_load(tb, expected_url=fx.url("p/sel-b"))
    b.wait_for_load(e, expected_url=fx.url("p/sel-e"))
    na = b.call("page.nonce.set", tab=a)["nonce"]
    nb = b.call("page.nonce.set", tab=tb)["nonce"]
    ne = b.call("page.nonce.set", tab=e)["nonce"]

    def check_invariants(expected_active: str, step_tag: str) -> None:
        ctx.assert_eq(b.call("page.nonce.get", tab=a)["nonce"], na, f"{step_tag}: A nonce unchanged")
        ctx.assert_eq(b.call("page.nonce.get", tab=tb)["nonce"], nb, f"{step_tag}: B nonce unchanged")
        ctx.assert_eq(b.call("page.nonce.get", tab=e)["nonce"], ne, f"{step_tag}: E nonce unchanged")
        tree = b.call("sidebar.tree", window=w1)
        ctx.assert_eq(len(flatten_tree_tabs(tree)), 4, f"{step_tag}: tab count stays 4")
        ui = b.call("ui.state", window=w1)
        ctx.ref(f"focus_tab_matches_{step_tag}", ui["focus"]["tab"] == expected_active)

    ctx.step("step_2")
    b.call("split.create", tabs=[a, tb], layout="vsep")

    ctx.step("step_3")
    # Exercise a wrong-pane selection without the reference backend's shim.
    pane = a if ctx.negative and not ctx.is_zen() else tb
    b.call("input.click", window=w1, target={"surface": "pane", "tab": pane})
    ui3 = b.call("ui.state", window=w1)
    ctx.assert_eq(ui3["content"]["tab"], tb, "after 3: B active")
    ctx.assert_true(ui3["split"] is not None, "after 3: split active")
    ctx.assert_eq([p["tab"] for p in ui3["split"]["panes"]], [a, tb], "after 3: split panes [A, B]")
    ctx.assert_eq(ui3["split"]["panes"][1]["active"], True, "after 3: pane B active")
    check_invariants(tb, "step3")

    ctx.step("step_4")
    b.call("input.click", window=w1, target={"surface": "pane", "tab": a})
    ui4 = b.call("ui.state", window=w1)
    ctx.assert_eq(ui4["content"]["tab"], a, "after 4: A active")
    check_invariants(a, "step4")

    ctx.step("step_5")
    b.call("tab.activate", tab=tb, window=w1)
    ui5 = b.call("ui.state", window=w1)
    ctx.assert_eq(ui5["content"]["tab"], tb, "after 5: B active")
    ctx.assert_eq(ui5["split"]["panes"][1]["active"], True, "after 5: pane B active")
    check_invariants(tb, "step5")

    ctx.step("step_6")
    b.call("tab.set_kind", tab=e, kind="essential")
    tree6 = b.call("sidebar.tree", window=w1)
    ctx.assert_true(any(t["id"] == e for t in tree6["essentials"]), "E in essentials")
    for sp in tree6["spaces"]:
        sp_tabs = flatten_nodes_tabs(sp["pinned"]) + flatten_nodes_tabs(sp["tabs"])
        ctx.assert_true(all(t["id"] != e for t in sp_tabs), "E not in any Space")

    ctx.step("step_7")
    b.call("tab.activate", tab=e, window=w1)
    ui7 = b.call("ui.state", window=w1)
    ctx.assert_eq(ui7["content"]["tab"], e, "after 7: E active")
    ctx.assert_eq(ui7["split"], None, "after 7: split null")
    check_invariants(e, "step7")

    ctx.step("step_8")
    b.call("tab.activate", tab=a, window=w1)
    b.call("input.click", window=w1, target={"surface": "sidebar", "tab": e})
    ui8 = b.call("ui.state", window=w1)
    ctx.assert_eq(ui8["content"]["tab"], e, "after 8: E active")
    ctx.assert_eq(ui8["split"], None, "after 8: split null")
    check_invariants(e, "step8")

    ctx.step("step_9")
    b.call("input.click", window=w1, target={"surface": "sidebar", "tab": tb})
    ui9 = b.call("ui.state", window=w1)
    ctx.assert_eq(ui9["content"]["tab"], tb, "after 9: B active")
    ctx.assert_eq(ui9["split"]["panes"][1]["active"], True, "after 9: pane B active")
    check_invariants(tb, "step9")


def p0_05_real_extension(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("step_1")
    ext_dir = fx.prepare_test_extension()
    b.call("extensions.load_unpacked", path=str(ext_dir))
    fx.wait_for_ext(timeout=20.0)

    t = b.call("tab.open", window=w1, url=fx.url("p/ext-target"), space=s1, foreground=True)["tab"]
    b.wait_for_load(t, expected_url=fx.url("p/ext-target"))
    b.call("tab.activate", tab=t, window=w1)
    t_info = b.call("tab.get", tab=t, window=w1)

    target_id = PINNED_EXTENSION["amo_id"] if ctx.is_zen() else PINNED_EXTENSION["chrome_store_id"]

    ctx.step("step_2")
    if not ctx.negative:
        inst = b.call("extensions.install_from_store", id=target_id)
        if ctx.is_open():
            ctx.assert_true(bool(inst.get("dialog")), "[open] install prompt shown")
            b.call("dialog.respond", dialog=inst["dialog"], button="accept")
        else:
            ctx.skipped_open_checks.append("step_2: Chrome Web Store install prompt (AMO used on Zen)")

    ctx.step("after_3")
    exts = b.call("extensions.list")
    ctx.assert_non_empty(exts, "extensions.list is non-empty")
    matches = [x for x in exts if x["id"] == target_id]
    ctx.assert_eq(len(matches), 1, f"exactly one matching extension for {target_id} (0 matching extensions)")
    ctx.assert_eq(matches[0]["enabled"], True, "extension enabled")
    ctx.assert_eq(matches[0]["has_action"], True, "extension has_action")
    ctx.check_open(lambda: matches[0]["source"] == "store", "extension source is store")

    ctx.step("step_4_5")
    # Installation can open a welcome tab. Activate T again before opening the popup.
    time.sleep(0.5)
    b.call("tab.activate", tab=t, window=w1)
    pop = b.call("extensions.open_popup", id=target_id, window=w1)["popup"]
    # Wait briefly for popup DOM to render
    def _eval_popup() -> dict[str, Any] | None:
        res = b.call(
            "page.eval",
            target={"popup": pop},
            js="""
            const api = typeof browser !== "undefined" ? browser : chrome;
            const active = await api.tabs.query({active: true, currentWindow: true});
            return {
              protocol: location.protocol,
              elementCount: document.querySelectorAll("*").length,
              textLen: (document.body ? document.body.innerText.trim().length : 0),
              activeTabIds: active.map(t => t.id),
            };
            """,
        )
        if res and res.get("elementCount", 0) >= 10 and res.get("textLen", 0) > 0:
            return res
        return None

    pop_info = wait_until(_eval_popup, timeout=15.0, interval=0.25, what="extension popup render")
    expected_proto = "moz-extension:" if ctx.is_zen() else "chrome-extension:"
    ctx.assert_eq(pop_info["protocol"], expected_proto, "popup protocol")
    ctx.assert_true(pop_info["elementCount"] >= 10, "popup elementCount >= 10", actual=pop_info["elementCount"])
    ctx.assert_true(pop_info["textLen"] > 0, "popup textLen > 0", actual=pop_info["textLen"])
    ctx.assert_eq(pop_info["activeTabIds"], [t_info["chrome_tab_id"]], "popup sees active tab chrome_tab_id")

    ctx.step("step_6")
    ext_active = fx.ext_query({"q": "active"})
    ctx.assert_non_empty(ext_active, "test extension active tabs non-empty")
    ctx.assert_true(
        any(x["id"] == t_info["chrome_tab_id"] for x in ext_active),
        "test extension sees T chrome_tab_id as active",
        actual=ext_active,
        expected=t_info["chrome_tab_id"],
    )


def p0_06_identity_through_journey(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("step_1")
    s2 = b.call("space.create", window=w1, name="Work")["space"]
    t = b.call("tab.open", window=w1, url=fx.url("glance-src"), space=s1, foreground=True)["tab"]
    b.wait_for_load(t, expected_url=fx.url("glance-src"))
    follow_link(b, w1, t, fx.url("glance-src-2"))
    t1_nonce = b.call("page.nonce.set", tab=t)["nonce"]

    ctx.step("after_2")
    b.call("tab.move", tab=t, space=s2)
    t_info2 = b.call("tab.get", tab=t, window=w1)
    ctx.assert_eq(t_info2["space"], s2, "T moved to S2")
    ctx.assert_eq(b.call("page.nonce.get", tab=t)["nonce"], t1_nonce, "T nonce unchanged after Space move")
    tree2 = b.call("sidebar.tree", window=w1)
    ctx.ref("active_space_after_move", "S2" if tree2["active_space"] == s2 else "S1")

    ctx.step("step_3")
    b.call("space.activate", window=w1, space=s2)
    b.call("tab.activate", tab=t, window=w1)

    ctx.step("after_4")
    b.call(
        "input.click",
        window=w1,
        target={"surface": "page", "tab": t, "selector": "a#g"},
        modifiers=["Shift"],
    )
    ui4 = wait_until(
        lambda: (u := b.call("ui.state", window=w1)) if b.call("ui.state", window=w1).get("glance") else None,
        timeout=15.0,
        interval=0.2,
        what="Glance overlay open",
    )
    g = ui4["glance"]["tab"]
    ctx.assert_eq(ui4["glance"]["parent"], t, "Glance parent is T")
    b.wait_for_load(g, expected_url=fx.url("p/glance-target"))
    g1_nonce = b.call("page.nonce.set", tab=g)["nonce"]

    ctx.step("after_5")
    b.call("command.run", window=w1, action="glance-split")
    ui5 = wait_until(
        lambda: u if (u := b.call("ui.state", window=w1)).get("split") and not u.get("glance") else None,
        timeout=15.0,
        interval=0.2,
        what="Glance promoted to split",
    )
    ctx.assert_eq(ui5["split"]["layout"], "vsep", "Glance promoted to vsep split")
    ctx.assert_eq([p["tab"] for p in ui5["split"]["panes"]], [t, g], "split panes are [T, G]")
    g_info5 = b.call("tab.get", tab=g, window=w1)
    ctx.assert_eq(g_info5["glance_parent"], None, "G glance_parent cleared")
    ctx.assert_eq(b.call("page.nonce.get", tab=t)["nonce"], t1_nonce, "T nonce unchanged after glance-split")
    ctx.assert_eq(b.call("page.nonce.get", tab=g)["nonce"], g1_nonce, "G nonce unchanged after glance-split")

    ctx.step("after_6")
    b.call("input.click", window=w1, target={"surface": "pane", "tab": t})
    ui6_t = b.call("ui.state", window=w1)
    ctx.assert_eq(ui6_t["content"]["tab"], t, "pane click activates T")
    ctx.ref("focus_after_click_T", {"area": ui6_t["focus"]["area"], "is_T": ui6_t["focus"]["tab"] == t})

    b.call("input.click", window=w1, target={"surface": "pane", "tab": g})
    ui6_g = b.call("ui.state", window=w1)
    ctx.assert_eq(ui6_g["content"]["tab"], g, "pane click activates G")
    ctx.ref("focus_after_click_G", {"area": ui6_g["focus"]["area"], "is_G": ui6_g["focus"]["tab"] == g})

    ctx.step("after_7")
    w2 = b.call("window.new", synced=True)["window"]
    b.call("window.focus", window=w2)
    # Switch W2 to S2 so G is visible in W2's sidebar
    b.call("space.activate", window=w2, space=s2)
    w2_tabs = flatten_tree_tabs(b.call("sidebar.tree", window=w2))
    w2_ids = {x["id"] for x in w2_tabs}
    ctx.assert_true(t in w2_ids and g in w2_ids, "W2 lists T and G with same IDs")
    b.call("input.click", window=w2, target={"surface": "sidebar", "tab": g})
    wait_until(
        lambda: b.call("tab.get", tab=g, window=w2)["live_in_window"] == w2,
        timeout=10.0,
        interval=0.2,
        what="G live_in_window == W2",
    )
    ctx.assert_eq(b.call("page.nonce.get", tab=g)["nonce"], g1_nonce, "G nonce unchanged in W2")
    t_live_after_7 = b.call("tab.get", tab=t, window=w2)["live_in_window"]
    ctx.ref("T_live_in_after_W2_select_G", "W2" if t_live_after_7 == w2 else "W1")

    ctx.step("after_8_close_w2")
    b.call("window.close", window=w2)
    wait_until(
        lambda: b.call("tab.get", tab=g, window=w1)["live_in_window"] == w1,
        timeout=10.0,
        interval=0.2,
        what="G live_in_window returned to W1",
    )
    ctx.assert_eq(b.call("page.nonce.get", tab=g)["nonce"], g1_nonce, "G nonce unchanged after W2 close")

    ctx.step("after_8")
    wait_durable(b, [t, g], timeout=75.0)
    if ctx.negative and ctx.is_zen():
        # Set after W2 closes so step 7 still syncs unpinned tabs T and G; on quit
        # restore, Zen then uses Firefox SessionStore where max_serialize_back=0 applies.
        b.set_raw_zen_pref("zen.window-sync.sync-only-pinned-tabs", True)
    elif ctx.negative:
        # Keep the same document URL and split, with no back entry.
        b.call("page.eval", target={"tab": t}, js="history.back()")
        b.wait_for_load(t, expected_url=fx.url("glance-src"))
        b.call("page.eval", target={"tab": t}, js="location.replace('/glance-src-2')")
        b.wait_for_load(t, expected_url=fx.url("glance-src-2"))
        wait_durable(b, [t, g])
    b.quit()
    b.relaunch()
    w1, tabs8, spaces8, _, tree8 = rebind_after_restart(
        b,
        ctx,
        tab_urls={"L0": fx.url("p/start"), "T": fx.url("glance-src-2"), "G": fx.url("p/glance-target")},
        old_tab_ids={"L0": l0, "T": t, "G": g},
        space_names={"S2": "Work"},
        old_space_ids={"S2": s2},
    )
    ctx.assert_true("T" in tabs8 and "G" in tabs8 and "S2" in spaces8, "T, G, S2 restored after quit")
    t, g, s2 = tabs8["T"], tabs8["G"], spaces8["S2"]
    t_info8 = b.call("tab.get", tab=t, window=w1, history=True)
    g_info8 = b.call("tab.get", tab=g, window=w1)
    ctx.assert_eq(t_info8["space"], s2, "T in S2 after quit")
    ctx.assert_eq(g_info8["space"], s2, "G in S2 after quit")
    ctx.assert_true(t_info8["split"] is not None and g_info8["split"] is not None, "split restored after quit")
    ctx.assert_eq(t_info8["split"]["id"], g_info8["split"]["id"], "T and G share split after quit")
    ctx.ref("T_history_after_quit", [e["url"] for e in t_info8["history"]["entries"]])
    ctx.ref("T_history_index_after_quit", t_info8["history"]["index"])

    ctx.step("after_9")
    wait_durable(b, [t, g], timeout=75.0)
    b.kill()
    b.relaunch()
    w1, tabs9, spaces9, _, tree9 = rebind_after_restart(
        b,
        ctx,
        tab_urls={"L0": fx.url("p/start"), "T": fx.url("glance-src-2"), "G": fx.url("p/glance-target")},
        old_tab_ids={"L0": l0, "T": t, "G": g},
        space_names={"S2": "Work"},
        old_space_ids={"S2": s2},
    )
    ctx.assert_true("T" in tabs9 and "G" in tabs9 and "S2" in spaces9, "T, G, S2 restored after kill")
    t, g, s2 = tabs9["T"], tabs9["G"], spaces9["S2"]
    t_info9 = b.call("tab.get", tab=t, window=w1, history=True)
    g_info9 = b.call("tab.get", tab=g, window=w1)
    ctx.assert_true(t_info9["split"] is not None and g_info9["split"] is not None, "split restored after kill")
    ctx.ref("T_history_after_kill", [e["url"] for e in t_info9["history"]["entries"]])
    ctx.ref("T_history_index_after_kill", t_info9["history"]["index"])

    b.call("tab.activate", tab=t, window=w1)
    b.wait_for_load(t, expected_url=fx.url("glance-src-2"))
    b.call("input.key", window=w1, chord=BACK_CHORD)
    b.wait_for_load(t, expected_url=fx.url("glance-src"))
    ctx.ref("T_url_after_back", b.call("tab.get", tab=t, window=w1)["url"])


def p0_07_pinned_in_folder_restart(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    if ctx.negative:
        b.call("pref.set", name="pinned.close_behavior", value="close")

    ctx.step("step_1")
    url_p = fx.url("p/box-1")
    url_p2 = fx.url("p/box-1-2")
    url_q = fx.url("p/box-2")
    url_o = fx.url("p/outside")
    p = b.call("tab.open", window=w1, url=url_p, space=s1, foreground=True)["tab"]
    q = b.call("tab.open", window=w1, url=url_q, space=s1, foreground=True)["tab"]
    o = b.call("tab.open", window=w1, url=url_o, space=s1, foreground=True)["tab"]
    b.wait_for_load(p, expected_url=url_p)
    b.wait_for_load(q, expected_url=url_q)
    b.wait_for_load(o, expected_url=url_o)

    ctx.step("after_2")
    box = b.call("folder.create", tabs=[p, q], name="Box")["folder"]
    tree2 = b.call("sidebar.tree", window=w1)
    f2 = find_folder_in_tree(tree2, box)
    ctx.assert_true(f2 is not None, "Box folder exists in S1 pinned section")
    ctx.assert_eq(f2["level"], 0, "Box level 0")
    child_ids = [t["id"] for t in flatten_nodes_tabs(f2["children"])]
    ctx.assert_eq(child_ids, [p, q], "Box children are [P, Q]")
    ctx.assert_eq(b.call("tab.get", tab=p, window=w1)["kind"], "pinned", "P is pinned")
    ctx.assert_eq(b.call("tab.get", tab=q, window=w1)["kind"], "pinned", "Q is pinned")

    ctx.step("step_3")
    b.call("tab.activate", tab=p, window=w1)
    follow_link(b, w1, p, url_p2)

    ctx.step("after_4")
    b.call("input.key", window=w1, chord="Accel+W")
    tree4 = b.call("sidebar.tree", window=w1)
    f4 = find_folder_in_tree(tree4, box)
    ctx.assert_true(f4 is not None, "Box still exists after Accel+W")
    child_ids4 = [t["id"] for t in flatten_nodes_tabs(f4["children"])]
    ctx.assert_true(p in child_ids4, "P in Box after Accel+W")
    p_info4 = b.call("tab.get", tab=p, window=w1, history=True)
    ctx.assert_eq(p_info4["loaded"], False, "P unloaded")
    ctx.assert_eq(p_info4["url"], url_p, "P reset to box-1")
    ctx.assert_eq(len(p_info4["history"]["entries"]), 1, "P has 1 history entry")
    w1_state = next(w for w in b.call("window.list") if w["id"] == w1)
    ctx.assert_ne(w1_state["active_tab"], p, "active tab != P")

    ctx.step("after_5")
    b.call("tab.activate", tab=o, window=w1)
    wait_durable(b, [o], timeout=75.0)
    b.quit()
    b.relaunch()
    w1, tabs5, _, folders5, tree5 = rebind_after_restart(
        b,
        ctx,
        tab_urls={"L0": fx.url("p/start"), "P": url_p, "Q": url_q, "O": url_o},
        old_tab_ids={"L0": l0, "P": p, "Q": q, "O": o},
        folder_names={"Box": "Box"},
        old_folder_ids={"Box": box},
    )
    ctx.assert_true("Box" in folders5 and "P" in tabs5 and "Q" in tabs5, "Box, P, Q restored")
    box, p, q = folders5["Box"], tabs5["P"], tabs5["Q"]
    f5 = find_folder_in_tree(tree5, box)
    ctx.assert_true(f5 is not None, "Box restored in tree")
    ctx.assert_eq([t["id"] for t in flatten_nodes_tabs(f5["children"])], [p, q], "Box order [P, Q]")
    p_info5 = b.call("tab.get", tab=p, window=w1)
    q_info5 = b.call("tab.get", tab=q, window=w1)
    ctx.assert_eq(p_info5["loaded"], False, "P unloaded after restart")
    ctx.assert_eq(q_info5["loaded"], False, "Q unloaded after restart")
    ctx.assert_eq(p_info5["pinned_url"], url_p, "P pinned_url preserved")
    ctx.ref("box_collapsed_after_restart", f5["collapsed"])

    ctx.step("after_6")
    if f5["collapsed"]:
        b.call("folder.set_collapsed", folder=box, collapsed=False)
    b.call("input.click", window=w1, target={"surface": "sidebar", "tab": p})
    b.wait_for_load(p, expected_url=url_p)
    p_info6 = b.call("tab.get", tab=p, window=w1)
    ctx.assert_eq(p_info6["active"], True, "P active after click")
    ctx.assert_eq(p_info6["url"], url_p, "P loaded box-1")
    ctx.assert_eq(p_info6["folder"], box, "P still in Box")


def p0_08_isolated_containers_extension_restart(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("step_1")
    alpha = b.call("container.create", name="Alpha")["container"]
    beta = b.call("container.create", name="Beta")["container"]
    ext_dir = fx.prepare_test_extension()
    b.call("extensions.load_unpacked", path=str(ext_dir))
    fx.wait_for_ext(timeout=20.0)

    ctx.step("step_2")
    ta = b.call("tab.open", window=w1, url=fx.url("login?acct=alpha"), space=s1, container=alpha, foreground=True)["tab"]
    tb_container = alpha if ctx.negative else beta
    tb = b.call("tab.open", window=w1, url=fx.url("login?acct=beta"), space=s1, container=tb_container, foreground=True)["tab"]
    td = b.call("tab.open", window=w1, url=fx.url("whoami?t=d"), space=s1, foreground=True)["tab"]
    b.wait_for_load(ta, expected_url=fx.url("login?acct=alpha"))
    b.wait_for_load(tb, expected_url=fx.url("login?acct=beta"))
    b.wait_for_load(td, expected_url=fx.url("whoami?t=d"))

    def read_whoami(tab_id: str) -> dict[str, str]:
        return b.call(
            "page.eval",
            target={"tab": tab_id},
            js='({cookie: document.documentElement.dataset.cookie || "", storage: document.documentElement.dataset.storage || ""})',
        )

    ctx.step("after_3")
    b.call("tab.navigate", tab=ta, url=fx.url("whoami?t=a"))
    b.call("tab.navigate", tab=tb, url=fx.url("whoami?t=b"))
    b.wait_for_load(ta, expected_url=fx.url("whoami?t=a"))
    b.wait_for_load(tb, expected_url=fx.url("whoami?t=b"))
    ctx.assert_eq(read_whoami(ta), {"cookie": "alpha", "storage": "alpha"}, "TA sees alpha only")
    ctx.assert_eq(read_whoami(tb), {"cookie": "beta", "storage": "beta"}, "TB sees beta only")
    ctx.assert_eq(read_whoami(td), {"cookie": "", "storage": ""}, "TD sees neither")

    ctx.step("after_4")
    ext_tabs4 = fx.ext_query({"q": "tabs"})
    ext_ids4 = {x["id"] for x in ext_tabs4}
    for alias, tid in [("TA", ta), ("TB", tb), ("TD", td)]:
        cid = b.call("tab.get", tab=tid, window=w1)["chrome_tab_id"]
        ctx.assert_true(cid in ext_ids4, f"test extension sees {alias} chrome_tab_id")

    ctx.step("after_5")
    target_id = PINNED_EXTENSION["amo_id"] if ctx.is_zen() else PINNED_EXTENSION["chrome_store_id"]
    inst = b.call("extensions.install_from_store", id=target_id)
    if ctx.is_open() and inst.get("dialog"):
        b.call("dialog.respond", dialog=inst["dialog"], button="accept")
    # Wait briefly for any post-install welcome tab opened asynchronously by the extension.
    time.sleep(0.6)

    for alias, tid in [("TA", ta), ("TB", tb)]:
        b.call("tab.activate", tab=tid, window=w1)
        expected_cid = b.call("tab.get", tab=tid, window=w1)["chrome_tab_id"]
        pop = b.call("extensions.open_popup", id=target_id, window=w1)["popup"]
        res = b.call(
            "page.eval",
            target={"popup": pop},
            js="""
            const api = typeof browser !== "undefined" ? browser : chrome;
            const active = await api.tabs.query({active: true, currentWindow: true});
            return active.map(t => t.id);
            """,
        )
        ctx.assert_eq(res, [expected_cid], f"store extension popup sees {alias} active tab")
        b.call("input.key", window=w1, chord="Escape")

    ctx.step("step_6_restart")
    wait_durable(b, [ta, tb, td], timeout=75.0)
    b.quit()
    fx.reset_ext_connection()
    b.relaunch()
    # Temporary addon is not persisted across restart on Firefox/Zen; reload test extension
    if ctx.is_zen():
        b.call("extensions.load_unpacked", path=str(ext_dir))
    fx.wait_for_ext(timeout=20.0)

    ctx.step("after_7")
    w1, tabs7, _, _, _ = rebind_after_restart(
        b,
        ctx,
        tab_urls={
            "L0": fx.url("p/start"),
            "TA": fx.url("whoami?t=a"),
            "TB": fx.url("whoami?t=b"),
            "TD": fx.url("whoami?t=d"),
        },
        old_tab_ids={"L0": l0, "TA": ta, "TB": tb, "TD": td},
    )
    ta, tb, td = tabs7["TA"], tabs7["TB"], tabs7["TD"]
    ctx.assert_eq(b.call("tab.get", tab=ta, window=w1)["container"], alpha, "TA container preserved")
    ctx.assert_eq(b.call("tab.get", tab=tb, window=w1)["container"], beta, "TB container preserved")

    # Activate each to ensure loaded for whoami eval
    for tid, url in [(ta, fx.url("whoami?t=a")), (tb, fx.url("whoami?t=b")), (td, fx.url("whoami?t=d"))]:
        b.call("tab.activate", tab=tid, window=w1)
        b.wait_for_load(tid, expected_url=url)
    ctx.assert_eq(read_whoami(ta), {"cookie": "alpha", "storage": "alpha"}, "TA still sees alpha only")
    ctx.assert_eq(read_whoami(tb), {"cookie": "beta", "storage": "beta"}, "TB still sees beta only")
    ctx.assert_eq(read_whoami(td), {"cookie": "", "storage": ""}, "TD still sees neither")

    ext_tabs7 = fx.ext_query({"q": "tabs"})
    ext_ids7 = {x["id"] for x in ext_tabs7}
    for alias, tid in [("TA", ta), ("TB", tb), ("TD", td)]:
        cid = b.call("tab.get", tab=tid, window=w1)["chrome_tab_id"]
        ctx.assert_true(cid in ext_ids7, f"after restart test extension sees {alias}")


def p0_09_build_identity(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    if ctx.is_zen():
        raise ScenarioSkip("SKIP(open-only): P0-09 verifies Open Desktop Chromium build identity")

    ctx.step("step_1")
    versions_path = Path(__file__).resolve().parents[3] / "VERSIONS"
    kv: dict[str, str] = {}
    for line in versions_path.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if line and not line.startswith("#") and "=" in line:
            k, v = line.split("=", 1)
            kv[k.strip()] = v.strip()

    hello = b.call("hello")
    expected_tag = "160.0.8195.0" if ctx.negative else kv["CHROMIUM_TAG"]
    ctx.assert_eq(hello["engine"]["version"], expected_tag, "engine.version matches Desktop/VERSIONS")
    ctx.assert_eq(hello["engine"]["commit"], kv["CHROMIUM_COMMIT"], "engine.commit matches Desktop/VERSIONS")
    ctx.assert_true("zen" not in hello["product"].lower() and "firefox" not in hello["product"].lower(), "product brand clean")
    ctx.assert_true(bool(hello["os"]) and bool(hello["arch"]), "os and arch reported")

    ctx.step("step_2")
    wins = b.call("window.list")
    ctx.assert_eq(len(wins), 1, "one window")
    w1 = wins[0]["id"]
    layout = b.call("ui.layout", window=w1)
    ctx.assert_true(layout["regions"].get("sidebar", {}).get("visible") is True, "sidebar region visible")
    # The start page in an empty Space has no row (spec/start.md).
    ctx.assert_eq(flatten_tree_tabs(b.call("sidebar.tree", window=w1)), [], "empty initial tree")
    ctx.assert_true(bool(b.call("ui.state", window=w1)["start_page"]["line"]), "start page visible")
    _, _, opened = bootstrap_start(b, fx)
    tabs = flatten_tree_tabs(b.call("sidebar.tree", window=w1))
    ctx.assert_eq([tab["id"] for tab in tabs], [opened], "only the opened tab in tree")
    ctx.assert_true(isinstance(tabs[0].get("chrome_tab_id"), int), "tab has chrome_tab_id")


def p0_10_window_geometry(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)
    shot_dir = Path(__file__).resolve().parents[4] / ".re" / "e2e" / "screenshots" / (
        "p0_10_neg" if ctx.negative else "p0_10"
    )
    shot_dir.mkdir(parents=True, exist_ok=True)

    def _stable_regions(layout: dict[str, Any]) -> dict[str, dict[str, Any]]:
        """Extract named chrome regions (excluding dynamic tab:/pane: UUIDs)."""
        return {
            k: v
            for k, v in layout["regions"].items()
            if not k.startswith("tab:") and not k.startswith("pane:")
        }

    def _check_regions(state_name: str, layout: dict[str, Any]) -> None:
        regions = _stable_regions(layout)
        ctx.assert_non_empty(regions, f"{state_name}: regions non-empty")
        if ctx.is_zen() and not ctx.negative:
            ctx.recorded_refs[f"{state_name}_regions"] = regions
            ctx.recorded_refs[f"{state_name}_scale"] = layout["scale"]
            ctx.recorded_refs[f"{state_name}_client"] = layout["client"]
            return

        ref_regions = ctx.existing_refs.get(f"{state_name}_regions")
        if ref_regions is None:
            raise ScenarioInconclusive(ctx.current_step, f"Missing ref for {state_name}_regions")
        for rname, ref_r in ref_regions.items():
            ctx.assert_true(rname in regions, f"{state_name}: region {rname} exists")
            if platform.system().lower() == "linux":
                actual_r = regions[rname]
                for field in ("x", "y", "width", "height"):
                    ctx.assert_near(
                        float(actual_r[field]),
                        float(ref_r[field]),
                        1.0,
                        f"{state_name}: {rname}.{field}",
                    )

    if ctx.negative:
        if ctx.is_zen():
            b.set_raw_zen_pref("zen.view.sidebar-expanded", False)
        else:
            b.call("settings.open", pane="appearance")
            b.call("settings.select_layout", layout="collapsed")
            b.call("settings.close")

    # 1. default
    ctx.step("state_default")
    t_home = b.call("tab.open", window=w1, url=fx.url("p/home"), space=s1, foreground=True)["tab"]
    t_notes = b.call("tab.open", window=w1, url=fx.url("p/notes"), space=s1, foreground=False)["tab"]
    b.wait_for_load(t_home, expected_url=fx.url("p/home"))
    b.wait_for_load(t_notes, expected_url=fx.url("p/notes"))
    cap_def = b.call("capture.window", window=w1, path=str(shot_dir / "default.png"))
    default_sidebar_w = b.call("ui.state", window=w1)["sidebar"]["width"]
    ctx.check_open(lambda: b.call("ui.state", window=w1)["sidebar"]["expanded"],
                   "the default sidebar is expanded")
    _check_regions("default", cap_def["layout"])

    # 2. default-dark (relaunch in dark mode per P0.md §3.3)
    ctx.step("state_default_dark")
    b.quit()
    b.relaunch(dark_mode=True)
    w1, tabs_dk, _, _, _ = rebind_after_restart(
        b,
        ctx,
        tab_urls={"L0": fx.url("p/start"), "home": fx.url("p/home"), "notes": fx.url("p/notes")},
        old_tab_ids={"L0": l0, "home": t_home, "notes": t_notes},
    )
    t_home = tabs_dk["home"]
    b.call("tab.activate", tab=t_home, window=w1)
    b.wait_for_load(t_home, expected_url=fx.url("p/home"))
    cap_dk = b.call("capture.window", window=w1, path=str(shot_dir / "default-dark.png"))
    _check_regions("default-dark", cap_dk["layout"])

    # Relaunch back to light mode for remaining states
    b.quit()
    b.relaunch(dark_mode=False)
    w1, tabs_lt, _, _, tree_lt = rebind_after_restart(
        b,
        ctx,
        tab_urls={"L0": fx.url("p/start"), "home": fx.url("p/home"), "notes": fx.url("p/notes")},
        old_tab_ids={"L0": l0, "home": t_home, "notes": t_notes},
    )
    s1 = tree_lt["active_space"]
    t_home = tabs_lt["home"]
    b.call("tab.activate", tab=t_home, window=w1)
    b.wait_for_load(t_home, expected_url=fx.url("p/home"))

    # 3. compact-mode
    ctx.step("state_compact_mode")
    b.call("input.key", window=w1, chord="Accel+S")
    wait_until(
        lambda: b.call("ui.state", window=w1)["compact"]["enabled"],
        timeout=5.0,
        interval=0.1,
        what="compact mode enabled",
    )
    cap_cm = b.call("capture.window", window=w1, path=str(shot_dir / "compact-mode.png"))
    cm_ui = b.call("ui.state", window=w1)
    ctx.assert_near(cm_ui["sidebar"]["width"], default_sidebar_w, 1.0, "compact sidebar.width == default")
    _check_regions("compact-mode", cap_cm["layout"])
    b.call("input.key", window=w1, chord="Accel+S")
    wait_until(
        lambda: not b.call("ui.state", window=w1)["compact"]["enabled"],
        timeout=5.0,
        interval=0.1,
        what="compact mode disabled",
    )

    # 4. split-view
    ctx.step("state_split_view")
    t_sl = b.call("tab.open", window=w1, url=fx.url("p/split-left"), space=s1, foreground=True)["tab"]
    t_sr = b.call("tab.open", window=w1, url=fx.url("p/split-right"), space=s1, foreground=False)["tab"]
    b.wait_for_load(t_sl, expected_url=fx.url("p/split-left"))
    b.wait_for_load(t_sr, expected_url=fx.url("p/split-right"))
    b.call("split.create", tabs=[t_sl, t_sr], layout="vsep")
    cap_sv = b.call("capture.window", window=w1, path=str(shot_dir / "split-view.png"))
    sv_regions = cap_sv["layout"]["regions"]
    pl = sv_regions[f"pane:{t_sl}"]
    pr = sv_regions[f"pane:{t_sr}"]
    ctx.assert_near(pl["width"], pr["width"], 2.0, "split panes 50% each")
    _check_regions("split-view", cap_sv["layout"])

    # 5. glance
    ctx.step("state_glance")
    b.call("tab.activate", tab=t_home, window=w1)
    b.call(
        "input.click",
        window=w1,
        target={"surface": "page", "tab": t_home, "selector": "a#g"},
        modifiers=["Shift"],
    )
    ui_gl = wait_until(
        lambda: u if (u := b.call("ui.state", window=w1)).get("glance") else None,
        timeout=15.0,
        interval=0.2,
        what="Glance overlay open in P0-10",
    )
    b.wait_for_load(ui_gl["glance"]["tab"], expected_url=fx.url("p/glance-target"))
    cap_gl = b.call("capture.window", window=w1, path=str(shot_dir / "glance.png"))
    gl_regions = cap_gl["layout"]["regions"]
    ctx.assert_true("glance" in gl_regions and "content" in gl_regions, "glance and content regions exist")
    # Spec glance B1: Glance width is ~80% of content width (record exact ratio as ref + check spec)
    content_w = gl_regions["content"]["width"]
    glance_w = gl_regions["glance"]["width"]
    ctx.ref("glance_width_ratio", round(glance_w / content_w, 4))
    ctx.assert_near(glance_w, content_w * 0.8, 1.0, "glance width = 80% of content ±1 DIP")
    _check_regions("glance", cap_gl["layout"])

    # 6. space-switch
    ctx.step("state_space_switch")
    s2 = b.call("space.create", window=w1, name="Work")["space"]
    b.call("space.activate", window=w1, space=s2)
    t_wk = b.call("tab.open", window=w1, url=fx.url("p/work"), space=s2, foreground=True)["tab"]
    b.wait_for_load(t_wk, expected_url=fx.url("p/work"))
    cap_sw = b.call("capture.window", window=w1, path=str(shot_dir / "space-switch.png"))
    _check_regions("space-switch", cap_sw["layout"])


def p0_11_chrome_tabs_single_owner(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("after_1")
    ext_dir = fx.prepare_test_extension(drop="last" if ctx.negative else None)
    b.call("extensions.load_unpacked", path=str(ext_dir))
    fx.wait_for_ext(timeout=20.0)

    n1 = b.call("tab.open", window=w1, url=fx.url("p/n1"), space=s1, foreground=True)["tab"]
    n2 = b.call("tab.open", window=w1, url=fx.url("p/n2"), space=s1, foreground=True)["tab"]
    b.wait_for_load(n1, expected_url=fx.url("p/n1"))
    b.wait_for_load(n2, expected_url=fx.url("p/n2"))

    tree1 = b.call("sidebar.tree", window=w1)
    tree_tabs1 = flatten_tree_tabs(tree1)
    ext_tabs1 = fx.ext_query({"q": "tabs"})
    ctx.assert_non_empty(ext_tabs1, "extension tabs non-empty after 1")
    ctx.assert_eq(
        {x["id"] for x in ext_tabs1},
        {t["chrome_tab_id"] for t in tree_tabs1},
        "extension tab IDs match sidebar tree chrome_tab_ids after 1",
    )
    by_cid1 = {x["id"]: x for x in ext_tabs1}
    for t in tree_tabs1:
        ctx.assert_eq(by_cid1[t["chrome_tab_id"]]["url"], t["url"], f"URL matches for {t['url']}")

    ctx.step("step_2_and_3")
    s2 = b.call("space.create", window=w1, name="S2")["space"]
    n3 = b.call("tab.open", window=w1, url=fx.url("p/n3"), space=s2, foreground=False)["tab"]
    b.wait_for_load(n3, expected_url=fx.url("p/n3"))

    if ctx.is_open():
        pin2 = b.call("tab.open", window=w1, url=fx.url("p/pin2"), space=s2, foreground=False)["tab"]
        b.wait_for_load(pin2, expected_url=fx.url("p/pin2"))
        b.call("tab.set_kind", tab=pin2, kind="pinned")
        b.call("tab.activate", window=w1, tab=n3)

    p = b.call("tab.open", window=w1, url=fx.url("p/pin"), space=s1, foreground=True)["tab"]
    b.wait_for_load(p, expected_url=fx.url("p/pin"))
    b.call("tab.set_kind", tab=p, kind="pinned")
    b.call("tab.close", tab=p)

    e = b.call("tab.open", window=w1, url=fx.url("p/ess"), space=s1, foreground=True)["tab"]
    b.wait_for_load(e, expected_url=fx.url("p/ess"))
    b.call("tab.set_kind", tab=e, kind="essential")

    tree3 = b.call("sidebar.tree", window=w1)
    tree_tabs3 = flatten_tree_tabs(tree3)
    ext_tabs3 = fx.ext_query({"q": "tabs"})
    ctx.assert_non_empty(ext_tabs3, "extension tabs non-empty after 3")
    by_cid3 = {x["id"]: x for x in ext_tabs3}
    tree_by_cid3 = {t["chrome_tab_id"]: t for t in tree_tabs3}
    ctx.check_open(
        lambda: set(by_cid3.keys()) == set(tree_by_cid3.keys()),
        "exact ID set match across all Spaces after 3",
    )
    # Spec checks: P (unloaded pin) and E (Essential) and active-Space tabs are visible with matching URLs.
    p_cid = b.call("tab.get", tab=p, window=w1)["chrome_tab_id"]
    e_cid = b.call("tab.get", tab=e, window=w1)["chrome_tab_id"]
    ctx.assert_true(p_cid in by_cid3, "extension sees unloaded pinned tab P")
    ctx.assert_eq(by_cid3[p_cid]["url"], fx.url("p/pin"), "P URL is F/p/pin")
    ctx.assert_true(e_cid in by_cid3, "extension sees Essential E")
    for cid, ext_t in by_cid3.items():
        if cid in tree_by_cid3:
            ctx.assert_eq(ext_t["url"], tree_by_cid3[cid]["url"], f"URL matches for {tree_by_cid3[cid]['url']}")
    pinned_map = {
        ctx.normalize_url(tree_by_cid3[cid]["url"]): by_cid3[cid]["pinned"]
        for cid in by_cid3
        if cid in tree_by_cid3
    }
    if ctx.is_open():
        # The Zen capture omits the background Space. Open requires N3 too.
        if "pinned_flags" not in ctx.existing_refs:
            raise ScenarioInconclusive(ctx.current_step, "Missing reference value for P0-11.pinned_flags")
        expected = {
            **ctx.existing_refs["pinned_flags"],
            ctx.normalize_url(fx.url("p/n3")): False,
            ctx.normalize_url(fx.url("p/pin2")): True,
        }
        ctx.assert_eq(b.call("tab.get", tab=pin2)["space"], s2, "second pin belongs to S2")
        ctx.assert_eq(pinned_map, expected, "pinned flags for all Spaces")
        ctx.assert_eq([t["id"] for t in ext_tabs3], [t["chrome_tab_id"] for t in tree_tabs3],
                      "extension order includes the Essential, unloaded pin and both Spaces")
        ctx.assert_eq([t["index"] for t in ext_tabs3], list(range(len(tree_tabs3))), "strip indices")
        ctx.assert_eq(fx.ext_query({"q": "windows"}), [{"id": w1, "tabs": ext_tabs3}],
                      "chrome.windows and chrome.tabs agree on every tab")
    else:
        ctx.ref("pinned_flags", pinned_map)

    ctx.step("after_4")
    fx.ext_query({"q": "events"})  # flush prior events
    b.call("space.activate", window=w1, space=s2)
    n3_cid = b.call("tab.get", tab=n3, window=w1)["chrome_tab_id"]
    if ctx.is_open():
        _check_tab_events(fx, ctx, w1, n3_cid, "onActivated")
        ext_act4 = fx.ext_query({"q": "active"})
        # P0-11 requires a positive activation even though Zen missed N3.
        ctx.assert_eq([t["id"] for t in ext_act4], [n3_cid], "only N3 is active")
    else:
        ext_ev4 = fx.ext_query({"q": "events"})
        ext_act4 = fx.ext_query({"q": "active"})
        activated = any(ev.get("type") == "onActivated" and ev.get("tabId") == n3_cid for ev in ext_ev4)
        ctx.ref("active_after_space_switch_is_n3", any(x["id"] == n3_cid for x in ext_act4))
        ctx.ref("got_onActivated_for_n3", activated)

    ctx.step("after_5")
    created = fx.ext_query({"q": "create", "url": fx.url("p/from-ext")})
    tree5 = b.call("sidebar.tree", window=w1)
    found_space = None
    for sp in tree5["spaces"]:
        for t in flatten_nodes_tabs(sp["pinned"]) + flatten_nodes_tabs(sp["tabs"]):
            if t["chrome_tab_id"] == created["id"]:
                found_space = "S2" if sp["id"] == s2 else "S1"
    ctx.ref("ext_created_tab_space", found_space)

    ctx.step("after_6")
    fx.ext_query({"q": "remove", "id": n3_cid})
    tree6 = b.call("sidebar.tree", window=w1)
    ctx.assert_true(
        all(t["id"] != n3 for t in flatten_tree_tabs(tree6)),
        "N3 removed from sidebar tree",
    )
    if ctx.is_open():
        _check_sidebar_events(b, fx, ctx, w1, s1, s2, n1, n2)


def _check_tab_events(
    fx: FixtureServer, ctx: ScenarioContext, window: int, cid: int, *expected: str, pinned: bool | None = None
) -> None:
    events = fx.wait_for_ext_events(len(expected))
    ctx.assert_eq(sorted(e["type"] for e in events), sorted(expected), f"exact event batch for {cid}")
    for event in events:
        ctx.assert_eq(event["tabId"], cid, "event tab")
        if event["type"] == "onUpdated":
            ctx.assert_eq(event["pinned"], pinned, "pin transition")
        else:
            ctx.assert_eq(event["windowId"], window, "event window")


def _check_sidebar_events(
    b: Any, fx: FixtureServer, ctx: ScenarioContext, window: int, s1: str, s2: str, n1: str, n2: str
) -> None:
    def check_event(cid: int, *expected: str, pinned: bool | None = None) -> None:
        _check_tab_events(fx, ctx, window, cid, *expected, pinned=pinned)

    fx.ext_query({"q": "events"})
    tab = b.call("tab.open", window=window, url=fx.url("p/events"), space=s1, foreground=False)["tab"]
    b.wait_for_load(tab, expected_url=fx.url("p/events"))
    cid = b.call("tab.get", tab=tab)["chrome_tab_id"]
    check_event(cid, "onCreated")
    b.call("tab.move", tab=tab, space=s2)
    check_event(cid, "onMoved")
    b.call("tab.close", tab=tab)
    check_event(cid, "onRemoved")

    first = b.call("tab.get", tab=n1)["chrome_tab_id"]
    second = b.call("tab.get", tab=n2)["chrome_tab_id"]
    b.call("tab.set_kind", tab=n1, kind="pinned")
    check_event(first, "onUpdated", "onMoved", pinned=True)
    b.call("tab.set_kind", tab=n2, kind="pinned")
    check_event(second, "onUpdated", "onMoved", pinned=True)
    fx.ext_query({"q": "events"})
    b.call("folder.create", tabs=[n1], name="Moved")
    check_event(first, "onMoved")
    tree = b.call("sidebar.tree", window=window)
    ctx.assert_eq([t["id"] for t in fx.ext_query({"q": "tabs"})],
                  [t["chrome_tab_id"] for t in flatten_tree_tabs(tree)], "folder and strip order")


def p0_12_window_sync_one_live_page(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("after_1")
    w2 = b.call("window.new", synced=not ctx.negative)["window"]
    b.call("window.focus", window=w1)
    t = b.call("tab.open", window=w1, url=fx.url("p/sync"), space=s1, foreground=True)["tab"]
    b.wait_for_load(t, expected_url=fx.url("p/sync"))
    nonce = b.call("page.nonce.set", tab=t)["nonce"]
    b.call("page.eval", target={"tab": t}, js='(document.getElementById("draft").value = "draft")')

    w2_tabs = flatten_tree_tabs(b.call("sidebar.tree", window=w2))
    w2_t = next((x for x in w2_tabs if x["id"] == t), None)
    ctx.assert_true(w2_t is not None, "W2 lists T with same ID")
    t_w1 = b.call("tab.get", tab=t, window=w1)
    ctx.assert_eq(w2_t["title"], t_w1["title"], "W2 lists T with same title")
    ctx.assert_eq(w2_t["url"], fx.url("p/sync"), "W2 reports T's URL")
    ctx.assert_eq(t_w1["live_in_window"], w1, "T live_in_window == W1")

    ctx.step("after_2")
    b.call("window.focus", window=w2)
    b.call("input.click", window=w2, target={"surface": "sidebar", "tab": t})
    wait_until(
        lambda: b.call("tab.get", tab=t, window=w2)["live_in_window"] == w2,
        timeout=10.0,
        interval=0.2,
        what="T live_in_window == W2",
    )
    ctx.assert_eq(b.call("page.nonce.get", tab=t)["nonce"], nonce, "nonce unchanged after W2 transfer")
    draft_val = b.call("page.eval", target={"tab": t}, js='document.getElementById("draft").value')
    ctx.assert_eq(draft_val, "draft", "input draft value unchanged after W2 transfer")
    w1_ui = b.call("ui.state", window=w1)
    ctx.assert_eq(w1_ui["content"]["tab"], t, "W1 content.tab is T")
    ctx.assert_eq(w1_ui["content"]["live"], False, "W1 content.live is false (placeholder)")

    ctx.step("after_3")
    b.call("window.close", window=w2)
    wait_until(
        lambda: b.call("tab.get", tab=t, window=w1)["live_in_window"] == w1,
        timeout=10.0,
        interval=0.2,
        what="T live_in_window == W1 after W2 close",
    )
    ctx.assert_eq(b.call("page.nonce.get", tab=t)["nonce"], nonce, "nonce unchanged after W2 close")
    draft_val3 = b.call("page.eval", target={"tab": t}, js='document.getElementById("draft").value')
    ctx.assert_eq(draft_val3, "draft", "input draft value unchanged after W2 close")


def p0_13_spaces_separate_runs(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ext_dir = fx.prepare_test_extension()
    b.call("extensions.load_unpacked", path=str(ext_dir))
    fx.wait_for_ext(timeout=20.0)

    if ctx.negative and ctx.is_zen():
        b.set_perturbation("flat_sidebar_order", True)

    ctx.step("step_1")
    a1 = b.call("tab.open", window=w1, url=fx.url("p/a1"), space=s1, foreground=True)["tab"]
    a2 = b.call("tab.open", window=w1, url=fx.url("p/a2"), space=s1, foreground=True)["tab"]
    a3 = b.call("tab.open", window=w1, url=fx.url("p/a3"), space=s1, foreground=True)["tab"]
    s2 = b.call("space.create", window=w1, name="S2")["space"]
    b1 = b.call("tab.open", window=w1, url=fx.url("p/b1"), space=s2, foreground=False)["tab"]
    b2 = b.call("tab.open", window=w1, url=fx.url("p/b2"), space=s2, foreground=False)["tab"]
    for tid, u in [(a1, "p/a1"), (a2, "p/a2"), (a3, "p/a3"), (b1, "p/b1"), (b2, "p/b2")]:
        b.wait_for_load(tid, expected_url=fx.url(u))
    b.call("space.activate", window=w1, space=s1)
    b.call("tab.activate", tab=a3, window=w1)

    def space_urls() -> tuple[list[str], list[str]]:
        tr = b.call("sidebar.tree", window=w1)
        sp1 = find_space(tr, s1)
        sp2 = find_space(tr, s2)
        u1 = [t["url"] for t in flatten_nodes_tabs(sp1["tabs"])]
        u2 = [t["url"] for t in flatten_nodes_tabs(sp2["tabs"])]
        return u1, u2

    ctx.step("after_2")
    if ctx.negative and not ctx.is_zen():
        # Break Space isolation through a real cross-Space move.
        b.call("tab.move", tab=b1, space=s1)
    b.call("input.key", window=w1, chord="Ctrl+Tab")
    u1_2, u2_2 = space_urls()
    ctx.ref("step2_s1_urls", u1_2)
    ctx.ref("step2_s2_urls", u2_2)
    ctx.ref("step2_active", _active_tab_url_in_window(b, w1))

    ctx.step("after_3")
    a4 = b.call("tab.open", window=w1, url=fx.url("p/a4"), space=s1, foreground=True)["tab"]
    b.wait_for_load(a4, expected_url=fx.url("p/a4"))
    u1_3, u2_3 = space_urls()
    ctx.ref("step3_s1_urls", u1_3)
    ctx.ref("step3_s2_urls", u2_3)
    ctx.ref("step3_a4_index", u1_3.index(fx.url("p/a4")) if fx.url("p/a4") in u1_3 else -1)

    ctx.step("after_4")
    b.call("input.key", window=w1, chord="Accel+W")
    # Key delivery can finish before Chromium detaches the closing tab.
    wait_until(lambda: fx.url("p/a4") not in space_urls()[0], what="a4 closes")
    u1_4, u2_4 = space_urls()
    ctx.ref("step4_s1_urls", u1_4)
    ctx.ref("step4_s2_urls", u2_4)
    ctx.ref("step4_active", _active_tab_url_in_window(b, w1))

    ctx.step("after_5")
    b1_cid = b.call("tab.get", tab=b1, window=w1)["chrome_tab_id"]
    fx.ext_query({"q": "move", "id": b1_cid, "index": 0})
    u1_5, u2_5 = space_urls()
    b1_info = b.call("tab.get", tab=b1, window=w1)
    if ctx.is_open():
        # Zen retained S2 in its tab metadata after moving the row into S1.
        # Open's tab and sidebar must have the same owner.
        ctx.assert_eq(b1_info["space"], s1, "b1 belongs to its destination Space")
    else:
        ctx.ref("step5_b1_space", "S2" if b1_info["space"] == s2 else "S1")
    ctx.ref("step5_s1_urls", u1_5)
    ctx.ref("step5_s2_urls", u2_5)


def p0_14_whole_tree_restart(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    if ctx.negative and ctx.is_zen():
        b.set_raw_zen_pref("browser.startup.page", 0)

    ctx.step("step_1")
    p = b.call("tab.open", window=w1, url=fx.url("p/p"), space=s1, foreground=True)["tab"]
    b.wait_for_load(p, expected_url=fx.url("p/p"))
    b.call("tab.set_kind", tab=p, kind="pinned")
    follow_link(b, w1, p, fx.url("p/p-2"))

    q = b.call("tab.open", window=w1, url=fx.url("p/q"), space=s1, foreground=True)["tab"]
    b.wait_for_load(q, expected_url=fx.url("p/q"))
    box = b.call("folder.create", tabs=[q], name="Box")["folder"]
    b.call("folder.set_collapsed", folder=box, collapsed=True)

    n = b.call("tab.open", window=w1, url=fx.url("p/n"), space=s1, foreground=True)["tab"]
    n2 = b.call("tab.open", window=w1, url=fx.url("p/n2"), space=s1, foreground=True)["tab"]
    b.wait_for_load(n, expected_url=fx.url("p/n"))
    b.wait_for_load(n2, expected_url=fx.url("p/n2"))
    b.call("split.create", tabs=[n, n2], layout="vsep")

    s2 = b.call("space.create", window=w1, name="Work", icon="💼")["space"]
    m = b.call("tab.open", window=w1, url=fx.url("p/m"), space=s2, foreground=True)["tab"]
    b.wait_for_load(m, expected_url=fx.url("p/m"))

    e = b.call("tab.open", window=w1, url=fx.url("p/ess"), space=s1, foreground=True)["tab"]
    b.wait_for_load(e, expected_url=fx.url("p/ess"))
    b.call("tab.set_kind", tab=e, kind="essential")

    b.call("space.activate", window=w1, space=s2)
    b.call("tab.activate", tab=m, window=w1)

    def summarize_tree(tr: dict[str, Any]) -> dict[str, Any]:
        def norm_nodes(nodes: list[dict[str, Any]]) -> list[dict[str, Any]]:
            out = []
            for nd in nodes:
                if nd["type"] == "tab":
                    out.append({"type": "tab", "key": nd["tab"]["pinned_url"] or nd["tab"]["url"], "kind": nd["tab"]["kind"]})
                elif nd["type"] == "folder":
                    out.append({"type": "folder", "name": nd["name"], "collapsed": nd["collapsed"], "children": norm_nodes(nd["children"])})
                elif nd["type"] == "split":
                    out.append({"type": "split", "layout": nd["layout"], "tabs": [t["url"] for t in nd["tabs"]]})
            return out

        return {
            "active_space_name": next((s["name"] for s in tr["spaces"] if s["id"] == tr["active_space"]), None),
            "essentials": [t["pinned_url"] or t["url"] for t in tr["essentials"]],
            "spaces": [
                {
                    "name": s["name"],
                    "icon": s["icon"],
                    "pinned": norm_nodes(s["pinned"]),
                    "tabs": norm_nodes(s["tabs"]),
                }
                for s in tr["spaces"]
            ],
        }

    t0_tree = b.call("sidebar.tree", window=w1)
    t0_sum = summarize_tree(t0_tree)

    tab_urls = {
        "L0": fx.url("p/start"),
        "P": fx.url("p/p"),
        "Q": fx.url("p/q"),
        "N": fx.url("p/n"),
        "N2": fx.url("p/n2"),
        "M": fx.url("p/m"),
        "E": fx.url("p/ess"),
    }
    cur_tabs = {"L0": l0, "P": p, "Q": q, "N": n, "N2": n2, "M": m, "E": e}
    cur_spaces = {"S2": s2}
    cur_folders = {"Box": box}

    # Quit restart -> T1
    ctx.step("after_T1")
    wait_durable(b, [m, n, n2], timeout=75.0)
    b.quit()
    if ctx.negative and not ctx.is_zen():
        withhold_open_session(b)
    b.relaunch()
    w1, cur_tabs, cur_spaces, cur_folders, t1_tree = rebind_after_restart(
        b,
        ctx,
        tab_urls=tab_urls,
        old_tab_ids=cur_tabs,
        space_names={"S2": "Work"},
        old_space_ids=cur_spaces,
        folder_names={"Box": "Box"},
        old_folder_ids=cur_folders,
    )
    ctx.assert_eq(summarize_tree(t1_tree), t0_sum, "T1 tree matches T0 after quit")
    ctx.assert_true("P" in cur_tabs and "Q" in cur_tabs and "M" in cur_tabs, "key tabs restored at T1")
    p_t1 = b.call("tab.get", tab=cur_tabs["P"], window=w1)
    q_t1 = b.call("tab.get", tab=cur_tabs["Q"], window=w1)
    ctx.assert_eq(p_t1["loaded"], False, "P unloaded after quit")
    ctx.assert_eq(q_t1["loaded"], False, "Q unloaded after quit")
    ctx.assert_eq(p_t1["pinned_url"], fx.url("p/p"), "P pinned_url preserved after quit")
    ctx.ref("P_url_after_quit", p_t1["url"])
    ctx.ref("P_pinned_changed_after_quit", p_t1["pinned_changed"])

    # Kill restart -> T2
    ctx.step("after_T2")
    wait_durable(b, [cur_tabs["M"]], timeout=75.0)
    b.kill()
    b.relaunch()
    w1, cur_tabs2, cur_spaces2, cur_folders2, t2_tree = rebind_after_restart(
        b,
        ctx,
        tab_urls=tab_urls,
        old_tab_ids=cur_tabs,
        space_names={"S2": "Work"},
        old_space_ids=cur_spaces,
        folder_names={"Box": "Box"},
        old_folder_ids=cur_folders,
    )
    ctx.assert_eq(summarize_tree(t2_tree), t0_sum, "T2 tree matches T0 after kill")
    p_t2 = b.call("tab.get", tab=cur_tabs2["P"], window=w1)
    q_t2 = b.call("tab.get", tab=cur_tabs2["Q"], window=w1)
    ctx.assert_eq(p_t2["loaded"], False, "P unloaded after kill")
    ctx.assert_eq(q_t2["loaded"], False, "Q unloaded after kill")
    ctx.assert_eq(p_t2["pinned_url"], fx.url("p/p"), "P pinned_url preserved after kill")
    ctx.ref("P_url_after_kill", p_t2["url"])
    ctx.ref("P_pinned_changed_after_kill", p_t2["pinned_changed"])


def p0_15_space_switching_shortcut(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    def switch_to_space_2() -> None:
        if ctx.is_zen() and sys.platform == "linux":
            ctx.info.setdefault("KNOWN-UPSTREAM", {})[ctx.current_step] = (
                "Alt+2: Firefox key_selectTab1..8 wins in Zen 1.26b "
                "(src/browser/base/content/browser-sets-inc-xhtml.patch:372-374)"
            )
            b.call("command.run", window=w1, action="space-switch-2")
        else:
            b.call("input.key", window=w1, chord=space_chord(2))

    if ctx.negative:
        b.call("pref.set", name="spaces.wrap_around", value=False)

    ctx.step("step_1")
    s2 = b.call("space.create", window=w1, name="S2")["space"]
    s3 = b.call("space.create", window=w1, name="S3")["space"]
    t_s2 = b.call("tab.open", window=w1, url=fx.url("p/s2"), space=s2, foreground=False)["tab"]
    t_s3 = b.call("tab.open", window=w1, url=fx.url("p/s3"), space=s3, foreground=False)["tab"]
    e = b.call("tab.open", window=w1, url=fx.url("p/ess"), space=s1, foreground=True)["tab"]
    b.wait_for_load(t_s2, expected_url=fx.url("p/s2"))
    b.wait_for_load(t_s3, expected_url=fx.url("p/s3"))
    b.wait_for_load(e, expected_url=fx.url("p/ess"))
    b.call("tab.set_kind", tab=e, kind="essential")
    b.call("space.activate", window=w1, space=s1)

    ctx.step("after_2")
    switch_to_space_2()
    wait_until(
        lambda: b.call("sidebar.tree", window=w1)["active_space"] == s2,
        timeout=5.0,
        interval=0.1,
        what="active Space S2",
    )
    ctx.assert_eq(b.call("sidebar.tree", window=w1)["active_space"], s2, "active Space is S2")

    ctx.step("after_3")
    t_s2b = b.call("tab.open", window=w1, url=fx.url("p/s2b"), space=s2, foreground=True)["tab"]
    b.wait_for_load(t_s2b, expected_url=fx.url("p/s2b"))
    b.call("tab.activate", tab=t_s2b, window=w1)
    b.call("input.key", window=w1, chord=NEXT_SPACE_CHORD)
    b.call("input.key", window=w1, chord=NEXT_SPACE_CHORD)
    ctx.assert_eq(
        b.call("sidebar.tree", window=w1)["active_space"],
        s1,
        "wrap-around returned to S1 after 2 next-space chords",
    )

    ctx.step("after_4")
    switch_to_space_2()
    wait_until(
        lambda: b.call("sidebar.tree", window=w1)["active_space"] == s2,
        timeout=5.0,
        interval=0.1,
        what="active Space S2 again",
    )
    active4 = _active_tab_url_in_window(b, w1)
    ctx.ref("active_tab_return_to_s2", active4)

    ctx.step("after_5")
    b.call("tab.activate", tab=e, window=w1)
    tree5 = b.call("sidebar.tree", window=w1)
    ctx.assert_eq(tree5["active_space"], s2, "Space unchanged when activating Essential")
    ctx.assert_true(any(t["id"] == e for t in tree5["essentials"]), "E in essentials")

    ctx.step("after_6")
    b.call("tab.activate", tab=l0, window=w1)
    ctx.assert_eq(b.call("sidebar.tree", window=w1)["active_space"], s1, "activating L0 switches to S1")


def p0_16_glance_open_hide_expand(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    if ctx.negative:
        b.call("pref.set", name="glance.activation_modifiers", value="alt")
        if ctx.is_open():  # Shift+click has its own switch in Open.
            b.call("pref.set", name="peek.shift_click", value=False)

    ctx.step("step_1")
    t = b.call("tab.open", window=w1, url=fx.url("glance-src"), space=s1, foreground=True)["tab"]
    o = b.call("tab.open", window=w1, url=fx.url("p/other"), space=s1, foreground=False)["tab"]
    b.wait_for_load(t, expected_url=fx.url("glance-src"))
    b.wait_for_load(o, expected_url=fx.url("p/other"))
    b.call("tab.activate", tab=t, window=w1)

    ctx.step("after_2")
    b.call(
        "input.click",
        window=w1,
        target={"surface": "page", "tab": t, "selector": "a#g"},
        modifiers=["Shift"],
    )
    time.sleep(0.6)
    ui2 = b.call("ui.state", window=w1)
    ctx.assert_true(ui2["glance"] is not None, "glance shown after Shift-click")
    g = ui2["glance"]["tab"]
    ctx.assert_eq(ui2["glance"]["parent"], t, "glance parent is T")
    ctx.assert_eq(ui2["glance"]["parent_interactive"], False, "parent not interactive under glance")
    b.wait_for_load(g, expected_url=fx.url("p/glance-target"))
    ctx.assert_eq(len(b.call("window.list")), 1, "no new window opened")
    layout2 = b.call("ui.layout", window=w1)
    cw = layout2["regions"]["content"]["width"]
    gw = layout2["regions"]["glance"]["width"]
    ctx.assert_near(gw, cw * 0.8, 1.0, "glance width = 80% of content ±1 DIP")
    g_nonce = b.call("page.nonce.set", tab=g)["nonce"]

    ctx.step("after_3")
    b.call("tab.activate", tab=o, window=w1)
    ui3 = b.call("ui.state", window=w1)
    ctx.assert_eq(ui3["glance"], None, "glance hidden when switching to O")
    ctx.assert_eq(b.call("tab.get", tab=g, window=w1)["glance_parent"], t, "G still attached to T")

    ctx.step("after_4")
    b.call("tab.activate", tab=t, window=w1)
    ui4 = wait_until(
        lambda: u if (u := b.call("ui.state", window=w1)).get("glance") else None,
        timeout=5.0,
        interval=0.1,
        what="glance reshown with T",
    )
    ctx.assert_eq(ui4["glance"]["tab"], g, "same G reshown")

    ctx.step("after_5")
    b.call("input.key", window=w1, chord="Accel+O")
    wait_until(
        lambda: b.call("ui.state", window=w1)["glance"] is None,
        timeout=5.0,
        interval=0.1,
        what="glance expanded",
    )
    tree5 = b.call("sidebar.tree", window=w1)
    sp1_tabs = [x["id"] for x in flatten_nodes_tabs(find_space(tree5, s1)["tabs"])]
    ctx.assert_true(t in sp1_tabs and g in sp1_tabs, "T and G are normal tabs in S1")
    ctx.assert_eq(sp1_tabs.index(g), sp1_tabs.index(t) + 1, "G placed right after T")
    ctx.assert_eq(b.call("page.nonce.get", tab=g)["nonce"], g_nonce, "G nonce unchanged after expand")


def p0_17_glance_split(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("step_1_2")
    t = b.call("tab.open", window=w1, url=fx.url("glance-src"), space=s1, foreground=True)["tab"]
    b.wait_for_load(t, expected_url=fx.url("glance-src"))
    b.call("tab.activate", tab=t, window=w1)
    b.call(
        "input.click",
        window=w1,
        target={"surface": "page", "tab": t, "selector": "a#g"},
        modifiers=["Shift"],
    )
    ui2 = wait_until(
        lambda: u if (u := b.call("ui.state", window=w1)).get("glance") else None,
        timeout=10.0,
        interval=0.2,
        what="Glance open in P0-17",
    )
    g = ui2["glance"]["tab"]
    b.wait_for_load(g, expected_url=fx.url("p/glance-target"))
    g_nonce = b.call("page.nonce.set", tab=g)["nonce"]

    ctx.step("after_3")
    action = "glance-expand" if ctx.negative else "glance-split"
    b.call("command.run", window=w1, action=action)
    wait_until(
        lambda: b.call("ui.state", window=w1)["glance"] is None,
        timeout=5.0,
        interval=0.1,
        what="Glance closed after promote",
    )
    ui3 = b.call("ui.state", window=w1)
    ctx.assert_true(ui3["split"] is not None, "split active after glance-split")
    ctx.assert_eq(ui3["split"]["layout"], "vsep", "split layout vsep")
    ctx.assert_eq([p["tab"] for p in ui3["split"]["panes"]], [t, g], "panes [T, G]")
    ctx.assert_eq(ui3["content"]["tab"], g, "G active")
    ctx.assert_eq(b.call("page.nonce.get", tab=g)["nonce"], g_nonce, "G nonce unchanged")

    ctx.step("after_4")
    b.call("input.key", window=w1, chord="Accel+W")
    ui4 = b.call("ui.state", window=w1)
    ctx.assert_eq(ui4["split"], None, "split dissolved after closing G")
    ctx.assert_eq(ui4["content"]["tab"], t, "T active after split dissolves")
    layout4 = b.call("ui.layout", window=w1)
    ctx.assert_near(
        layout4["regions"][f"pane:{t}"]["width"],
        layout4["regions"]["content"]["width"],
        2.0,
        "T fills content width",
    )


def p0_18_split_view_limit_and_dissolve(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("step_1")
    names = ["sa", "sb", "sc", "sd", "se", "sf", "sg"]
    tabs: dict[str, str] = {}
    for nm in names:
        tid = b.call("tab.open", window=w1, url=fx.url(f"p/{nm}"), space=s1, foreground=True)["tab"]
        b.wait_for_load(tid, expected_url=fx.url(f"p/{nm}"))
        tabs[nm] = tid
    a, tb, c, d, e, f, g = (tabs[nm] for nm in names)

    def check_panes(stage: str, members: dict[str, str]) -> None:
        # Zen transitions pane insets for 150 ms. Compare settled rectangles,
        # including the gaps, in the content coordinate system of each window.
        previous = None

        def settled():
            nonlocal previous
            layout = b.call("ui.layout", window=w1)
            regions = layout["regions"]
            panes = [regions.get(f"pane:{tid}") for tid in members.values()]
            stable = panes == previous and all(p and p["visible"] for p in panes)
            previous = panes
            return layout if stable else None

        layout = wait_until(settled, timeout=5, interval=0.2, what=f"{stage} pane layout")
        regions = layout["regions"]
        content, sidebar = regions["content"], regions["sidebar"]
        left = sidebar["x"] + sidebar["width"]
        width = layout["client"]["width"] - left
        height = content["height"]
        for label, tid in members.items():
            pane = regions[f"pane:{tid}"]
            for field, origin, extent in (("x", left, width), ("width", 0, width),
                                          ("y", content["y"], height), ("height", 0, height)):
                ctx.ref(f"{stage}.{label}.{field}", (pane[field] - origin) / extent,
                        compare_tol=1 / extent)
            if stage == "vsep":
                ctx.assert_near(pane["height"], height - 9, 1, f"{label} height minus 9 DIP")
        if stage == "vsep":
            pa, pb = regions[f"pane:{a}"], regions[f"pane:{tb}"]
            ctx.assert_true(pa["x"] < pb["x"], "A is left of B")
            ctx.assert_near(pa["width"], pb["width"], 1, "equal columns")
            ctx.assert_near(pa["y"], pb["y"], 1, "aligned columns")
        elif stage == "grid":
            pc, pd, pe, pf = (regions[f"pane:{tid}"] for tid in members.values())
            ctx.assert_true(pc["x"] < pe["x"] and pc["y"] < pd["y"], "2x2 grid")
            for top, bottom in ((pc, pd), (pe, pf)):
                ctx.assert_near(top["height"], bottom["height"], 1, "equal row heights")
                ctx.assert_near(top["x"], bottom["x"], 1, "aligned column")
            for first, second in ((pc, pe), (pd, pf)):
                ctx.assert_near(first["width"], second["width"], 1, "equal column widths")
                ctx.assert_near(first["y"], second["y"], 1, "aligned row")

    ctx.step("after_2")
    ab_layout = "hsep" if ctx.negative else "vsep"
    ab_split = b.call("split.create", tabs=[a, tb], layout=ab_layout)["split"]
    check_panes("vsep", {"A": a, "B": tb})

    ctx.step("after_3")
    b.call("split.create", tabs=[c, d, e, f], layout="grid")
    check_panes("grid", {"C": c, "D": d, "E": e, "F": f})

    ctx.step("after_4")
    rejected_limit = False
    try:
        # This attempts to extend the existing C–F split with G, which triggers the limit toast.
        b.call("split.create", tabs=[c, d, e, f, g], layout="grid")
    except ProtocolError as err:
        ctx.assert_eq(err.code, "rejected", "5th pane rejected")
        ctx.assert_eq(err.data.get("reason"), "split-limit", "5th pane reason split-limit")
        rejected_limit = True
    ctx.assert_true(rejected_limit, "5th pane must be rejected")
    ui4 = b.call("ui.state", window=w1)
    ctx.assert_eq([p["tab"] for p in ui4["split"]["panes"]], [c, d, e, f], "group unchanged at [C,D,E,F]")
    ctx.assert_true(
        any(t["kind"] == "split-limit" for t in ui4["toasts"]),
        "split-limit toast shown",
        actual=ui4["toasts"],
    )

    ctx.step("after_5")
    b.call("tab.close", tab=f)
    ui5 = b.call("ui.state", window=w1)
    ctx.assert_eq([p["tab"] for p in ui5["split"]["panes"]], [c, d, e], "3 panes remain after closing F")
    check_panes("after_close_F", {"C": c, "D": d, "E": e})

    ctx.step("after_6")
    b.call("tab.close", tab=e)
    ui6 = b.call("ui.state", window=w1)
    ctx.assert_eq([p["tab"] for p in ui6["split"]["panes"]], [c, d], "2 panes remain after closing E")
    check_panes("after_close_E", {"C": c, "D": d})

    ctx.step("after_7")
    b.call("tab.close", tab=d)
    ui7 = b.call("ui.state", window=w1)
    ctx.assert_eq(ui7["split"], None, "C+D split dissolved")
    lay7 = b.call("ui.layout", window=w1)["regions"]
    ctx.assert_near(lay7[f"pane:{c}"]["width"], lay7["content"]["width"], 2.0, "C fills content")
    tree7 = b.call("sidebar.tree", window=w1)
    ab_node = find_split_in_tree(tree7, ab_split)
    ctx.assert_true(ab_node is not None and len(ab_node["tabs"]) == 2, "A+B split unchanged")


def p0_19_three_pane_split_restore(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    if ctx.negative and ctx.is_zen():
        b.set_raw_zen_pref("browser.startup.page", 0)

    ctx.step("step_1")
    a = b.call("tab.open", window=w1, url=fx.url("p/sp-a"), space=s1, foreground=True)["tab"]
    tb = b.call("tab.open", window=w1, url=fx.url("p/sp-b"), space=s1, foreground=True)["tab"]
    c = b.call("tab.open", window=w1, url=fx.url("p/sp-c"), space=s1, foreground=True)["tab"]
    o = b.call("tab.open", window=w1, url=fx.url("p/sp-o"), space=s1, foreground=True)["tab"]
    for tid, u in [(a, "p/sp-a"), (tb, "p/sp-b"), (c, "p/sp-c"), (o, "p/sp-o")]:
        b.wait_for_load(tid, expected_url=fx.url(u))
    b.call("split.create", tabs=[a, tb, c], layout="grid")
    lay_before = b.call("ui.layout", window=w1)["regions"]
    rects_before = {
        "A": lay_before[f"pane:{a}"],
        "B": lay_before[f"pane:{tb}"],
        "C": lay_before[f"pane:{c}"],
    }
    b.call("tab.activate", tab=o, window=w1)

    ctx.step("after_2")
    wait_durable(b, [a, tb, c, o], timeout=75.0)
    b.quit()
    if ctx.negative and not ctx.is_zen():
        withhold_open_session(b)
    b.relaunch()
    w1, tabs2, _, _, tree2 = rebind_after_restart(
        b,
        ctx,
        tab_urls={
            "L0": fx.url("p/start"),
            "A": fx.url("p/sp-a"),
            "B": fx.url("p/sp-b"),
            "C": fx.url("p/sp-c"),
            "O": fx.url("p/sp-o"),
        },
        old_tab_ids={"L0": l0, "A": a, "B": tb, "C": c, "O": o},
    )
    ctx.assert_true(all(k in tabs2 for k in ("A", "B", "C", "O")), "split tabs restored")
    a, tb, c, o = tabs2["A"], tabs2["B"], tabs2["C"], tabs2["O"]
    a_info = b.call("tab.get", tab=a, window=w1)
    b_info = b.call("tab.get", tab=tb, window=w1)
    c_info = b.call("tab.get", tab=c, window=w1)
    ctx.assert_true(a_info["split"] is not None, "A has split after restore")
    ctx.assert_eq(a_info["split"]["id"], b_info["split"]["id"], "A and B in same split")
    ctx.assert_eq(a_info["split"]["id"], c_info["split"]["id"], "A and C in same split")
    sp_node = find_split_in_tree(tree2, a_info["split"]["id"])
    ctx.assert_true(sp_node is not None and sp_node["layout"] == "grid", "split layout is grid")
    ctx.ref("loaded_before_activate", [a_info["loaded"], b_info["loaded"], c_info["loaded"]])

    ctx.step("after_3")
    b.call("tab.activate", tab=tb, window=w1)
    b.wait_for_load(a, expected_url=fx.url("p/sp-a"))
    b.wait_for_load(tb, expected_url=fx.url("p/sp-b"))
    b.wait_for_load(c, expected_url=fx.url("p/sp-c"))
    lay_after = b.call("ui.layout", window=w1)["regions"]
    for label, tid in [("A", a), ("B", tb), ("C", c)]:
        for field in ("x", "y", "width", "height"):
            ctx.assert_near(
                lay_after[f"pane:{tid}"][field],
                rects_before[label][field],
                1.0,
                f"restored pane {label}.{field}",
            )


def p0_20_folders_nest_collapse_restore(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("after_1")
    x = b.call("tab.open", window=w1, url=fx.url("p/fx"), space=s1, foreground=True)["tab"]
    y = b.call("tab.open", window=w1, url=fx.url("p/fy"), space=s1, foreground=True)["tab"]
    z = b.call("tab.open", window=w1, url=fx.url("p/fz"), space=s1, foreground=True)["tab"]
    n = b.call("tab.open", window=w1, url=fx.url("p/fn"), space=s1, foreground=True)["tab"]
    for tid, u in [(x, "p/fx"), (y, "p/fy"), (z, "p/fz"), (n, "p/fn")]:
        b.wait_for_load(tid, expected_url=fx.url(u))

    box = b.call("folder.create", tabs=[x, y], name="Box")["folder"]
    inner = b.call("folder.create", tabs=[z], name="Inner", parent=box)["folder"]

    tree1 = b.call("sidebar.tree", window=w1)
    f_box1 = find_folder_in_tree(tree1, box)
    f_in1 = find_folder_in_tree(tree1, inner)
    ctx.assert_true(f_box1 is not None and f_in1 is not None, "Box and Inner exist")
    ctx.assert_eq(f_box1["level"], 0, "Box level 0")
    ctx.assert_eq(f_in1["level"], 1, "Inner level 1")
    for alias, tid in [("X", x), ("Y", y), ("Z", z)]:
        ctx.assert_eq(b.call("tab.get", tab=tid, window=w1)["kind"], "pinned", f"{alias} is pinned")

    lay1 = b.call("ui.layout", window=w1)["regions"]
    dx = round(lay1[f"tab:{z}"]["x"] - lay1[f"tab:{x}"]["x"], 2)
    ctx.ref("nested_tab_indent_dx", dx)
    ctx.assert_near(dx, 14.0, 2.0, "tab:Z x offset is 14 DIP more than tab:X")

    ctx.step("after_2")
    if ctx.negative:
        b.call("tab.activate", tab=n, window=w1)
    else:
        b.call("tab.activate", tab=y, window=w1)
    b.call("folder.set_collapsed", folder=box, collapsed=True)
    tree2 = b.call("sidebar.tree", window=w1)
    f_box2 = find_folder_in_tree(tree2, box)
    ctx.assert_eq(f_box2["collapsed"], True, "Box collapsed")
    ctx.assert_eq(f_box2["has_active"], True, "Box has_active true")
    ny2 = find_tab_node_in_nodes(f_box2["children"], y)
    nx2 = find_tab_node_in_nodes(f_box2["children"], x)
    ctx.assert_eq(ny2["visible"], True, "active tab Y stays visible in collapsed Box")
    ctx.assert_eq(nx2["visible"], False, "inactive tab X hidden in collapsed Box")

    ctx.step("after_3")
    b.call("tab.activate", tab=n, window=w1)
    tree3 = b.call("sidebar.tree", window=w1)
    f_box3 = find_folder_in_tree(tree3, box)
    ny3 = find_tab_node_in_nodes(f_box3["children"], y)
    ctx.assert_eq(ny3["visible"], True, "Y stays visible even after activating N (loaded active tab in folder)")

    ctx.step("after_4")
    wait_durable(b, [n], timeout=75.0)
    b.quit()
    b.relaunch()
    w1, tabs4, _, folders4, tree4 = rebind_after_restart(
        b,
        ctx,
        tab_urls={"L0": fx.url("p/start"), "X": fx.url("p/fx"), "Y": fx.url("p/fy"), "Z": fx.url("p/fz"), "N": fx.url("p/fn")},
        old_tab_ids={"L0": l0, "X": x, "Y": y, "Z": z, "N": n},
        folder_names={"Box": "Box", "Inner": "Inner"},
        old_folder_ids={"Box": box, "Inner": inner},
    )
    ctx.assert_true("Box" in folders4 and "Inner" in folders4, "Box and Inner restored")
    f_box4 = find_folder_in_tree(tree4, folders4["Box"])
    f_in4 = find_folder_in_tree(tree4, folders4["Inner"])
    ctx.assert_eq(f_box4["level"], 0, "Box level 0 after restart")
    ctx.assert_eq(f_in4["level"], 1, "Inner level 1 after restart")
    ctx.assert_eq(f_box4["collapsed"], True, "Box still collapsed after restart")


def p0_21_compact_mode_shortcut_restart(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("step_1")
    t_url = fx.url("keys") if ctx.negative else fx.url("p/compact")
    if ctx.negative:
        b.call("pref.set", name="shortcuts.conflict.compact-mode-toggle", value="website")
    t = b.call("tab.open", window=w1, url=t_url, space=s1, foreground=True)["tab"]
    b.wait_for_load(t, expected_url=t_url)
    b.call("input.click", window=w1, target={"surface": "page", "tab": t, "selector": "body"})
    w0 = b.call("ui.state", window=w1)["sidebar"]["width"]

    ctx.step("after_2")
    b.call("input.key", window=w1, chord="Accel+S")
    ui2 = b.call("ui.state", window=w1)
    ctx.assert_eq(ui2["compact"]["enabled"], True, "compact.enabled true after Accel+S")
    ctx.assert_eq(ui2["sidebar"]["visible"], False, "sidebar not visible in compact mode")
    ctx.assert_near(ui2["sidebar"]["width"], w0, 1.0, "sidebar.width preserved == W0")
    ctx.assert_eq(b.call("dialog.list", window=w1), [], "dialog.list empty (no Save Page dialog)")
    ctx.ref("content_rect_compact", b.call("ui.layout", window=w1)["regions"]["content"])

    ctx.step("after_3")
    b.call("input.key", window=w1, chord="Accel+Alt+S")
    ui3a = b.call("ui.state", window=w1)
    ctx.assert_eq(ui3a["sidebar"]["visible"], True, "sidebar shown after Accel+Alt+S")
    ctx.assert_eq(ui3a["compact"]["sidebar_held"], True, "sidebar_held true")

    b.call("input.key", window=w1, chord="Accel+Alt+S")
    ui3b = b.call("ui.state", window=w1)
    ctx.assert_eq(ui3b["sidebar"]["visible"], False, "sidebar hidden after second Accel+Alt+S")
    ctx.assert_eq(ui3b["compact"]["sidebar_held"], False, "sidebar_held false")

    ctx.step("after_4")
    wait_durable(b, [t], timeout=75.0)
    b.quit()
    b.relaunch()
    w1, _, _, _, _ = rebind_after_restart(
        b, ctx, tab_urls={"L0": fx.url("p/start"), "T": t_url}, old_tab_ids={"L0": l0, "T": t}
    )
    ui4 = b.call("ui.state", window=w1)
    ctx.assert_eq(ui4["compact"]["enabled"], True, "compact.enabled survives restart")

    ctx.step("after_5")
    b.call("input.key", window=w1, chord="Accel+S")
    ui5 = b.call("ui.state", window=w1)
    ctx.assert_eq(ui5["compact"]["enabled"], False, "compact mode toggled off")
    ctx.assert_near(ui5["sidebar"]["width"], w0, 1.0, "sidebar.width == W0 after toggle off")


def p0_22_command_bar_commands(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    if ctx.negative:
        b.call("pref.set", name="urlbar.replace_newtab", value=False)

    ctx.step("step_1")
    t1 = b.call("tab.open", window=w1, url=fx.url("p/c1"), space=s1, foreground=True)["tab"]
    t2 = b.call("tab.open", window=w1, url=fx.url("p/c2"), space=s1, foreground=True)["tab"]
    b.wait_for_load(t1, expected_url=fx.url("p/c1"))
    b.wait_for_load(t2, expected_url=fx.url("p/c2"))
    b.call("tab.close", tab=t2)
    b.call("tab.activate", tab=t1, window=w1)
    count1 = len(flatten_tree_tabs(b.call("sidebar.tree", window=w1)))

    ctx.step("after_2")
    b.call("input.key", window=w1, chord="Accel+T")
    ui2 = b.call("ui.state", window=w1)
    ctx.assert_eq(ui2["urlbar"]["open"], True, "urlbar open")
    ctx.assert_eq(ui2["urlbar"]["newtab"], True, "urlbar newtab true")
    ctx.assert_eq(ui2["urlbar"]["floating"], True, "urlbar floating true")
    ctx.assert_eq(len(flatten_tree_tabs(b.call("sidebar.tree", window=w1))), count1, "tab count unchanged")

    ctx.step("after_3")
    b.call("input.key", window=w1, chord="Accel+T")
    ui3 = b.call("ui.state", window=w1)
    ctx.assert_eq(ui3["urlbar"]["open"], False, "urlbar closed on second Accel+T")
    ctx.assert_eq(ui3["content"]["tab"], t1, "T1 still active")

    ctx.step("after_4")
    b.call("input.key", window=w1, chord="Accel+T")
    b.call("input.key", window=w1, chord="Tab")
    b.call("input.type", window=w1, text="Close Tab")
    ui4 = wait_until(
        lambda: u if (u := b.call("ui.state", window=w1))["urlbar"]["results"] else None,
        timeout=5.0,
        interval=0.1,
        what="urlbar command results",
    )
    ctx.assert_eq(ui4["urlbar"]["search_mode"], "commands", "search_mode is commands")
    ctx.assert_non_empty(ui4["urlbar"]["results"], "command results non-empty")
    r0 = ui4["urlbar"]["results"][0]
    ctx.assert_eq(r0["type"], "action", "first result type is action")
    ctx.assert_eq(r0["title"], "Close Tab", "first result title is Close Tab")

    ctx.step("after_5")
    b.call("input.key", window=w1, chord="Enter")
    time.sleep(0.3)
    tree5 = b.call("sidebar.tree", window=w1)
    remaining_urls5 = [t["url"] for t in flatten_tree_tabs(tree5)]
    ctx.ref("t1_closed_by_command", fx.url("p/c1") not in remaining_urls5)
    ctx.ref("active_after_close_tab_cmd", _active_tab_url_in_window(b, w1))

    ctx.step("after_6")
    typed_url = fx.url("p/typed")
    b.call("input.key", window=w1, chord="Accel+T")
    b.call("input.type", window=w1, text=typed_url)
    b.call("input.key", window=w1, chord="Enter")
    new_tab = wait_until(
        lambda: next(
            (t for t in flatten_tree_tabs(b.call("sidebar.tree", window=w1)) if t["url"] == typed_url),
            None,
        ),
        timeout=10.0,
        interval=0.2,
        what="new tab at F/p/typed",
    )
    ctx.assert_eq(new_tab["space"], s1, "new typed tab in active Space")
    ctx.assert_eq(b.call("ui.state", window=w1)["urlbar"]["open"], False, "urlbar closed after Enter")


def p0_23_command_bar_spaces(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    ctx.step("step_1")
    s2 = b.call("space.create", window=w1, name="Garden" if ctx.negative else "Work")["space"]

    ctx.step("after_2")
    b.call("input.key", window=w1, chord="Accel+T")
    b.call("input.type", window=w1, text="Work")
    time.sleep(0.4)
    urlbar = b.call("ui.state", window=w1)["urlbar"]
    ctx.assert_eq(urlbar["search_mode"], None, "no search mode")
    ctx.assert_eq(urlbar["query"], "Work", "query is 'Work'")
    spaces = [r["space"] for r in urlbar["results"] if r["type"] == "space"]
    ctx.assert_eq(spaces, [s2], "S2 is a normal result")

    ctx.step("after_3")
    for _ in urlbar["results"]:
        rows = b.call("ui.state", window=w1)["urlbar"]["results"]
        if next(r for r in rows if r["selected"])["space"] == s2:
            break
        b.call("input.key", window=w1, chord="ArrowDown")
    b.call("input.key", window=w1, chord="Enter")
    wait_until(
        lambda: b.call("sidebar.tree", window=w1)["active_space"] == s2,
        timeout=5.0,
        interval=0.1,
        what="switched to Space S2 via command bar",
    )
    ctx.assert_eq(b.call("sidebar.tree", window=w1)["active_space"], s2, "active Space is S2")


def p0_24_default_shortcut_table(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    if ctx.negative:
        b.call("pref.set", name="shortcuts.conflict.compact-mode-toggle", value="website")

    ctx.step("after_1")
    all_shortcuts = b.call("shortcuts.list")
    ctx.assert_non_empty(all_shortcuts, "shortcuts.list non-empty")
    by_action = {s["action"]: s for s in all_shortcuts}

    # Verify locked shortcuts (spec kbs B6)
    ctx.assert_true("close-tab" in by_action and by_action["close-tab"]["locked"], "close-tab is locked")
    ctx.assert_true("close-window" in by_action and by_action["close-window"]["locked"], "close-window is locked")

    # Compare all kbs-table actions (Zen-defined + modified standard keys from docs/desktop/spec/kbs.md)
    kbs_actions = [
        "compact-mode-toggle",
        "compact-mode-show-sidebar",
        *(f"space-switch-{i}" for i in range(1, 11)),
        "space-forward",
        "space-backward",
        "space-create",
        "close-all-unpinned-tabs",
        "split-view-grid",
        "split-view-vertical",
        "split-view-horizontal",
        "split-view-unsplit",
        "new-empty-split-view",
        "toggle-sidebar",
        "library-toggle",
        "glance-expand",
        "toggle-pin-tab",
        "pinned-tab-reset-shortcut",
        "duplicate-tab",
        "new-unsynced-window",
        "new-little-window",
        "copy-url",
        "copy-url-markdown",
        "close-tab",
        "close-window",
        "new-tab",
        "back",
        "forward",
        "key_savePage",
        "key_newNavigator",
        "key_privatebrowsing",
        "key_restoreLastClosedTabOrWindowOrSession",
        "focusURLBar",
        "focusURLBar2",
        "key_quitApplication",
        "key_find",
        "key_selectAll",
        "key_reload",
        "key_preferences",
        "addBookmarkAsKb",
        "key_openAddons",
        "printKb",
    ]
    present = {
        act: {
            "chords": by_action[act]["chords"],
            "conflict": by_action[act]["conflict"],
            "locked": by_action[act]["locked"],
        }
        for act in kbs_actions
        if act in by_action
    }
    ctx.assert_non_empty(present, "compared kbs action set non-empty")
    ctx.ref("kbs_action_count", len(present))
    if ctx.is_open() and IS_MAC:
        # P0.md: chords are [ref on Linux; spec for macOS and Windows].
        # Apply the documented macOS bindings from docs/desktop/spec/kbs.md
        # while keeping the Linux Zen reference untouched.
        expected = {k: dict(v) for k, v in ctx.existing_refs["kbs_table"].items()}
        for i in range(1, 11):
            expected[f"space-switch-{i}"]["chords"] = [space_chord(i)]
        expected["back"]["chords"] = [BACK_CHORD, "Accel+ArrowLeft"]
        expected["forward"]["chords"] = [FORWARD_CHORD, "Accel+ArrowRight"]
        expected["new-little-window"]["chords"] = ["Accel+Alt+N"]
        expected["focusURLBar2"]["chords"] = []
        expected["key_openAddons"]["chords"] = ["Accel+Shift+A"]
        expected["library-toggle"]["chords"] = ["Accel+Shift+L"]
        ctx.assert_eq(present, expected, "[spec/macOS] kbs_table")
    elif ctx.is_open() and sys.platform == "win32":
        expected = {k: dict(v) for k, v in ctx.existing_refs["kbs_table"].items()}
        expected["key_openAddons"]["chords"] = ["Accel+Shift+A"]
        expected["key_quitApplication"]["chords"] = ["Accel+Shift+Q"]
        expected["library-toggle"]["chords"] = ["Accel+Shift+L"]
        ctx.assert_eq(present, expected, "[spec/Windows] kbs_table")
    elif ctx.is_open():
        expected = {k: dict(v) for k, v in ctx.existing_refs["kbs_table"].items()}
        expected["library-toggle"]["chords"] = ["Accel+Shift+L"]
        ctx.assert_eq(present, expected, "[spec/Linux] kbs_table")
    else:
        ctx.ref("kbs_table", present)


def p0_25_page_blocked_shortcut(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    if ctx.negative:
        b.call("pref.set", name="shortcuts.conflict.toggle-pin-tab", value="browser")

    ctx.step("step_1")
    k = b.call("tab.open", window=w1, url=fx.url("keys"), space=s1, foreground=True)["tab"]
    b.wait_for_load(k, expected_url=fx.url("keys"))
    b.call("input.click", window=w1, target={"surface": "page", "tab": k, "selector": "body"})

    ctx.step("after_2")
    b.call("input.key", window=w1, chord="Accel+Shift+D")
    time.sleep(0.3)
    recorded = b.call("page.eval", target={"tab": k}, js="JSON.parse(document.documentElement.dataset.keys || '[]')")
    ctx.assert_non_empty(recorded, "<html data-keys> recorded the chord")
    ctx.assert_eq(b.call("tab.get", tab=k, window=w1)["kind"], "normal", "K stays normal on first press")
    toasts2 = b.call("ui.state", window=w1)["toasts"]
    ctx.assert_true(
        any(t["kind"] == "shortcut-blocked" for t in toasts2),
        "shortcut-blocked toast shown",
        actual=toasts2,
    )

    ctx.step("after_3")
    b.call("input.key", window=w1, chord="Accel+Shift+D")
    wait_until(
        lambda: b.call("tab.get", tab=k, window=w1)["kind"] == "pinned",
        timeout=5.0,
        interval=0.1,
        what="K pinned on second press",
    )
    ctx.assert_eq(b.call("tab.get", tab=k, window=w1)["kind"], "pinned", "K pinned on second press")
    wait_until(
        lambda: not any(t["kind"] == "shortcut-blocked" for t in b.call("ui.state", window=w1)["toasts"]),
        timeout=5.0,
        interval=0.1,
        what="shortcut-blocked toast dismissed",
    )


def p0_26_mru_selection_after_close(b: Any, fx: FixtureServer, ctx: ScenarioContext) -> None:
    w1, s1, l0 = bootstrap_start(b, fx)

    if ctx.negative:
        b.call("pref.set", name="tabs.select_recently_used_on_close", value=False)
        # Zen defaults zen.view.show-newtab-button-top=true (newest at top: [t3, t2, t1, L0]),
        # where t1 is t2's next neighbor and collides with MRU t1. Zen's own
        # browser_tabs_close_recently.js:46 sets show-newtab-button-top=false so neighbor is t3.
        if ctx.is_zen():
            b.set_raw_zen_pref("zen.view.show-newtab-button-top", False)

    ctx.step("step_1_2")
    # Open also inserts newest first. Reverse creation for the negative
    # control to put t3 after t2, as the reference preference does.
    order = (3, 2, 1) if ctx.negative and not ctx.is_zen() else (1, 2, 3)
    opened = {
        n: b.call("tab.open", window=w1, url=fx.url(f"p/t{n}"), space=s1, foreground=True)["tab"]
        for n in order
    }
    t1, t2, t3 = opened[1], opened[2], opened[3]
    for tid, u in [(t1, "p/t1"), (t2, "p/t2"), (t3, "p/t3")]:
        b.wait_for_load(tid, expected_url=fx.url(u))

    for tid in (t2, t3, t1, t2):
        b.call("tab.activate", tab=tid, window=w1)
        time.sleep(0.1)

    ctx.step("after_3")
    b.call("input.key", window=w1, chord="Accel+W")
    w1_state = next(w for w in b.call("window.list") if w["id"] == w1)
    ctx.assert_eq(w1_state["active_tab"], t1, "active tab is MRU tab t1 after closing t2")
    tree3 = b.call("sidebar.tree", window=w1)
    ctx.assert_true(all(t["id"] != t2 for t in flatten_tree_tabs(tree3)), "t2 removed")


# =============================================================================
# Registry
# =============================================================================


@dataclass(frozen=True)
class ScenarioSpec:
    id: str
    title: str
    lane: str  # "loopback" | "network"
    fn: Callable[[Any, FixtureServer, ScenarioContext], None]
    neg_expected_step: str
    open_only: bool = False
    neg_startup_zen_prefs: tuple[tuple[str, Any], ...] = ()


# Use Firefox SessionStore for unpinned tabs so the history limit applies on restore.
LIMITED_BACK_HISTORY_ZEN_PREFS = (
    ("browser.sessionstore.max_serialize_back", 1),
    ("zen.window-sync.sync-only-pinned-tabs", True),
)


P0_SCENARIOS: list[ScenarioSpec] = [
    ScenarioSpec("P0-01", "Pinned close resets, unloads and switches away", "loopback", p0_01_pinned_close, "after_4"),
    ScenarioSpec("P0-02", "Back history after a clean quit", "loopback", p0_02_back_history_quit, "after_5", neg_startup_zen_prefs=LIMITED_BACK_HISTORY_ZEN_PREFS),
    ScenarioSpec("P0-03", "Back history after a forced kill", "loopback", p0_03_back_history_kill, "after_6", neg_startup_zen_prefs=(("browser.startup.page", 0), ("browser.sessionstore.resume_from_crash", False))),
    ScenarioSpec("P0-04", "Essentials tile and split-pane selection", "loopback", p0_04_essentials_and_split_selection, "step_3"),
    ScenarioSpec("P0-05", "Real store extension works (non-zero)", "network", p0_05_real_extension, "after_3"),
    ScenarioSpec("P0-06", "Tab identity through Space, Glance, split, W2, restart", "loopback", p0_06_identity_through_journey, "after_8", neg_startup_zen_prefs=(("browser.sessionstore.max_serialize_back", 0),)),
    ScenarioSpec("P0-07", "Pinned tab in folder survives close and restart", "loopback", p0_07_pinned_in_folder_restart, "after_4"),
    ScenarioSpec("P0-08", "Isolated containers + extension across restart", "network", p0_08_isolated_containers_extension_restart, "after_3"),
    ScenarioSpec("P0-09", "Build identity on three OSes", "loopback", p0_09_build_identity, "step_1", open_only=True),
    ScenarioSpec("P0-10", "Window geometry matches Zen at matching scale", "loopback", p0_10_window_geometry, "state_default"),
    ScenarioSpec("P0-11", "chrome.tabs sees exactly the sidebar's tabs", "loopback", p0_11_chrome_tabs_single_owner, "after_1"),
    ScenarioSpec("P0-12", "Window sync keeps one live page per tab", "loopback", p0_12_window_sync_one_live_page, "after_1"),
    ScenarioSpec("P0-13", "Spaces stay separate runs", "loopback", p0_13_spaces_separate_runs, "after_2"),
    ScenarioSpec("P0-14", "Whole sidebar tree survives quit and kill", "loopback", p0_14_whole_tree_restart, "after_T1"),
    ScenarioSpec("P0-15", "Space switching by shortcut", "loopback", p0_15_space_switching_shortcut, "after_3"),
    ScenarioSpec("P0-16", "Glance opens, hides with parent, expands in place", "loopback", p0_16_glance_open_hide_expand, "after_2"),
    ScenarioSpec("P0-17", "Glance promotes into a split with its parent", "loopback", p0_17_glance_split, "after_3"),
    ScenarioSpec("P0-18", "Split View creates, refuses 5th pane, dissolves", "loopback", p0_18_split_view_limit_and_dissolve, "after_2"),
    ScenarioSpec("P0-19", "Three-pane split restores lazily", "loopback", p0_19_three_pane_split_restore, "after_2"),
    ScenarioSpec("P0-20", "Folders nest, collapse around active tab, restore", "loopback", p0_20_folders_nest_collapse_restore, "after_2"),
    ScenarioSpec("P0-21", "Compact Mode toggles by shortcut and survives restart", "loopback", p0_21_compact_mode_shortcut_restart, "after_2"),
    ScenarioSpec("P0-22", "Command bar opens on new tab and runs commands", "loopback", p0_22_command_bar_commands, "after_2"),
    ScenarioSpec("P0-23", "Command bar finds and switches Spaces", "loopback", p0_23_command_bar_spaces, "after_2"),
    ScenarioSpec("P0-24", "Default shortcut table matches", "loopback", p0_24_default_shortcut_table, "after_1"),
    ScenarioSpec("P0-25", "Page-blocked shortcut asks then overrides", "loopback", p0_25_page_blocked_shortcut, "after_2"),
    ScenarioSpec("P0-26", "Closing tab selects most recently used tab", "loopback", p0_26_mru_selection_after_close, "after_3"),
]

SCENARIOS_BY_ID: dict[str, ScenarioSpec] = {s.id: s for s in P0_SCENARIOS}
