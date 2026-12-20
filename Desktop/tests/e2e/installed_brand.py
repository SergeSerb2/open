"""Verify the installed product name, logo and credits through a real browser."""

import argparse
from pathlib import Path

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import wait_until


def check(browser):
    call = browser.call
    window = call("window.list")[0]["id"]
    tab = call("tab.open", window=window, url="chrome://version/")["tab"]
    wait_until(lambda: call("tab.get", tab=tab)["title"], what="version page")

    def rendered():
        return call("page.eval", target={"tab": tab}, js="""(() => {
          const logo = document.querySelector('img');
          if (!logo?.naturalWidth || !logo.checkVisibility()) return null;
          const text = document.body.innerText;
          return {
            product: text.includes('Open Desktop'),
            logo: logo.alt,
            width: logo.naturalWidth,
            credits: text.includes('Chromium Authors')
          };
        })()""")

    state = wait_until(rendered, what="visible product logo")
    assert state["product"] and "Open Desktop" in state["logo"], state
    assert state["width"] in (171, 342) and state["credits"], state
    print("PASS installed product identity and Chromium credits", state)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    args = parser.parse_args()
    fixtures = FixtureServer()
    app = OpenBackend(args.open_binary.resolve(strict=True), fixture_origin=fixtures.origin,
                      extra_args=["--headless", "--lang=en-US"])
    try:
        app.launch()
        check(app)
    finally:
        app.close()
        fixtures.close()
