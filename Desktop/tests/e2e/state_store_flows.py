"""Exercise the profile sidebar store, one tab order and MoveItems on Open Desktop.

Run state_store_flows.py --open-binary /path/to/chrome [--with-negative] [flow ...].
"""

import argparse
import json
import shutil
import struct
import subprocess
import time
import traceback
from pathlib import Path

from backend_open import OpenBackend
from empty_space_flows import enable_last_tab_per_space
from fixtures_server import FixtureServer
from order_flows import Orders
from protocol import ProtocolError, wait_until
from scenarios.p0 import (bootstrap_start, find_folder_in_tree, find_space, flatten_tree_tabs,
                          wait_durable, withhold_open_session)
from scenarios.p1 import lib_element, set_click
from sync_flows import ControlFailure, new_id, record, remove, snapshot

LOG_TO_STDERR = "--enable-logging=stderr"
# Chromium's ProcessSingletonNotificationCallback rejects a second
# launch if either process is headless. These flows open a second profile.
MULTI_PROFILE = {"first_document", "loading", "profiles", "copied_store"}


def outline(nodes):
    result = []
    for node in nodes:
        if node["type"] == "folder":
            result.append([node["id"], node["name"], node["collapsed"], outline(node["children"])])
        elif node["type"] == "split":
            result.append([node["layout"], [t["id"] for t in node["tabs"]]])
        else:
            result.append(node["tab"]["id"])
    return result


def large_space_names(count):
    # ValidSpace accepts up to 400 UTF-8 bytes per name. Use enough
    # distinct, valid names to cross the session record limits.
    return [f"{index:03} " + "x" * 396 for index in range(count)]


def rewrite_session(path, change):
    """Edit the extra data of each window and tab in a cleartext session file."""
    raw = path.read_bytes()
    assert raw[:8] == struct.pack("<ii", 0x53534E53, 3), raw[:8]
    out, at = [raw[:8]], 8
    while at + 2 <= len(raw):
        [size] = struct.unpack_from("<H", raw, at)
        command = raw[at + 2:at + 2 + size]
        at += 2 + size
        if len(command) == size and size and command[0] in (33, 34):
            # A pickle: payload size, session ID, then two padded strings.
            session, *strings = struct.unpack_from("<i", command, 5)
            offset = 9
            for _ in range(2):
                [length] = struct.unpack_from("<i", command, offset)
                strings.append(command[offset + 4:offset + 4 + length].decode())
                offset += 4 + (length + 3) // 4 * 4
            key, text = strings
            payload = struct.pack("<i", session)
            for value in (key, change(key, text)):
                data = value.encode()
                payload += struct.pack("<i", len(data)) + data + bytes(-len(data) % 4)
            command = command[:1] + struct.pack("<I", len(payload)) + payload
        out.append(struct.pack("<H", len(command)) + command)
    path.write_bytes(b"".join(out))


