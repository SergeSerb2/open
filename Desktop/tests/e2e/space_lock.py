"""SPACES-S5 on a running, disposable Open Desktop profile.

Uses only the real sidebar and the existing automation socket. Native prompts
stay outside the socket. See docs/desktop/spec/spaces.md for the checkpoints.
"""

import argparse
import sys
import time

from backend_open import OpenSocketClient
from protocol import ProtocolError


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
        click('[data-open="space-lock-menu"] summary', w=w)
        click(f'[data-open="space-lock-{command}"]', w=w)

    def concealed():
        assert state()["locked"] and state()["blank"], state()
        wait_for(lambda: sidebar("""(() => {
            const scroll = document.querySelector('[data-open=space][locked] [data-open=space-scroll]');
            if (!scroll || !scroll.inert) return false;
            const css = getComputedStyle(scroll);
            const status = document.querySelector('[data-open=space-lock-status]');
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
        assert sidebar("!!document.querySelector('#tab-menu:popover-open [data-open=menu-new-folder]')")
        assert not sidebar("!!document.querySelector('[data-open=space-lock-menu]')")
        return

    assert state()["supported"], state()
    if mode == "restored":
        assert current()["active_space"] == next(s["id"] for s in spaces() if s["name"] == "Protected")
        concealed()
        return

    assert len(spaces()) == 1 and not state()["enabled"], "Use a fresh, disposable profile"
    home = current()["active_space"]
    protected = call("space.create", window=window, name="Protected")["space"]
    other = call("space.create", window=window, name="Other")["space"]
    call("space.activate", window=window, space=protected)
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
        print("Quit normally now. Restore the same session and run --mode restored.")
        return

    lock_menu("now")
    wait_for(lambda: state()["locked"], "Lock Now")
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
        wait_for(lambda: sidebar("""document.querySelector('[data-open=space-lock-message]')
            ?.textContent.includes('Try again') &&
            !document.querySelector('[data-open=space-unlock]')?.disabled"""), "error and retry")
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
        "basic", "native", "idle", "system", "unavailable", "restart", "restored"))
    args = parser.parse_args()
    client = OpenSocketClient.wait_for(args.socket)
    try:
        exercise(client, args.mode)
        print(f"PASS SPACES-S5 {sys.platform} {args.mode}")
    finally:
        client.close()


if __name__ == "__main__":
    main()
