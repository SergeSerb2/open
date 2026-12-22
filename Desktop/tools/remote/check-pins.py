"""Close normal and pinned tabs in a disposable Open window and relaunch it."""
from pathlib import Path
import sys

run = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(run / "Desktop/tests/e2e"))
from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import wait_until
from state_store_flows import Flows

fixtures = FixtureServer()
browser = OpenBackend(Path("src/out/Open/Chromium.app/Contents/MacOS/Chromium").resolve(),
                      fixture_origin=fixtures.origin, log_dir=run / "pins",
                      extra_args=["--disable-component-update", "--disable-background-networking"])
try:
    hello = browser.launch()
    print("hello", hello["product"], hello["arch"], hello["engine"])
    flow = Flows(browser, fixtures, False)
    # The default close command resets and unloads a pin. Exercise the
    # preference that removes the pin from the store on the first close.
    flow.call("pref.set", name="pinned.close_behavior", value="close")
    normal = flow.page("close-normal")
    pins = [flow.page("pin-" + str(i)) for i in range(3)]
    for tab in pins:
        flow.call("tab.set_kind", tab=tab, kind="pinned")

    def pinned():
        return [t["id"] for t in flow.tabs() if t["kind"] == "pinned"]

    before = pinned()
    if set(before) != set(pins) or len(before) != 3:
        sys.exit("could not create the three pins")
    for kind, tab in (("normal", normal), ("pinned", pins[1])):
        flow.call("tab.close", tab=tab)
        wait_until(lambda: all(t["id"] != tab for t in flow.tabs()), what=f"{kind} tab closed")
        print("closed", kind, tab)
    expected = [tab for tab in before if tab != pins[1]]
    print("closed normal and middle pin, remaining pins", pinned())
    flow.restart()
    if pinned() != expected or any(t["id"] in (normal, pins[1]) for t in flow.tabs()):
        sys.exit(f"unexpected tabs after restart, expected pins {expected}, got {pinned()}")
    print("restart PASS", pinned())
    browser.quit()
finally:
    browser.close()
    fixtures.close()
