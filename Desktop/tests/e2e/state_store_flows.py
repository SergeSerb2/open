"""Exercise the profile sidebar store, one tab order and MoveItems on Open Desktop.

Run state_store_flows.py --open-binary /path/to/chrome [--with-negative] [flow ...].
migration rewrites a stopped profile to the format before the store. With
--old-binary it lets that older build write the profile instead.
"""

import argparse
import json
import shutil
import struct
import traceback
from pathlib import Path

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from order_flows import Orders
from protocol import ProtocolError, wait_until
from scenarios.p0 import (bootstrap_start, find_folder_in_tree, find_space, flatten_tree_tabs,
                          wait_durable, withhold_open_session)
from scenarios.p1 import active_tab_id, lib_element, set_click
from sync_flows import ControlFailure, record

LOG_TO_STDERR = "--enable-logging=stderr"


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
    def __init__(self, browser, fixtures, negative, new_binary):
        self.browser = browser
        self.call = browser.call
        self.fixtures = fixtures
        self.negative = negative
        self.new_binary = new_binary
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
        """Finding 6: closing the last tab of a Space stays there."""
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
            unused = active_tab_id(self.browser, peer)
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

        # A pane takes its split along.
        self.call("split.create", tabs=[z, y], layout="vsep")
        self.move([y], "normal", neighbor=self.root, before=True)
        assert self.normal() == [[z, y], self.root, w, x], self.normal()
        self.rejected("split", [y], "essential")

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

    def downgrade(self, positions):
        """Write the stopped profile as the build before the store did."""
        saved = json.loads(self.store.read_text())
        pins = {t["id"]: {k: v for k, v in t.items() if k not in ("split", "layout")}
                for t in saved["tabs"]}

        def change(key, text):
            if key not in ("open.window", "open.tab") or not text.startswith("{"):
                return text
            row = json.loads(text)
            if key == "open.tab":
                return json.dumps(pins.get(row["id"], row))
            last = row.pop("last")
            row["spaces"] = [{**s, "last": last.get(s["id"], "")} for s in saved["spaces"]]
            row["positions"] = positions
            return json.dumps(row)

        sessions = list((self.profile / "Sessions").glob("Session_*"))
        assert sessions, "no cleartext session to rewrite"
        for path in sessions:
            rewrite_session(path, change)
        # Chromium prefers this copy. It has the same commands, encrypted.
        shutil.rmtree(self.profile / "Sessions_Encrypted", ignore_errors=True)
        for path in self.profile.glob("Open Sidebar*"):
            path.unlink()
        folders = {}
        for folder in saved["folders"]:
            space = folder.pop("space")
            folders.setdefault(space, []).append(folder)
        # The old build ignored damaged folder records. Migration must too.
        folders[self.space] += [{}, {"id": "00000000-0000-4000-8000-000000000001", "name": "Lost",
                                     "parent": "00000000-0000-4000-8000-000000000002",
                                     "collapsed": False}]
        path = self.profile / "Preferences"
        prefs = json.loads(path.read_text())
        prefs.setdefault("open", {})["folders"] = {} if self.negative else folders
        path.write_text(json.dumps(prefs))

    def check_migration(self):
        """A profile of the build before the store opens with nothing lost."""
        old = self.browser.binary_path != self.new_binary
        if old:
            call = self.call
            self.work = call("space.create", window=self.window, name="Work", icon="💼")["space"]
            essential, pin, inner = (self.page(n) for n in ("essential", "pin", "in-folder"))
            call("tab.set_kind", tab=essential, kind="essential")
            call("tab.set_kind", tab=pin, kind="pinned")
            folder = call("folder.create", tabs=[inner], name="Travel")["folder"]
            call("folder.create", tabs=[self.page("in-nested")], name="Trips", parent=folder)
            shape = self.shape()
        else:
            shape = self.fill()
        pages = [self.page(name) for name in "abc"]
        order = self.normal()
        moved = order[1:] + order[:1]
        if old:
            self.call("library.toggle", window=self.window, tab="spaces")
            lib_element(self.browser, self.window, f'.space-card[data-space-id="{self.space}"]')
            Orders.drag(self, order[0], order[-1], before=False)
            wait_until(lambda: self.normal() == moved, timeout=6, what="Library reorder")
            self.call("library.toggle", window=self.window)
        wait_durable(self.browser, [self.root, *pages])
        self.browser.quit()
        if old:
            assert not self.store.exists(), "--old-binary already has the sidebar store"
            if self.negative:
                path = self.profile / "Preferences"
                prefs = json.loads(path.read_text())
                del prefs["open"]["folders"]
                path.write_text(json.dumps(prefs))
            self.browser.binary_path = self.new_binary
        else:
            self.downgrade({tab: i for i, tab in enumerate(moved)})
        for _ in range(2):
            self.browser.relaunch()
            [self.window] = self.synced()
            self.target(self.shape(), shape, "sidebar of an older profile")
            assert self.normal() == moved, self.normal()
            self.unique()
            assert json.loads(self.store.read_text())["version"] == 1
            self.browser.quit()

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
        texts = {p.read_bytes() for p in self.profile.glob("Open Sidebar*damaged-*")}
        assert {broken, b"damaged Open Sidebar", b"damaged Open Sidebar.bak"} <= texts, texts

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


def main():
    flows = {name[6:]: flow for name, flow in vars(Flows).items() if name.startswith("check_")}
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--old-binary", type=Path, help="a build before the store, for migration")
    parser.add_argument("--out-dir", type=Path, default=Path(".re/state-store-flows"))
    parser.add_argument("--with-negative", action="store_true")
    parser.add_argument("flows", nargs="*", help=", ".join(flows))
    args = parser.parse_args()
    if not __debug__:
        parser.error("assertions must be enabled")
    failed = False
    for name in args.flows or flows:
        flow = flows[name]
        first = args.old_binary if name == "migration" and args.old_binary else args.open_binary
        for negative in [False, True] if args.with_negative else [False]:
            label = name + ("_neg" if negative else "")
            fixtures = FixtureServer()
            browser = OpenBackend(
                first, fixture_origin=fixtures.origin, log_dir=args.out_dir / label,
                extra_args=["--headless", "--screen-info={3200x2000}", LOG_TO_STDERR],
            )
            try:
                browser.launch()
                try:
                    flow(Flows(browser, fixtures, negative, args.open_binary))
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
