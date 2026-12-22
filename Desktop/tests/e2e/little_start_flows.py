"""Restore the waiting session when an outside link opened Little first.

Run little_start_flows.py --open-binary BROWSER [flow ...] on a Mac.
Each flow creates its own profile. The Dock flows invoke the browser's
delegate in process, without sending any system input.
"""

import argparse
import json
import subprocess
import tempfile
import traceback
from pathlib import Path

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import wait_until
from scenarios.p0 import bootstrap_start, flatten_tree_tabs, wait_durable
from scenarios.p1 import panel_click

FLOWS = ("cmd_n", "new", "unsynced", "promote", "dock", "dock_twice",
         "crash_dock", "crash_promote")


def seed(browser, fixtures):
    call = browser.call
    browser.launch()
    front, home, left = bootstrap_start(browser, fixtures)

    def page(window, name):
        url = fixtures.url("p/" + name)
        tab = call("tab.open", window=window, space=home, url=url, foreground=True)["tab"]
        browser.wait_for_load(tab, expected_url=url)
        return tab

    right = page(front, "right")
    other = page(front, "other")
    call("split.create", tabs=[left, right], layout="vsep")
    call("tab.activate", window=front, tab=left)
    second = call("window.new", synced=True)["window"]
    far = page(second, "far")
    next_url = fixtures.url("p/farther")
    call("tab.navigate", tab=far, url=next_url)
    browser.wait_for_load(far, expected_url=next_url)
    tabs = [left, right, other, far]
    wait_durable(browser, tabs)
    check_session(call, tabs)
    histories = {tab: history(call, tab) for tab in tabs}
    assert histories[far] == ([fixtures.url("p/far"), next_url], 1), histories[far]
    browser.quit()
    return tabs, histories


def history(call, tab):
    saved = call("tab.get", tab=tab, history=True)["history"]
    return [entry["url"] for entry in saved["entries"]], saved["index"]


def check_histories(call, expected):
    for tab, before in expected.items():
        after = history(call, tab)
        assert after == before, (tab, before, after)


def check_session(call, tabs, *, little=None, promoted=None, blank=None):
    windows = call("window.list")
    synced = [w for w in windows if w["kind"] == "normal" and w["synced"]]
    assert len(synced) == 2, windows
    assert len(windows) == 2 + (little is not None) + (blank is not None), windows
    if little is not None:
        assert any(w["id"] == little and w["kind"] == "little" for w in windows), windows
    if blank is not None:
        empty = next(w for w in windows if w["id"] == blank)
        assert empty["kind"] == "normal" and not empty["synced"] and empty["focused"], windows
        assert empty["active_tab"] is None, empty
        assert not flatten_tree_tabs(call("sidebar.tree", window=blank)), empty

    # A synced sidebar shows both windows. Count each row once per sidebar
    # and make sure the two windows still own their original tabs.
    expected = set(tabs)
    if promoted:
        expected.add(promoted)
        assert any(w["active_tab"] == promoted for w in synced), windows
    for window in synced:
        rows = flatten_tree_tabs(call("sidebar.tree", window=window["id"]))
        ids = [row["id"] for row in rows]
        assert len(ids) == len(expected) and set(ids) == expected, (ids, expected)
        owners = {row["id"]: row["live_in_window"] for row in rows}
        assert set(owners.values()) == {w["id"] for w in synced}, owners
        assert owners[tabs[0]] == owners[tabs[1]] == owners[tabs[2]] != owners[tabs[3]], owners
    left, right = [call("tab.get", tab=tab)["split"] for tab in tabs[:2]]
    assert left and right and left["id"] == right["id"], (left, right)
    return {w["id"] for w in synced}


def crash_three_times(browser, tabs):
    counter = browser.profile_dir / "Default" / "Open Crash Count"
    for count in range(1, 4):
        browser.relaunch()
        restored = check_session(browser.call, tabs)
        if count == 3:
            for window in restored:
                wait_until(lambda: browser.call("ui.state", window=window)["crash_hold"]["visible"],
                           what=f"crash message in {window}")
        else:
            browser.wait_for_load(tabs[0])
        assert counter.read_text().strip() == str(count)
        browser.kill()