class Flows:
    def __init__(self, browser, fixtures, negative):
        self.browser = browser
        self.call = browser.call
        self.fixtures = fixtures
        self.negative = negative
        self.profile = browser.profile_dir / "Default"
        self.store = self.profile / "Open Sidebar"
        self.window, self.space, self.root = bootstrap_start(browser, fixtures)

    def target(self, actual, expected, label):
        if actual != expected:
            raise ControlFailure(f"{label}: expected {expected!r}, got {actual!r}")

    def tree(self, window=None):
        return self.call("sidebar.tree", window=window or self.window)

    def tabs(self, window=None):
        return flatten_tree_tabs(self.tree(window))

    def shape(self, window=None):
        """Everything in the sidebar that a user must never lose."""
        tree = self.tree(window)
        return {
            "essentials": [t["id"] for t in tree["essentials"]],
            "spaces": [(s["id"], s["name"], s["icon"], outline(s["pinned"])) for s in tree["spaces"]],
            "pages": {t["id"]: (t["kind"], t["pinned_url"], t["space"], t["folder"])
                      for t in flatten_tree_tabs(tree) if t["kind"] != "normal"},
        }

    def normal(self, space=None, window=None):
        return [n if isinstance(n, str) else n[1]
                for n in outline(find_space(self.tree(window), space or self.space)["tabs"])]

    def selected(self, window=None):
        return self.call("ui.state", window=window or self.window)["content"]["tab"]

    def synced(self):
        return [w["id"] for w in self.call("window.list") if w["kind"] == "normal" and w["synced"]]

    def page(self, name, *, space=None, window=None, foreground=False, **args):
        url = self.fixtures.url(f"p/{name}")
        tab = self.call("tab.open", window=window or self.window, space=space or self.space, url=url,
                        foreground=foreground, **args)["tab"]
        self.browser.wait_for_load(tab, expected_url=url)
        return tab

    def fill(self):
        """An Essential, pins, a nested folder and an empty folder in two Spaces."""
        call = self.call
        self.work = call("space.create", window=self.window, name="Work", icon="💼")["space"]
        self.essential = self.page("essential")
        call("tab.set_kind", tab=self.essential, kind="essential")
        self.pin = self.page("pin")
        call("tab.set_kind", tab=self.pin, kind="pinned")
        self.folder = call("folder.create", tabs=[self.page("in-folder")], name="Travel")["folder"]
        self.nested = self.page("in-nested")
        nested = call("folder.create", tabs=[self.nested], name="Trips")["folder"]
        self.move([nested], "pinned", folder=self.folder)
        call("folder.create", tabs=[], name="Empty", parent=self.folder)
        self.work_pin = self.page("work-pin", space=self.work)
        call("tab.set_kind", tab=self.work_pin, kind="pinned")
        assert self.selected() == self.root
        shape = self.shape()
        assert len(shape["essentials"]) == 1 and len(shape["pages"]) == 5, shape
        return shape

    def move(self, ids, section, *, space=None, window=None, **args):
        self.call("sidebar.move", window=window or self.window, ids=ids, section=section,
                  space=space or self.space, **args)

    def rejected(self, reason, ids, section, **args):
        try:
            self.move(ids, section, **args)
        except ProtocolError as exc:
            assert exc.code == "rejected" and exc.data["reason"] == reason, exc
        else:
            raise AssertionError(f"sidebar.move accepted {ids} to {section} {args}")

    def wait_saved(self, shape):
        """The store holds this sidebar. No session save is waited for."""
        def names(nodes):
            return [name for n in nodes if isinstance(n, list) and len(n) == 4
                    for name in [n[0], *names(n[3])]]

        folders = {f for s in shape["spaces"] for f in names(s[3])}

        def ready():
            if not self.store.exists():
                return False
            saved = json.loads(self.store.read_text())
            return ({t["id"] for t in saved["tabs"]} == set(shape["pages"])
                    and {f["id"] for f in saved["folders"]} == folders
                    and [s["id"] for s in saved["spaces"]] == [s[0] for s in shape["spaces"]])

        wait_until(ready, timeout=5, what="sidebar store written")

    def lose_profile_state(self):
        withhold_open_session(self.browser)
        for path in self.profile.glob("Open Sidebar*"):
            path.unlink()

    def restart(self, *, kill=False):
        (self.browser.kill if kill else self.browser.quit)()
        if self.negative:
            self.lose_profile_state()
        self.browser.relaunch()
        self.window = self.synced()[0]

    def close_window(self, window):
        self.call("window.close", window=window)
        wait_until(lambda: all(w["id"] != window for w in self.call("window.list")),
                   timeout=8, what="window closed")

    def state(self, window=None):
        return self.call("sidebar.store", window=window or self.window)

    def fault(self, step, count=1):
        self.call("sidebar.fault", step=step, count=count)

    def saved_space(self, name):
        return name in [s["name"] for s in json.loads(self.store.read_text())["spaces"]]

    def refuses(self, reason):
        self.rejected(reason, [self.root], "pinned")
        for command, args in (
                ("space.create", {"window": self.window, "name": "Refused"}),
                ("folder.create", {"tabs": [self.root], "name": "Refused"}),
                ("device_sync.apply", {"records": [], "profile": self.state()["id"]})):
            try:
                self.call(command, **args)
            except ProtocolError as exc:
                assert exc.code == "rejected", exc
            else:
                raise AssertionError(f"{command} accepted while the sidebar is {reason}")

    def second_profile(self):
        """Open a window of another profile in the running process."""
        before = {w["id"] for w in self.call("window.list")}
        subprocess.run([self.browser.binary_path, f"--user-data-dir={self.browser.profile_dir}",
                        "--profile-directory=Profile 1", "--no-first-run",
                        "--no-default-browser-check", "--use-mock-keychain", *self.browser.extra_args],
                       timeout=30, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        return wait_until(lambda: next((w["id"] for w in self.call("window.list")
                                        if w["id"] not in before), None),
                          timeout=15, what="window of the second profile")

    def remote_tab(self, key, page, *, space=None, folder=None):
        return record("tab", key, tabId=key, url=self.fixtures.url(f"p/{page}"), title=page,
                      workspaceUuid=space or self.space, pinned=True, essential=False,
                      folderId=folder, containerGuid=None, icon=None, staticLabel=None,
                      hasStaticIcon=False, defaultContainer=False)

    def remote_folder(self, key, *children):
        return record("folder", key, folderId=key, name="Remote", workspaceUuid=self.space,
                      parentFolderId=None, children=list(children))

    def remote_records(self):
        return {r["id"]: r for r in self.call("device_sync.project")["records"]}

    def unique(self, window=None):
        ids = [t["id"] for t in self.tabs(window)]
        assert len(ids) == len(set(ids)), ids

    def check_reopen(self):
        """Finding 1: the sidebar survives its last window. Suspicion 1 with a live process."""
        shape = self.fill()
        self.call("window.new", synced=False)
        self.close_window(self.window)
        assert self.synced() == []
        self.window = self.call("window.new", synced=not self.negative)["window"]
        self.target(self.shape(), shape, "sidebar in a window opened after the last one closed")
        assert not any(t["loaded"] for t in self.tabs() if t["kind"] != "normal")
        self.unique()
        # The closed window is still in Recently Closed. Its pins are open again.
        self.call("input.key", window=self.window, chord="Accel+Shift+T")
        wait_until(lambda: len(self.synced()) == 2, timeout=8, what="closed window reopened")
        for window in self.synced():
            assert self.shape(window) == shape, self.shape(window)
            self.unique(window)
        assert self.fixtures.url("p/start") in [t["url"] for t in self.tabs()]

    def check_little(self):
        """Finding 2: a Little Open page opens a main window with the sidebar."""
        shape = self.fill()
        url = self.fixtures.url("p/little")
        little = self.call("little_window.open", url=url)["window"]
        if self.negative:
            self.call("tab.set_kind", tab=self.pin, kind="normal")
        self.close_window(self.window)
        adopted = self.call("little_window.open_in_space", window=little)
        assert adopted["window"] in self.synced(), adopted
        self.target(self.shape(adopted["window"]), shape, "sidebar in the window that Little Open made")
        [page] = adopted["tabs"]
        assert self.call("tab.get", tab=page)["live_in_window"] == adopted["window"]
        self.unique(adopted["window"])

    def check_setting(self):
        """Finding 3: Open previous windows and tabs is off."""
        shape = self.fill()
        self.call("settings.open", pane="general")
        set_click(self.browser, self.window, "#pref-restore-session")
        wait_until(lambda: self.call("settings.rendered",
                                     selector="#pref-restore-session")["checked"] is False,
                   what="Open previous windows and tabs is off")
        self.call("settings.close")
        for _ in range(2):
            self.restart()
            self.target(self.shape(), shape, "sidebar with the setting off")
            assert self.root not in [t["id"] for t in self.tabs()]
            assert not any(t["loaded"] for t in self.tabs() if t["kind"] != "normal")
            self.unique()

    def check_blank_window(self):
        """Finding 4: only a blank window is open at quit."""
        shape = self.fill()
        blank = self.call("window.new", synced=False)["window"]
        self.close_window(self.window)
        assert self.shape(blank)["pages"] == {}
        self.restart()
        self.target(self.shape(), shape, "sidebar after a quit with only a blank window")
        self.unique()

    def check_crash(self):
        """The process dies 250 ms after a change, long before the session is saved."""
        self.wait_saved(self.fill())
        self.move([self.work_pin], "pinned", folder=self.folder)
        shape = self.shape()

        def saved():
            rows = json.loads(self.store.read_text())["tabs"]
            return any(t["id"] == self.work_pin and t.get("folder") == self.folder for t in rows)

        wait_until(saved, timeout=5, what="last move written")
        self.restart(kill=True)
        self.target(self.shape(), shape, "sidebar after a crash")
        self.unique()

    def check_peers(self):
        """Two synced windows own pins. Quit, start, and close one of them."""
        self.fill()
        peer = self.call("window.new", synced=True)["window"]
        far = self.page("peer-pin", window=peer)
        self.call("tab.set_kind", tab=far, kind="pinned")
        near = self.page("peer-page", window=peer)
        self.move([far], "pinned", neighbor=self.pin, before=True)
        assert self.call("tab.get", tab=far)["live_in_window"] == peer
        shape = self.shape()
        assert self.shape(peer) == shape, self.shape(peer)
        wait_durable(self.browser, [self.root, near])
        self.restart()
        self.target(self.shape(), shape, "sidebar of two windows after a restart")
        windows = self.synced()
        assert len(windows) == 2, windows
        order = self.normal()
        assert {self.root, near} <= set(order), order
        for window in windows:
            assert self.shape(window) == shape and self.normal(window=window) == order
            self.unique(window)
        owner = self.call("tab.get", tab=far)["live_in_window"]
        [other] = set(windows) - {owner}
        self.close_window(owner)
        assert self.shape(other) == shape and {self.root, near} <= set(self.normal(window=other))
        self.unique(other)

    def check_last_tab(self):
        """Closing the last tab of a Space stays there. Accel+W closes the selected
        tabs inside a guard of the strip, so a nested insertion would crash."""
        work = self.call("space.create", window=self.window, name="Work")["space"]
        only = self.page("only", space=work, foreground=True)
        assert self.selected() == only and self.tree()["active_space"] == work
        self.call("input.key", window=self.window, chord="Accel+W")
        wait_until(lambda: only not in [t["id"] for t in self.tabs()], what="last tab closed")
        if self.negative:
            self.call("tab.activate", window=self.window, tab=self.root)
        self.target((self.tree()["active_space"], self.selected()), (work, None),
                    "Space and tab after its last tab closed")
        assert self.call("ui.state", window=self.window)["space_lock"]["blank"]
        # The other Space still opens with its own tab.
        self.call("space.activate", window=self.window, space=self.space)
        assert self.selected() == self.root

    def strip(self):
        [mine] = [w for w in self.fixtures.ext_query({"q": "windows"}) if w["id"] == self.window]
        ids = {t["chrome_tab_id"]: t["id"] for t in self.tabs()}
        shown = [ids[t["id"]] for t in mine["tabs"] if t["id"] in ids]
        return [tab for tab in shown if tab in self.normal()]

    def check_order(self):
        """Finding 7: after a Library reorder, the sidebar still shows the strip."""
        extension = self.fixtures.prepare_test_extension()
        self.call("extensions.load_unpacked", path=str(extension))
        self.fixtures.wait_for_ext(timeout=20)
        a, b, c = (self.page(name) for name in "abc")
        assert self.strip() == self.normal()
        order = [t for t in self.normal() if t != c]
        order.insert(order.index(a) + 1, c)
        if order == self.normal():
            order.remove(c)
            order.insert(order.index(b) + 1, c)
        anchor = order[order.index(c) - 1]
        self.call("library.toggle", window=self.window, tab="spaces")
        lib_element(self.browser, self.window, f'.space-card[data-space-id="{self.space}"]')
        Orders.drag(self, c, anchor, before=False)
        wait_until(lambda: self.normal() == order, timeout=6, what="Library reorder")
        self.call("library.toggle", window=self.window)
        assert self.strip() == order, self.strip()
        before = self.strip()
        new = self.page("new", foreground=True)
        self.target(self.normal(), before if self.negative else self.strip(),
                    "sidebar order after a new tab")
        order = self.normal()
        assert [t for t in order if t != new] == before, order
        wait_durable(self.browser, order)
        self.browser.quit()
        self.browser.relaunch()
        self.window = self.synced()[0]
        assert self.normal() == order, self.normal()

    def check_remembered(self):
        """Finding 9: a Space remembers an Essential and never loads an unrelated pin."""
        enable_last_tab_per_space(self.browser, self.window)
        self.fill()
        quiet = self.call("space.create", window=self.window, name="Quiet")["space"]
        pin = self.page("quiet-pin", space=quiet)
        self.call("tab.set_kind", tab=pin, kind="pinned")
        self.call("tab.activate", window=self.window, tab=self.essential)
        own = self.page("own", space=self.work, foreground=True)
        self.call("space.activate", window=self.window, space=self.space)
        assert self.selected() == self.essential
        wait_durable(self.browser, [own])
        self.browser.quit()
        self.browser.relaunch()
        self.window = self.synced()[0]
        assert self.selected() == self.essential
        self.call("space.activate", window=self.window, space=self.work)
        assert self.selected() == own
        assert not self.call("tab.get", tab=pin)["loaded"]
        if self.negative:
            self.call("tab.activate", window=self.window, tab=pin)
        self.call("space.activate", window=self.window, space=quiet)
        self.target((self.selected(), self.call("tab.get", tab=pin)["loaded"]), (None, False),
                    "Space with a pin that was never selected")
        self.call("space.activate", window=self.window, space=self.space)
        assert self.selected() == self.essential

    def check_new_tabs(self):
        """Finding 11: an unused New Tab page does not outlive its window."""
        kept = []
        for name in ("one", "two"):
            peer = self.call("window.new", synced=True)["window"]
            unused = self.call("tab.open", window=peer, url="chrome://newtab/")["tab"]
            assert self.call("tab.get", tab=unused)["kind"] == "normal"
            kept.append(self.page(name, window=peer))
            if self.negative:
                url = self.fixtures.url("p/used")
                self.call("tab.navigate", tab=unused, url=url)
                self.browser.wait_for_load(unused, expected_url=url)
            self.close_window(peer)
        self.target(sorted(self.normal()), sorted([self.root, *kept]),
                    "tabs after two windows with a New Tab page closed")

    def check_moves(self):
        """MoveItems: each section, folders, splits, two windows and each rejection."""
        shape = self.fill()
        a, b, c, d = (self.page(name) for name in "abcd")
        nonces = {t: self.call("page.nonce.set", tab=t)["nonce"] for t in (a, b, c, d, self.pin)}
        self.move([a, b, c, d], "normal", neighbor=self.root)
        start = self.normal()
        assert start[0] == self.root and set(start[1:]) == {a, b, c, d}, start
        w, x, y, z = start[1:]
        self.move([z], "normal", neighbor=w, before=True)
        expected = [self.root, w, x, y, z] if self.negative else [self.root, z, w, x, y]
        self.target(self.normal(), expected, "one tab before its neighbor")
        # A set keeps its own order.
        self.move([y, z], "normal", neighbor=w)
        assert self.normal() == [self.root, w, z, y, x], self.normal()

        # A pane takes its split along, including into and out of Essentials.
        self.call("split.create", tabs=[z, y], layout="vsep")
        self.move([y], "normal", neighbor=self.root, before=True)
        assert self.normal() == [[z, y], self.root, w, x], self.normal()
        self.move([y], "essential", neighbor=self.essential)
        assert self.shape()["essentials"] == [self.essential, [z, y]], self.shape()["essentials"]
        self.move([y], "normal", neighbor=self.root, before=True)
        assert self.normal() == [[z, y], self.root, w, x], self.normal()

        # Into a folder in another Space, beside a neighbor.
        inside = find_folder_in_tree(self.tree(), self.folder)["children"]
        first = next(n["tab"]["id"] for n in inside if n["type"] == "tab")
        self.move([w], "pinned", folder=self.folder, neighbor=first, before=True)
        assert outline(find_folder_in_tree(self.tree(), self.folder)["children"])[:2] == [w, first]
        self.move([self.folder], "pinned", space=self.work, neighbor=self.work_pin, before=True)
        work = outline(find_space(self.tree(), self.work)["pinned"])
        assert work[0][0] == self.folder and work[1] == self.work_pin, work
        for tab in (w, first, self.nested):
            assert self.call("tab.get", tab=tab)["space"] == self.work
        assert self.tree()["active_space"] == self.space

        # Essentials have an order too.
        self.move([x], "essential", neighbor=self.essential, before=True)
        assert self.shape()["essentials"] == [x, self.essential]
        self.move([x], "essential", neighbor=self.essential)
        assert self.shape()["essentials"] == [self.essential, x]
        self.move([x], "normal", neighbor=self.root)
        assert self.normal() == [[z, y], self.root, x], self.normal()

        # A neighbor in another window does not change the owner.
        peer = self.call("window.new", synced=True)["window"]
        far = self.page("far", window=peer)
        self.move([far], "normal", neighbor=self.root)
        assert self.call("tab.get", tab=far)["live_in_window"] == peer
        for window in (self.window, peer):
            order = self.normal(window=window)
            assert order[order.index(self.root) + 1] == far, order
        self.close_window(peer)
        order = self.normal()
        assert order[order.index(self.root) + 1] == far, order

        before = self.tree()
        missing = "00000000-0000-4000-8000-000000000000"
        self.rejected("unknown-space", [x], "normal", space=missing)
        self.rejected("unknown-tab", [missing], "normal")
        self.rejected("unknown-tab", [], "normal")
        self.rejected("unknown-folder", [x], "pinned", folder=missing)
        self.rejected("unknown-folder", [x], "normal", space=self.work, folder=self.folder)
        self.rejected("invalid-neighbor", [x], "normal", neighbor=self.work_pin)
        self.rejected("invalid-neighbor", [x], "normal", neighbor=x)
        self.rejected("unsupported-section", [self.folder], "normal")
        child = next(f for f in work[0][3] if isinstance(f, list))[0]
        self.rejected("folder-cycle", [self.folder], "pinned", space=self.work, folder=child)
        assert self.tree() == before, "a rejected move changed the sidebar"
        for tab, nonce in nonces.items():
            assert self.call("page.nonce.get", tab=tab)["nonce"] == nonce, "a move reloaded a page"

        assert set(shape["pages"]) < set(self.shape()["pages"])
        shape = self.shape()
        self.browser.quit()
        self.browser.relaunch()
        self.window = self.synced()[0]
        assert self.shape() == shape, self.shape()

    def sessions(self):
        """The session files of the stopped profile, from old to new."""
        # Chromium prefers this copy. It has the same commands, encrypted.
        shutil.rmtree(self.profile / "Sessions_Encrypted", ignore_errors=True)
        files = sorted((self.profile / "Sessions").glob("Session_*"))
        assert files, "no cleartext session to rewrite"
        return files

    def check_first_document(self):
        """With no store, the live restored windows supply the first document."""
        self.wait_saved(self.fill())
        self.fault("write", 1000)
        other = self.second_profile()
        wait_until(lambda: self.state(other)["settled"], what="second profile")
        space = self.call("space.create", window=other, name="First")["space"]
        pin = self.page("first", window=other, space=space, foreground=True)
        self.call("tab.set_kind", tab=pin, kind="pinned")
        shape = self.shape(other)
        wait_durable(self.browser, [pin])
        path = self.browser.profile_dir / "Profile 1" / "Open Sidebar"
        assert not path.exists() and not self.state(other)["durable"]
        self.browser.quit()
        assert not path.exists()
        if self.negative:
            shutil.rmtree(path.parent / "Sessions")
            shutil.rmtree(path.parent / "Sessions_Encrypted", ignore_errors=True)
        self.browser.relaunch()
        if not any(self.shape(w) == shape for w in self.synced()):
            self.second_profile()
        wait_until(path.exists, what="first document")
        doc = json.loads(path.read_text())
        self.target([row["id"] for row in doc["tabs"]], [pin], "first restored pin")
        assert any(self.shape(w) == shape for w in self.synced())

    def check_damaged(self):
        """A damaged store is kept, reported and replaced by the last good copy."""
        shape = self.fill()
        self.wait_saved(shape)
        backup = self.store.with_name("Open Sidebar.bak")
        # A second write moves the full sidebar to the last good copy.
        self.call("space.activate", window=self.window, space=self.work)

        def rotated():
            return (json.loads(self.store.read_text())["active"] == self.work and backup.exists()
                    and len(json.loads(backup.read_text())["tabs"]) == len(shape["pages"]))

        wait_until(rotated, timeout=5, what="last good copy")
        self.browser.quit()
        broken = self.store.read_bytes()[:200]
        self.store.write_bytes(broken)
        if self.negative:
            backup.write_bytes(b"{}")
        self.browser.relaunch()
        self.window = self.synced()[0]
        self.target(self.shape(), shape, "sidebar from the last good copy")
        [kept] = self.profile.glob("Open Sidebar.damaged-*")
        assert kept.read_bytes() == broken
        log = (self.browser.log_dir / "open-stderr.log").read_text(errors="replace")
        assert "The sidebar file is damaged" in log and "Restored the last good sidebar" in log
        self.wait_saved(shape)

        # With both copies damaged, both are kept and nothing stands in for them.
        self.browser.quit()
        for path in (self.store, backup):
            path.write_text("damaged " + path.name)
        self.browser.relaunch()
        self.window = self.synced()[0]
        assert self.shape()["pages"] == {}, self.shape()
        assert self.state()["notice"] == "lost", self.state()
        texts = {p.read_bytes() for p in self.profile.glob("Open Sidebar*damaged-*")}
        assert {broken, b"damaged Open Sidebar", b"damaged Open Sidebar.bak"} <= texts, texts

        # A crash before the new file exists. The kept files still say that this
        # profile had a store and the loss notice must still appear.
        self.browser.quit()
        for path in (self.store, backup):
            path.unlink(missing_ok=True)
        self.browser.relaunch()
        self.window = self.synced()[0]
        assert self.shape()["pages"] == {} and self.state()["notice"] == "lost", self.state()

    def check_closed_tabs(self):
        """Suspicion 1: Recently Closed after a restart cannot duplicate a live tab."""
        self.fill()
        gone = self.page("gone")
        peer = self.call("window.new", synced=True)["window"]
        self.page("returned", window=peer)
        self.close_window(peer)
        self.call("tab.close", tab=gone)
        wait_durable(self.browser, [self.root])
        self.browser.quit()
        self.browser.relaunch()
        self.window = self.synced()[0]
        url = self.fixtures.url("p/gone")
        assert url not in [t["url"] for t in self.tabs()]
        for _ in range(0 if self.negative else 4):
            self.call("input.key", window=self.window, chord="Accel+Shift+T")
            self.unique()
        try:
            wait_until(lambda: url in [t["url"] for t in self.tabs()], timeout=5, what="tab reopened")
        except TimeoutError as exc:
            raise ControlFailure("Reopen Closed Tab after a restart") from exc
        self.unique()

    def check_container(self):
        """Suspicion 3: deleting a Container deletes its data."""
        def read(tab):
            return self.call("page.eval", target={"tab": tab},
                             js="[localStorage.getItem('jar'), document.cookie]")

        jar = self.call("container.create", name="Retired")["container"]
        victim = self.page("jar", container=jar)
        for tab, value in ((self.root, "default"), (victim, "retired")):
            self.call("page.eval", target={"tab": tab},
                      js=f"(localStorage.jar = '{value}', document.cookie = 'jar={value}; max-age=9999')")
        assert read(victim) == ["retired", "jar=retired"], read(victim)
        self.call("tab.close", tab=victim)
        if not self.negative:
            row = f'.container-row[data-container-id="{jar}"]'
            self.call("settings.open", pane="containers")
            set_click(self.browser, self.window, row + " .container-delete")
            wait_until(lambda: self.call("settings.rendered", selector=row) is None,
                       timeout=6, what="Container removed")
            self.call("settings.close")
            # Device sync can bring back the same Container ID.
            restored = record("container", jar, guid=jar, name="Retired", color="", icon="")
            assert self.call("device_sync.apply", records=[restored])["failed"] == []

        def cleared():
            tab = self.page("jar", container=jar)
            data = read(tab)
            self.call("tab.close", tab=tab)
            return data == [None, ""]

        try:
            wait_until(cleared, timeout=10, interval=0.5, what="Container data cleared")
        except TimeoutError as exc:
            raise ControlFailure("Container data after its Container was deleted") from exc
        assert read(self.root) == ["default", "jar=default"], read(self.root)

    def check_failed_write(self):
        """Findings 7 and 17: a failed write is reported, retried and never counted as saved."""
        self.wait_saved(self.fill())
        self.fault("write", 1000 if self.negative else 2)
        self.call("space.create", window=self.window, name="Later")
        store = wait_until(lambda: (s := self.state())["notice"] and s, timeout=5, what="notice")
        assert store["notice"] == "write-failed", store
        assert int(store["committed"]) < int(store["dirty"]), store
        assert not self.saved_space("Later")
        self.call("input.click", window=self.window,
                  target={"surface": "sidebar", "selector": "[data-open=store-notice][shown]"})
        try:
            wait_until(lambda: self.saved_space("Later"), timeout=8, what="retry")
        except TimeoutError as exc:
            raise ControlFailure("sidebar after two failed writes") from exc
        wait_until(lambda: (s := self.state())["notice"] == "" and s["committed"] == s["dirty"],
                   timeout=5, what="notice gone")

        # The user quits while a write fails. The quit tries once more.
        self.fault("write", 1)
        self.call("space.create", window=self.window, name="Last")
        wait_until(lambda: self.state()["notice"], timeout=5, what="notice")
        self.browser.quit()
        assert self.saved_space("Last")

        # The user quits right after an edit, and the only write of the quit fails.
        self.browser.relaunch()
        self.window = self.synced()[0]
        self.fault("write", 1)
        self.call("space.create", window=self.window, name="Now")
        self.browser.quit()
        assert self.saved_space("Now")

    def check_failed_backup(self):
        """Finding 8: without a new safety copy, the good file is not replaced."""
        self.wait_saved(self.fill())
        wait_until(lambda: (s := self.state())["committed"] == s["dirty"], what="write settled")
        before = self.store.read_bytes()
        self.fault("none" if self.negative else "backup", 2)
        self.call("space.create", window=self.window, name="Later")
        try:
            wait_until(lambda: self.state()["notice"] == "backup-failed", timeout=3, what="notice")
        except TimeoutError as exc:
            raise ControlFailure("notice of a failed safety copy") from exc
        assert self.store.read_bytes() == before
        wait_until(lambda: self.saved_space("Later"), timeout=8, what="retry")

    def check_crash_between(self):
        """The process dies after the safety copy and before the new file."""
        shape = self.fill()
        self.wait_saved(shape)
        wait_until(lambda: (s := self.state())["committed"] == s["dirty"], what="write settled")
        self.fault("crash-after-backup")
        self.call("space.create", window=self.window, name="Lost with the crash")
        wait_until(lambda: self.browser._proc.poll() is not None, timeout=8, what="crash")
        self.browser.kill()
        assert self.store.read_bytes() == self.store.with_name("Open Sidebar.bak").read_bytes()
        if self.negative:
            self.lose_profile_state()
        self.browser.relaunch()
        self.window = self.synced()[0]
        self.target(self.shape(), shape, "sidebar after a crash between the two files")
        self.unique()

    def check_unknown_version(self):
        """An unknown version in either file protects both copies."""
        shape = self.fill()
        self.wait_saved(shape)
        self.browser.quit()
        backup = self.store.with_name("Open Sidebar.bak")
        good = self.store.read_bytes()
        for path, version in ((self.store, 1), (self.store, 4), (backup, 1)):
            self.store.write_bytes(good)
            backup.write_bytes(good)
            if not self.negative:
                path.write_text(json.dumps({"version": version, "tabs": "unknown"}))
            before = [f.read_bytes() for f in (self.store, backup)]
            self.browser.relaunch()
            self.window = self.synced()[0]
            self.target(self.state()["state"], "read-only", f"version {version} in {path.name}")
            assert self.state()["notice"] == "unknown-version", self.state()
            self.refuses("sidebar-read-only")
            self.browser.quit()
            assert [f.read_bytes() for f in (self.store, backup)] == before
            assert not list(self.profile.glob("Open Sidebar*damaged-*"))

    def check_unreadable(self):
        """Finding 9: a file that cannot be read is not a damaged file."""
        shape = self.fill()
        self.wait_saved(shape)
        self.browser.quit()
        good = self.store.read_bytes()
        if not self.negative:
            self.store.chmod(0)
        self.browser.relaunch()
        self.window = self.synced()[0]
        self.target(self.state()["notice"], "unreadable", "notice for an unreadable file")
        self.refuses("sidebar-read-only")
        self.browser.quit()
        self.store.chmod(0o600)
        assert self.store.read_bytes() == good
        self.browser.relaunch()
        self.window = self.synced()[0]
        assert self.shape() == shape, self.shape()

    def check_invalid(self):
        """Finding 14: a file that would crash a reader is damaged as a whole."""
        self.fill()
        self.call("tab.set_kind", tab=self.page("beside"), kind="pinned")
        shape = self.shape()
        self.wait_saved(shape)
        self.browser.quit()
        good = json.loads(self.store.read_text())
        backup = self.store.with_name("Open Sidebar.bak")
        beside = [t["id"] for t in good["tabs"] if t["space"] == self.space and "folder" not in t]
        assert len(beside) == 2, beside

        def shared_id(doc):
            doc["folders"][0]["id"] = doc["tabs"][0]["id"]

        def broken_theme(doc):
            doc["spaces"][0]["theme"] = "{"

        def empty_split(doc):
            doc["splits"] = [{"id": "0" * 32, "layout": "vsep", "tabs": beside}]

        def shared_pane(doc):
            doc["splits"] = [{"id": digit * 32, "layout": "vsep", "tabs": beside} for digit in "12"]

        for change in (shared_id, broken_theme, empty_split, shared_pane):
            backup.write_text(json.dumps(good))
            broken = json.loads(json.dumps(good))
            change(broken)
            self.store.write_text(json.dumps(broken))
            if self.negative:
                backup.unlink()
            self.browser.relaunch()
            self.window = self.synced()[0]
            self.target(self.shape(), shape, f"sidebar after {change.__name__}")
            self.browser.quit()
        # Sync cannot bring in such a file either.
        self.browser.relaunch()
        self.window = self.synced()[0]
        clash = self.remote_folder(self.pin)
        assert self.call("device_sync.apply", records=[clash])["failed"] == [self.pin]
        assert self.shape() == shape

    def check_loading(self):
        """Findings 11 and 22: a slow disk shows a window, and an edit waits for it."""
        self.wait_saved(self.fill())
        # Session restore waits for the sidebar before it reconciles pins.
        # Exercise opening a new window instead. Use Settings because Chromium
        # protects the startup preference against edits to Preferences on Mac.
        second = self.second_profile()
        self.call("window.focus", window=second)
        self.call("settings.open", pane="general")
        if self.call("settings.state")["restore_session"]:
            set_click(self.browser, second, "#pref-restore-session")
        wait_until(lambda: self.call("settings.state")["restore_on_startup"] == 5,
                   what="open a new tab on startup")
        self.call("settings.close")
        self.browser.quit()
        self.browser.extra_args.append("--profile-directory=Default")
        try:
            self.browser.relaunch()
        finally:
            self.browser.extra_args.pop()
        self.window = self.synced()[0]
        assert len(self.call("window.list")) == 1
        if not self.negative:
            self.fault("slow-read")
        window = self.second_profile()
        self.target(self.state(window)["state"], "loading", "sidebar of a profile on a slow disk")
        start = time.monotonic()
        self.call("ui.state", window=window)
        assert time.monotonic() - start < 1, "the UI thread waits for the disk"
        space = self.call("space.create", window=window, name="Early")["space"]
        assert self.state(window)["state"] == "ready", self.state(window)
        assert space in [s["id"] for s in self.tree(window)["spaces"]]
        other = self.browser.profile_dir / "Profile 1" / "Open Sidebar"
        wait_until(lambda: other.exists() and space in other.read_text(), timeout=5, what="saved")

    def check_profiles(self):
        """Findings 2 and 3: two profiles hold the same IDs, and a batch keeps its profile."""
        shape = self.fill()
        mine = self.state()["id"]
        second = self.second_profile()
        wait_until(lambda: self.state(second)["settled"], what="second profile loaded")
        theirs = self.state(second)["id"]
        assert mine and theirs and mine != theirs
        their_space = self.tree(second)["active_space"]
        self.call("window.focus", window=second)
        # The same pin, in both profiles at once.
        result = self.call("device_sync.apply", profile=theirs,
                           records=[self.remote_tab(self.pin, "theirs", space=their_space)])
        assert result == {"failed": [], "profile": theirs}, result
        page = {t["id"]: t["pinned_url"] for t in self.tabs(second)}
        self.target(page.get(self.pin), self.fixtures.url("p/theirs"), "pin of the second profile")
        assert self.shape() == shape, self.shape()
        # The second profile is in front, but this batch began in the first one.
        change = self.remote_tab(self.pin, "mine")
        self.call("device_sync.apply", profile=theirs if self.negative else mine, records=[change])
        pages = {t["id"]: t["pinned_url"] for t in self.tabs()}
        self.target(pages[self.pin], self.fixtures.url("p/mine"), "pin of the first profile")
        page = {t["id"]: t["pinned_url"] for t in self.tabs(second)}
        assert page[self.pin] == self.fixtures.url("p/theirs"), page
        self.close_window(self.window)
        try:
            self.call("device_sync.apply", profile=mine, records=[change])
        except ProtocolError as exc:
            assert exc.data["reason"] == "profile-unavailable", exc
        else:
            raise AssertionError("a batch moved to another profile")

    def check_remote_folder(self):
        """Finding 6: another device deletes a folder that has an unsent local tab."""
        folder, known, below = new_id(), new_id(), new_id()
        assert self.call("device_sync.apply", records=[
            self.remote_folder(folder, known), self.remote_tab(known, "known", folder=folder),
            self.remote_tab(below, "below")])["failed"] == []
        self.move([below], "pinned", neighbor=folder)
        sent = snapshot(self.remote_records())
        local = self.page("local")
        self.move([local], "pinned", folder=folder)
        inner = self.call("folder.create", tabs=[self.page("inner")], name="Mine",
                          parent=folder)["folder"]
        if self.negative:
            sent = snapshot(self.remote_records())
        result = self.call("device_sync.apply", records=[remove(folder)], uploaded=sent)
        assert result["failed"] == [], result
        pinned = outline(find_space(self.tree(), self.space)["pinned"])
        assert find_folder_in_tree(self.tree(), folder) is None
        self.target([n if isinstance(n, str) else n[0] for n in pinned], [local, inner, below],
                    "place of the deleted folder")
        assert known not in [t["id"] for t in self.tabs()]
        # Without a record of what the other device knew, nothing closes.
        result = self.call("device_sync.apply", records=[remove(inner)])
        assert result["failed"] == []
        pinned = outline(find_space(self.tree(), self.space)["pinned"])
        assert len(pinned) == 3 and all(isinstance(n, str) for n in pinned), pinned

    def check_unsynced(self):
        """Finding 12: a closed unsynced window comes back unsynced."""
        shape = self.fill()
        window = self.call("window.new", synced=self.negative)["window"]
        space = self.call("space.create", window=window, name="Alone")["space"]
        self.page("alone", space=space, window=window, foreground=True)
        known = {w["id"] for w in self.call("window.list")}
        self.close_window(window)
        self.call("input.key", window=self.window, chord="Accel+Shift+T")
        window = wait_until(lambda: next((w["id"] for w in self.call("window.list")
                                          if w["id"] not in known), None),
                            timeout=8, what="window reopened")
        self.target(window in self.synced(), False, "reopened window shares the sidebar")
        tree = self.tree(window)
        assert tree["active_space"] == space and find_space(tree, space)["name"] == "Alone", tree
        [tab] = [t for t in self.tabs(window) if t["url"] == self.fixtures.url("p/alone")]
        assert tab["space"] == space, tab
        assert self.shape(window)["pages"] == {} and self.shape() == shape

    def check_lost_container(self):
        """Finding 13: a pin can use the default jar only after confirmation."""
        def markers(tab):
            return self.call("page.eval", target={"tab": tab},
                             js="[localStorage.getItem('jar'), document.cookie]")

        jar = self.call("container.create", name="Gone")["container"]
        pin = self.page("jar", container=jar)
        for tab, value in ((self.root, "default"), (pin, "gone")):
            self.call("page.eval", target={"tab": tab},
                      js=f"(localStorage.jar = '{value}', document.cookie = 'jar={value}; path=/; max-age=9999')")
            assert markers(tab) == [value, f"jar={value}"]
        self.call("tab.set_kind", tab=pin, kind="pinned")
        self.page("other", foreground=True)
        self.wait_saved(self.shape())
        self.browser.quit()
        path = self.profile / "Preferences"
        prefs = json.loads(path.read_text())
        if not self.negative:
            del prefs["open"]["containers"][jar]
        path.write_text(json.dumps(prefs))
        self.browser.relaunch()
        self.window = self.synced()[0]
        assert not self.call("tab.get", tab=pin)["loaded"]
        self.call("tab.activate", window=self.window, tab=pin)
        time.sleep(1.5)
        info = self.call("tab.get", tab=pin)
        # A live renderer can still be waiting for the answer. Check the
        # document itself before accepting the question.
        self.target(markers(pin) if info["loaded"] else None, None,
                    "page of a missing container before confirmation")
        assert info["container"] == jar, info
        # Yes in the question: open it without a container.
        self.call("input.key", window=self.window, chord="Enter")
        wait_until(lambda: markers(pin) == ["default", "jar=default"],
                   timeout=8, what="pin opened with only the default storage")
        info = self.browser.wait_for_load(pin, expected_url=self.fixtures.url("p/jar"))
        assert info["container"] in ("", None) and info["kind"] == "pinned", info

    def check_container_pins(self):
        """Finding 13: deleting a container asks about its pins."""
        for answer in ("keep", "remove"):
            jar = self.call("container.create", name="Asked")["container"]
            pin = self.page("jar", container=jar)
            self.call("tab.set_kind", tab=pin, kind="pinned")
            row = f'.container-row[data-container-id="{jar}"]'
            self.call("settings.open", pane="containers")
            set_click(self.browser, self.window, row + " .container-delete")
            wait_until(lambda: (m := self.call("settings.rendered", selector="#container-delete-msg"))
                       and "1 pinned tab" in m["text"], timeout=6, what="question about the pin")
            button = "confirm" if answer == "remove" or self.negative else "keep"
            set_click(self.browser, self.window, f"#container-delete-{button}")
            wait_until(lambda: self.call("settings.rendered", selector=row) is None,
                       timeout=6, what="Container removed")
            self.call("settings.close")
            left = [t for t in self.tabs() if t["id"] == pin]
            self.target(len(left), int(answer == "keep"), f"pins after {answer}")
            for tab in left:
                assert tab["container"] in ("", None) and not tab["loaded"], tab

    def check_split(self):
        """Findings 15 to 17: a split is pinned, moved, restored and separated as one item."""
        def shown(section="pinned"):
            return outline(find_space(self.tree(), self.space)[section])

        a, b, c = (self.page(name) for name in "abc")
        self.call("tab.set_kind", tab=c, kind="pinned")
        self.call("split.create", tabs=[a, b], layout="hsep")
        if self.negative:
            self.call("tab.close", tab=b)
        self.call("tab.set_kind", tab=a, kind="pinned")
        self.target(["hsep", [a, b]] in shown(), True, "split after Pin Tab")
        self.move([b], "pinned", neighbor=c, before=True)
        assert shown() == [["hsep", [a, b]], c], shown()
        self.move([a], "normal")
        assert ["hsep", [a, b]] in shown("tabs") and shown() == [c], shown("tabs")
        self.move([a], "pinned", neighbor=c)
        shape = self.shape()

        # The session is older than the file: it has the panes, and no split.
        def row():
            rows = json.loads(self.store.read_text())["splits"]
            return next((r["layout"] for r in rows if r["tabs"] == [a, b]), None)

        wait_until(lambda: row() == "hsep", timeout=5, what="split saved")
        self.restart(kill=True)
        assert self.shape() == shape, self.shape()

        # A split that is not on screen separates without a move of a tab.
        self.call("tab.activate", window=self.window, tab=c)
        [split] = [key for key, r in self.remote_records().items() if r["kind"] == "split"]
        assert self.call("device_sync.apply", records=[remove(split)])["failed"] == []
        assert shown() == [c, a, b], shown()
        wait_until(lambda: row() is None, timeout=5, what="separated split saved")
        self.restart(kill=True)
        assert shown() == [c, a, b], shown()

    def check_split_beside(self):
        """Finding 15: a split that is pinned beside a pinned split stays a split."""
        first, second = ([self.page(name) for name in names] for names in ("ab", "cd"))
        self.call("split.create", tabs=first, layout="hsep")
        self.call("split.create", tabs=second, layout="vsep")
        if self.negative:
            self.call("tab.close", tab=second[1])
        for tab in (first[0], second[0]):
            self.call("tab.set_kind", tab=tab, kind="pinned")
        shown = outline(find_space(self.tree(), self.space)["pinned"])
        self.target(sorted(shown), [["hsep", first], ["vsep", second]], "two pinned splits")
        self.move([first[1]], "normal")
        assert outline(find_space(self.tree(), self.space)["pinned"]) == [["vsep", second]]
        assert ["hsep", first] in outline(find_space(self.tree(), self.space)["tabs"])

    def check_split_windows(self):
        """Findings 16 and 26: the store decides who is in a split, not the session."""
        a, b, c = (self.page(name) for name in "abc")
        split = self.call("split.create", tabs=[a, b], layout="vsep")["split"]
        for tab in (a, c):
            self.call("tab.set_kind", tab=tab, kind="pinned")
        # The only tab of its window is one of the panes.
        peer = self.call("window.new", synced=True)["window"]
        far = self.page("far", window=peer)
        self.call("tab.set_kind", tab=far, kind="pinned")
        wait_durable(self.browser, [self.root, a, b, c, far])
        self.browser.quit()
        doc = json.loads(self.store.read_text())
        assert [(r["id"], r["tabs"]) for r in doc["splits"]] == [(split, [a, b])], doc["splits"]
        if not self.negative:
            doc["splits"] = [{"id": split, "layout": "vsep", "tabs": [b, c]},
                             {"id": "1" * 32, "layout": "hsep", "tabs": [a, far]}]
        self.store.write_text(json.dumps(doc))
        self.browser.relaunch()
        self.window = self.synced()[0]
        shown = outline(find_space(self.tree(), self.space)["pinned"])
        self.target(sorted(n for n in shown if isinstance(n, list)),
                    [["hsep", [a, far]], ["vsep", [b, c]]], "splits of the store")
        assert len(self.synced()) == 2, self.synced()
        self.unique()
        self.restart()
        assert outline(find_space(self.tree(), self.space)["pinned"]) == shown

    def check_copied_store(self):
        """Finding 3: a sidebar file that was copied to another profile is another sidebar."""
        shape = self.fill()
        self.wait_saved(shape)
        wait_until(lambda: (s := self.state())["committed"] == s["dirty"], what="write settled")
        other = self.browser.profile_dir / "Profile 1"
        other.mkdir()
        if not self.negative:
            shutil.copy(self.store, other / "Open Sidebar")
        second = self.second_profile()
        wait_until(lambda: self.state(second)["settled"], what="second profile loaded")
        self.target(self.shape(second), shape, "copied sidebar")
        mine, theirs = self.state()["id"], self.state(second)["id"]
        assert mine and theirs and mine != theirs
        self.call("window.focus", window=second)
        change = self.remote_tab(self.pin, "changed")
        result = self.call("device_sync.apply", profile=mine, records=[change])
        assert result == {"failed": [], "profile": mine}, result
        page = {t["id"]: t["pinned_url"] for t in self.tabs()}
        assert page[self.pin] == self.fixtures.url("p/changed"), page
        assert self.shape(second) == shape

    def check_archive_reopen(self):
        """R3.14. A second insertion must not inherit a deletion deadline."""
        self.wait_saved(self.fill())
        gone = self.page("kept")
        self.call("tab.close", tab=gone)

        def archived():
            rows = self.call("archive.list", window=self.window, limit=1000)["rows"]
            return gone in [row["id"] for row in rows]

        wait_until(archived, what="closed tab in Archive")
        time.sleep(11)  # Drain any earlier timer.
        start = time.monotonic()
        other = self.page("starts-timer")
        wait_durable(self.browser, [other])
        time.sleep(max(0, start + 9 - time.monotonic()))
        done = self.call("archive.restore", window=self.window, ids=[gone], space=self.space)
        assert done["restored"] == 1 and not archived()
        time.sleep(max(0, start + 10.6 - time.monotonic()))
        assert not self.call("session.status", tab=gone)["saved"], "missed the unsaved interval"
        self.browser.kill()
        if self.negative:
            withhold_open_session(self.browser)
            for path in self.profile.glob("*Archive*"):
                if path.is_file():
                    path.unlink()
        self.browser.relaunch()
        self.window = self.synced()[0]
        self.target(archived(), True, "Archive copy of an unsaved reopened tab")

    def check_import_close(self):
        """R3.8. Close a pin after batch one and before its split exists."""
        source = self.browser.profile_dir / "Zen" / "test.Default"
        source.mkdir(parents=True)
        tabs = [{"zenSyncId": str(i), "zenWorkspace": "w", "pinned": True,
                 "groupId": "pair" if i < 2 else "",
                 "entries": [{"url": self.fixtures.url(f"p/part-{i}")}]} for i in range(12)]
        tree = {"children": [{"type": "leaf", "tabId": str(i)} for i in range(2)]}
        data = json.dumps({"spaces": [{"uuid": "w", "name": "Batch"}], "tabs": tabs,
                           "splitViewData": [{"groupId": "pair", "layoutTree": tree}]}).encode()
        # A single LZ4 literal run, with the source browser's header.
        runs, tail = divmod(len(data) - 15, 255)
        (source / "zen-sessions.jsonlz4").write_bytes(
            b"mozLz40\0" + struct.pack("<I", len(data)) + b"\xf0" + b"\xff" * runs + bytes([tail]) + data)

        def welcome(command="state"):
            return self.call("welcome." + command, window=self.window)

        self.call("pref.set", name="pinned.close_behavior", value="close")
        welcome("import")
        wait_until(lambda: welcome()["items"], what="import source")
        welcome("advance")
        wait_until(lambda: not welcome()["busy"], what="import review")
        self.fault("slow-next-batch", 100)
        welcome("advance")
        wait_until(lambda: self.state()["state"] == "adding" and
                   len(self.shape()["pages"]) == 5 and self.state()["committed"] == self.state()["dirty"],
                   what="first five pins")
        [split] = json.loads(self.store.read_text())["splits"]
        a, b = split["tabs"]
        assert self.call("tab.get", tab=a)["split"] is None
        if not self.negative:
            self.call("tab.close", tab=a)
        self.fault("none")
        wait_until(lambda: self.state()["state"] == "ready", what="import finished")
        self.call("space.create", window=self.window, name="After import")
        wait_until(lambda: self.saved_space("After import"), what="edit after import")
        doc = json.loads(self.store.read_text())
        ids = {row["id"] for row in doc["tabs"]}
        self.target((a in ids, b in ids, doc["splits"]), (False, True, []), "one surviving pin")
        self.restart(kill=True)
        assert set(self.shape()["pages"]) == ids

    def check_repeated_split(self):
        """R3.2 and R3.9. Reapplying X does not release its row or either pin."""
        a, b = self.page("left"), self.page("right")
        self.call("split.create", tabs=[a, b], layout="vsep")
        self.call("tab.set_kind", tab=a, kind="pinned")
        self.wait_saved(self.shape())
        before = json.loads(self.store.read_text())
        [split] = [r for r in self.remote_records().values() if r["kind"] == "split"]
        self.fault("omit-rows", 10)
        item = remove(split["id"]) if self.negative else record("split", split["id"], **split["data"])
        assert self.call("device_sync.apply", records=[item])["failed"] == []
        self.call("space.create", window=self.window, name="Still saving")
        wait_until(lambda: self.saved_space("Still saving"), what="edit beside missing rows")
        after = json.loads(self.store.read_text())
        self.target(after["splits"], before["splits"], "retained split")
        assert {t["id"] for t in after["tabs"]} == {a, b}
        assert self.state()["notice"] == "recovered"
        self.call("space.create", window=self.window, name="Next")
        wait_until(lambda: self.saved_space("Next"), what="later edit")
        log = (self.browser.log_dir / "open-stderr.log").read_text(errors="replace")
        assert log.count("Recovered missing sidebar rows") == 1
        self.fault("none")
        assert self.call("device_sync.apply", records=[remove(split["id"])])["failed"] == []
        wait_until(lambda: not json.loads(self.store.read_text())["splits"], what="actual unsplit")

    def check_half_splits(self):
        """R3.10. Two strips replay the same token with two panes each."""
        peer = self.call("window.new", synced=True)["window"]
        tokens, panes = [], []
        for window in (self.window, peer):
            pair = [self.page(str(i), window=window) for i in range(2)]
            tokens.append(self.call("split.create", tabs=pair, layout="vsep")["split"])
            self.call("tab.set_kind", tab=pair[0], kind="pinned")
            panes.extend(pair)
        wait_durable(self.browser, panes)
        self.browser.quit()
        doc = json.loads(self.store.read_text())
        assert len(doc["splits"]) == 2
        if not self.negative:
            doc["splits"] = [{"id": tokens[0], "layout": "vsep", "tabs": panes}]
            self.store.write_text(json.dumps(doc))
        first, second = [struct.pack("<QQ", int(t[:16], 16), int(t[16:], 16)) for t in tokens]
        path = self.sessions()[-1]
        raw = path.read_bytes()
        assert raw.count(second) >= 2, "session does not contain both panes"
        path.write_bytes(raw.replace(second, first))
        self.browser.relaunch()
        self.window = self.synced()[0]
        self.target([self.call("tab.get", tab=t)["split"] for t in panes],
                    [{"id": tokens[0], "index": i} for i in range(4)], "one four-pane group")
        self.call("space.create", window=self.window, name="After regroup")
        wait_until(lambda: self.saved_space("After regroup"), what="save after regroup")
        assert json.loads(self.store.read_text())["splits"] == doc["splits"]

    def check_damaged_unsynced(self):
        """R3.6. A mismatched window piece must not make a local pin shared."""
        shared = self.fill()
        local = self.call("window.new", synced=False)["window"]
        for name in large_space_names(128):  # 50 KiB, more than one 32 KiB piece.
            space = self.call("space.create", window=local, name=name)["space"]
        pin = self.page("local", window=local, space=space, foreground=True)
        self.call("tab.set_kind", tab=pin, kind="pinned")
        wait_durable(self.browser, [pin, self.root])
        self.browser.quit()
        damaged = []

        def change(key, text):
            if self.negative and key == "open.window" and '"pieces"' in text:
                return json.dumps({"synced": True, "active": self.space, "last": {}})
            if key.startswith("open.piece.") and key.endswith(".0"):
                damaged.append(key)
                return "corrupt"
            return text

        for path in self.sessions():
            rewrite_session(path, change)
        assert damaged, "no window piece found"
        self.browser.relaunch()
        self.window = self.synced()[0]
        tab = self.call("tab.get", tab=pin)
        self.target(tab["live_in_window"] in self.synced(), False, "isolation of damaged window")
        assert tab["kind"] == "pinned" and self.shape() == shared
        self.call("space.create", window=self.window, name="Still shared")
        wait_until(lambda: self.saved_space("Still shared"), what="shared edit")
        assert pin not in {r["id"] for r in json.loads(self.store.read_text())["tabs"]}

    def check_long_pin(self):
        """R3.1 and R3.7. The saved URL exceeds a session command."""
        local = self.call("window.new", synced=False)["window"]
        space = self.tree(local)["active_space"]
        url = self.fixtures.url("p/long") + "#" + "x" * 70000
        pin = self.call("tab.open", window=local, space=space, url=url, foreground=True)["tab"]
        self.browser.wait_for_load(pin, expected_url=url)
        if not self.negative:
            self.call("tab.set_kind", tab=pin, kind="pinned")
        short = self.fixtures.url("p/short")
        self.call("tab.navigate", tab=pin, url=short)
        self.browser.wait_for_load(pin, expected_url=short)
        self.call("space.create", window=local, name="Incremental")
        wait_until(lambda: (saved := self.call("session.status", tab=pin)["saved"]) and
                   saved["entries"][saved["index"]]["url"] == short, what="short page saved")
        self.browser.kill()
        self.browser.relaunch()
        tab = self.call("tab.get", tab=pin)
        self.target(tab["pinned_url"], url, "long saved URL")
        assert tab["kind"] == "pinned" and tab["url"] == short
        local = tab["live_in_window"]
        assert local not in self.synced()
        assert "Incremental" in [s["name"] for s in self.tree(local)["spaces"]]

    def check_session_records(self):
        """Finding 10: with a store, a damaged session record costs no pin and no page."""
        shape = self.fill()
        self.wait_saved(shape)
        wait_durable(self.browser, [self.root, self.pin])
        self.browser.quit()
        for path in self.sessions():
            rewrite_session(path, lambda key, text: "{" if not self.negative and (
                key == "open.tab" and self.pin in text) else text)
        self.browser.relaunch()
        [self.window] = self.synced()
        assert self.shape() == shape, self.shape()
        # The store brings the pin back. The page of the session has no name any more.
        pages = [t["url"] for t in self.tabs() if t["kind"] == "normal"]
        self.target(self.fixtures.url("p/pin") in pages, True, "page of the damaged record")
        self.unique()

    def check_closed_unsynced(self):
        """Findings 12 and 25: a large unsynced sidebar survives a crash and Recently Closed."""
        shape = self.fill()
        window = self.call("window.new", synced=self.negative)["window"]
        # 75 KiB of names. Chromium drops a single value over 64 KiB.
        names = large_space_names(192)
        for name in names:
            space = self.call("space.create", window=window, name=name)["space"]
        page = self.page("alone", space=space, window=window, foreground=True)
        wait_durable(self.browser, [self.root, page])

        def alone():
            return [w["id"] for w in self.call("window.list")
                    if w["kind"] == "normal" and w["id"] not in self.synced()]

        def check(window):
            tree = self.tree(window)
            assert [s["name"] for s in tree["spaces"]][-len(names):] == names, tree["spaces"]
            assert self.fixtures.url("p/alone") in [t["url"] for t in self.tabs(window)]
            assert self.shape(window)["pages"] == {}

        self.browser.kill()
        self.browser.relaunch()
        self.window = self.synced()[0]
        self.target(len(alone()), 1, "unsynced windows after a crash")
        [window] = alone()
        check(window)
        assert self.shape() == shape
        self.close_window(window)
        self.browser.quit()
        self.browser.relaunch()
        self.window = self.synced()[0]
        assert alone() == []
        self.call("input.key", window=self.window, chord="Accel+Shift+T")
        [window] = wait_until(alone, timeout=8, what="window reopened after a restart")
        check(window)
        assert self.shape() == shape

    def check_delayed_restore(self):
        """Findings 23 and 24: the user restores a crashed session into the new window."""
        self.call("settings.open", pane="general")
        set_click(self.browser, self.window, "#pref-restore-session")
        self.call("settings.close")
        self.browser.quit()
        self.browser.relaunch()
        self.window = self.synced()[0]
        self.space = self.tree()["active_space"]
        self.root = self.page("start-again", foreground=True)
        shape = self.fill()
        url = self.fixtures.url("p/deeper")
        self.call("tab.navigate", tab=self.pin, url=url)
        self.browser.wait_for_load(self.pin, expected_url=url)
        # The unsynced window is the first one of the session.
        alone = self.call("window.new", synced=False)["window"]
        page = self.page("alone", window=alone, space=self.tree(alone)["active_space"])
        self.call("window.new", synced=True)
        self.close_window(self.window)
        self.window = self.synced()[0]
        wait_durable(self.browser, [self.pin, page])
        history = self.call("tab.get", tab=self.pin, history=True)["history"]["entries"]
        assert len(history) == 2, history
        self.browser.kill()
        self.browser.relaunch()
        self.window = self.synced()[0]
        assert self.shape() == shape, self.shape()
        if not self.negative:
            self.call("session.restore", window=self.window)
        try:
            wait_until(lambda: self.call("tab.get", tab=self.pin,
                                         history=True)["history"]["entries"] == history,
                       timeout=8, what="history of the pin")
        except TimeoutError as exc:
            raise ControlFailure("page history after a delayed restore") from exc
        for window in self.synced():
            assert self.shape(window) == shape, self.shape(window)
            self.unique(window)
        own = [w["id"] for w in self.call("window.list")
               if w["kind"] == "normal" and w["id"] not in self.synced()]
        assert len(own) == 1 and self.shape(own[0])["pages"] == {}, own
        assert self.fixtures.url("p/alone") in [t["url"] for t in self.tabs(own[0])]

    def check_container_returns(self):
        """Finding 13: a container that comes back gives its pin the right storage."""
        def jar_of(tab):
            return self.call("page.eval", target={"tab": tab}, js="localStorage.getItem('jar')")

        self.call("page.eval", target={"tab": self.root}, js="(localStorage.jar = 'default', 1)")
        jar = self.call("container.create", name="Back")["container"]
        pin = self.page("jar", container=jar)
        assert jar_of(pin) is None
        self.call("tab.set_kind", tab=pin, kind="pinned")
        self.wait_saved(self.shape())
        self.browser.quit()
        path = self.profile / "Preferences"
        prefs = json.loads(path.read_text())
        del prefs["open"]["containers"][jar]
        path.write_text(json.dumps(prefs))
        self.browser.relaunch()
        self.window = self.synced()[0]
        back = record("container", jar, guid=jar, name="Back", color="", icon="")
        if not self.negative:
            assert self.call("device_sync.apply", records=[back])["failed"] == []
        self.call("tab.activate", window=self.window, tab=pin)
        try:
            wait_until(lambda: self.call("tab.get", tab=pin)["loaded"], timeout=5, what="pin loaded")
        except TimeoutError as exc:
            raise ControlFailure("pin of a container that came back") from exc
        self.browser.wait_for_load(pin, expected_url=self.fixtures.url("p/jar"))
        assert self.call("tab.get", tab=pin)["container"] == jar
        assert jar_of(pin) is None, "the pin loaded with the default storage"

    def check_quit_canceled(self):
        """Finding 18: a page cancels the quit, and later edits are still saved."""
        self.wait_saved(self.fill())
        self.call("tab.activate", window=self.window, tab=self.root)
        self.call("page.eval", target={"tab": self.root},
                  js="(onbeforeunload = event => event.preventDefault(), 1)")
        self.call("input.click", window=self.window,
                  target={"surface": "page", "tab": self.root, "selector": "body"})
        if not self.negative:
            # The main connection stays open for the rest of the flow.
            self.browser._event_client.call("app.quit")
            time.sleep(1)
            self.call("input.key", window=self.window, chord="Escape")
        else:
            self.fault("write", 1000)
        assert self.window in self.synced()
        self.call("space.create", window=self.window, name="Later")
        try:
            wait_until(lambda: self.saved_space("Later"), timeout=6, what="edit after the quit")
        except TimeoutError as exc:
            raise ControlFailure("edit after a canceled quit") from exc

    def check_space_order(self):
        """Finding 19: a new order of Spaces changes no order inside a Space."""
        self.fill()
        peer = self.call("window.new", synced=True)["window"]
        # Both strips own pins of both Spaces, in turns.
        for index, window in enumerate((peer, self.window, peer)):
            for space in (self.space, self.work):
                tab = self.page(f"turn-{index}", space=space, window=window)
                self.call("tab.set_kind", tab=tab, kind="pinned")
                self.move([tab], "pinned", space=space, window=window)
        before = {s["id"]: outline(s["pinned"]) + outline(s["tabs"]) for s in self.tree()["spaces"]}
        layout = record("layout", "layout", spaces=[self.work, self.space], essentials={})
        assert self.call("device_sync.apply", records=[layout])["failed"] == []
        if self.negative:
            self.move([self.pin], "pinned", folder=self.folder)
        for window in (self.window, peer):
            spaces = self.tree(window)["spaces"]
            assert [s["id"] for s in spaces] == [self.work, self.space], spaces
            self.target({s["id"]: outline(s["pinned"]) + outline(s["tabs"]) for s in spaces},
                        before, "order inside the Spaces")


def main():
    flows = {name[6:]: flow for name, flow in vars(Flows).items() if name.startswith("check_")}
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--out-dir", type=Path, default=Path(".re/state-store-flows"))
    parser.add_argument("--with-negative", action="store_true")
    parser.add_argument("flows", nargs="*", help=", ".join(flows))
    args = parser.parse_args()
    if not __debug__:
        parser.error("assertions must be enabled")
    failed = False
    for name in args.flows or flows:
        flow = flows[name]
        for negative in [False, True] if args.with_negative else [False]:
            label = name + ("_neg" if negative else "")
            fixtures = FixtureServer()
            browser = OpenBackend(
                args.open_binary, fixture_origin=fixtures.origin, log_dir=args.out_dir / label,
                extra_args=[LOG_TO_STDERR] if name in MULTI_PROFILE else
                           ["--headless", "--screen-info={3200x2000}", LOG_TO_STDERR],
            )
            try:
                browser.launch()
                try:
                    flow(Flows(browser, fixtures, negative))
                except ControlFailure as exc:
                    if not negative:
                        raise
                    print(label, "EXPECTED FAILURE", exc, flush=True)
                else:
                    assert not negative, "negative control did not fail"
                    print(label, "PASS", flush=True)
            except Exception:  # noqa: BLE001 - report each failed flow and continue with fresh profiles
                failed = True
                print(label, "FAIL", flush=True)
                traceback.print_exc()
            finally:
                browser.close()
                fixtures.close()
    return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())
