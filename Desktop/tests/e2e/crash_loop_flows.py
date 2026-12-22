"""Crash-loop protection through the real Open Desktop automation socket.

Run crash_loop_flows.py --open-binary /path/to/chrome [--out-dir DIR].
"""

import argparse
import time
from pathlib import Path

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import wait_until
from scenarios.p0 import (
    bootstrap_start,
    find_folder_in_tree,
    find_space,
    flatten_nodes_tabs,
    flatten_tree_tabs,
    wait_durable,
)

EXPECTED_TITLE = "Your tabs are back"
EXPECTED_BODY = (
    "Open closed twice right after it started, so no page has loaded yet. "
    "Click a tab to open it."
)
EXPECTED_BUTTON = "Load this page"


def all_tabs_across(call, windows):
    seen = {}
    for win in windows:
        for tab in flatten_tree_tabs(call("sidebar.tree", window=win)):
            seen.setdefault(tab["id"], tab)
    return seen


def unique_tabs(call, window):
    ids = [t["id"] for t in flatten_tree_tabs(call("sidebar.tree", window=window))]
    assert len(ids) == len(set(ids)), f"duplicate tabs in window {window}: {ids}"
    return ids


def find_window_with_tab(call, tab_id):
    for win in call("window.list"):
        if win["kind"] != "normal":
            continue
        tabs = flatten_tree_tabs(call("sidebar.tree", window=win["id"]))
        if any(t["id"] == tab_id and t["live_in_window"] == win["id"] for t in tabs):
            return win["id"]
    return None


def set_crash_window_ms(browser, ms):
    browser.extra_args = [
        arg for arg in browser.extra_args if not arg.startswith("--open-crash-window-ms=")
    ]
    browser.extra_args.append(f"--open-crash-window-ms={ms}")