def exercise(browser, fixtures, name, helper):
    call = browser.call
    tabs, histories = seed(browser, fixtures)
    if name.startswith("crash_"):
        crash_three_times(browser, tabs)
    action = name.removeprefix("crash_")
    link = fixtures.url("p/outside")
    browser.extra_args.append(link)
    if action.startswith("dock"):
        browser.env = {"DYLD_INSERT_LIBRARIES": str(helper),
                       "OPEN_TEST_REOPEN_DIR": str(browser.profile_dir)}
        if action == "dock_twice":
            browser.env["OPEN_TEST_REOPEN_TWICE"] = "1"
    browser.relaunch()
    browser.env = None
    browser.extra_args.remove(link)
    windows = call("window.list")
    assert len(windows) == 1 and windows[0]["kind"] == "little", windows
    little = windows[0]["id"]
    outside = windows[0]["active_tab"]
    browser.wait_for_load(outside, expected_url=link)

    blank = promoted = returned = None
    if action == "cmd_n":
        call("input.key", window=little, chord="Accel+N")
        # The keyboard shortcut posts the new-window command.
        wait_until(lambda: any(w["kind"] == "normal" for w in call("window.list")),
                   what="first normal window after Cmd+N")
    elif action == "new":
        returned = call("window.new")["window"]
    elif action == "unsynced":
        blank = call("window.new", synced=False)["window"]
    elif action == "promote":
        histories[outside] = history(call, outside)
        panel_click(browser, little, "little", ".promote")
        wait_until(lambda: all(w["id"] != little for w in call("window.list")),
                   what="Little closed after promotion")
        promoted = outside
        little = None
    else:
        (browser.profile_dir / "reopen").touch()
        log = browser.profile_dir / "reopened"
        wait_until(log.exists, what="Dock delegate returned")
        calls = json.loads(log.read_text())
        print(name, "visible normal window numbers before each reopen", calls, flush=True)
        assert len(calls) == (2 if action == "dock_twice" else 1) and not calls[0], calls
        if action == "dock_twice":
            assert calls[1], "no normal window visible at second Dock reopen"

    restored = check_session(call, tabs, little=little, promoted=promoted, blank=blank)
    check_histories(call, histories)
    if returned is not None:
        assert returned in restored, (returned, restored)
    if promoted:
        browser.wait_for_load(promoted, expected_url=link)
        wait_durable(browser, [promoted])
    # An empty Space has no session entry. Leave even the requested blank
    # window open at quit so it cannot mask loss of either saved window.
    browser.quit()
    browser.relaunch()
    check_session(call, tabs, promoted=promoted)
    check_histories(call, histories)
    if promoted:
        browser.wait_for_load(promoted, expected_url=link)
    browser.quit()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", type=Path, required=True)
    parser.add_argument("--out-dir", type=Path, default=Path(".re/little-start"))
    parser.add_argument("flows", nargs="*", help=", ".join(FLOWS))
    args = parser.parse_args()
    flows = args.flows or FLOWS
    if not __debug__ or set(flows) - set(FLOWS):
        parser.error("Enable assertions and select only named flows")
    failed = False
    with tempfile.TemporaryDirectory() as tmp:
        helper = Path(tmp).resolve() / "reopen.dylib"
        if any("dock" in name for name in flows):
            source = Path(__file__).with_name("little_start_mac.m")
            subprocess.run(["/usr/bin/xcrun", "clang", "-dynamiclib", "-fobjc-arc",
                            "-Wall", source, "-framework", "AppKit", "-o", helper], check=True)
        for name in flows:
            fixtures = FixtureServer()
            # Dock reopen depends on AppKit visibility. Run those cases with
            # real windows under the screen lock.
            flags = [] if "dock" in name else ["--headless", "--screen-info={3200x2000}"]
            browser = OpenBackend(args.open_binary, fixture_origin=fixtures.origin,
                                  log_dir=args.out_dir / name,
                                  extra_args=[*flags, "--open-crash-window-ms=30000"])
            try:
                exercise(browser, fixtures, name, helper)
                print(name, "PASS", flush=True)
            except Exception:
                failed = True
                print(name, "FAIL", flush=True)
                traceback.print_exc()
            finally:
                browser.close()
                fixtures.close()
    raise SystemExit(int(failed))


if __name__ == "__main__":
    main()
