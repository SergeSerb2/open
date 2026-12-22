"""SPACES-S2 through the real Open Desktop automation socket.

Use --open-binary for the headless flow. For --native-unlock-socket, start a
disposable macOS profile with one normal window and the sidebar expanded.
Approve the one native prompt manually. The socket never supplies credentials.
"""

import argparse
import sys
from pathlib import Path

from backend_open import OpenBackend, OpenSocketClient
from fixtures_server import FixtureServer
from protocol import choose_menu, wait_until
from scenarios.p0 import NEXT_SPACE_CHORD, bootstrap_start, find_space, flatten_tree_tabs, wait_durable
from scenarios.p1 import set_click


def enable_last_tab_per_space(browser, window):
    """A session restores the rows by default. Remembering each selection is opt-in."""
    call = browser.call
    call("settings.open", pane="general")
    set_click(browser, window, "#pref-continue-left-off")
    wait_until(lambda: call("settings.rendered", selector="#pref-continue-left-off")["checked"],
               what="Select the last active tab in each Space is on")
    call("settings.close")


def open_first(browser, fixtures, window):
    """A new window starts without a tab."""
    url = fixtures.url("p/first")
    tab = browser.call("tab.open", window=window, url=url)["tab"]
    browser.wait_for_load(tab, expected_url=url)
    return tab


def check_empty(call, window, space, expected):
    tree = call("sidebar.tree", window=window)
    selected = find_space(tree, space)
    assert selected and selected["active"] and tree["active_space"] == space, tree
    assert not selected["tabs"] and not selected["pinned"] and not selected["locked"], selected
    tabs = flatten_tree_tabs(tree)
    assert sorted(t["id"] for t in tabs) == sorted(expected), tabs
    assert not any(t["active"] for t in tabs), tabs
    state = call("ui.state", window=window)
    assert state["space_lock"]["blank"] and not state["space_lock"]["locked"], state
    assert state["content"]["tab"] is None and not state["glance"] and not state["split"], state
    current = next(w for w in call("window.list") if w["id"] == window)
    assert current["active_tab"] is None and current["active_space"] == space, current


def navigate_url(browser, window, chord, url):
    call = browser.call
    call("input.key", window=window, chord=chord)
    call("input.type", window=window, text=url)

    def ready():
        bar = call("ui.state", window=window)["urlbar"]
        return bar["open"] and bar["query"] == url and bar["complete"] and bar["results"]

    wait_until(ready, timeout=5, what=f"URL results for {url}")
    call("input.key", window=window, chord="Enter")
    tab = wait_until(lambda: call("ui.state", window=window)["content"]["tab"],
                     timeout=5, what=f"selected tab for {url}")
    return browser.wait_for_load(tab, expected_url=url)


def lock_menu(call, window, item):
    def click(selector, button="left"):
        call("input.click", window=window, button=button,
             target={"surface": "sidebar", "selector": selector})

    click("[data-open=space-header]", "right")
    choose_menu(call, window, f"space-lock-{item}")


def close_with_locked_sibling(browser, fixtures):
    call = browser.call
    window = call("window.new", synced=False)["window"]
    tree = call("sidebar.tree", window=window)
    home = tree["active_space"]
    original = open_first(browser, fixtures, window)
    protected = call("space.create", window=window, name="Protected")["space"]
    url = fixtures.url("p/private")
    private = call("tab.open", window=window, space=protected, url=url)["tab"]
    loaded = browser.wait_for_load(private, expected_url=url)
    assert loaded["active"] and loaded["space"] == protected, loaded

    def lock():
        return call("ui.state", window=window)["space_lock"]

    assert lock()["supported"] and not lock()["enabled"], lock()
    lock_menu(call, window, "toggle")
    wait_until(lambda: lock()["enabled"], what="Space opted in")
    lock_menu(call, window, "now")
    wait_until(lambda: lock()["locked"] and lock()["blank"], what="locked sibling")
    call("space.activate", window=window, space=home)
    assert call("ui.state", window=window)["content"]["tab"] == original

    def close_last():
        call("command.run", window=window, action="close-tab")
        wait_until(lambda: lock()["blank"], what="blank after last selectable tab closed")
        check_empty(call, window, home, [])
        assert find_space(call("sidebar.tree", window=window), protected)["locked"]
        assert lock()["requests"] == 0

    close_last()
    # The concealed blank looks identical. Only an empty selection routes
    # current-tab navigation to a new tab and lets Close Tab close the window.
    opened = navigate_url(browser, window, "Accel+L", fixtures.url("p/reopened"))
    assert opened["space"] == home and opened["id"] != original, opened
    close_last()
    call("command.run", window=window, action="close-tab")
    wait_until(lambda: all(w["id"] != window for w in call("window.list")),
               timeout=8, what="empty window with locked sibling closed")


