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

    def keeps(self, tab, reason, hours=13):
        """tab stays for this reason while a control of the same age leaves."""
        control = self.open(f"control-{reason}")
        self.call("tab.activate", window=self.window, tab=self.root)
        self.advance(hours)
        self.gone(control)
        kept = self.call("archive.keeps", tab=tab)
        assert kept["reason"] == reason and kept["unused_seconds"] > 12 * HOUR, (reason, kept)
        assert tab in self.tabs(), f"{reason}: the tab left the sidebar"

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
        wait_until(lambda: self.call("archive.keeps", tab=tab)["reason"] in ("sound", "on-screen"),
                   timeout=5, what="playback")
        self.keeps(tab, "sound")
        self.eval(tab, "document.getElementById('player').pause(); 0")
        time.sleep(4)
        self.advance(13)
        self.gone(tab)

    def capture(self, js):
        tab = self.open("capture")
        self.button(tab, js + ".then(s => { window.stream = s; })")
        wait_until(lambda: self.eval(tab, "Boolean(window.stream)"), timeout=10, what="capture")
        self.keeps(tab, "capture")
        self.eval(tab, "stream.getTracks().forEach(t => t.stop()); 0")
        time.sleep(1)
        self.advance(13)
        self.gone(tab)

    def camera(self):
        self.capture("navigator.mediaDevices.getUserMedia({video: true})")

    def microphone(self):
        self.capture("navigator.mediaDevices.getUserMedia({audio: true})")

    def screen(self):
        self.capture("navigator.mediaDevices.getDisplayMedia({video: true})")

    def download(self):
        tab = self.open("download", path="download-trigger")
        self.call("tab.activate", window=self.window, tab=tab)
        self.click(tab, "#start-download")
        wait_until(lambda: self.call("archive.keeps", tab=tab)["reason"] in ("download", "on-screen"),
                   timeout=5, what="download")
        self.keeps(tab, "download")

    def form(self):
        tab = self.open("form")
        self.eval(tab, "document.body.insertAdjacentHTML('afterbegin', '<input id=field>'); 0")
        self.call("tab.activate", window=self.window, tab=tab)
        self.click(tab, "#field")
        self.call("input.type", window=self.window, text="half a sentence", surface="page")
        self.keeps(tab, "form")

    def leave_prompt(self):
        tab = self.open("leave")
        self.button(tab, "addEventListener('beforeunload', event => event.preventDefault())")
        self.keeps(tab, "leave-prompt")

    def agent(self):
        """An attached debugger. agent_flows.py has the tools to connect a named agent."""
        tab = self.open("agent")
        port, _ = (self.browser.profile_dir / "DevToolsActivePort").read_text().split("\n", 1)
        with urllib.request.urlopen(f"http://127.0.0.1:{port}/json/list") as reply:
            target = next(t for t in json.load(reply) if t["url"] == self.fixtures.url("p/agent"))
        address = urlsplit(target["webSocketDebuggerUrl"])
        with socket.create_connection((address.hostname, address.port), timeout=5) as link:
            key = base64.b64encode(os.urandom(16)).decode()
            link.sendall(f"GET {address.path} HTTP/1.1\r\nHost: {address.netloc}\r\nUpgrade: websocket\r\n"
                         f"Connection: Upgrade\r\nSec-WebSocket-Key: {key}\r\n"
                         "Sec-WebSocket-Version: 13\r\n\r\n".encode())
            assert b" 101 " in link.recv(4096)
            self.keeps(tab, "agent")
        time.sleep(1)
        self.advance(13)
        self.gone(tab)

    def split(self):
        left, right = self.open("left"), self.open("right")
        self.call("split.create", tabs=[left, right], layout="vsep")
        self.call("tab.activate", window=self.window, tab=left)
        control = self.open("control-split")
        self.advance(13)
        self.gone(control)
        assert {left, right} <= self.tabs(), "a pane on screen left"
        assert self.call("archive.keeps", tab=right)["reason"] == "on-screen"
        self.call("tab.activate", window=self.window, tab=self.root)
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
        self.click(second, "#next")
        self.browser.wait_for_load(second, expected_url=self.fixtures.url("h/2"))
        before = self.order()
        index = before.index(second)
        self.call("tab.close", tab=second)
        wait_until(lambda: self.rows(text="h/2"), timeout=5, what="row")
        result = self.call("archive.restore", window=self.window, ids=[self.row("h/2")["id"]])
        assert result == {"restored": 1, "homeless": []}, result
        after = self.order()
        assert after[:index] == before[:index] and after[index + 1:] == before[index + 1:], (before, after)
        history = self.call("tab.get", tab=after[index], history=True)["history"]
        assert [e["url"] for e in history["entries"]][-2:] == [
            self.fixtures.url("h/1"), self.fixtures.url("h/2")], history
        wait_until(lambda: not self.rows(text="h/2"), timeout=20, what="entry leaves after the restore")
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
        assert asked == {"restored": 0, "homeless": [entry]}, asked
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
        wait_until(lambda: len(self.rows(text="shut")) == 1, timeout=20, what="reopened entry leaves")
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
        self.browser.wait_for_load(active_tab_id(self.browser, self.window),
                                   expected_url=self.fixtures.url("p/stale"))

    # Storage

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
        lib_click(self.browser, self.window, "#confirm-ok")
        wait_until(lambda: not self.rows(text="forget"), timeout=10, what="entry follows the history")
        assert self.rows(text="remember"), "deleting one page deleted the others"

    def many(self):
        """10,000 entries in the real database: a search stays fast."""
        self.call("tab.close", tab=self.open("many"))
        wait_until(lambda: self.rows(text="many"), timeout=5, what="row")
        self.browser.quit()
        [path] = self.browser.profile_dir.glob("*/Open Archive")
        with contextlib.closing(sqlite3.connect(path)) as db, db:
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
             "keeps", "capture"}]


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
                        *(["--remote-debugging-port=0"] if name == "agent" else [])],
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
