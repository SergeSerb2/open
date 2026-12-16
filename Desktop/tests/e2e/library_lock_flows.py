"""Run with --open-binary /path/to/chrome against a disposable profile.

Exercise the real Library through the automation socket. Only use Lock Now,
never select a locked Space or invoke OS authentication. Linux covers stale
drop targets and window isolation, since it has no Space Lock.
"""

import argparse
import sys
from pathlib import Path

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import ProtocolError, wait_until
from scenarios.p0 import bootstrap_start, find_space


def exercise(browser, fixtures):
    call = browser.call
    window, home, root = bootstrap_start(browser, fixtures)

    def page(label, owner=window):
        url = fixtures.url(f"p/{label}")
        tab = call("tab.open", window=owner, url=url)["tab"]
        browser.wait_for_load(tab, expected_url=url)
        return tab

    def library(js):
        return call("page.eval", target={"surface": "library", "window": window}, js=js)

    def lock_menu(owner, action):
        def click(selector, button="left"):
            call("input.click", window=owner, button=button,
                 target={"surface": "sidebar", "selector": selector})

        click("[data-open=space-header]", "right")
        click("[data-open=space-lock-menu] summary")
        click(f"[data-open=space-lock-{action}]")

    def lock_state():
        return call("ui.state", window=window)["space_lock"]

    supported = lock_state()["supported"]
    assert supported == (not sys.platform.startswith("linux")), lock_state()
    protected = call("space.create", window=window, name="Protected")["space"]
    other = call("space.create", window=window, name="Other")["space"]
    mover = page("mover")
    control = page("control")
    anchor = page("old-anchor")
    call("tab.move", tab=anchor, space=other)
    target = page("valid-anchor")
    call("tab.move", tab=target, space=other)
    destination = call("folder.create", tabs=[target], name="Destination")["folder"]
    call("space.activate", window=window, space=protected)
    pin = page("private-pin")
    folder = call("folder.create", tabs=[pin], name="private-folder")["folder"]
    normal = page("private-normal")
    if supported:
        call("extensions.load_unpacked", path=str(fixtures.prepare_test_extension()))
        fixtures.wait_for_ext(timeout=20)
        normal_id = call("tab.get", tab=normal)["chrome_tab_id"]
        home_ids = {call("tab.get", tab=t)["chrome_tab_id"] for t in (root, mover, control)}
        # Observe only document lifetime. A reset, unload or close destroys
        # this listener. No socket access to a protected tab after Lock Now.
        for tab in (pin, normal):
            assert call("page.eval", target={"tab": tab}, js=f"""
                window.probe = new BroadcastChannel('lifetime-{tab}');
                probe.onmessage = () => probe.postMessage('alive');
                true
            """)
        lock_menu(window, "toggle")
        wait_until(lambda: lock_state()["enabled"], what="Space opted in")
        assert not lock_state()["locked"]

    call("space.activate", window=window, space=home)
    call("tab.activate", window=window, tab=root)
    peer = call("window.new", synced=False)["window"]
    foreign = page("outside-board", peer)
    foreign_space = call("tab.get", tab=foreign)["space"]

    # Hold the actual pre-refresh elements in the socket's isolated world.
    # Their original listeners still send commands through the real Mojo pipe.
    assert call("library.toggle", window=window, tab="spaces")["open"]
    assert library(f"""
        window.card = id => document.querySelector('.space-card[data-space-id="' + id + '"]');
        window.row = id => document.querySelector('.space-tab-row[data-tab-id="' + id + '"]');
        window.dropTab = (tab, target) => {{
            const dataTransfer = new DataTransfer();
            dataTransfer.setData('application/x-open-tab', tab);
            return !target.dispatchEvent(new DragEvent('drop', {{dataTransfer, bubbles: true, cancelable: true}}));
        }};
        window.oldCard = card('{protected}');
        window.oldFolder = oldCard.querySelector('.space-folder-head');
        window.oldPin = row('{pin}');
        window.oldNormal = row('{normal}');
        window.oldAnchor = row('{anchor}');
        !!(oldAnchor && oldFolder && oldPin && oldNormal && !oldCard.inert &&
           oldPin.dataset.folderId === '{folder}' && oldFolder.textContent.includes('private-folder') &&
           oldNormal.textContent.includes('private-normal') && !row('{foreign}'))
    """)
    call("tab.move", tab=anchor, space=protected)
    wait_until(lambda: library(f"card('{protected}').contains(row('{anchor}'))"),
               what="anchor moved off its original card")

    def concealed():
        return library(f"""(() => {{
            const board = document.querySelector('#spaces-board');
            const locked = board.querySelector('.space-card[data-space-id="{protected}"]');
            return locked?.inert && !locked.draggable &&
                locked.querySelector('.space-locked-status')?.checkVisibility() &&
                !locked.querySelector('button,input,[draggable=true],.space-tab-row,.space-folder') &&
                ['private-', '{folder}', '{pin}', '{normal}', '{anchor}'].every(s => !board.outerHTML.includes(s)) &&
                !!board.querySelector('.space-card[data-space-id="{home}"]:not([inert]) [data-tab-id="{mover}"]');
        }})()""")

    if supported:
        # Lock in another window so the Library stays open on Home.
        lock_menu(peer, "now")
        wait_until(concealed, what="live Library refreshed to an inert, redacted card")

        def indices():
            return {t["id"]: t["index"] for t in fixtures.ext_query({"q": "tabs"})
                    if t["windowId"] == window}

        before = indices()
        try:
            call("tab.move", tab=mover, space=protected)
        except ProtocolError as error:
            assert error.code == "rejected" and error.data["reason"] == "space-locked", error
        else:
            raise AssertionError("tab.move accepted a locked destination")
        assert indices() == before

        # Aim past two siblings. Clamping the rejected move to the Home run
        # would change native order even if the Space assignment stayed put.
        source = min(home_ids, key=before.__getitem__)
        assert len(home_ids) == 3 and max(before[t] for t in home_ids) < before[normal_id], before
        fixtures.ext_query({"q": "events"})
        try:
            fixtures.ext_query({"q": "move", "id": source, "index": before[normal_id]})
        except RuntimeError as error:
            assert "Cannot move a tab into a locked Space." in str(error), error
        else:
            raise AssertionError("chrome.tabs.move accepted a locked destination")
        assert indices() == before
        events = fixtures.ext_query({"q": "events"})
        assert not any(e["type"] == "onMoved" and e["tabId"] == source for e in events), events
        assert library(f"""
            !oldCard.isConnected && !oldPin.isConnected &&
            dropTab('{mover}', oldCard) && dropTab('{mover}', oldFolder) &&
            dropTab('{mover}', oldPin) && dropTab('{normal}', row('{target}')) &&
            dropTab('{pin}', card('{other}'))
        """)
        assert library("""
            oldPin.querySelector('.space-tab-close').click();
            oldNormal.querySelector('.space-tab-close').click();
            oldPin.click();
            true
        """)

    # The stale anchor used to be in Other. A bad drop must not first move
    # the tab there. Order the assertions behind a valid drop on the same pipe.
    assert library(f"""
        dropTab('{mover}', oldAnchor) && dropTab('{foreign}', card('{other}')) &&
        dropTab('{control}', row('{target}'))
    """)
    wait_until(lambda: call("tab.get", tab=control)["folder"] == destination,
               what="valid Library drop onto a pinned tab in an unlocked Folder")
    moved = call("tab.get", tab=control)
    assert (moved["space"], moved["kind"]) == (other, "pinned"), moved
    for tab, expected in ((mover, home), (foreign, foreign_space)):
        info = call("tab.get", tab=tab)
        assert (info["space"], info["kind"], info["folder"]) == (expected, "normal", None), info
    assert call("library.state", window=window)["open"]
    current = next(w for w in call("window.list") if w["id"] == window)
    assert (current["active_space"], current["active_tab"]) == (home, root), current

    if supported:
        assert find_space(call("sidebar.tree", window=window), protected)["locked"]
        assert concealed()
        for tab in (pin, normal):
            assert call("page.eval", target={"tab": root}, js=f"""
                window.reply = false;
                window.listener = new BroadcastChannel('lifetime-{tab}');
                listener.onmessage = e => {{ window.reply = e.data === 'alive'; listener.close(); }};
                listener.postMessage('ping');
                true
            """)
            wait_until(lambda: call("page.eval", target={"tab": root}, js="window.reply"),
                       what=f"original document survived stale close for {tab}")
        assert not call("library.toggle", window=window)["open"]
        assert call("library.toggle", window=window, tab="spaces")["open"]
        assert concealed()
        assert lock_state()["requests"] == 0 and not lock_state()["pending"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--out-dir", type=Path, default=Path(".re/library-lock-flows"))
    args = parser.parse_args()
    fixtures = FixtureServer()
    browser = OpenBackend(args.open_binary, fixture_origin=fixtures.origin, log_dir=args.out_dir,
                          extra_args=["--headless", "--screen-info={3200x2000}"])
    try:
        browser.launch()
        exercise(browser, fixtures)
        print(f"PASS Library stale drops and window isolation ({sys.platform})")
        if not sys.platform.startswith("linux"):
            print("PASS Library Lock Now, rejected socket and extension moves, redaction and document lifetime")
    finally:
        browser.close()
        fixtures.close()


if __name__ == "__main__":
    main()
