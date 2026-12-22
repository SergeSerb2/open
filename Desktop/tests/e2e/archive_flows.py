"""Exercise the Archive on Open Desktop: what leaves the sidebar, what stays,
and how a tab comes back.

Run archive_flows.py --open-binary /path/to/chrome [flow ...].

`archive.advance` moves only the clock that decides when a tab is unused. Every
"never archived" case has a control tab of the same age that must leave in the
same sweep, so a sweep that did nothing cannot pass.

NOT VERIFIED: no build has run these flows yet.
"""

import argparse
import base64
import contextlib
import json
import os
import re
import socket
import sqlite3
import sys
import time
import traceback
import urllib.request
from pathlib import Path
from urllib.parse import urlsplit

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import ProtocolError, choose_menu, wait_until
from scenarios.p0 import bootstrap_start, find_space, flatten_nodes_tabs, flatten_tree_tabs
from scenarios.p1 import active_tab_id, lib_click, lib_element, panel_read

HOUR = 3600
UNUSED, CLOSED, CLEARED = 0, 1, 2
# Flows that need the DevTools of the page.
DEVTOOLS = {"agent", "given_file", "clear_data"}


class Flows:
    def __init__(self, browser, fixtures):
        self.browser = browser
        self.call = browser.call
        self.fixtures = fixtures
        self.window, self.space, self.root = bootstrap_start(browser, fixtures)

    # Helpers

    def open(self, name, *, path=None, space=None, foreground=False):
        url = self.fixtures.url(path or f"p/{name}")
        tab = self.call("tab.open", window=self.window, url=url, space=space or self.space,
                        foreground=foreground)["tab"]
        self.browser.wait_for_load(tab, expected_url=url)
        return tab

    def tabs(self):
        return {tab["id"] for tab in flatten_tree_tabs(self.call("sidebar.tree", window=self.window))}

    def order(self, space=None):
        tree = self.call("sidebar.tree", window=self.window)
        return [tab["id"] for tab in flatten_nodes_tabs(find_space(tree, space or self.space)["tabs"])]

    def rows(self, **query):
        return self.call("archive.list", window=self.window, **query)["rows"]

    def row(self, name):
        found = [row for row in self.rows(limit=1000) if row["url"].endswith(name)]
        assert len(found) == 1, (name, found)
        return found[0]

    def notes(self):
        return [t for t in self.call("ui.state", window=self.window)["toasts"] if t["kind"] == "archived"]

    def advance(self, hours):
        self.call("archive.advance", seconds=hours * HOUR)

    def gone(self, tab):
        wait_until(lambda: tab not in self.tabs(), timeout=15, what="tab leaves the sidebar")

    def eval(self, tab, js):
        return self.call("page.eval", target={"tab": tab}, js=js)

    def click(self, tab, selector):
        self.call("input.click", window=self.window,
                  target={"surface": "page", "tab": tab, "selector": selector})

    def button(self, tab, js):
        """Runs js from a real click, so the page has the activation of a person."""
        self.eval(tab, "document.body.insertAdjacentHTML('afterbegin', '<button id=act>Act</button>');"
                       f"document.getElementById('act').onclick = () => {{ {js} }}; 0")
        self.call("tab.activate", window=self.window, tab=tab)
        self.click(tab, "#act")

    def keeps(self, tab, *reasons):
        """tab stays for one of these reasons while a control of the same age leaves."""
        control = self.open("control")
        self.call("tab.activate", window=self.window, tab=self.root)
        self.advance(13)
        self.gone(control)
        kept = self.call("archive.keeps", tab=tab)
        assert kept["reason"] in reasons and kept["unused_seconds"] > 12 * HOUR, (reasons, kept)
        assert tab in self.tabs(), f"{reasons}: the tab left the sidebar"

    def because(self, tab, *reasons):
        wait_until(lambda: self.call("archive.keeps", tab=tab)["reason"] in reasons,
                   timeout=10, what=f"tab is in use: {reasons}")

    def database(self):
        """The file on disk. Open must not run."""
        [path] = self.browser.profile_dir.glob("*/Open Archive")
        return path

    def restart(self):
        self.browser.relaunch()
        self.window = self.call("window.list")[0]["id"]

    @contextlib.contextmanager
    def devtools(self, url):
        """Yields a function that calls a DevTools method of the page at url."""
        port, _ = (self.browser.profile_dir / "DevToolsActivePort").read_text().split("\n", 1)
        with urllib.request.urlopen(f"http://127.0.0.1:{port}/json/list") as reply:
            target = next(t for t in json.load(reply) if t["url"] == url)
        address = urlsplit(target["webSocketDebuggerUrl"])
        with socket.create_connection((address.hostname, address.port), timeout=10) as link:
            key = base64.b64encode(os.urandom(16)).decode()
            link.sendall(f"GET {address.path} HTTP/1.1\r\nHost: {address.netloc}\r\nUpgrade: websocket\r\n"
                         f"Connection: Upgrade\r\nSec-WebSocket-Key: {key}\r\n"
                         "Sec-WebSocket-Version: 13\r\n\r\n".encode())
            stream = link.makefile("rb")
            assert b" 101 " in stream.readline()
            while stream.readline().strip():
                pass

            def method(name, **params):
                body = json.dumps({"id": 1, "method": name, "params": params}).encode()
                # A client must mask its frames. A mask of zeros changes nothing.
                link.sendall(b"\x81\xfe" + len(body).to_bytes(2, "big") + bytes(4) + body)
                while True:
                    size = stream.read(2)[1]
                    if size >= 126:
                        size = int.from_bytes(stream.read(2 if size == 126 else 8), "big")
                    message = json.loads(stream.read(size))
                    if message.get("id") == 1:
                        assert "error" not in message, message
                        return message["result"]

            # The caller can still hold method after the context exits.
            # Its buffered reader keeps the debugger attached until closed.
            try:
                yield method
            finally:
                stream.close()

    # What leaves

    def unused(self):
        used, idle = self.open("used"), self.open("idle")
        self.advance(11)
        assert {used, idle} <= self.tabs(), "a tab left before 12 hours"
        self.call("tab.activate", window=self.window, tab=used)
        self.call("tab.activate", window=self.window, tab=self.root)
        self.advance(2)
        self.gone(idle)
        assert used in self.tabs(), "selecting a tab did not count as use"
        row = self.row("p/idle")
        assert (row["reason"], row["space"]) == (UNUSED, self.space) and row["title"], row

    def loading_is_not_use(self):
        tab = self.open("reloaded")
        self.advance(11)
        url = self.fixtures.url("p/reloaded-again")
        self.call("tab.navigate", tab=tab, url=url)
        self.browser.wait_for_load(tab, expected_url=url)
        self.advance(2)
        self.gone(tab)

    def setting(self):
        for hours in (0, 24, 168, 720):
            self.call("pref.set", name="archive.hours", value=hours)
            tab = self.open(f"after-{hours}")
            if hours == 0:
                self.advance(2000)
                time.sleep(1)
                assert tab in self.tabs(), "Never archived a tab"
                self.call("tab.close", tab=tab)
                continue
            self.advance(hours - 1)
            time.sleep(1)
            assert tab in self.tabs(), f"{hours}: too early"
            self.advance(2)
            self.gone(tab)
        try:
            self.call("pref.set", name="archive.hours", value=5)
        except ProtocolError:
            return
        raise AssertionError("the setting accepted 5 hours")

    def wake(self):
        tab = self.open("asleep")
        self.advance(11.99)
        self.call("archive.wake")
        self.call("archive.advance", seconds=60)
        time.sleep(1)
        assert tab in self.tabs(), "a tab left just after wake"
        self.advance(0.1)
        self.gone(tab)

    def launch(self):
        """Time while Open is closed counts, but nothing leaves in the first minutes."""
        # The clock is 13 hours back for this run only. After the relaunch the
        # tab is 13 hours old.
        self.advance(-13)
        self.open("old")
        self.browser.quit()
        self.browser.relaunch()
        self.window = self.call("window.list")[0]["id"]

        def old():
            return next((t["id"] for t in flatten_tree_tabs(self.call("sidebar.tree", window=self.window))
                         if t["url"] == self.fixtures.url("p/old")), None)

        tab = wait_until(old, timeout=15, what="restored tab")
        self.call("archive.advance", seconds=1)
        time.sleep(3)
        assert old(), "a tab left just after launch"
        kept = self.call("archive.keeps", tab=tab)
        assert kept["reason"] == "" and kept["unused_seconds"] > 12 * HOUR, kept
        assert not self.rows(text="old"), "quit archived an open tab"
        self.advance(0.1)
        self.gone(tab)

    # What stays

    def pinned(self):
        tab = self.open("pin")
        self.call("tab.set_kind", tab=tab, kind="pinned")
        self.keeps(tab, "pinned")

    def essential(self):
        tab = self.open("essential")
        self.call("tab.set_kind", tab=tab, kind="essential")
        self.keeps(tab, "essential")

    def folder(self):
        tab = self.open("folder")
        self.call("folder.create", tabs=[tab], name="Keep")
        self.keeps(tab, "folder")

    def sound(self):
        tab = self.open("sound", path="media")
        self.call("tab.activate", window=self.window, tab=tab)
        self.click(tab, "#play")
        # On screen wins over audio in the archive rules. Wait for the
        # actual audio signal in the background before advancing the clock.
        self.call("tab.activate", window=self.window, tab=self.root)
        self.because(tab, "Tab is playing audio")
        self.keeps(tab, "Tab is playing audio")
        self.eval(tab, "document.getElementById('player').pause(); 0")
        self.because(tab, "Tab has recently played audio")
        # Chromium protects the tab for one more minute.
        time.sleep(65)
        self.advance(13)
        self.gone(tab)

    def capture(self, js, kind, *, display=False):
        # MediaDevices requires a secure context. The fixture server binds
        # to loopback, but an HTTP fixture.test origin is not trustworthy.
        url = f"{self.fixtures.loopback_origin}/p/capture"
        tab = self.call("tab.open", window=self.window, url=url, foreground=True)["tab"]
        self.browser.wait_for_load(tab, expected_url=url)
        assert self.eval(tab, "isSecureContext && !!navigator.mediaDevices")
        self.button(tab, js + ".then(s => { window.stream = s; })")
        wait_until(lambda: self.eval(tab, "Boolean(window.stream)"), timeout=10, what="capture")
        # A live MediaStreamTrack registers kWebRTC. Archive checks this
        # before Chromium's discard reasons, so all three report "call".
        def track():
            return self.eval(tab, """stream.getTracks().map(t =>
                [t.kind, t.readyState, !!t.getSettings().displaySurface])""")

        assert track() == [[kind, "live", display]], track()
        self.keeps(tab, "call")
        assert track() == [[kind, "live", display]], track()
        self.eval(tab, "stream.getTracks().forEach(t => t.stop()); 0")
        assert self.eval(tab, "stream.getTracks().every(t => t.readyState === 'ended')")
        time.sleep(1)
        self.advance(13)
        self.gone(tab)

    def camera(self):
        self.capture("navigator.mediaDevices.getUserMedia({video: true})", "video")

    def microphone(self):
        self.capture("navigator.mediaDevices.getUserMedia({audio: true})", "audio")

    def screen(self):
        self.capture("navigator.mediaDevices.getDisplayMedia({video: true})", "video", display=True)

    def web_call(self):
        tab = self.open("call")
        self.eval(tab, """(async () => {
          const [a, b] = window.peers = [new RTCPeerConnection(), new RTCPeerConnection()];
          a.onicecandidate = e => b.addIceCandidate(e.candidate);
          b.onicecandidate = e => a.addIceCandidate(e.candidate);
          a.createDataChannel('talk');
          await a.setLocalDescription();
          await b.setRemoteDescription(a.localDescription);
          await b.setLocalDescription();
          await a.setRemoteDescription(b.localDescription);
        })(); 0""")
        self.because(tab, "call")
        self.keeps(tab, "call")
        self.eval(tab, "peers.forEach(peer => peer.close()); 0")
        time.sleep(1)
        self.advance(13)
        self.gone(tab)

    def download(self):
        tab = self.open("download", path="download-trigger")
        self.eval(tab, "document.getElementById('start-download').href = '/download-slow?chunks=100&delay_ms=300'; 0")
        self.call("tab.activate", window=self.window, tab=tab)
        self.click(tab, "#start-download")
        self.because(tab, "download", "on-screen")
        # The download goes on when its tab shows another page.
        url = self.fixtures.url("p/after-download")
        self.call("tab.navigate", tab=tab, url=url)
        self.browser.wait_for_load(tab, expected_url=url)
        self.keeps(tab, "download")

    def loading(self):
        tab, control = self.open("before"), self.open("control")
        self.call("tab.navigate", tab=tab, url=self.fixtures.url("slow?ms=10000"))
        self.because(tab, "loading")
        self.advance(13)
        self.gone(control)
        assert tab in self.tabs(), "a loading tab left"

    def form(self):
        tab = self.open("form", foreground=True)
        self.click(tab, "#draft")
        wait_until(lambda: self.eval(tab, "document.activeElement.id") == "draft",
                   timeout=4, what="focused draft field")
        self.call("input.type", window=self.window, text="half a sentence")
        assert self.eval(tab, "document.querySelector('#draft').value") == "half a sentence"
        self.keeps(tab, "Tab has form interactions")

    def given_file(self):
        """A page that got a file may still send it."""
        tab = self.open("upload")
        self.eval(tab, "document.body.insertAdjacentHTML('afterbegin', '<input id=file type=file>'); 0")
        file = self.browser.profile_dir / "given.txt"
        file.write_text("to send")
        with self.devtools(self.fixtures.url("p/upload")) as page:
            element = page("Runtime.evaluate", expression="document.getElementById('file')")["result"]
            page("DOM.setFileInputFiles", files=[str(file)], objectId=element["objectId"])
        assert self.eval(tab, "document.querySelector('#file').files[0].name") == file.name
        self.because(tab, "Tab has form interactions")
        self.keeps(tab, "Tab has form interactions")
        # The next document has nothing to send.
        url = self.fixtures.url("p/sent")
        self.call("tab.navigate", tab=tab, url=url)
        self.browser.wait_for_load(tab, expected_url=url)
        self.advance(13)
        self.gone(tab)

    def leave_prompt(self):
        tab = self.open("leave")
        self.button(tab, "addEventListener('beforeunload', event => event.preventDefault())")
        self.keeps(tab, "leave-prompt")

    def agent(self):
        """An attached debugger. agent_flows.py has the tools to connect a named agent."""
        tab = self.open("agent")
        with self.devtools(self.fixtures.url("p/agent")):
            self.keeps(tab, "agent")
        time.sleep(1)
        self.advance(13)
        self.gone(tab)

    # The clock

    def clock_set(self):
        """Somebody sets the clock. No tab gets older or stays forever by that."""
        tab = self.open("clock")
        for hours in (24, -48, 24 * 365):
            self.call("archive.advance", seconds=hours * HOUR, jump=True)
            time.sleep(1)
            kept = self.call("archive.keeps", tab=tab)
            assert tab in self.tabs() and -60 < kept["unused_seconds"] < 10 * 60, (hours, kept)
        self.advance(11)
        time.sleep(1)
        assert tab in self.tabs(), "a tab left before 12 hours"
        self.advance(2)
        self.gone(tab)

    def impossible_time(self):
        """A last use in 1976 or in the future counts as now."""
        for name, hours in (("past", -24 * 365 * 50), ("future", 24 * 365)):
            self.call("archive.advance", seconds=hours * HOUR, jump=True)
            self.open(name)
            self.browser.quit()
            self.restart()
            tab = wait_until(lambda: next((
                t["id"] for t in flatten_tree_tabs(self.call("sidebar.tree", window=self.window))
                if t["url"] == self.fixtures.url(f"p/{name}")), None), timeout=15, what="restored tab")
            kept = self.call("archive.keeps", tab=tab)
            assert -60 < kept["unused_seconds"] < 10 * 60, (name, kept)

    def split(self):
        left, right = self.open("left"), self.open("right")
        self.call("split.create", tabs=[left, right], layout="vsep")
        self.call("tab.activate", window=self.window, tab=left)
        control = self.open("control")
        self.advance(13)
        self.gone(control)
        assert {left, right} <= self.tabs(), "a pane on screen left"
        assert self.call("archive.keeps", tab=right)["reason"] == "on-screen"
        # The old root was in the background for 13 hours, like the control.
        self.gone(self.root)
        self.open("after-split", foreground=True)
        self.advance(13)
        self.gone(left)
        assert right not in self.tabs(), "half a split stayed"

    def preview(self):
        self.call("pref.set", name="glance.activation_modifiers", value="alt")
        parent = self.open("parent", foreground=True)
        self.call("input.click", window=self.window, modifiers=["Alt"],
                  target={"surface": "page", "tab": parent, "selector": "#g"})
        wait_until(lambda: self.call("archive.keeps", tab=parent)["reason"] == "preview",
                   timeout=5, what="preview")
        self.keeps(parent, "preview")

    def locked_space(self):
        if sys.platform.startswith("linux"):
            print("locked_space SKIP Space Lock has no Linux backend")
            return
        other = self.call("space.create", window=self.window, name="Locked")["space"]
        tab = self.open("secret", space=other)
        self.call("space.activate", window=self.window, space=other)
        for step in ("toggle", "now"):
            self.call("input.click", window=self.window, button="right",
                      target={"surface": "sidebar", "selector": '[data-open="space-header"]'})
            choose_menu(self.call, self.window, f"space-lock-{step}")
        wait_until(lambda: self.call("ui.state", window=self.window)["space_lock"]["locked"],
                   timeout=8, what="Lock Now")
        self.call("space.activate", window=self.window, space=self.space)
        control = self.open("control-locked")
        self.advance(13)
        self.gone(control)
        assert not [r for r in self.rows() if "secret" in r["url"]], "a locked tab was archived"
        assert self.call("archive.keeps", tab=tab)["reason"] == "locked-space"

    # Close, clear and private windows

    def reasons(self):
        closed = self.open("closed")
        self.call("tab.close", tab=closed)
        wait_until(lambda: self.rows(text="closed"), timeout=5, what="closed row")
        assert self.row("p/closed")["reason"] == CLOSED
        self.open("cleared")
        self.call("command.run", window=self.window, action="close-all-unpinned-tabs")
        wait_until(lambda: self.rows(text="cleared"), timeout=5, what="cleared row")
        assert self.row("p/cleared")["reason"] == CLEARED
        # The filters of the Library.
        assert {r["reason"] for r in self.rows(reason=CLOSED)} == {CLOSED}
        assert self.rows(space="no-such-space") == []

    def private(self):
        before = len(self.rows(limit=1000))
        self.call("input.key", window=self.window, chord="Accel+Shift+P")
        wait_until(lambda: len(self.call("window.list")) == 2, timeout=8, what="private window")
        private = next(w["id"] for w in self.call("window.list") if w["id"] != self.window)
        url = self.fixtures.url("p/private-one")
        tab = self.call("tab.open", window=private, url=url, foreground=False)["tab"]
        self.browser.wait_for_load(tab, expected_url=url)
        self.call("tab.close", tab=tab)
        time.sleep(1)
        assert len(self.rows(limit=1000)) == before, "a private tab was archived"
        try:
            self.call("archive.list", window=private)
        except ProtocolError:
            return
        raise AssertionError("a private window can read the Archive")

    # Restore

    def restore(self):
        first, second, third = (self.open(name) for name in ("one", "two", "three"))
        self.call("tab.navigate", tab=second, url=self.fixtures.url("h/1"))
        self.browser.wait_for_load(second, expected_url=self.fixtures.url("h/1"))
        self.call("tab.activate", window=self.window, tab=second)
        self.click(second, "#next")
        self.browser.wait_for_load(second, expected_url=self.fixtures.url("h/2"))
        before = self.order()
        index = before.index(second)
        self.call("tab.close", tab=second)
        wait_until(lambda: self.rows(text="h/2"), timeout=5, what="row")
        result = self.call("archive.restore", window=self.window, ids=[self.row("h/2")["id"]])
        assert result == {"restored": 1, "homeless": [], "damaged": []}, result
        after = self.order()
        assert after[:index] == before[:index] and after[index + 1:] == before[index + 1:], (before, after)
        history = self.call("tab.get", tab=after[index], history=True)["history"]
        assert [e["url"] for e in history["entries"]][-2:] == [
            self.fixtures.url("h/1"), self.fixtures.url("h/2")], history
        wait_until(lambda: not self.rows(text="h/2"), timeout=5, what="entry of an open tab is hidden")
        assert {first, third} <= self.tabs()

    def deleted_space(self):
        other = self.call("space.create", window=self.window, name="Trip")["space"]
        tab = self.open("trip", space=other)
        self.call("tab.close", tab=tab)
        wait_until(lambda: self.rows(text="trip"), timeout=5, what="row")
        self.call("library.toggle", window=self.window, tab="spaces")
        lib_click(self.browser, self.window, f'.space-card[data-space-id="{other}"] .space-delete')
        lib_click(self.browser, self.window, "#confirm-ok")
        wait_until(lambda: not find_space(self.call("sidebar.tree", window=self.window), other),
                   timeout=5, what="Space deleted")
        entry = self.row("p/trip")["id"]
        asked = self.call("archive.restore", window=self.window, ids=[entry])
        assert asked == {"restored": 0, "homeless": [entry], "damaged": []}, asked
        done = self.call("archive.restore", window=self.window, ids=[entry], space=self.space)
        assert done["restored"] == 1 and done["homeless"] == [], done
        urls = [self.call("tab.get", tab=t)["url"] for t in self.order()]
        assert self.fixtures.url("p/trip") in urls

    def reopen_agrees(self):
        """Reopen Closed Tab and the Archive never offer the same tab twice."""
        a, b = self.open("shut-a"), self.open("shut-b")
        for tab in (a, b):
            self.call("tab.close", tab=tab)
        wait_until(lambda: len(self.rows(text="shut")) == 2, timeout=5, what="rows")
        self.call("input.key", window=self.window, chord="Accel+Shift+T")
        self.browser.wait_for_load(active_tab_id(self.browser, self.window),
                                   expected_url=self.fixtures.url("p/shut-b"))
        wait_until(lambda: len(self.rows(text="shut")) == 1, timeout=5, what="entry of the reopened tab is hidden")
        self.call("archive.restore", window=self.window, ids=[self.row("p/shut-a")["id"]])
        count = len(self.tabs())
        self.call("input.key", window=self.window, chord="Accel+Shift+T")
        time.sleep(1)
        urls = [self.call("tab.get", tab=t)["url"] for t in self.tabs()]
        assert urls.count(self.fixtures.url("p/shut-a")) == 1, (count, urls)

    def reopen_unused(self):
        tab = self.open("stale")
        self.advance(13)
        self.gone(tab)
        self.call("input.key", window=self.window, chord="Accel+Shift+T")
        reopened = wait_until(lambda: (t := active_tab_id(self.browser, self.window))
                             and t != self.root and t, timeout=5, what="reopened tab selected")
        self.browser.wait_for_load(reopened, expected_url=self.fixtures.url("p/stale"))
        assert not self.rows(text="stale"), "the reopened tab stayed in the Archive"

    def restored_then_closed(self):
        """A restored tab has one entry, and that shows its last page."""
        self.call("tab.close", tab=self.open("first-life"))
        wait_until(lambda: self.rows(text="first-life"), timeout=5, what="row")
        entry = self.row("p/first-life")["id"]
        self.call("archive.restore", window=self.window, ids=[entry])
        assert not self.rows(text="life"), "an open tab is in the Archive"
        url = self.fixtures.url("p/second-life")
        self.call("tab.navigate", tab=entry, url=url)
        self.browser.wait_for_load(entry, expected_url=url)
        self.call("tab.close", tab=entry)
        wait_until(lambda: self.rows(text="life"), timeout=5, what="row")
        assert [(r["id"], r["url"], r["reason"]) for r in self.rows(text="life")] == [(entry, url, CLOSED)]

    def restore_then_crash(self):
        """The tab is in the sidebar or in the Archive after a crash, never nowhere."""
        self.call("tab.close", tab=self.open("precious"))
        wait_until(lambda: self.rows(text="precious"), timeout=5, what="row")
        done = self.call("archive.restore", window=self.window, ids=[self.row("p/precious")["id"]])
        assert done["restored"] == 1, done
        self.browser.kill()
        self.restart()
        url = self.fixtures.url("p/precious")
        open_now = [t["url"] for t in flatten_tree_tabs(self.call("sidebar.tree", window=self.window))]
        assert url in open_now or self.rows(text="precious"), "the restored tab is lost"

    def other_window(self):
        """A tab goes back to the window that has its Space."""
        self.call("tab.close", tab=self.open("homeward"))
        wait_until(lambda: self.rows(text="homeward"), timeout=5, what="row")
        entry = self.row("p/homeward")["id"]
        peer = self.call("window.new", synced=False)["window"]
        done = self.call("archive.restore", window=peer, ids=[entry])
        assert done == {"restored": 1, "homeless": [], "damaged": []}, done
        assert entry in self.tabs(), "the tab is not in the window of its Space"

    def damaged(self):
        """A damaged entry opens its last address, or stays and says so."""
        names = ("bad-record", "no-pages", "no-address", "bad-id")
        for name in names:
            self.call("tab.close", tab=self.open(name))
        wait_until(lambda: len(self.rows()) >= 4, timeout=5, what="rows")
        ids = {name: self.row(f"p/{name}")["id"] for name in names}
        self.browser.quit()
        with contextlib.closing(sqlite3.connect(self.database())) as db, db:
            db.execute("UPDATE entries SET record='{broken' WHERE id=?", [ids["bad-record"]])
            db.execute("UPDATE pages SET state=x'0102' WHERE id=?", [ids["bad-record"]])
            for name in ("no-pages", "no-address"):
                db.execute("DELETE FROM pages WHERE id=?", [ids[name]])
            db.execute("UPDATE entries SET url='' WHERE id=?", [ids["no-address"]])
            for table in ("entries", "pages"):
                db.execute(f"UPDATE {table} SET id='bad-id' WHERE id=?", [ids["bad-id"]])
        self.restart()
        done = self.call("archive.restore", window=self.window, ids=[*ids.values(), "bad-id"])
        assert done["restored"] == 2 and done["homeless"] == [], done
        assert sorted(done["damaged"]) == sorted([ids["no-address"], "bad-id"]), done
        for name in names[:2]:
            assert self.call("tab.get", tab=ids[name])["url"] == self.fixtures.url(f"p/{name}")
        assert {"bad-id", ids["no-address"]} <= {row["id"] for row in self.rows()}, "a damaged entry left"

    # Storage

    def clear_data(self):
        """Clear Data and Clear Archive leave no trace in the file."""
        def fill(name):
            tab = self.open(name)
            self.call("tab.set_kind", tab=tab, kind="pinned")
            self.call("tab.close", tab=tab)
            self.call("tab.close", tab=self.open(f"{name}-too"))
            wait_until(lambda: self.rows(text=f"{name}-too"), timeout=5, what="row")

        fill("clearme")
        settings = self.call("tab.open", window=self.window, url="chrome://settings/", foreground=True)["tab"]
        self.browser.wait_for_load(settings, expected_url="chrome://settings/")
        with self.devtools("chrome://settings/") as page:
            page("Runtime.evaluate", expression="chrome.send('clearBrowsingData', "
                                                "['e2e', ['browser.clear_data.browsing_history'], 4])")
        wait_until(lambda: not self.rows(text="clearme"), timeout=15, what="Clear Data")
        fill("wipeme")
        self.call("archive.clear", window=self.window)
        assert not self.rows(text="wipeme"), "Clear Archive left an entry"
        self.browser.quit()
        found = set(re.findall(rb"(?:clear|wipe)me", self.database().read_bytes()))
        assert not found, f"the file still has {found}"
        with contextlib.closing(sqlite3.connect(self.database())) as db:
            for table in ("pages", "icons"):
                [(count,)] = db.execute(f"SELECT COUNT(*) FROM {table}")
                [(entries,)] = db.execute("SELECT COUNT(*) FROM entries")
                assert entries or not count, f"{count} rows without an entry in {table}"

    def crash(self):
        """The entry is on disk before the tab leaves."""
        tab = self.open("crash")
        self.advance(13)
        self.gone(tab)
        self.browser.kill()
        self.browser.relaunch()
        self.window = self.call("window.list")[0]["id"]
        assert self.row("p/crash")["reason"] == UNUSED

    def history_deletion(self):
        for name in ("forget", "remember"):
            self.call("tab.close", tab=self.open(name))
        wait_until(lambda: len(self.rows(limit=1000)) >= 2, timeout=5, what="rows")
        self.call("library.toggle", window=self.window, tab="history")
        url = self.fixtures.url("p/forget")
        lib_click(self.browser, self.window, f'.history-row[data-url="{url}"] .history-forget-btn')
        # Only Forget Site asks for confirmation. Verify the single URL
        # disappeared from history as well as from the Archive.
        wait_until(lambda: all(row["url"] != url for row in self.call(
            "library.history_items", window=self.window, closed_tabs=False)),
            timeout=6, what="forgotten URL removed from History")
        wait_until(lambda: not self.rows(text="forget"), timeout=10, what="entry follows the history")
        assert self.rows(text="remember"), "deleting one page deleted the others"

    def many(self):
        """10,000 entries in the real database: a search stays fast."""
        self.call("tab.close", tab=self.open("many"))
        wait_until(lambda: self.rows(text="many"), timeout=5, what="row")
        self.browser.quit()
        with contextlib.closing(sqlite3.connect(self.database())) as db, db:
            columns = [row[1] for row in db.execute("PRAGMA table_info(entries)")]
            values = {"seq": "NULL", "id": "id || '-' || n", "time": "time - n * 60000000",
                      "title": "title || ' ' || n", "search": "search || ' ' || n"}
            db.execute(f"""WITH RECURSIVE k(n) AS (SELECT 1 UNION ALL SELECT n + 1 FROM k WHERE n < 9999)
                INSERT INTO entries({", ".join(columns)})
                SELECT {", ".join(values.get(name, name) for name in columns)} FROM entries, k
                WHERE entries.search LIKE '%many%'""")
        self.browser.relaunch()
        self.window = self.call("window.list")[0]["id"]
        assert self.call("archive.list", window=self.window)["all"] >= 10000
        times = []
        for text in ("many", "many 1", "many 99", "many 9999", "nothing") * 4:
            started = time.monotonic()
            self.rows(text=text)
            times.append((time.monotonic() - started) * 1000)
        times.sort()
        print("many INFO search ms", [round(t, 1) for t in times], flush=True)
        assert times[len(times) // 2] < 50, times

    # The Library and the note

    def library(self):
        self.call("tab.close", tab=self.open("findme"))
        self.call("input.key", window=self.window, chord="Accel+Shift+L")
        lib_click(self.browser, self.window, '.rail-tab[data-section="archive"]')
        lib_element(self.browser, self.window, ".archive-row")
        panel_read(self.browser, self.window, "library", """(() => {
          const search = document.getElementById('archive-search');
          search.value = 'findme';
          search.dispatchEvent(new Event('input'));
          return true;
        })()""")
        wait_until(lambda: panel_read(self.browser, self.window, "library",
                                      "document.querySelectorAll('.archive-row').length") == 1,
                   timeout=5, what="search result")
        lib_click(self.browser, self.window, ".archive-row .row-main")
        self.browser.wait_for_load(active_tab_id(self.browser, self.window),
                                   expected_url=self.fixtures.url("p/findme"))
        self.call("input.key", window=self.window, chord="Accel+Shift+L")

    def note(self):
        """One note, its Undo, and no second note."""
        tab = self.open("noted")
        self.advance(13)
        self.gone(tab)
        wait_until(lambda: self.notes(), timeout=5, what="the note")
        assert self.notes()[0]["undo"], self.notes()
        # The toast draws after the browser has added it.
        def pressed():
            try:
                self.call("input.click", window=self.window, target={
                    "surface": "toast", "tab": active_tab_id(self.browser, self.window),
                    "selector": '[data-id="archived"] [data-open="toast-button"]'})
            except ProtocolError as error:
                if error.code not in ("no_such_element", "not_visible"):
                    raise
                return False
            return True

        wait_until(pressed, timeout=5, what="Undo button")
        wait_until(lambda: self.fixtures.url("p/noted") in [
            self.call("tab.get", tab=t)["url"] for t in self.tabs()], timeout=10, what="Undo")
        again = self.open("again")
        self.advance(13)
        self.gone(again)
        time.sleep(1)
        assert not self.notes(), "a second note appeared"


FLOWS = [name for name in vars(Flows)
         if not name.startswith("_") and name not in {
             "open", "tabs", "notes", "order", "rows", "row", "advance", "gone", "eval", "click", "button",
             "keeps", "because", "capture", "database", "restart", "devtools"}]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--out-dir", type=Path, default=Path(".re/archive-flows"))
    parser.add_argument("flows", nargs="*", help=", ".join(FLOWS))
    args = parser.parse_args()
    if not __debug__:
        parser.error("assertions must be enabled")
    if unknown := set(args.flows) - set(FLOWS):
        parser.error(f"unknown flows: {', '.join(sorted(unknown))}")
    failed = False
    for name in args.flows or FLOWS:
        fixtures = FixtureServer()
        browser = OpenBackend(
            args.open_binary, fixture_origin=fixtures.origin, log_dir=args.out_dir / name,
            extra_args=["--headless", "--screen-info={3200x2000}",
                        "--use-fake-device-for-media-stream", "--use-fake-ui-for-media-stream",
                        *(["--remote-debugging-port=0"] if name in DEVTOOLS else [])],
        )
        try:
            browser.launch()
            getattr(Flows(browser, fixtures), name)()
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
