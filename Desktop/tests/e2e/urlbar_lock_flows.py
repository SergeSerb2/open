"""Address bar and Space Lock on a running disposable macOS or Windows profile.

Run with --socket PATH after onboarding, with one expanded, synced window.
Only Lock This Space and Lock Now are used. No OS prompt should start.
"""

import argparse
import sys

from backend_open import OpenSocketClient
from protocol import ProtocolError, choose_menu, wait_until
from scenarios.p0 import find_folder_in_tree, find_space
from urlbar_flows import check_blank_split_shortcuts


def exercise(client):
    call = client.call
    windows = call("window.list")
    assert len(windows) == 1 and windows[0]["synced"], windows
    window = windows[0]["id"]
    home = windows[0]["active_space"]

    def state(w=window):
        return call("ui.state", window=w)

    def tree():
        return call("sidebar.tree", window=window)

    def key(chord, w=window):
        call("input.key", window=w, chord=chord)

    def page(title, w=window, **options):
        url = f"data:text/html,<title>{title}</title>{title}"
        tab = call("tab.open", window=w, url=url, **options)["tab"]
        wait_until(lambda: call("tab.get", tab=tab)["title"] == title, what=title)
        return tab

    def folder(name, parent=None):
        args = {"parent": parent} if parent else {}
        return call("folder.create", tabs=[page(name + "Page")], name=name, **args)["folder"]

    def lock_menu(w, command):
        def click(selector, button="left"):
            call("input.click", window=w, button=button,
                 target={"surface": "sidebar", "selector": selector})

        click("[data-open=space-header]", "right")
        choose_menu(call, w, f"space-lock-{command}")

    def rejected(action, w=window):
        try:
            call("command.run", window=w, action=action)
        except ProtocolError as error:
            assert error.code == "rejected" and error.data["reason"] == "unavailable", error
        else:
            raise AssertionError(f"Locked Space accepted {action}")

    def results(text):
        def ready():
            bar = state()["urlbar"]
            if not bar["open"] or bar["query"] != text or not bar["complete"] or not bar["results"]:
                return None
            # Check the rendered rows as well as the browser model, including
            # the path that can disclose a locked Folder's ancestors.
            view = call("page.eval", target={"surface": "urlbar", "window": window}, js="""({
                query: document.querySelector('[data-open=urlbar-input]')?.value,
                titles: Array.from(document.querySelectorAll('[data-open=urlbar-title]'), e => e.textContent),
                paths: Array.from(document.querySelectorAll('[kind=folder] [data-open=urlbar-detail]'),
                                  e => e.textContent)
            })""")
            rows = bar["results"]
            if view == {"query": text, "titles": [r["title"] for r in rows],
                        "paths": [r["path"] for r in rows if r["type"] == "folder"]}:
                return rows

        return wait_until(ready, timeout=10, what=f"rendered results for {text!r}")

    def query(text):
        # In an open bar the same chord closes it.
        if state()["urlbar"]["open"]:
            key("Escape")
        key("Accel+L")
        call("input.type", window=window, text=text)
        return results(text)

    def select(text, kind, target):
        rows = query(text)
        assert any(r[kind] == target for r in rows), rows
        for _ in rows:
            if any(r[kind] == target and r["selected"] for r in state()["urlbar"]["results"]):
                return
            key("ArrowDown")
        raise AssertionError(f"Cannot select {target}")

    def stale_enter(text, active):
        rows = results(text)
        assert not any(r["selected"] for r in rows), rows
        assert not any(r["folder"] or r["action"] in commands for r in rows), rows
        key("Enter")
        after = state()
        assert after["urlbar"]["open"] and after["urlbar"]["query"] == text, after
        assert after["active_space"] == home and after["content"]["tab"] == active, after
        assert after["space_lock"]["requests"] == 0
        key("Escape")

    lock = state()["space_lock"]
    assert lock["supported"], "Requires a Space Lock capable build"
    assert len(tree()["spaces"]) == 1 and not lock["enabled"] and not lock["requests"], lock
    commands = ("expand-folders", "collapse-folders", "new-folder")
    shared = page("UniversalMarker")
    call("tab.set_kind", tab=shared, kind="essential")
    local = folder("LocalArchive")
    folder("LocalExpanded")
    root = page("HomeMarker")
    call("folder.set_collapsed", folder=local, collapsed=True)
    protected = call("space.create", window=window, name="Protected")["space"]
    call("space.activate", window=window, space=protected)
    parent = folder("OuterMarker")
    child = folder("InnerMarker", parent)
    page("ProtectedMarker")
    # A new window can take longer to start than the first idle-lock poll
    # on a headless desktop. Prepare both windows before opting in.
    peer = call("window.new", synced=True)["window"]
    page("PeerMarker", peer, space=protected)
    assert state(peer)["active_space"] == protected
    call("window.focus", window=window)
    lock_menu(window, "toggle")
    wait_until(lambda: state()["space_lock"]["enabled"], what="Space opted in")
    assert not state()["space_lock"]["locked"]

    # Opt-in alone must not suppress commands or cross-Space reveal.
    for action, collapsed in (("collapse-folders", True), ("expand-folders", False),
                              ("collapse-folders", True)):
        call("command.run", window=window, action=action)
        assert all(find_folder_in_tree(tree(), f)["collapsed"] == collapsed for f in (parent, child))
        assert find_folder_in_tree(tree(), local)["collapsed"]
    call("tab.activate", window=window, tab=root)
    select("InnerMarker", "folder", child)
    key("Enter")
    assert state()["active_space"] == protected
    assert all(not find_folder_in_tree(tree(), f)["collapsed"] for f in (parent, child))
    call("folder.set_collapsed", folder=child, collapsed=True)

    # Keep the picker open in Home while the peer locks its own Space.
    call("tab.activate", window=window, tab=root)
    select("InnerMarker", "folder", child)
    lock_menu(peer, "now")
    wait_until(lambda: state(peer)["space_lock"]["blank"], what="locked peer placeholder")
    assert find_space(tree(), protected)["locked"]
    stale_enter("InnerMarker", root)
    assert not any(r["folder"] for r in query("OuterMarker"))
    key("Escape")
    assert any(r["folder"] == local for r in query("LocalArchive"))
    key("Escape")

    call("window.focus", window=peer)
    check_blank_split_shortcuts(call, peer, protected, locked=True)
    for action in (*commands, "focusURLBar", "focusURLBar2"):
        rejected(action, peer)
    for replace in (True, False):
        call("pref.set", name="urlbar.replace_newtab", value=replace)
        rejected("new-tab", peer)
        native = () if sys.platform == "darwin" else ("Accel+E", "Alt+D")
        for chord in ("Accel+T", "Accel+L", "F6", "Accel+K", *native):
            key(chord, peer)
            current = state(peer)
            assert not current["urlbar"]["open"] and current["focus"]["area"] != "urlbar", current
            assert current["space_lock"]["blank"] and current["space_lock"]["locked"], current
            assert current["space_lock"]["requests"] == 0
    call("pref.set", name="urlbar.replace_newtab", value=True)

    # Lock Home with an Essential active. Its tab stays selected, so only a
    # live change notification can invalidate the highlighted command.
    call("window.focus", window=window)
    key("Accel+T")
    assert state()["urlbar"]["newtab"]
    key("Escape")
    select("UniversalMarker", "tab", shared)
    key("Enter")
    assert state()["content"]["tab"] == shared
    lock_menu(window, "toggle")
    wait_until(lambda: state()["space_lock"]["enabled"], what="Home opted in")
    select("Expand All Folders", "action", "expand-folders")
    lock_menu(peer, "now")
    wait_until(lambda: state()["space_lock"]["locked"], what="Home locked")
    stale_enter("Expand All Folders", shared)
    for action in commands:
        rejected(action)
    key("Accel+T")
    assert not state()["urlbar"]["open"]
    key("Accel+L")
    key("Accel+A")
    key("Backspace")
    bar = state()["urlbar"]
    assert bar["open"] and bar["query"] == "", bar
    key("Tab")
    assert state()["urlbar"]["search_mode"] == "commands"
    assert not any(r["action"] in commands for r in results(""))
    key("Escape")
    assert not any(r["folder"] for r in query("LocalArchive"))
    key("Escape")
    rows = query("about:blank")
    assert any(r["selected"] and r["url"] == "about:blank" for r in rows), rows
    key("Enter")
    wait_until(lambda: call("tab.get", tab=shared)["url"] == "about:blank",
               what="current-tab navigation in the Essential")
    assert state()["content"]["tab"] == shared and state()["space_lock"]["requests"] == 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--socket", required=True)
    args = parser.parse_args()
    client = OpenSocketClient.wait_for(args.socket)
    try:
        exercise(client)
        print("PASS Address bar Space Lock")
    finally:
        client.close()


if __name__ == "__main__":
    main()
