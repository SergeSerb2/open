"""Headless device sync regressions through the Open Desktop automation socket.

Run sync_flows.py --open-binary /path/to/chrome [--with-negative] [flow ...].
Each run uses a new profile, a loopback server and the real tab strip.
"""

import argparse
import base64
import hashlib
import json
import traceback
import uuid
from pathlib import Path

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from scenarios.p0 import (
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
        assert self.project()["builtin-2"]["data"]["name"] == "My Work"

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
        other = self.call("space.create", window=self.window, name="Other")["space"]
        self.call(
            "tab.open", window=self.window, space=other, foreground=True, url=self.fixtures.url("p/other")
        )
        self.call("command.run", window=self.window, action="unload-all-other-spaces")
        assert not self.call("tab.get", tab=key)["loaded"]
        self.apply(self.tab(key, "third"))
        discarded = self.call("tab.get", tab=key, history=True)
        assert not discarded["loaded"] and discarded["space"] == self.space
        third = self.fixtures.url("p/third")
        assert discarded["history"]["entries"][-1]["url"] == third
        assert self.project()[key]["data"]["url"] == third
        wait_durable(self.browser, [key])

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
        self.apply(remove(nested if self.negative else folder))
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
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--out-dir", type=Path, default=Path(".re/sync-flows"))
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
                args.open_binary,
                extra_args=["--headless", "--screen-info={3200x2000}"],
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
