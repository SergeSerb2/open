"""Headless Space Routing regressions. Run with --open-binary /path/to/Chromium."""

import argparse
from pathlib import Path

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import wait_until
from scenarios.p0 import bootstrap_start
from scenarios.p1 import lib_click, lib_element


def check_stale_edit(browser, window):
    call = browser.call
    rule = {"reference": "draft.test", "match_type": "contains", "open_in": "little-window"}
    call("space_routing.set_rules", rules=[rule])
    (original,) = call("space_routing.list_rules")["rules"]
    call("library.toggle", window=window, tab="space-routing")
    lib_click(browser, window, ".routing-edit")
    lib_click(browser, window, '.routing-match-chip[data-match-type="equal-to"]')

    # Save a different destination under the same ID in another Library.
    peer = call("window.new", synced=False)["window"]
    call("library.toggle", window=peer, tab="space-routing")
    lib_click(browser, peer, ".routing-edit")
    lib_click(browser, peer, '.routing-space-chip[data-space-id="most-recent-space"]')
    lib_click(browser, peer, "#routing-save-btn")
    lib_element(browser, peer, '.routing-rule[data-open-in="most-recent-space"]')
    call("window.close", window=peer)
    wait_until(lambda: len(call("window.list")) == 1, timeout=5, what="second Library closed")

    def reject_edit(reason):
        lib_click(browser, window, "#routing-save-btn")

        def has_error():
            error = call("library.rendered", window=window, selector="#routing-save-error")
            return error and reason in error["text"]

        wait_until(has_error, timeout=5, what=f"editor reports rule {reason}")
        lib_click(browser, window, "#routing-refresh-btn")
        assert lib_element(browser, window, "#routing-pattern")["value"] == rule["reference"]
        lib_element(browser, window, '.routing-match-chip[data-match-type="equal-to"][aria-pressed="true"]')
        lib_element(browser, window, '.routing-space-chip[data-space-id="little-window"][aria-pressed="true"]')

    reject_edit("changed")
    assert call("space_routing.list_rules")["rules"] == [{**original, "open_in": "most-recent-space"}]
    call("space_routing.set_rules", rules=[])
    lib_element(browser, window, "#routing-rules-list .empty-state")
    reject_edit("deleted")
    assert call("space_routing.list_rules")["rules"] == []
    lib_click(browser, window, "#routing-cancel-btn")
    call("library.toggle", window=window)
    print("changed and deleted edits rejected, draft preserved PASS", flush=True)


def check_external(browser, fixtures, window, space):
    call = browser.call
    container = call("container.create", name="Reading")["container"]
    login = fixtures.url("login?acct=reading")
    seed = call("tab.open", window=window, space=space, container=container, url=login, foreground=True)["tab"]
    browser.wait_for_load(seed, expected_url=login)
    url = fixtures.url("whoami?external=reading")
    rule = {"reference": url, "match_type": "equal-to", "open_in": "little-window", "container": container}
    call("space_routing.set_rules", rules=[rule], default_external="most-recent-space")

    def check_little(tab):
        info = browser.wait_for_load(tab, expected_url=url)
        assert info["container"] == container, info
        identity = call(
            "page.eval",
            target={"tab": tab},
            js="[document.documentElement.dataset.cookie, document.documentElement.dataset.storage]",
        )
        assert identity == ["reading", "reading"], identity

    opened = call("space_routing.open_external", window=window, url=url)
    assert opened["little"] and opened["window"] != window, opened
    check_little(opened["tab"])
    call("window.close", window=opened["window"])
    wait_until(lambda: len(call("window.list")) == 1, timeout=5, what="socket Little Open closed")
    print("socket external Container PASS", flush=True)

    # Launch the real binary with a URL in the same disposable profile.
    # No regular browser window exists yet when the startup hook runs.
    browser.quit()
    browser.extra_args.append(url)
    browser.relaunch()
    little = wait_until(
        lambda: [win for win in call("window.list") if win["kind"] == "little" and win["active_tab"]],
        timeout=10, what="command-line Little Open",
    )
    assert len(little) == 1 and not little[0]["synced"], little
    check_little(little[0]["active_tab"])
    print("command-line external Container PASS", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--out-dir", type=Path, default=Path(".re/routing-flows"))
    args = parser.parse_args()
    fixtures = FixtureServer()
    browser = OpenBackend(
        args.open_binary, fixture_origin=fixtures.origin, log_dir=args.out_dir,
        extra_args=["--headless", "--screen-info={3200x2000}"],
    )
    try:
        browser.launch()
        window, space, _ = bootstrap_start(browser, fixtures)
        check_stale_edit(browser, window)
        check_external(browser, fixtures, window, space)
        browser.quit()
    finally:
        browser.close()
        fixtures.close()


if __name__ == "__main__":
    main()
