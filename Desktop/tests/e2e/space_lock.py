"""SPACES-S5 on a running, disposable Open Desktop profile.

Uses only the real sidebar and the existing automation socket. Native prompts
stay outside the socket. See docs/desktop/spec/spaces.md for the checkpoints.
"""

import argparse
import sys
import time

from backend_open import OpenSocketClient
from protocol import ProtocolError, choose_menu, read_menu
from scenarios.p0 import find_folder_in_tree


def wait_for(check, description, timeout=8):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if check():
            return
        time.sleep(0.05)
    raise AssertionError(f"Timed out waiting for {description}")


def exercise(client, mode):
    call = client.call
    windows = call("window.list")
    assert len(windows) == 1 and windows[0]["kind"] == "normal", windows
    window = windows[0]["id"]

    def state(w=window):
        return call("ui.state", window=w)["space_lock"]

    def current(w=window):
        return next(row for row in call("window.list") if row["id"] == w)

    def spaces():
        return call("sidebar.tree", window=window)["spaces"]

    def sidebar(js):
        return call("page.eval", target={"surface": "sidebar", "window": window}, js=js)

    def click(selector, button="left", w=window):
        call("input.click", window=w, button=button,
             target={"surface": "sidebar", "selector": selector})

    def lock_menu(command, w=window):
        click('[data-open="space-header"]', "right", w)
        choose_menu(call, w, f"space-lock-{command}")

    def concealed():
        assert state()["locked"] and state()["blank"], state()
        wait_for(lambda: sidebar("""(() => {
            const scroll = document.querySelector('[data-open=space][active][locked] [data-open=space-scroll]');
            if (!scroll || !scroll.inert) return false;
            const css = getComputedStyle(scroll);
            const status = document.querySelector('[data-open=space][active] [data-open=space-lock-status]');
            return css.filter === 'blur(6px)' && css.opacity === '0.6' &&
                css.pointerEvents === 'none' && status.checkVisibility() &&
                !scroll.outerHTML.includes('private-marker');
        })()"""), "inert tab list, hidden titles and lock status")
        active = next(space for space in spaces() if space["active"])
        assert active["lock_enabled"] and active["locked"]
        assert not active["tabs"] and not active["pinned"]

    def checkpoint(instruction, start=None, timeout=90):
        before = state()["requests"]
        print(instruction, flush=True)
        if start:
            start()
        wait_for(lambda: state()["requests"] > before, "one native request", timeout)
        wait_for(lambda: not state()["pending"], "native prompt completion", 90)
        assert state()["requests"] == before + 1, state()

    if sys.platform.startswith("linux"):
        assert mode == "basic"
        assert not state()["supported"] and not state()["enabled"]
        click('[data-open="space-header"]', "right")
        menu = read_menu(call, window)
        assert "menu-new-folder" in menu and "space-lock-menu" not in menu, menu
        call("ui.context_menu", window=window, action="close")
        return

    assert state()["supported"], state()
    if mode in ("restored", "restored-unlock"):
        assert current()["active_space"] == next(s["id"] for s in spaces() if s["name"] == "Protected")
        concealed()
        if mode == "restored-unlock":
            checkpoint("Select Unlock and approve the native prompt.")
            wait_for(lambda: not state()["locked"] and not state()["blank"], "restored selection")
            selected = current()["active_tab"]
            wait_for(lambda: "restart-selected-marker" in call("tab.get", tab=selected)["url"],
                     "last selected protected tab after restart")
        return

    assert len(spaces()) == 1 and not state()["enabled"], "Use a fresh, disposable profile"
    profile = call("sidebar.store", window=window)["id"]
    home = current()["active_space"]
    if mode == "sync-essential":
        shared = call("tab.open", window=window, url="data:text/html,shared")["tab"]
        wait_for(lambda: call("tab.get", tab=shared)["url"] == "data:text/html,shared", "Essential loaded")
        call("tab.set_kind", tab=shared, kind="essential")
    protected = call("space.create", window=window, name="Protected")["space"]
    other = call("space.create", window=window, name="Other")["space"]
    call("space.activate", window=window, space=protected)
    if mode in ("basic", "native"):
        pin = call("tab.open", window=window, url="data:text/html,<title>Folder member</title>")["tab"]
        wait_for(lambda: call("tab.get", tab=pin)["title"] == "Folder member", "Folder member loaded")
        folder = call("folder.create", tabs=[pin], name="Private folder")["folder"]
        call("folder.set_collapsed", folder=folder, collapsed=True)
        assert find_folder_in_tree(call("sidebar.tree", window=window), folder)["collapsed"]
    tab = call("tab.open", window=window, url="data:text/html,<title>private-marker</title>private-marker")["tab"]
    wait_for(lambda: sidebar("document.body.textContent.includes('private-marker')"), "loaded tab")
    lock_menu("toggle")
    wait_for(lambda: state()["enabled"], "Space opted in")
    assert not state()["locked"] and current()["active_tab"] == tab
    assert state()["requests"] == 0

    if mode == "idle":
        print("Leave Open active and the device idle. Keep the display awake.", flush=True)
        wait_for(lambda: state()["locked"], "five-minute idle lock", 330)
        concealed()
        assert state()["requests"] == 0
        checkpoint("Return to Open and approve the native prompt.")
        assert current()["active_tab"] == tab and not state()["locked"]
        return
    if mode == "system":
        checkpoint("Lock the OS session, then return to Open and cancel the native prompt.",
                   timeout=180)
        concealed()
        assert not state()["auth_error"]
        checkpoint("Select Unlock and approve the new prompt.")
        assert not state()["locked"] and current()["active_tab"] == tab
        return
    if mode == "restart":
        selected = call("tab.open", window=window,
                        url="data:text/html,<title>restart-selected-marker</title>")["tab"]
        wait_for(lambda: current()["active_tab"] == selected and
                 "restart-selected-marker" in call("tab.get", tab=selected)["url"],
                 "second protected tab selected")
        print("Quit normally now. Restore the same session and run --mode restored-unlock.")
        return

    lock_menu("now")
    wait_for(lambda: state()["locked"], "Lock Now")
    concealed()
    if mode in ("basic", "native"):
        try:
            call("folder.set_collapsed", folder=folder, collapsed=False)
        except ProtocolError as error:
            assert error.code == "rejected" and error.data["reason"] == "space-locked", error
        else:
            raise AssertionError("Expanded a locked Folder")
        concealed()
    if mode == "sync-essential":
        if sys.platform != "darwin":
            for chord in ("Accel+K", "Accel+E"):
                call("input.key", window=window, chord=chord)
                ui = call("ui.state", window=window)
                assert not ui["urlbar"]["open"] and ui["focus"]["area"] != "urlbar", (chord, ui)
                concealed()
        # Demotion would first put the Essential in the locked active Space.
        prior = {shared: "shared-digest"}
        change = {"id": shared, "cleartext": {"kind": "tab", "data": {
            "tabId": shared, "workspaceUuid": home, "url": "https://example.test/shared",
            "title": "shared", "pinned": True, "essential": False,
        }}}
        result = call("device_sync.apply", profile=profile, records=[change], uploaded=prior)
        assert result["failed"] == [shared] and result["uploaded"] == prior, result
        original = call("tab.get", tab=shared)
        assert original["kind"] == "essential" and original["space"] is None, original
        concealed()
        # No other Essential is available. Each switch must reuse the lock
        # blank without opening a normal tab in the protected Space.
        rows = "document.querySelectorAll('[data-open=space][active] [data-open=tab-list] [role=tab]').length"
        assert sidebar(rows) == 1
        for behavior in ("switch", "unload-switch", "reset-unload-switch"):
            call("pref.set", name="pinned.close_behavior", value=behavior)
            call("tab.activate", window=window, tab=shared)
            wait_for(lambda: current()["active_tab"] == shared and call("tab.get", tab=shared)["loaded"],
                     "only Essential active in locked Space")
            assert state()["locked"] and not state()["blank"], state()
            call("input.key", window=window, chord="Accel+W")
            wait_for(lambda: state()["blank"], f"lock blank after {behavior}")
            concealed()
            assert sidebar(rows) == 1, f"hidden tab created by {behavior}"
            assert current()["active_tab"] is None and current()["active_space"] == protected
            assert state()["requests"] == 0
            info = call("tab.get", tab=shared)
            assert info["kind"] == "essential" and info["loaded"] == (behavior == "switch"), info
        return
    # An inbound pin move must leave the locked tab and its prior digest intact.
    prior = {tab: "prior-digest"}
    update = {"id": tab, "cleartext": {"kind": "tab", "data": {
        "tabId": tab, "workspaceUuid": home, "url": "https://example.test/locked",
        "title": "remote", "pinned": True, "essential": False,
    }}}
    applied = call("device_sync.apply", profile=profile, records=[update], uploaded=prior)
    assert applied["failed"] == [tab] and applied["uploaded"] == prior, applied
    concealed()
    for command, args in [
        ("tab.activate", {"window": window, "tab": tab}),
        ("page.eval", {"target": {"tab": tab}, "js": "document.title"}),
        ("input.click", {"window": window, "target": {"surface": "sidebar", "tab": tab}}),
        ("input.click", {"window": window, "target": {
            "surface": "sidebar", "selector": f'[role=tab][data-id="{tab}"]'}}),
    ]:
        try:
            call(command, **args)
        except ProtocolError as error:
            assert error.code in ("no_such_tab", "not_visible"), error
        else:
            raise AssertionError(f"{command} reached a protected tab")
    call("command.run", window=window, action="next-tab")
    concealed()
    assert state()["requests"] == 0
    if mode == "unavailable":
        checkpoint("Select Unlock on a device without configured OS authentication.")
        assert state()["auth_error"]
        concealed()
        wait_for(lambda: sidebar("""document.querySelector('[data-open=space][active] [data-open=space-lock-message]')
            ?.textContent.includes('Try again') &&
            !document.querySelector('[data-open=space][active] [data-open=space-unlock]')?.disabled"""), "error and retry")
        return

    def cycle():
        call("command.run", window=window, action="space-forward")

    call("space.activate", window=window, space=home)
    cycle()
    assert state()["settling"] and state()["blank"]
    cycle()
    time.sleep(1.2)  # Beyond the 800 ms settle interval.
    assert current()["active_space"] == other and state()["requests"] == 0
    if mode == "basic":
        return

    checkpoint("Cancel the direct switch prompt.",
               lambda: click(f'[data-open=space-button][data-id="{protected}"]'))
    assert current()["active_space"] == other
    call("space.activate", window=window, space=home)

    def settle():
        cycle()
        assert state()["settling"] and state()["requests"] == 1
        time.sleep(0.4)
        assert state()["requests"] == 1, "Prompt started before the settle delay"

    checkpoint("Approve the prompt after cycling stops.", settle)
    assert not state()["locked"] and current()["active_tab"] == tab
    assert find_folder_in_tree(call("sidebar.tree", window=window), folder)["collapsed"]
    peer = call("window.new", synced=True)["window"]
    call("space.activate", window=peer, space=other)
    second = call("tab.open", window=peer, url="data:text/html,<title>second-marker</title>")["tab"]
    lock_menu("toggle", peer)
    wait_for(lambda: state(peer)["enabled"], "second Space opted in")
    lock_menu("now", peer)
    wait_for(lambda: state(peer)["blank"] and state()["blank"], "both windows concealed")
    checkpoint("In Other, choose Unlock and cancel the native prompt.")
    assert state(peer)["blank"] and state()["blank"]
    checkpoint("In Other, uncheck Lock This Space and cancel.")
    assert state(peer)["enabled"] and state(peer)["locked"] and state()["locked"]
    checkpoint("In Other, uncheck Lock This Space and approve.")
    assert not state(peer)["enabled"] and current(peer)["active_tab"] == second
    assert state()["enabled"] and not state()["locked"] and current()["active_tab"] == tab


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--socket", required=True)
    parser.add_argument("--mode", default="basic", choices=(
        "basic", "sync-essential", "native", "idle", "system", "unavailable", "restart", "restored", "restored-unlock"))
    args = parser.parse_args()
    client = OpenSocketClient.wait_for(args.socket)
    try:
        exercise(client, args.mode)
        print(f"PASS SPACES-S5 {sys.platform} {args.mode}")
    finally:
        client.close()


if __name__ == "__main__":
    main()
