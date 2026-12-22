"""Device sync regressions through the Open Desktop automation socket.

Run sync_flows.py --open-binary /path/to/chrome [--with-negative] [flow ...].
Each run uses a new profile, a loopback server and the real tab strip.
For the locked retry, use --native-unlock-socket PATH on a fresh disposable
macOS or Windows profile. Approve the native unlock prompt when requested.
"""

import argparse
import base64
import hashlib
import json
import sys
import traceback
import uuid
from pathlib import Path

from backend_open import OpenBackend, OpenSocketClient
from fixtures_server import FixtureServer
from protocol import choose_menu, wait_until
from scenarios.p0 import (
    BACK_CHORD,
    FORWARD_CHORD,
    bootstrap_start,
    find_folder_in_tree,
    flatten_tree_tabs,
    wait_durable,
)


def new_id():
    return str(uuid.uuid4())


def record(kind, key, **data):
    return {"id": key, "cleartext": {"kind": kind, "data": data}}


def remove(key):
    return {"id": key, "deleted": True}


def snapshot(records):
    return {key: item["digest"] for key, item in records.items()}


class ControlFailure(AssertionError):
    """Only the targeted assertion counts as a successful negative control."""


def retry_parent(call, window, source, move, uploaded):
    parent = remove(source)
    pending = call("device_sync.apply", records=[parent], uploaded=uploaded)
    assert pending == {"failed": [source], "uploaded": uploaded}, pending
    call("input.key", window=window, chord="Enter")
    assert call("dialog.list", window=window) == []
    result = call("device_sync.apply", records=[parent], uploaded=uploaded)
    if result["failed"] != [source]:
        raise ControlFailure(f"approved parent omitted the promised move: {result}")
    assert result["uploaded"] == uploaded
    assert call("tab.get", tab=move["id"])["space"] == source
    result = call("device_sync.apply", records=[parent, move], uploaded=uploaded)
    assert not result["failed"] and source not in result["uploaded"], result
    assert result["uploaded"][move["id"]] != uploaded[move["id"]]
    assert call("tab.get", tab=move["id"])["space"] == move["cleartext"]["data"]["workspaceUuid"]
    assert source not in {s["id"] for s in call("sidebar.tree", window=window)["spaces"]}


def locked_retry(call):
    [win] = call("window.list")
    window, home = win["id"], win["active_space"]

    def lock():
        return call("ui.state", window=window)["space_lock"]

    def menu(action):
        def click(selector, button="left"):
            call("input.click", window=window, button=button,
                 target={"surface": "sidebar", "selector": selector})

        click("[data-open=space-header]", "right")
        choose_menu(call, window, f"space-lock-{action}")

    assert lock()["supported"] and not lock()["enabled"], lock()
    assert len(call("sidebar.tree", window=window)["spaces"]) == 1
    source = call("space.create", window=window, name="Protected")["space"]
    call("space.activate", window=window, space=source)
    call("tab.open", window=window, url="data:text/html,protected", foreground=True)
    tab = new_id()
    pin = record("tab", tab, tabId=tab, workspaceUuid=source, pinned=True,
                 title="Protected", url="https://example.test/protected")
    assert not call("device_sync.apply", records=[pin])["failed"]
    before = {r["id"]: r for r in call("device_sync.project")["records"]}
    move = record("tab", tab, **dict(before[tab]["data"], workspaceUuid=home))
    uploaded = snapshot(before)
    menu("toggle")
    wait_until(lambda: lock()["enabled"], what="Space opted in")
    menu("now")
    wait_until(lambda: lock()["locked"] and lock()["blank"], what="Space locked")
    result = call("device_sync.apply", records=[remove(source), move], uploaded=uploaded)
    assert set(result["failed"]) == {source, tab} and result["uploaded"] == uploaded, result
    assert lock()["locked"] and lock()["requests"] == 0
    call("space.activate", window=window, space=home)
    print("Approve the native unlock prompt.", flush=True)
    call("space.activate", window=window, space=source)
    wait_until(lambda: not lock()["locked"] and not lock()["pending"], timeout=90, what="unlock")
    assert lock()["requests"] == 1
    call("space.activate", window=window, space=home)
    retry_parent(call, window, source, move, uploaded)


