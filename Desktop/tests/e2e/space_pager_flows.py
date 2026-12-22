"""Exercise the Space pager in the real sidebar of Open Desktop.

Run space_pager_flows.py --open-binary /path/to/chrome.

The socket has no wheel input, so a scroll inside the sidebar page stands in
for the fingers; from the end of the scroll on, the path is that of a swipe
(space-pager.ts, Sidebar.SettleSpace, OpenTabData). The gesture itself is
covered on the demo page by Desktop/tests/webui/pager_flows.mjs.
"""

import argparse
import json
import time
from pathlib import Path

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import wait_until
from scenarios.p0 import bootstrap_start


def exercise(browser, fixtures):
    call = browser.call
    window, home, root = bootstrap_start(browser, fixtures)
    spaces = [home]
    tabs = [root]
    for name in ("Pager Two", "Pager Three"):
        space = call("space.create", window=window, name=name)["space"]
        call("space.activate", window=window, space=space)
        url = fixtures.url("p/" + name.split()[1].lower())
        tab = call("tab.open", window=window, url=url)["tab"]
        browser.wait_for_load(tab, expected_url=url)
        spaces.append(space)
        tabs.append(tab)

    def sidebar(js):
        return call("page.eval", target={"surface": "sidebar", "window": window}, js=js)

    def current():
        row = next(row for row in call("window.list") if row["id"] == window)
        return row["active_space"], row["active_tab"]

    def order():
        return sidebar("Array.from(document.querySelectorAll('[data-open=space]'), page => page.dataset.id)")

    def position():
        return sidebar("""(() => {
            const pager = document.querySelector('[data-open=space-pager]');
            return pager.hasAttribute('moving') ? null : pager.scrollLeft / pager.clientWidth - 1;
        })()""")

    def scroll(position):
        sidebar(f"""(() => {{
            const pager = document.querySelector('[data-open=space-pager]');
            pager.scrollTo({{left: ({position} + 1) * pager.clientWidth, behavior: 'smooth'}});
        }})()""")

    def rests_on(space):
        wait_until(lambda: position() == order().index(space) and
                   sidebar("document.querySelector('[data-open=space][active]').dataset.id") == space,
                   what=f"the pager to rest on {space}")

    assert set(spaces) <= set(order()), order()
    rests_on(spaces[2])

    # The list of a Space that is not active is there before any switch.
    row = f'[data-open=space][data-id="{spaces[1]}"] [role=tab][data-id="{tabs[1]}"]'
    assert sidebar(f"!!document.querySelector({json.dumps(row)})?.closest('[inert]')")
    assert sidebar(f"document.querySelector({json.dumps(row)}).hasAttribute('resumes')")

    # A switch from the browser moves the pager.
    call("space.activate", window=window, space=spaces[0])
    rests_on(spaces[0])
    assert current() == (spaces[0], tabs[0])

    # A scroll that comes to rest on another page switches the Space.
    scroll(order().index(spaces[1]))
    wait_until(lambda: current() == (spaces[1], tabs[1]), what="the settled Space to be active")
    rests_on(spaces[1])

    # Control: a scroll that returns to the page switches nothing.
    scroll(order().index(spaces[1]) + 0.3)
    time.sleep(1)
    rests_on(spaces[1])
    assert current() == (spaces[1], tabs[1])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--out-dir", default=Path("out/space-pager"), type=Path)
    args = parser.parse_args()
    fixtures = FixtureServer()
    browser = OpenBackend(args.open_binary, fixture_origin=fixtures.origin, log_dir=args.out_dir,
                          extra_args=["--headless"])
    try:
        browser.launch()
        exercise(browser, fixtures)
        print("space_pager PASS")
    finally:
        browser.close()
        fixtures.close()


if __name__ == "__main__":
    main()