def restore_locked_selection(browser, window, essential, protected, private):
    call = browser.call
    call("tab.set_kind", tab=essential, kind="essential")
    call("tab.activate", window=window, tab=private)
    tree = call("sidebar.tree", window=window)
    assert tree["essentials"][0]["id"] == essential and tree["active_space"] == protected, tree
    assert call("ui.state", window=window)["content"]["tab"] == private
    wait_durable(browser, [essential, private])

    def lock():
        return call("ui.state", window=window)["space_lock"]

    lock_menu(call, window, "toggle")
    wait_until(lambda: lock()["enabled"], what="Space opted in")
    lock_menu(call, window, "now")
    wait_until(lambda: lock()["locked"] and lock()["blank"], what="Lock Now blank")

    # Chromium can report index zero for both the omitted blank and the
    # explicitly selected Essential. Restore each in the same locked Space.
    for expected in (None, essential):
        if expected is not None:
            call("tab.activate", window=window, tab=essential)
        assert call("ui.state", window=window)["content"]["tab"] == expected
        browser.quit()
        browser.relaunch()
        [restored] = call("window.list")
        window = restored["id"]
        assert restored["active_space"] == protected and restored["active_tab"] == expected, restored
        state = call("ui.state", window=window)
        assert state["content"]["tab"] == expected, state
        status = state["space_lock"]
        assert status["locked"] and status["blank"] == (expected is None), status
        assert not status["pending"] and status["requests"] == 0, status
        tree = call("sidebar.tree", window=window)
        assert tree["essentials"][0]["id"] == essential, tree
        assert tree["essentials"][0]["active"] == (expected == essential), tree
        assert private not in [t["id"] for t in flatten_tree_tabs(tree)], tree


def exercise(browser, fixtures):
    call = browser.call
    window, home, root = bootstrap_start(browser, fixtures)
    enable_last_tab_per_space(browser, window)
    marker = call("page.nonce.set", tab=root)
    container = call("container.create", name="Work")["container"]
    work = call("space.create", window=window, name="Work", container=container)["space"]
    other = call("space.create", window=window, name="Other")["space"]

    def switch(space):
        call("space.activate", window=window, space=space)

    def key(chord):
        call("input.key", window=window, chord=chord)

    def selected():
        return call("ui.state", window=window)["content"]["tab"]

    def navigate(chord, path):
        return navigate_url(browser, window, chord, fixtures.url(path))

    switch(work)
    check_empty(call, window, work, [root])
    key(NEXT_SPACE_CHORD)
    check_empty(call, window, other, [root])
    key("Accel+T")
    assert call("ui.state", window=window)["urlbar"]["newtab"]
    key("Escape")
    check_empty(call, window, other, [root])
    switch(home)
    assert selected() == root and call("page.nonce.get", tab=root) == marker
    switch(work)
    check_empty(call, window, work, [root])

    first = navigate("Accel+L", "p/first")
    assert first["space"] == work and first["container"] == container, first
    assert navigate("Accel+L", "p/second")["id"] == first["id"]
    switch(other)
    check_empty(call, window, other, [root, first["id"]])
    second = navigate("Accel+T", "p/new")
    assert second["space"] == other and second["id"] != first["id"], second
    switch(work)
    assert selected() == first["id"]
    assert call("page.nonce.get", tab=root) == marker

    empty = call("space.create", window=window, name="Empty")["space"]
    switch(empty)
    real = [root, first["id"], second["id"]]
    check_empty(call, window, empty, real)
    wait_durable(browser, real)
    browser.quit()
    browser.extra_args.append("--restore-last-session")
    browser.relaunch()
    [restored] = call("window.list")
    window = restored["id"]
    check_empty(call, window, empty, real)
    switch(work)
    assert selected() == first["id"]
    browser.wait_for_load(first["id"], expected_url=fixtures.url("p/second"))
    switch(empty)
    check_empty(call, window, empty, real)

    # Closing the blank closes its window. A retired blank must also not keep
    # a window alive after its last real tab closes.
    for leave_empty in (True, False):
        peer = call("window.new", synced=False)["window"]
        original = open_first(browser, fixtures, peer)
        target = call("space.create", window=peer, name="Empty")["space"]
        call("space.activate", window=peer, space=target)
        check_empty(call, peer, target, [original])
        if not leave_empty:
            call("tab.activate", window=peer, tab=original)
            assert call("ui.state", window=peer)["content"]["tab"] == original
        call("command.run", window=peer, action="close-tab")
        wait_until(lambda: [w["id"] for w in call("window.list")] == [window],
                   timeout=8, what="unsynced window closed")
        check_empty(call, window, empty, real)

    if not sys.platform.startswith("linux"):
        close_with_locked_sibling(browser, fixtures)
        check_empty(call, window, empty, real)
        print("PASS last selectable tab close with a locked sibling")

    # With the overlay disabled, New Tab must create a real tab immediately.
    call("pref.set", name="urlbar.replace_newtab", value=False)
    key("Accel+T")
    new_tab = wait_until(selected, timeout=5, what="native New Tab")
    assert new_tab not in real and call("tab.get", tab=new_tab)["space"] == empty
    assert len(flatten_tree_tabs(call("sidebar.tree", window=window))) == len(real) + 1

    if not sys.platform.startswith("linux"):
        restore_locked_selection(browser, window, root, other, second["id"])
        print("PASS locked Space restores the blank and an explicitly selected Essential")