class Flows:
    def __init__(self, browser: OpenBackend, fixtures: FixtureServer, negative: bool):
        self.browser = browser
        self.call = browser.call
        self.fixtures = fixtures
        self.negative = negative
        self.window, self.space, self.root = bootstrap_start(browser, fixtures)

    def target(self, actual, expected, label):
        if actual != expected:
            raise ControlFailure(f"{label}: expected {expected!r}, got {actual!r}")

    def tree(self, window=None):
        return self.call("sidebar.tree", window=window or self.window)

    def ids(self, window=None):
        return [t["id"] for t in flatten_tree_tabs(self.tree(window))]

    def normal(self, enabled):
        self.call("pref.set", name="device_sync.normal_tabs", value=enabled)

    def tab(self, key, page, *, pinned=False, folder=None, title=None):
        return record(
            "tab",
            key,
            tabId=key,
            url=self.fixtures.url(f"p/{page}"),
            title=title or page,
            workspaceUuid=self.space,
            pinned=pinned,
            essential=False,
            folderId=folder,
            containerGuid=None,
            icon=None,
            staticLabel=None,
            hasStaticIcon=False,
            defaultContainer=False,
        )

    def apply(self, *records, uploaded=None):
        args = {} if uploaded is None else {"uploaded": uploaded}
        result = self.call("device_sync.apply", records=list(records), **args)
        assert result["failed"] == [], result
        if uploaded is not None:
            return result["uploaded"]

    def held(self, *records, uploaded):
        result = self.call("device_sync.apply", records=list(records), uploaded=uploaded)
        assert sorted(result["failed"]) == sorted(r["id"] for r in records), result
        assert result["uploaded"] == uploaded, result

    def unload_space(self):
        other = self.call("space.create", window=self.window, name="Other")["space"]
        url = self.fixtures.url("p/other")
        tab = self.call("tab.open", window=self.window, space=other, foreground=True, url=url)["tab"]
        self.browser.wait_for_load(tab, expected_url=url)
        self.call("command.run", window=self.window, action="unload-all-other-spaces")

    def project(self, uploaded=None, *, changed=(), deleted=()):
        args = {} if uploaded is None else {"uploaded": uploaded}
        result = self.call("device_sync.project", **args)
        if uploaded is not None:
            assert sorted(result["changed"]) == sorted(changed), result
            assert sorted(result["deleted"]) == sorted(deleted), result
        records = {r["id"]: r for r in result["records"]}
        assert self.space in records and len(records) == len(result["records"]), records
        for item in records.values():
            payload = {"kind": item["kind"], "data": item["data"]}
            encoded = json.dumps(payload, sort_keys=True, separators=(",", ":"), ensure_ascii=False)
            digest = base64.b64encode(hashlib.sha256(encoded.encode()).digest()).decode()
            assert digest == item["digest"], item
        return records

    def check_containers(self):
        personal, work, invalid, missing, key = (new_id() for _ in range(5))
        jar = "builtin-1"
        tab = self.tab(key, "personal", pinned=True)
        tab["cleartext"]["data"].update(workspaceUuid=personal, containerGuid=jar)

        def space(uid, guid):
            return record("space", uid, uuid=uid, name="Remote", containerGuid=guid)

        result = self.call(
            "device_sync.apply",
            uploaded={},
            records=[
                tab,
                space(personal, jar),
                space(work, jar if self.negative else "builtin-2"),
                space(invalid, "builtin-5"),
                space(missing, new_id()),
                record("future-widget", new_id()),
            ],
        )
        assert result["failed"] == [invalid, missing], result
        assert set(result["uploaded"]) == {personal, work, key}, result
        spaces = {s["id"]: s["container"] for s in self.tree()["spaces"]}
        self.target(spaces[work], "builtin-2", "Work container")
        assert spaces[personal] == jar and {invalid, missing}.isdisjoint(spaces)
        assert self.call("tab.get", tab=key)["container"] == jar
        projected = self.project()
        assert projected[key]["data"]["containerGuid"] == jar
        assert projected[work]["data"]["containerGuid"] == "builtin-2"
        assert {jar, "builtin-2", invalid, missing}.isdisjoint(projected)
        self.apply(record("container", "builtin-2", guid="builtin-2", name="My Work"))
        renamed = self.project()
        assert renamed["builtin-2"]["data"]["name"] == "My Work"
        self.apply(record("container", "builtin-2", guid="builtin-2", name="Work"))
        assert "builtin-2" not in self.project(snapshot(renamed))

    def check_container_removal(self):
        self.normal(True)
        jar = self.call("container.create", name="Assigned")["container"]
        peer = self.call("window.new", synced=False)["window"]
        remote = self.call("space.create", window=peer, name="Private work", container=jar)["space"]
        local = self.call("space.create", window=self.window, name="Shared", container=jar)["space"]
        rule = {"reference": "alt.test", "match_type": "contains", "open_in": local, "container": jar}
        assert self.call("space_routing.set_rules", rules=[rule])["count"] == 1

        def assignments(expected):
            for window, key in ((self.window, local), (peer, remote)):
                space = next(s for s in self.tree(window)["spaces"] if s["id"] == key)
                assert space["container"] == expected, space
            rules = self.call("space_routing.list_rules")["rules"]
            assert len(rules) == 1 and rules[0]["container"] == expected, rules

        url = self.fixtures.url("p/member")
        live = self.call("tab.open", window=peer, space=remote, foreground=False, url=url)["tab"]
        assert self.browser.wait_for_load(live, expected_url=url)["container"] == jar
        before = self.project()
        assert jar in before and live not in before
        assignments(jar)
        if self.negative:
            self.call("tab.close", tab=live)
        result = self.call("device_sync.apply", records=[remove(jar)], uploaded=snapshot(before))
        self.target(result["failed"], [jar], "live member in an unsynced window blocks deletion")
        assert result["uploaded"] == snapshot(before)
        assert self.call("tab.get", tab=live)["loaded"]
        assignments(jar)

        key = new_id()
        lazy = self.tab(key, "lazy")
        lazy["cleartext"]["data"].update(workspaceUuid=local, containerGuid=jar)
        self.apply(lazy)
        self.call("tab.close", tab=live)
        uploaded = snapshot(self.project())
        self.held(remove(jar), uploaded=uploaded)
        tab = self.call("tab.get", tab=key)
        assert not tab["loaded"] and tab["container"] == jar, tab
        assignments(jar)
        self.project(uploaded)
        self.call("tab.close", tab=key)
        uploaded = snapshot(self.project())
        acknowledged = self.apply(remove(jar), uploaded=uploaded)
        assert acknowledged == {k: v for k, v in uploaded.items() if k != jar}
        assignments("")
        after = self.project(acknowledged, changed=[local])
        assert jar not in after and after[local]["data"]["containerGuid"] is None
        assert self.apply(remove(jar), uploaded=acknowledged) == acknowledged

    def check_opt_in(self):
        a, b, split, pin = (new_id() for _ in range(4))
        incoming = [
            record(
                "split",
                split,
                splitId=split,
                tabs=[a, b],
                pinned=False,
                workspaceUuid=self.space,
                gridType="vsep",
            ),
            self.tab(a, "one"),
            self.tab(b, "two"),
        ]
        self.apply(self.tab(pin, "pin", pinned=True), *incoming)
        assert self.ids() == [pin, self.root]
        initial = self.project()
        assert initial[self.space]["data"]["children"] == [pin]
        assert {a, b, self.root, split}.isdisjoint(initial)

        self.normal(True)
        self.apply(*incoming)
        enabled = self.project()
        assert enabled[split]["data"]["tabs"] == [a, b]
        assert enabled[self.space]["data"]["children"] == [pin, self.root, split]
        for key in (a, b, self.root):
            assert enabled[key]["data"]["pinned"] is False
        uploaded = snapshot(enabled)
        self.project(uploaded)
        self.normal(False)
        # A genuine deletion must be distinguishable from preference filtering.
        if self.negative:
            self.call("tab.close", tab=pin)
        assert self.apply(self.tab(a, "ignored"), incoming[0], uploaded=uploaded) == uploaded
        off = self.call("device_sync.project", uploaded=uploaded)
        self.target(off["deleted"], [], "opt-out tombstones")
        assert off["changed"] == [self.space], off
        assert self.ids() == [pin, self.root, a, b]
        assert self.project() == initial
        self.normal(True)
        assert self.project(uploaded) == enabled
        acknowledged = self.apply(remove(pin), uploaded=uploaded)
        assert pin not in acknowledged
        self.project(acknowledged, changed=[self.space])
        local_url = self.fixtures.url("p/local")
        local = self.call("tab.open", window=self.window, url=local_url, foreground=False)["tab"]
        self.browser.wait_for_load(local, expected_url=local_url)
        with_local = snapshot(self.project())
        assert local in with_local
        self.call("tab.close", tab=local)
        self.project(with_local, changed=[self.space], deleted=[local])

    def check_archived(self):
        """A tab that one device archived goes to the Archive of the other device too."""
        self.normal(True)
        url = self.fixtures.url("p/idle")
        there = self.call("tab.open", window=self.window, url=url, foreground=False)["tab"]
        self.browser.wait_for_load(there, expected_url=url)
        uploaded = snapshot(self.project())
        self.call("archive.advance", seconds=13 * 3600)
        wait_until(lambda: there not in self.ids(), timeout=15, what="unused tab leaves")
        result = self.call("device_sync.project", uploaded=uploaded)
        assert result["deleted"] == [there] and result["archived"] == {there: 0}, result

        # Now this is the other device. It has two such tabs. The user is in one.
        idle, used = new_id(), new_id()
        self.apply(self.tab(idle, "idle-here"), self.tab(used, "used-here"))
        self.call("archive.advance", seconds=11 * 3600)
        self.call("tab.activate", window=self.window, tab=used)
        self.call("tab.activate", window=self.window, tab=self.root)
        # One more hour, but not by the sweep of this device.
        self.call("pref.set", name="archive.hours", value=0)
        self.call("archive.advance", seconds=2 * 3600)
        gone = [{**remove(key), "archived": 0} for key in (idle, used)]
        result = self.call("device_sync.apply", records=gone, uploaded={idle: "x", used: "x"})
        assert result["failed"] == [used] and result["uploaded"] == {used: "x"}, result
        assert idle not in self.ids() and used in self.ids()

        def rows():
            return {r["id"]: r["reason"] for r in
                    self.call("archive.list", window=self.window, limit=1000)["rows"]}

        wait_until(lambda: idle in rows(), timeout=5, what="entry on this device")
        assert rows()[idle] == 0 and used not in rows(), rows()

    def check_ineligible(self):
        self.normal(True)
        url = self.fixtures.url("p/pane")
        pane = self.call("tab.open", window=self.window, foreground=False, url=url)["tab"]
        self.browser.wait_for_load(pane, expected_url=url)
        self.call("split.create", tabs=[self.root, pane], layout="vsep")
        before = self.project()
        split = next(k for k, r in before.items() if r["kind"] == "split")
        assert before[split]["data"]["tabs"] == [self.root, pane]
        uploaded = snapshot(before)
        self.call("tab.navigate", tab=pane, url="chrome://settings/")
        internal = self.browser.wait_for_load(pane, expected_url="chrome://settings/")
        assert internal["split"] and internal["id"] == pane, internal
        if self.negative:
            # A WebUI can finish closing after tab.close returns. Project only
            # after the negative control has actually removed the pane.
            self.call("tab.close", tab=pane)
            wait_until(lambda: pane not in self.ids(), what="internal pane closed")
        result = self.call("device_sync.project", uploaded=uploaded)
        self.target(result["deleted"], [], "ineligible pane and split still exist")
        hidden = self.project(uploaded, changed=[self.space])
        assert {pane, split}.isdisjoint(hidden) and self.root in hidden
        self.call("tab.navigate", tab=pane, url=url)
        self.browser.wait_for_load(pane, expected_url=url)
        assert self.project(uploaded) == before
        self.call("tab.close", tab=pane)
        wait_until(lambda: pane not in self.ids(), what="restored pane closed")
        self.project(uploaded, changed=[self.space], deleted=[pane, split])

    def check_retarget(self):
        self.normal(True)
        key = new_id()
        uploaded = snapshot(self.project())
        acknowledged = self.apply(self.tab(key, "first"), uploaded=uploaded)
        before = self.project(acknowledged, changed=[self.space])
        assert before[key]["data"]["url"] == self.fixtures.url("p/first")
        assert not self.call("tab.get", tab=key)["loaded"]
        updated = self.tab(key, "second", title="Remote title")
        if not self.negative:
            self.apply(updated)
        tab = self.call("tab.get", tab=key, history=True)
        url = self.fixtures.url("p/second")
        self.target(tab["history"]["entries"][-1]["url"], url, "unloaded navigation")
        assert not tab["loaded"] and tab["id"] == key and tab["space"] == self.space, tab
        assert tab["title"] == "Remote title" and tab["pinned_url"] is None, tab
        after = self.project(snapshot(before), changed=[key])
        acknowledged = self.apply(updated, uploaded=snapshot(before))
        assert self.project(acknowledged) == after
        assert after[key]["data"]["url"] == url and after[key]["data"]["title"] == tab["title"]
        wait_durable(self.browser, [key])
        assert self.project(acknowledged) == after
        self.apply(self.tab(key, "second", title="Retitled"))
        tab = self.call("tab.get", tab=key)
        assert tab["title"] == "Retitled" and not tab["loaded"], tab
        self.apply(self.tab(key, "second", pinned=True))
        assert self.call("tab.get", tab=key)["pinned_url"] == url
        self.apply(updated)
        assert self.call("tab.get", tab=key)["pinned_url"] is None
        # Unpinning inserts the tab at the start of the normal section.
        demoted = self.project(snapshot(after), changed=[self.space])
        assert demoted[key] == after[key]
        assert demoted[self.space]["data"]["children"] == self.ids() == [key, self.root]
        self.call("tab.activate", window=self.window, tab=key)
        self.browser.wait_for_load(key, expected_url=url)

        # Retarget the same ID after a real load and a user-requested discard.
        self.unload_space()
        assert not self.call("tab.get", tab=key)["loaded"]
        self.apply(self.tab(key, "third"))
        discarded = self.call("tab.get", tab=key, history=True)
        assert not discarded["loaded"] and discarded["space"] == self.space
        third = self.fixtures.url("p/third")
        assert discarded["history"]["entries"][-1]["url"] == third
        assert self.project()[key]["data"]["url"] == third
        wait_durable(self.browser, [key])

    def check_live_url(self):
        self.normal(True)
        background = self.call("tab.open", window=self.window, foreground=False,
                               url=self.fixtures.url("p/background"))["tab"]
        self.browser.wait_for_load(background, expected_url=self.fixtures.url("p/background"))
        marker = self.call("page.nonce.set", tab=background)
        jar = self.call("container.create", name="Other")["container"]
        before = self.project()
        uploaded = snapshot(before)
        change = dict(before[background]["data"], containerGuid=jar)
        self.held(record("tab", background, **change), uploaded=uploaded)
        assert self.call("page.nonce.get", tab=background) == marker
        assert self.project(uploaded) == before
        incoming = self.tab(self.root, "remote", title="Remote page")
        incoming["cleartext"]["data"]["staticLabel"] = "From another device"
        if self.negative:
            self.unload_space()
        result = self.call("device_sync.apply", records=[incoming], uploaded=uploaded)
        self.target(result["failed"], [self.root], "live normal tab cannot acknowledge a different URL")
        assert result["uploaded"] == uploaded
        assert self.project(uploaded) == before
        assert self.call("tab.get", tab=self.root)["url"] == self.fixtures.url("p/start")

        # The same retry can succeed after an explicit unload. Its digest
        # must describe the new page even before the session save finishes.
        self.unload_space()
        assert not self.call("tab.get", tab=self.root)["loaded"]
        uploaded = snapshot(self.project())
        acknowledged = self.apply(incoming, uploaded=uploaded)
        after = self.project(acknowledged)
        assert after[self.root]["data"] == incoming["cleartext"]["data"]
        assert acknowledged[self.root] != uploaded[self.root]
        wait_durable(self.browser, [self.root])
        assert self.project(acknowledged) == after
        self.call("tab.activate", window=self.window, tab=self.root)
        self.browser.wait_for_load(self.root, expected_url=self.fixtures.url("p/remote"))

    def check_metadata(self):
        self.normal(True)
        first, middle, last = (self.fixtures.url(f"p/{key}") for key in ("first", "middle", "last"))
        normal = self.call("tab.open", window=self.window, foreground=True, url=first)["tab"]
        self.browser.wait_for_load(normal, expected_url=first)
        for url in (middle, last):
            self.call("tab.navigate", tab=normal, url=url)
            self.browser.wait_for_load(normal, expected_url=url)
        self.call("input.key", window=self.window, chord=BACK_CHORD)
        self.browser.wait_for_load(normal, expected_url=middle)

        # A pinned tab can have navigated away from the frozen sync URL.
        self.call("tab.set_kind", tab=self.root, kind="pinned")
        self.call("tab.navigate", tab=self.root, url=last)
        self.browser.wait_for_load(self.root, expected_url=last)
        self.unload_space()
        before = self.project()
        history = {}
        for key in (normal, self.root):
            tab = self.call("tab.get", tab=key, history=True)
            assert not tab["loaded"] and len(tab["history"]["entries"]) >= 2, tab
            history[key] = tab["history"]
        assert [e["url"] for e in history[normal]["entries"]] == [first, middle, last]
        assert history[normal]["index"] == 1
        assert before[self.root]["data"]["url"] == self.fixtures.url("p/start")
        assert history[self.root]["entries"][-1]["url"] == last

        data = dict(before[normal]["data"], title="Retitled", staticLabel="Local reading")
        if self.negative:
            data["url"] = first
        pin = dict(before[self.root]["data"], title="New pin title", staticLabel="My pin")
        acknowledged = self.apply(
            record("tab", normal, **data), record("tab", self.root, **pin), uploaded=snapshot(before)
        )
        current = self.call("tab.get", tab=normal, history=True)
        history[normal]["entries"][1]["title"] = "Retitled"
        self.target(current["history"], history[normal], "metadata keeps back and forward entries")
        assert not current["loaded"] and current["title"] == "Local reading"
        pinned = self.call("tab.get", tab=self.root, history=True)
        assert pinned["history"] == history[self.root] and pinned["title"] == "My pin", pinned
        assert not pinned["loaded"] and pinned["pinned_url"] == pin["url"]
        after = self.project(acknowledged)
        assert after[normal]["data"] == data and after[self.root]["data"] == pin
        wait_durable(self.browser, [normal, self.root])
        self.call("tab.activate", window=self.window, tab=normal)
        self.browser.wait_for_load(normal, expected_url=middle)
        for chord, url in ((BACK_CHORD, first), (FORWARD_CHORD, middle), (FORWARD_CHORD, last)):
            self.call("input.key", window=self.window, chord=chord)
            self.browser.wait_for_load(normal, expected_url=url)

    def check_space_order(self):
        self.normal(True)
        other = self.call("space.create", window=self.window, name="Other")["space"]
        child = new_id()
        self.apply(self.tab(child, "second"))
        layout = record("layout", "layout", spaces=[other, self.space], essentials={})
        self.apply(layout)
        before = self.project()
        assert before["layout"]["data"]["spaces"] == [other, self.space]
        assert before[self.space]["data"]["children"] == [self.root, child]

        # Drag the second Space before the first through the Library's DOM
        # handlers. This updates the local order independently of sync.
        self.call("library.toggle", window=self.window, tab="spaces")
        wait_until(
            lambda: (
                (cards := self.call("library.rendered", window=self.window, selector=".space-card"))
                and cards["count"] == 2
            ),
            what="both Space cards",
        )
        dragged = self.call(
            "page.eval",
            target={"surface": "library", "window": self.window},
            js="""(() => {
              const [dest, src] = document.querySelectorAll('.space-card');
              const dataTransfer = new DataTransfer();
              const clientX = dest.getBoundingClientRect().left + 1;
              for (const [node, type] of [[src, 'dragstart'], [dest, 'dragover'],
                                          [dest, 'drop'], [src, 'dragend']]) {
                node.dispatchEvent(new DragEvent(type, {dataTransfer, clientX, bubbles: true, cancelable: true}));
              }
              return src.dataset.spaceId;
            })()""",
        )
        assert dragged == self.space
        local = [self.space, other]
        wait_until(lambda: [s["id"] for s in self.tree()["spaces"]] == local, what="local Space order")
        self.call("library.toggle", window=self.window)
        children = [child, self.root]
        update = record("space", self.space, **dict(before[self.space]["data"], children=children))
        batch = [update, layout] if self.negative else [update]
        acknowledged = self.apply(*batch, uploaded=snapshot(before))
        self.target(
            [s["id"] for s in self.tree()["spaces"]], local, "child order preserves local Space order"
        )
        after = self.project(acknowledged, changed=["layout"])
        assert after[self.space]["data"]["children"] == children
        assert after["layout"]["data"]["spaces"] == local
        self.apply(layout)
        assert self.project(acknowledged)["layout"] == before["layout"]

    def check_order(self):
        self.normal(True)
        opened = [
            self.call(
                "tab.open",
                window=self.window,
                foreground=False,
                url=self.fixtures.url(f"p/rapid-{i}"),
            )["tab"]
            for i in range(60)
        ]
        assert len(set(opened + [self.root])) == 61 and all(opened)
        for i, key in enumerate(opened):
            self.browser.wait_for_load(key, expected_url=self.fixtures.url(f"p/rapid-{i}"))
        original = self.ids()
        assert sorted(original) == sorted(opened + [self.root])
        first, middle, last = original[1:4]
        space = self.project()[self.space]["data"]

        def order(*keys):
            self.apply(record("space", self.space, **{**space, "children": keys}))

        incoming = (last, first) if self.negative else (first, last)
        order(*incoming)
        self.target(self.ids().index(middle), 2, "local tab between ordered neighbours")
        assert self.ids() == original
        assert self.project()[self.space]["data"]["children"] == original
        order(last, first)
        expected = [original[0], middle, last, first, *original[4:]]
        assert self.ids() == expected
        order(last, first)
        assert self.ids() == expected
        assert self.project()[self.space]["data"]["children"] == expected

    def folder(self, key, *children, parent=None):
        return record(
            "folder",
            key,
            folderId=key,
            name="Remote folder",
            workspaceUuid=self.space,
            parentFolderId=parent,
            children=children,
        )

    def check_last_space_retry(self):
        moved, destination = new_id(), new_id()
        self.apply(self.tab(moved, "moved", pinned=True))
        before = self.project()
        move = record("tab", moved, **dict(before[moved]["data"], workspaceUuid=destination))
        batch = [remove(self.space)]
        if not self.negative:
            batch.append(move)
        self.held(*batch, uploaded=snapshot(before))
        assert self.call("dialog.list", window=self.window) == []
        assert self.project() == before
        self.apply(record("space", destination, name="Destination"))
        self.call("space.activate", window=self.window, space=destination)
        retry_parent(self.call, self.window, self.space, move, snapshot(self.project()))

    def check_space_superseded(self):
        child = new_id()
        self.apply(self.tab(child, "child", pinned=True))
        before = self.project()
        uploaded = snapshot(before)
        self.held(remove(self.space), uploaded=uploaded)
        restored = dict(before[self.space]["data"], name="Restored", children=[])
        jar = new_id()
        restore = record("space", self.space, **dict(restored, containerGuid=jar))
        # A missing Container cannot supersede the hold, even on another retry.
        self.held(restore, remove(child), uploaded=uploaded)
        self.held(remove(child), uploaded=uploaded)
        assert self.project(uploaded) == before
        batch = [remove(child), restore]
        if not self.negative:
            batch.append(record("container", jar, guid=jar, name="New", color="", icon=""))
        result = self.call("device_sync.apply", records=batch, uploaded=uploaded)
        self.target(result["failed"], [], "valid replacement releases the child in the same batch")
        assert child not in result["uploaded"]
        after = self.project(result["uploaded"])
        assert child not in after and after[self.space]["data"] == dict(restored, containerGuid=jar)

    def check_space_live_move(self):
        self.normal(True)
        source = self.call("space.create", window=self.window, name="Away")["space"]
        url = self.fixtures.url("p/live")
        tab = self.call("tab.open", window=self.window, space=source, foreground=True, url=url)["tab"]
        self.browser.wait_for_load(tab, expected_url=url)
        self.call("space.activate", window=self.window, space=self.space)
        marker = self.call("page.nonce.set", tab=tab)
        jar = self.call("container.create", name="Destination")["container"]
        victim, added = new_id(), new_id()
        self.apply(self.tab(victim, "unrelated", pinned=True))
        before = self.project()
        uploaded = snapshot(before)
        move = dict(before[tab]["data"], workspaceUuid=self.space, containerGuid=jar)
        siblings = [remove(source), remove(victim), self.tab(added, "added", pinned=True)]
        batch = [*siblings, record("tab", tab, **move)]
        self.held(*batch, uploaded=uploaded)
        self.call("input.key", window=self.window, chord="Enter")
        assert self.call("dialog.list", window=self.window) == []
        if self.negative:
            self.apply(remove(victim))
        self.held(*batch, uploaded=uploaded)
        self.target(self.project(), before, "blocked live move leaves siblings untouched")
        assert self.call("page.nonce.get", tab=tab) == marker
        self.call("command.run", window=self.window, action="unload-all-other-spaces")
        assert not self.call("tab.get", tab=tab)["loaded"]
        unloaded = self.project()
        # The page can now change Container, but a missing Folder still
        # blocks the entire retry, including the earlier insert.
        missing = dict(move, pinned=True, folderId=new_id())
        self.held(*siblings, record("tab", tab, **missing), uploaded=uploaded)
        assert self.project() == unloaded
        acknowledged = self.apply(*batch, uploaded=uploaded)
        assert {source, victim}.isdisjoint(acknowledged)
        after = self.project(acknowledged, changed=[self.space, "layout"])
        assert {source, victim}.isdisjoint(after) and added in after
        assert after[tab]["data"] == move

    def check_space_removal(self):
        self.normal(True)
        initial = self.project()
        self.held(remove(self.space), uploaded=snapshot(initial))
        self.held(remove(self.root), uploaded=snapshot(initial))
        assert self.project() == initial
        self.apply(record("space", self.space, **initial[self.space]["data"]))
        space, folder, child, moved, added = (new_id() for _ in range(5))
        parent = self.folder(folder, child, moved)
        victim = self.tab(child, "child", pinned=True, folder=folder)
        survivor = self.tab(moved, "moved", pinned=True, folder=folder)
        for item in (parent, victim, survivor):
            item["cleartext"]["data"]["workspaceUuid"] = space
        self.apply(record("space", space, name="Away"), parent, victim, survivor)
        before = self.project()
        uploaded = snapshot(before)
        assert {space, folder, child, moved}.issubset(before)
        batch = [
            remove(child),
            remove(folder),
            self.tab(moved, "moved", pinned=True),
            self.tab(added, "added", pinned=True),
        ]
        if not self.negative:
            batch.append(remove(space))
        result = self.call("device_sync.apply", records=batch, uploaded=uploaded)
        self.target(set(result["failed"]), {space, folder, child, moved, added}, "defer the entire batch")
        assert result["uploaded"] == uploaded
        self.held(*batch, uploaded=uploaded)
        self.held(remove(child), remove(folder), uploaded=uploaded)
        assert self.project(uploaded) == before

        # One Escape dismisses the only question. Retrying a declined
        # tombstone cannot silently close a child or open another question.
        self.call("input.key", window=self.window, chord="Escape")
        self.held(*batch, uploaded=uploaded)
        assert self.call("dialog.list", window=self.window) == []
        assert self.project(uploaded) == before

        # An upsert supersedes the declined deletion. Another upsert while
        # the next dialog is open must invalidate that dialog's later Yes.
        self.apply(record("space", space, **before[space]["data"]))
        self.held(*batch, uploaded=uploaded)
        renamed = record("space", space, **dict(before[space]["data"], name="Restored"))
        uploaded = self.apply(renamed, uploaded=uploaded)
        self.call("input.key", window=self.window, chord="Enter")
        restored = self.project(uploaded)
        assert restored[space]["data"]["name"] == "Restored"
        self.held(*batch, uploaded=uploaded)
        assert self.project(uploaded) == restored

        # Accept the current question and replay the original batch. Moves
        # must precede the confirmed deletion, including its implicit closes.
        self.call("input.key", window=self.window, chord="Enter")
        self.held(remove(space), uploaded=uploaded)
        assert self.project(uploaded) == restored

        def retry():
            result = self.call("device_sync.apply", records=batch, uploaded=uploaded)
            if result["failed"]:
                assert result["uploaded"] == uploaded
                return None
            return result["uploaded"]

        acknowledged = wait_until(retry, what="confirmed Space removal")
        assert {space, folder, child}.isdisjoint(acknowledged)
        after = self.project(acknowledged, changed=[self.space, "layout"])
        assert {space, folder, child}.isdisjoint(after)
        assert after[moved]["data"]["workspaceUuid"] == self.space
        assert after[moved]["data"]["folderId"] is None and added in after
        assert self.apply(remove(space), uploaded=acknowledged) == acknowledged

    def check_folder_only(self):
        folder, nested, a, b = (new_id() for _ in range(4))
        peer = self.call("window.new", synced=True)["window"]
        self.apply(
            self.tab(a, "a", pinned=True, folder=folder),
            self.tab(b, "b", pinned=True, folder=nested),
            self.folder(nested, b, parent=folder),
            self.folder(folder, a, nested),
        )
        before = self.project()
        assert before[folder]["data"]["children"] == [a, nested]
        assert before[nested]["data"]["children"] == [b]
        for window in (self.window, peer):
            assert find_folder_in_tree(self.tree(window), nested)
            assert {a, b}.issubset(self.ids(window))
        # The other device knew every descendant. One it did not know would stay.
        self.apply(remove(nested if self.negative else folder), uploaded=snapshot(before))
        for window in (self.window, peer):
            self.target(
                set(self.ids(window)) & {a, b},
                set(),
                "folder descendants still present",
            )
            assert find_folder_in_tree(self.tree(window), folder) is None
        remaining = self.project(snapshot(before), changed=[self.space], deleted=[folder, nested, a, b])
        assert remaining[self.space]["data"]["children"] == []
        self.apply(remove(folder))
        assert self.project(snapshot(remaining)) == remaining

    def check_folder_moves(self):
        folder, moved, stays, deleted = (new_id() for _ in range(4))
        self.apply(
            self.folder(folder, moved, stays, deleted),
            self.tab(moved, "moved", pinned=True, folder=folder),
            self.tab(stays, "stays", pinned=True, folder=folder),
            self.tab(deleted, "deleted", pinned=True, folder=folder),
        )
        before = self.project()
        for key in (moved, stays, deleted):
            assert before[key]["data"]["folderId"] == folder
        # A move whose destination has not arrived must be safe to retry.
        rejected = self.call(
            "device_sync.apply",
            records=[remove(folder), self.tab(moved, "moved", pinned=True, folder=new_id())],
            uploaded=snapshot(before),
        )
        assert rejected["failed"] == [moved, folder] and rejected["uploaded"] == snapshot(before)
        assert self.project(snapshot(before)) == before
        batch = [remove(folder), remove(deleted)]
        if not self.negative:
            batch.append(self.tab(moved, "moved", pinned=True))
        acknowledged = self.apply(*batch, uploaded=snapshot(before))
        self.target(moved in self.ids(), True, "moved tab survives")
        assert self.ids() == [moved, self.root]
        assert self.call("tab.get", tab=moved)["folder"] is None
        assert folder not in acknowledged and deleted not in acknowledged
        after = self.project(acknowledged, changed=[self.space], deleted=[stays])
        assert after[moved]["data"]["folderId"] is None
        assert after[self.space]["data"]["children"] == [moved]
        wait_durable(self.browser, [moved])
        assert self.project(acknowledged, changed=[self.space], deleted=[stays]) == after
        self.browser.quit()
        self.browser.relaunch()
        self.window = self.call("window.list")[0]["id"]
        assert self.ids() == [moved, self.root]
        assert self.project(snapshot(after)) == after