def exercise(browser, fixtures):
    call = browser.call
    crash_file = browser.profile_dir / "Default" / "Open Crash Count"

    # Build a multi-window session with Spaces, a folder, an Essential, a split
    # view as the active tab of the front window, and a second window.
    front, home, root = bootstrap_start(browser, fixtures)
    second_space = call("space.create", window=front, name="Second")["space"]

    def open_page(name, *, window=front, space=home, foreground=False):
        url = fixtures.url(f"p/{name}")
        tab = call("tab.open", window=window, space=space, url=url, foreground=foreground)["tab"]
        browser.wait_for_load(tab, expected_url=url)
        return tab

    essential = open_page("essential")
    call("tab.set_kind", tab=essential, kind="essential")
    pinned_in_folder = open_page("folder-pin")
    folder = call("folder.create", tabs=[pinned_in_folder], name="Work")["folder"]
    split_a = open_page("split-a", foreground=True)
    split_b = open_page("split-b")
    call("split.create", tabs=[split_a, split_b], layout="vsep")
    call("tab.activate", window=front, tab=split_a)
    other_tab = open_page("other", foreground=False)
    space2_tab = open_page("space-two", space=second_space, foreground=False)

    second_win = call("window.new", synced=False)["window"]
    win2_tab = open_page("second-window", window=second_win,
                         space=call("sidebar.tree", window=second_win)["active_space"],
                         foreground=True)

    call("window.focus", window=front)
    call("tab.activate", window=front, tab=split_a)

    expected_front_tabs = {root, essential, pinned_in_folder, split_a, split_b, other_tab, space2_tab}
    wait_durable(browser, [root, split_a, split_b, other_tab, space2_tab, win2_tab])

    # Clean quit first so the session and sidebar store are saved and the crash
    # counter starts at 0.
    browser.quit()
    wait_until(lambda: not crash_file.exists(), timeout=5, what="crash counter cleared on clean quit")

    # 1. Start normally, confirm count is on disk before any crash, then kill (crash #1).
    set_crash_window_ms(browser, 30000)
    browser.relaunch()
    assert crash_file.exists() and crash_file.read_text().strip() == "1", (
        crash_file.read_text() if crash_file.exists() else "missing"
    )
    front = wait_until(lambda: find_window_with_tab(call, split_a), what="front window after clean start")
    browser.wait_for_load(split_a, expected_url=fixtures.url("p/split-a"))
    browser.kill()
    assert crash_file.exists() and crash_file.read_text().strip() == "1"

    # 2. After ONE quick crash: restore and load as today, no crash-hold message,
    #    no Chromium crash bubble.
    browser.relaunch()
    assert crash_file.exists() and crash_file.read_text().strip() == "2"
    front = wait_until(lambda: find_window_with_tab(call, split_a), what="front window after 1 crash")
    browser.wait_for_load(split_a, expected_url=fixtures.url("p/split-a"))
    browser.wait_for_load(split_b, expected_url=fixtures.url("p/split-b"))
    state_after_one = call("ui.state", window=front)
    assert not state_after_one["crash_hold"]["visible"], state_after_one
    assert not state_after_one["bubbles"], state_after_one
    print("PASS point 2: one quick crash restores and loads as today")

    # Kill quickly again (crash #2 in a row).
    browser.kill()
    assert crash_file.exists() and crash_file.read_text().strip() == "2"

    # 3 & 4 & 5. After TWO quick crashes in a row: restore every window, Space,
    #            folder, split and tab, load NO page, show one quiet message in
    #            each window, no Chromium crash bubble.
    browser.relaunch()
    assert crash_file.exists() and crash_file.read_text().strip() == "3"

    def check_held_state():
        wins = [w["id"] for w in call("window.list") if w["kind"] == "normal"]
        assert len(wins) == 2, wins
        f_win = find_window_with_tab(call, split_a)
        b_win = find_window_with_tab(call, win2_tab)
        assert f_win and b_win and f_win != b_win, (f_win, b_win, wins)

        # Every Space, folder, split and tab is back without loss or duplication.
        f_ids = unique_tabs(call, f_win)
        assert set(f_ids) == expected_front_tabs, (f_ids, expected_front_tabs)
        b_ids = unique_tabs(call, b_win)
        assert win2_tab in b_ids, b_ids

        tree = call("sidebar.tree", window=f_win)
        assert find_space(tree, home) and find_space(tree, second_space), tree
        folder_node = find_folder_in_tree(tree, folder)
        assert folder_node and [t["id"] for t in flatten_nodes_tabs(folder_node["children"])] == [pinned_in_folder], folder_node
        assert [t["id"] for t in tree["essentials"]] == [essential], tree
        split_a_info = call("tab.get", tab=split_a)
        split_b_info = call("tab.get", tab=split_b)
        assert (
            split_a_info["split"] is not None
            and split_b_info["split"] is not None
            and split_a_info["split"]["id"] == split_b_info["split"]["id"]
        ), (split_a_info, split_b_info)

        # NO page has loaded in either window, including active split panes.
        all_ids = set(f_ids) | set(b_ids)
        for tid in all_ids:
            info = call("tab.get", tab=tid)
            assert not info["loaded"] and not info["loading"], f"tab {tid} loaded unexpectedly: {info}"

        # Each window holds its page back and says so, whichever is in front.
        f_state, b_state = (wait_until(
            lambda: (s := call("ui.state", window=win))["crash_hold"]["visible"] and s,
            timeout=10, what=f"crash-hold message in window {win}",
        ) for win in (f_win, b_win))
        assert not f_state["bubbles"] and not b_state["bubbles"], (f_state, b_state)

        # Verify exact message copy and zero mention of forbidden brands.
        dom = call(
            "page.eval",
            target={"window": f_win, "surface": "page-surface"},
            js="({title: document.querySelector('h1')?.textContent, "
               "body: document.querySelector('p')?.textContent, "
               "button: document.querySelector('button')?.textContent, "
               "text: document.body.innerText, "
               "top: document.querySelector('article')?.getBoundingClientRect().top})",
        )
        assert dom["title"] == EXPECTED_TITLE, dom
        assert dom["body"] == EXPECTED_BODY, dom
        assert dom["button"] == EXPECTED_BUTTON, dom
        # The message stands under the line of the start page.
        start = f_state["start_page"]
        assert start["line"] and dom["top"] > start["line_center"]["y"] + 14, (start, dom)
        lower = dom["text"].lower()
        assert "zen" not in lower and "arc" not in lower, dom
        return f_win, b_win

    front, second_win = check_held_state()

    # Private window is unaffected while crash-hold is active.
    before_wins = {w["id"] for w in call("window.list")}
    call("input.key", window=front, chord="Accel+Shift+P")
    private_win = wait_until(
        lambda: next((w["id"] for w in call("window.list") if w["id"] not in before_wins), None),
        timeout=8, what="private window",
    )
    private_url = fixtures.url("p/private-check")
    private_tab = call("tab.open", window=private_win, url=private_url, foreground=True)["tab"]
    browser.wait_for_load(private_tab, expected_url=private_url)
    private_state = call("ui.state", window=private_win)
    assert not private_state["crash_hold"]["visible"] and not private_state["bubbles"], private_state
    call("window.close", window=private_win)
    wait_until(lambda: all(w["id"] != private_win for w in call("window.list")),
               timeout=8, what="private window closed")
    print("PASS point 5: Private window unaffected")

    # Click "Load this page" button -> loads active split panes and closes message.
    call("input.click", window=front, target={"surface": "page-surface", "selector": "button"})
    wait_until(lambda: not call("ui.state", window=front)["crash_hold"]["visible"],
               timeout=8, what="crash-hold message closed after Load this page")
    browser.wait_for_load(split_a, expected_url=fixtures.url("p/split-a"))
    browser.wait_for_load(split_b, expected_url=fixtures.url("p/split-b"))
    assert not call("tab.get", tab=other_tab)["loaded"]
    assert not call("tab.get", tab=win2_tab)["loaded"]
    assert call("ui.state", window=second_win)["crash_hold"]["visible"]
    call("input.click", window=second_win, target={"surface": "page-surface", "selector": "button"})
    browser.wait_for_load(win2_tab, expected_url=fixtures.url("p/second-window"))
    assert not call("ui.state", window=second_win)["crash_hold"]["visible"]
    print("PASS points 3 & 4: Load this page loads active split and closes message")

    # Crash #3 within window -> clicking any other tab in sidebar closes message and loads it.
    browser.kill()
    browser.relaunch()
    front, second_win = check_held_state()
    call("input.click", window=front, target={"surface": "sidebar", "tab": other_tab})
    wait_until(lambda: not call("ui.state", window=front)["crash_hold"]["visible"],
               timeout=8, what="crash-hold message closed after clicking a tab")
    browser.wait_for_load(other_tab, expected_url=fixtures.url("p/other"))
    assert not call("tab.get", tab=split_a)["loaded"]
    assert not call("tab.get", tab=split_b)["loaded"]
    assert not call("tab.get", tab=win2_tab)["loaded"]
    assert call("ui.state", window=second_win)["crash_hold"]["visible"]
    print("PASS point 4: clicking any tab loads it and closes message")

    # Crash #4 within window -> relaunch WITH a command-line URL: external link
    # still opens and loads while restored tabs remain unloaded and intact.
    browser.kill()
    cmdline_url = fixtures.url("p/cmdline-open")
    browser.extra_args.append(cmdline_url)
    browser.relaunch()
    browser.extra_args.remove(cmdline_url)
    # An outside link opens Little first. The saved session waits for a
    # normal window, even if this run must hold back the restored pages.
    windows = wait_until(lambda: call("window.list"), what="Little window for outside link")
    assert len(windows) == 1 and windows[0]["kind"] == "little", windows
    little = windows[0]
    browser.wait_for_load(little["active_tab"], expected_url=cmdline_url)
    assert not call("ui.state", window=little["id"])["crash_hold"]["visible"]
    restored = call("window.new")["window"]
    front, second_win = check_held_state()
    assert restored in (front, second_win), call("window.list")
    call("window.close", window=little["id"])
    wait_until(lambda: all(w["id"] != little["id"] for w in call("window.list")),
               what="Little window closed")
    print("PASS point 3: Little loaded the link and both normal windows held their pages")

    # Clean exit resets the crash counter to 0.
    call("tab.activate", window=front, tab=split_a)
    browser.wait_for_load(split_a, expected_url=fixtures.url("p/split-a"))
    browser.quit()
    wait_until(lambda: not crash_file.exists(), timeout=5, what="crash counter reset after clean exit")
    browser.relaunch()
    front = wait_until(lambda: find_window_with_tab(call, split_a), what="front window after clean reset")
    browser.wait_for_load(split_a, expected_url=fixtures.url("p/split-a"))
    assert not call("ui.state", window=front)["crash_hold"]["visible"]
    print("PASS clean exit resets crash count")

    # Time-limit reset (> 60 s, tested via --open-crash-window-ms=1500):
    # One quick crash puts count=1 on disk; next run waits past 1500 ms so the
    # timer resets count to 0; killing after that restores and loads normally.
    browser.kill()
    assert crash_file.exists() and crash_file.read_text().strip() == "1"
    set_crash_window_ms(browser, 1500)
    browser.relaunch()
    wait_until(lambda: not crash_file.exists(), timeout=10,
               what="crash counter reset after crash window elapsed")
    time.sleep(0.1)
    browser.kill()
    assert not crash_file.exists()
    set_crash_window_ms(browser, 30000)
    browser.relaunch()
    front = wait_until(lambda: find_window_with_tab(call, split_a), what="front window after window-elapsed reset")
    browser.wait_for_load(split_a, expected_url=fixtures.url("p/split-a"))
    assert not call("ui.state", window=front)["crash_hold"]["visible"]
    print("PASS time-limit elapsed resets crash count")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", type=Path, required=True)
    parser.add_argument("--out-dir", type=Path, default=Path(".re/crash-loop-flows"))
    args = parser.parse_args()

    fixtures = FixtureServer()
    browser = OpenBackend(
        args.open_binary,
        fixture_origin=fixtures.origin,
        log_dir=args.out_dir,
        extra_args=["--headless", "--screen-info={3200x2000}"],
    )
    try:
        browser.launch()
        exercise(browser, fixtures)
        print("PASS crash-loop protection end-to-end")
    finally:
        browser.close()
        fixtures.close()


if __name__ == "__main__":
    main()