def native_unlock(call):
    [win] = call("window.list")
    window = win["id"]
    tree = call("sidebar.tree", window=window)
    assert len(tree["spaces"]) == 1 and win["kind"] == "normal", win
    real = [t["id"] for t in flatten_tree_tabs(tree)]
    assert real

    def lock():
        return call("ui.state", window=window)["space_lock"]

    assert lock()["supported"] and not lock()["enabled"], lock()
    space = call("space.create", window=window, name="Protected")["space"]
    call("space.activate", window=window, space=space)
    check_empty(call, window, space, real)
    lock_menu(call, window, "toggle")
    wait_until(lambda: lock()["enabled"], timeout=5, what="opt in")
    check_empty(call, window, space, real)
    lock_menu(call, window, "now")
    wait_until(lambda: lock()["locked"] and lock()["blank"], timeout=5, what="locked blank")
    # Re-enter from a real tab so the unlock handler must resolve the
    # selection again, with no previous tab in this Space to return to.
    call("space.activate", window=window, space=win["active_space"])
    assert call("window.list")[0]["active_tab"] == win["active_tab"]
    requests = lock()["requests"]
    print("Approve the native unlock prompt.", flush=True)
    call("space.activate", window=window, space=space)
    wait_until(lambda: not lock()["locked"] and not lock()["pending"], timeout=90, what="unlock")
    assert lock()["requests"] == requests + 1
    check_empty(call, window, space, real)
    tab = call("tab.open", window=window, url="data:text/html,unlocked", foreground=True)["tab"]
    assert call("tab.get", tab=tab)["space"] == space and call("window.list")[0]["active_tab"] == tab


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--open-binary", type=Path)
    source.add_argument("--native-unlock-socket")
    parser.add_argument("--out-dir", type=Path, default=Path(".re/empty-space-flows"))
    args = parser.parse_args()
    if args.native_unlock_socket:
        client = OpenSocketClient.wait_for(args.native_unlock_socket)
        try:
            native_unlock(client.call)
        finally:
            client.close()
        print("PASS empty Space after native unlock")
        return

    fixtures = FixtureServer()
    browser = OpenBackend(args.open_binary, fixture_origin=fixtures.origin, log_dir=args.out_dir,
                          extra_args=["--headless", "--screen-info={3200x2000}"])
    try:
        browser.launch()
        exercise(browser, fixtures)
        print("PASS empty Space switching, navigation, session restore and window close")
    finally:
        browser.close()
        fixtures.close()


if __name__ == "__main__":
    main()
