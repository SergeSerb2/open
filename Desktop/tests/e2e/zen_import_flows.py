"""Import a real Zen profile through the import surface on Open Desktop.

Run zen_import_flows.py --open-binary /path/to/chrome --zen-profile DIR
    [--big-profile DIR] [--with-negative] [flow ...].
DIR is a snapshot from Desktop/tools/zen-import/make_profile.py. Make it on the
same day: Open does not import history that is older than 90 days.
"""

import argparse
import hashlib
import json
import shutil
import sqlite3
import tempfile
import time
import traceback
from pathlib import Path

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import ProtocolError, wait_until
from scenarios.p0 import bootstrap_start, flatten_tree_tabs
from state_store_flows import outline
from sync_flows import ControlFailure


def files(folder):
    return {str(p.relative_to(folder)): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in folder.rglob("*") if p.is_file()}


class Flows:
    def __init__(self, browser, fixtures, negative, profile, big):
        self.browser = browser
        self.call = browser.call
        self.negative = negative
        self.big = big
        self.default = browser.profile_dir / "Default"
        # An automated browser looks for other browsers only in its own folder.
        self.source = browser.profile_dir / "Zen" / "test.Default"
        self.window, self.space, self.root = bootstrap_start(browser, fixtures)
        self.put(profile)

    def put(self, profile):
        shutil.copytree(profile, self.source)

    def target(self, actual, expected, label):
        if actual != expected:
            raise ControlFailure(f"{label}: expected {expected!r}, got {actual!r}")

    def surface(self, command="state", **args):
        state = self.call(f"welcome.{command}", window=self.window, **args)
        state["payload"] = json.loads(state["payload"] or "{}")
        return state

    def tree(self):
        tree = self.call("sidebar.tree", window=self.window)
        return {
            "essentials": [t["id"] for t in tree["essentials"]],
            "spaces": [(s["id"], s["name"], s["icon"], outline(s["pinned"]), outline(s["tabs"]))
                       for s in tree["spaces"]],
            "pages": {t["id"]: (t["kind"], t["pinned_url"], t["space"], t["folder"])
                      for t in flatten_tree_tabs(tree)},
        }

    def review(self):
        """Opens the surface and reads the profile, but imports nothing."""
        self.surface("import")
        state = wait_until(lambda: (s := self.surface()) and s["items"] and s, what="sources")
        assert [i["label"] for i in state["items"]] == ["Import from Zen"], state["items"]
        self.surface("advance")
        return wait_until(lambda: not (s := self.surface())["busy"] and s, timeout=60, what="review")

    def run(self, *off):
        found = self.review()["payload"]
        assert found["stage"] == "found", found
        for part in off:
            self.surface("activate", id=part)
        if self.negative:
            self.surface("back")
            self.surface("back")
            return found, None
        self.surface("advance")
        result = wait_until(lambda: (p := self.surface()["payload"])["stage"] == "result" and p,
                            timeout=120, what="result")
        assert result["failed"] == [], result
        self.surface("advance")
        assert not self.surface()["active"]
        return found, result

    def history(self):
        with tempfile.TemporaryDirectory() as folder:
            for part in self.default.glob("History*"):
                shutil.copy2(part, folder)
            with sqlite3.connect(Path(folder) / "History") as db:
                return {url for [url] in db.execute("SELECT url FROM urls")}

    def bookmarks(self):
        path = self.default / "Bookmarks"
        found = []

        def walk(node):
            if node.get("type") == "url":
                found.append(node["url"])
            for child in node.get("children", []):
                walk(child)
        if path.exists():
            for root in json.loads(path.read_text())["roots"].values():
                if isinstance(root, dict):
                    walk(root)
        return sorted(found)

    def check_import(self):
        before, sources = self.tree(), files(self.source)
        found, result = self.run()
        after = self.tree()
        names = [s[1] for s in after["spaces"]]
        self.target(names[-3:], ["Home", "Work", "Lab “日本”"], "Spaces")
        assert after["spaces"][:len(before["spaces"])] == before["spaces"], "an old Space changed"
        assert files(self.source) == sources, "the source profile changed"
        # All that was found is in the sidebar.
        kinds = [page[0] for page in after["pages"].values()]
        old = [page[0] for page in before["pages"].values()]
        sidebar = found["sidebar"]
        assert kinds.count("essential") - old.count("essential") == sidebar["essentials"]
        assert kinds.count("pinned") - old.count("pinned") == sidebar["pins"]
        assert kinds.count("normal") - old.count("normal") == sidebar["tabs"]
        assert result["added"]["spaces"] == sidebar["spaces"] == 3
        text = json.dumps(after["spaces"], ensure_ascii=False)
        assert all(name in text for name in ("Research", "Deeper", "Empty")), text
        # No imported tab has loaded, except the selected one of the shown Space.
        shown = self.call("ui.state", window=self.window)["content"]["tab"]
        new = set(after["pages"]) - set(before["pages"])
        awake = [t for t in new if t != shown and self.call("tab.get", tab=t)["loaded"]]
        assert awake == [], awake
        # Chromium batches profile writes. Quit flushes both databases
        # before we check the on-disk state and restart the same profile.
        assert result["added"]["bookmarks"] == found["bookmarks"]["count"]
        self.browser.quit()
        assert len(self.bookmarks()) >= found["bookmarks"]["count"]
        assert result["added"]["history"] <= len(self.history())
        self.browser.relaunch()
        self.window = self.call("window.list")[0]["id"]
        wait_until(lambda: self.tree() == after, timeout=30, what="same sidebar after a restart")

    def interrupt(self, stop):
        """An import that stops while it adds its tabs loses no pin that it wrote."""
        store = self.default / "Open Sidebar"
        state = lambda: self.call("sidebar.store", window=self.window)
        self.review()
        self.call("sidebar.fault", step="slow-add", count=1000)
        self.surface("advance")
        wait_until(lambda: (s := state())["state"] == "adding" and s["dirty"] == s["committed"],
                   timeout=15, what="the new pins in the file")
        saved = json.loads(store.read_text())
        pins = {row["id"]: (row["space"] or None, row.get("folder")) for row in saved["tabs"]}
        live = self.tree()["pages"]
        assert set(pins) - set(live), "the import did not wait"
        try:
            self.call("space.create", window=self.window, name="Refused")
        except ProtocolError as exc:
            assert exc.code == "rejected", exc
        else:
            raise AssertionError("an edit was accepted while the import adds its tabs")
        stop()
        wait_until(lambda: state()["state"] == "ready", timeout=15, what="the store after the stop")
        wait_until(lambda: set(pins) <= set(self.tree()["pages"]), timeout=15, what="every pin")
        if self.negative:
            self.call("tab.close", tab=next(iter(set(pins) - set(live))))
        tree = self.tree()
        found = {key: page[2:] for key, page in tree["pages"].items() if page[0] != "normal"}
        self.target({key: found.get(key) for key in pins}, pins, "Space and folder of each pin")
        assert set(found) == set(pins), "a pin came twice"
        assert [s[0] for s in tree["spaces"]] == [s["id"] for s in saved["spaces"]], tree["spaces"]
        # The store saves again, and a restart shows the same.
        self.call("space.create", window=self.window, name="Later")
        wait_until(lambda: "Later" in [s["name"] for s in json.loads(store.read_text())["spaces"]],
                   timeout=8, what="a later edit in the file")
        after = self.tree()
        self.restart()
        wait_until(lambda: self.tree() == after, timeout=30, what="same sidebar after a restart")

    def restart(self, *, kill=False):
        (self.browser.kill if kill else self.browser.quit)()
        self.browser.relaunch()
        self.window = self.call("window.list")[0]["id"]

    def check_killed(self):
        self.interrupt(lambda: self.restart(kill=True))

    def check_quit(self):
        self.interrupt(self.restart)

    def check_window_closed(self):
        """Another window takes over from the window that imports."""
        peer = self.call("window.new", synced=True)["window"]

        def close():
            window, self.window = self.window, peer
            self.call("window.close", window=window)
        self.interrupt(close)

    def check_refused(self):
        """An import into a sidebar that is read-only changes nothing and says so."""
        store = self.default / "Open Sidebar"
        wait_until(store.exists, timeout=8, what="the first file")
        self.browser.quit()
        newer = json.loads(store.read_text())
        newer["version"] = 2 if self.negative else 3
        store.write_text(json.dumps(newer))
        text = store.read_bytes()
        self.browser.relaunch()
        self.window = self.call("window.list")[0]["id"]
        before = self.tree()
        self.review()
        self.surface("advance")
        result = wait_until(lambda: (p := self.surface()["payload"])["stage"] == "result" and p,
                            timeout=120, what="result")
        self.target(result["failed"], ["sidebar"], "failed parts")
        assert self.tree() == before
        self.browser.quit()
        assert store.read_bytes() == text

    def check_again(self):
        """A second import adds nothing and changes nothing."""
        self.run()
        first = self.tree()
        pages = self.bookmarks()
        _, result = self.run()
        self.target(result and {k: v for k, v in result["added"].items() if v}, {}, "second import")
        assert self.tree() == first
        assert self.bookmarks() == pages

    def check_parts(self):
        before = self.tree()
        found, result = self.run("sidebar", "history")
        assert self.tree() == before, "the sidebar was not chosen"
        self.browser.quit()
        if not self.bookmarks():
            raise ControlFailure("no bookmarks")
        assert len(self.bookmarks()) == result["added"]["bookmarks"] == found["bookmarks"]["count"]

    def check_damaged(self):
        """A file that cannot be read changes nothing."""
        before = self.tree()
        if not self.negative:
            # ReadSidebar also recovers from Firefox's window session.
            # Leave no readable copy in this damaged-profile case.
            for folder in ("zen-sessions-backup", "sessionstore-backups"):
                if (self.source / folder).is_dir():
                    shutil.rmtree(self.source / folder)
            for name in ("zen-sessions.jsonlz4", "sessionstore.jsonlz4", "places.sqlite"):
                path = self.source / name
                if path.exists():
                    path.write_bytes(path.read_bytes()[:40] + b"\xff" * 400)
        state = self.review()
        self.target((state["message"], state["payload"].get("stage")),
                    ("Could not read this profile. Nothing was imported.", None), "message")
        assert self.tree() == before

    def check_no_history(self):
        """Without a History database the rest is imported, and the result says so."""
        self.browser.quit()
        if not self.negative:
            for part in self.default.glob("History*"):
                part.unlink()
            # Chromium replaces a damaged file, but it cannot replace this folder.
            (self.default / "History" / "blocked").mkdir(parents=True)
        self.browser.relaunch()
        self.window = self.call("window.list")[0]["id"]
        before = self.tree()
        found = self.review()["payload"]
        self.surface("advance")
        result = wait_until(lambda: (p := self.surface()["payload"])["stage"] == "result" and p,
                            timeout=60, what="result")
        assert result["added"]["spaces"] == found["sidebar"]["spaces"], result
        assert len(self.tree()["pages"]) > len(before["pages"])
        self.target(result["failed"], ["history"], "failed parts")

    def check_big(self):
        """The browser answers while it adds 1,000 tabs and 100,000 pages."""
        shutil.rmtree(self.source)
        self.put(self.big)
        found = self.review()["payload"]
        assert found["sidebar"]["tabs"] >= 1000 and found["history"]["count"] >= 100000, found
        if self.negative:
            raise ControlFailure("the import did not start")
        self.surface("advance")
        slowest, start = 0.0, time.monotonic()
        while True:
            asked = time.monotonic()
            stage = self.surface()["payload"]["stage"]
            slowest = max(slowest, time.monotonic() - asked)
            if stage == "result":
                break
            assert time.monotonic() - start < 300, "the import did not end"
        print(f"big: {time.monotonic() - start:.1f} s, slowest answer {slowest * 1000:.0f} ms")
        assert slowest < 0.5, slowest


def main():
    flows = {name[6:]: flow for name, flow in vars(Flows).items() if name.startswith("check_")}
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--zen-profile", required=True, type=Path)
    parser.add_argument("--big-profile", type=Path)
    parser.add_argument("--out-dir", type=Path, default=Path(".re/zen-import-flows"))
    parser.add_argument("--with-negative", action="store_true")
    parser.add_argument("flows", nargs="*", help=", ".join(flows))
    args = parser.parse_args()
    if not __debug__:
        parser.error("assertions must be enabled")
    if not args.big_profile:
        del flows["big"]
        print("big NOT RUN: no --big-profile")
    failed = False
    for name in args.flows or flows:
        for negative in [False, True] if args.with_negative else [False]:
            label = name + ("_neg" if negative else "")
            fixtures = FixtureServer()
            browser = OpenBackend(
                args.open_binary, fixture_origin=fixtures.origin, log_dir=args.out_dir / label,
                extra_args=["--headless", "--screen-info={3200x2000}", "--enable-logging=stderr"],
            )
            try:
                browser.launch()
                try:
                    flows[name](Flows(browser, fixtures, negative, args.zen_profile, args.big_profile))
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