def main():
    flows = {key.removeprefix("check_"): fn for key, fn in vars(Flows).items() if key.startswith("check_")}
    parser = argparse.ArgumentParser(description=__doc__)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--open-binary", type=Path)
    source.add_argument("--native-unlock-socket")
    parser.add_argument("--out-dir", type=Path, default=Path(".re/sync-flows"))
    parser.add_argument("--with-negative", action="store_true")
    parser.add_argument("flows", nargs="*", help=", ".join(flows))
    args = parser.parse_args()
    if not __debug__:
        parser.error("assertions must be enabled")
    if args.native_unlock_socket:
        if args.flows or args.with_negative:
            parser.error("--native-unlock-socket runs only the locked Space retry")
        client = OpenSocketClient.wait_for(args.native_unlock_socket)
        try:
            locked_retry(client.call)
        finally:
            client.close()
        print("locked_retry PASS")
        return 0
    failed = False
    for name in args.flows or flows:
        flow = flows[name]
        for negative in [False, True] if args.with_negative else [False]:
            label = name + ("_neg" if negative else "")
            fixtures = FixtureServer()
            browser = OpenBackend(
                args.open_binary,
                # The removal confirmation needs a Mac window to receive Enter.
                extra_args=[] if sys.platform == "darwin" and name == "space_removal"
                else ["--headless", "--screen-info={3200x2000}"],
                fixture_origin=fixtures.origin,
                log_dir=args.out_dir / label,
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
