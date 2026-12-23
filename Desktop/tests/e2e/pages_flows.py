"""Drive "Open basics" and "What's new" in the real browser.

Run pages_flows.py --open-binary /path/to/chrome [--out-dir DIR] [flow ...].

The `setup` flow needs a screen and a graphics card to draw the balloon.
On macOS, `menus` also needs a screen. The update flows need a build with
DCHECKs because only such a build reads --open-test-releases.
"""

import argparse
import json
import math
import sys
import tempfile
import time
import traceback
from pathlib import Path

from PIL import Image

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import ProtocolError, wait_until
from scenarios.p0 import bootstrap_start, flatten_tree_tabs
from scenarios.p1 import panel_click, panel_read

BASICS = "chrome://open-pages/basics"
NEWS = "chrome://open-pages/news"
RELEASES = "https://github.com/SergeSerb2/open/releases"
PEEK = "chrome://open-pages/peek"
MOVES = ["bar", "space", "peek", "split", "compact"]
OLD = "0.0.9"
FLIGHT = "getComputedStyle(document.querySelector('.flight')).opacity"


def shape(path):
    """The light and dark parts of the page area, without its mean. A page
    that is not painted has none."""
    image = Image.open(path).convert("L")
    w, h = image.size
    cells = list(image.crop((int(w * .3), int(h * .1), int(w * .95), int(h * .9))).resize((48, 30)).getdata())
    mean = sum(cells) / len(cells)
    return [cell - mean for cell in cells]


def alike(a, b):
    """1 for the same picture, about 0 for a blank one."""
    size = math.sqrt(sum(x * x for x in a) * sum(x * x for x in b))
    return sum(x * y for x, y in zip(a, b)) / size if size else 0


def notes(version, kind="feature"):
    return json.dumps({"releases": [{
        "version": version, "date": "2026-12-22", "kind": kind, "title": "A test flight",
        "summary": "This is a test entry, not a release.",
        "changes": [{"kind": "new", "title": "Test: a new thing", "text": "Nobody will ever get it."},
                    {"kind": "fixed", "title": "Test: a repair"}]}]})


class Pages:
    def __init__(self, browser, fixtures, out):
        self.browser, self.fixtures, self.out = browser, fixtures, out

    def call(self, command, **args):
        return self.browser.call(command, **args)

    @property
    def window(self):
        return self.call("window.list")[0]["id"]

    def seed(self, seen=True, **settings):
        """A profile that has been through the setup, or a new one."""
        profile = self.browser.profile_dir / "Default"
        profile.mkdir()
        (profile / "Preferences").write_text(json.dumps({"open": {"welcome": {"seen": seen}, **settings}}))

    def last_version(self, version=None):
        """The version whose notes the person had. Only while the browser is closed."""
        path = self.browser.profile_dir / "Local State"
        state = json.loads(path.read_text())
        news = state.setdefault("open", {}).setdefault("news", {})
        before = news.get("version")
        if version:
            news["version"] = version
            path.write_text(json.dumps(state))
        return before

    def tabs(self, url=None):
        """Every tab of every window, once."""
        found = {tab["id"]: tab for window in self.call("window.list")
                 for tab in flatten_tree_tabs(self.call("sidebar.tree", window=window["id"]))}
        return [tab for tab in found.values() if not url or tab["url"] == url]

    def eval(self, tab, js):
        return self.call("page.eval", target={"tab": tab}, js=js)

    def state(self):
        return self.call("ui.state", window=self.window)

    def picture(self, name):
        path = self.out / f"{name}.png"
        self.call("capture.window", window=self.window, path=str(path))
        return path

    def done(self, tab):
        marks = self.eval(tab, "Array.from(document.querySelectorAll('ol > li'), item => item.dataset.done)")
        assert len(marks) == 5, marks
        return [move for move, mark in zip(MOVES, marks) if mark == "true"]

    def basics(self):
        tab = self.call("tab.open", window=self.window, url=BASICS, foreground=True)["tab"]
        self.browser.wait_for_load(tab, expected_url=BASICS)
        wait_until(lambda: self.eval(tab, "!!document.querySelector('ol > li[data-done]')"), what="the five moves")
        return tab

    def sail(self, tab, move):
        self.call("tab.activate", window=self.window, tab=tab)
        self.call("input.click", window=self.window, target={
            "surface": "page", "tab": tab, "selector": f"ol > li:nth-child({MOVES.index(move) + 1}) .sail"})

    def counts(self, tab, move):
        wait_until(lambda: move in self.done(tab), what=f"{move} counts as done")


def setup(p):
    """The setup ends on "Open basics", and the balloon carries its picture."""
    p.seed(seen=False)
    p.browser.launch()
    w = p.window
    wait_until(lambda: p.call("welcome.state", window=w)["active"], what="the setup")
    for _ in range(12):
        state = p.call("welcome.state", window=w)
        if state["page_id"] == "finish":
            break
        p.call("welcome.advance", window=w)
        wait_until(lambda: p.call("welcome.state", window=w) != state, what="the next question")
    assert p.call("welcome.state", window=w)["page_id"] == "finish"
    active = p.state()["content"]["tab"]
    assert p.call("tab.get", tab=active)["url"] == BASICS, "the page waits below the setup"
    panel_click(p.browser, w, "welcome", ".primary")
    # While the setup covers the window, all of it is the balloon and its sail.
    sails = []
    while p.call("welcome.state", window=w)["active"]:
        assert len(sails) < 200, "the balloon never lands"
        try:
            path = p.picture(f"flight-{len(sails):03}")
            if panel_read(p.browser, w, "welcome", FLIGHT) == "1":
                sails.append(path)
        except ProtocolError:  # The setup has just closed.
            break
    landed = shape(p.picture("landed"))
    time.sleep(1.5)
    after = shape(p.picture("after"))
    assert sum(cell * cell for cell in after) > 0, "the page is blank"
    likeness = alike(landed, after)
    assert likeness > .9, f"the page came late: {likeness:.2f}"
    sail = max(alike(shape(path), after) for path in sails)
    print(f"  the sail and the page are alike: {sail:.2f}", flush=True)
    assert sail > .5, f"the sail was empty: {sail:.2f}"
    names = [node.get("name") for space in p.call("sidebar.tree", window=w)["spaces"] for node in space["pinned"]]
    assert "Open basics" in names, names
    rows = p.tabs(BASICS)
    assert [row["id"] for row in rows] == [active], rows
    assert p.state()["content"]["tab"] == active
    assert p.eval(active, "document.querySelector('h1').textContent") == "Hello from up here."
    assert p.done(active) == [], "nothing is done by itself"
    assert not p.tabs(NEWS), "no news in a first launch"
    # A second start keeps the page and does not ask again.
    p.browser.quit()
    p.browser.relaunch()
    assert not p.call("welcome.state", window=p.window)["active"]
    assert len(p.tabs(BASICS)) == 1 and not p.tabs(NEWS)


def moves(p):
    """Each move works from its sail, counts once the person did it, and stays."""
    p.seed()
    p.browser.launch()
    _, first, _ = bootstrap_start(p.browser, p.fixtures)
    second = p.call("space.create", window=p.window, name="Work")["space"]
    p.call("space.activate", window=p.window, space=first)
    p.browser.quit()
    path = p.browser.profile_dir / "Default" / "Preferences"
    prefs = json.loads(path.read_text())
    prefs["open"].pop("basics", None)  # The Space of this test does not count.
    path.write_text(json.dumps(prefs))
    p.browser.relaunch()
    tab = p.basics()
    assert p.done(tab) == []
    p.picture("basics")

    p.sail(tab, "compact")
    wait_until(lambda: p.state()["compact"]["enabled"], what="Compact Mode")
    p.counts(tab, "compact")
    p.call("command.run", window=p.window, action="compact-mode-toggle")

    p.sail(tab, "peek")
    shown = wait_until(lambda: p.state()["glance"], what="the Peek")
    assert shown["parent"] == tab, shown
    p.browser.wait_for_load(shown["tab"], expected_url=PEEK)
    p.picture("peek")
    p.call("input.key", window=p.window, chord="Escape")
    wait_until(lambda: not p.state()["glance"], what="Esc closes the Peek")
    p.counts(tab, "peek")

    p.sail(tab, "space")
    wait_until(lambda: p.call("sidebar.tree", window=p.window)["active_space"] == second, what="the other Space")
    p.call("space.activate", window=p.window, space=first)
    p.counts(tab, "space")

    p.sail(tab, "bar")
    p.counts(tab, "bar")
    p.call("input.key", window=p.window, chord="Escape")

    # From a folder the page comes along in a normal tab.
    p.call("folder.create", tabs=[tab], name="Open basics")
    before = {row["id"] for row in p.tabs()}
    p.sail(tab, "split")
    wait_until(lambda: p.state()["split"], what="Split View")
    p.picture("split")
    assert tab in {row["id"] for row in p.tabs()} and {row["id"] for row in p.tabs()} > before
    p.counts(tab, "split")
    assert p.done(tab) == MOVES

    p.browser.quit()
    p.browser.relaunch()
    again = p.basics()
    assert p.done(again) == MOVES, "done survives a restart"


def web(p):
    """A page of the web can neither open nor peek at a page of the app."""
    p.seed()
    p.browser.launch()
    window, _, tab = bootstrap_start(p.browser, p.fixtures)
    for url in (PEEK, BASICS, NEWS):
        p.eval(tab, f"document.body.innerHTML = '<a id=own href=\"{url}\">own</a>'; true")
        for modifiers in ([], ["Shift"]):
            p.call("input.click", window=window, modifiers=modifiers,
                   target={"surface": "page", "tab": tab, "selector": "#own"})
            time.sleep(.7)
            assert not p.state()["glance"], (url, modifiers)
            assert not p.tabs(url), (url, modifiers)
        p.eval(tab, f"window.open('{url}'); true")
        time.sleep(.7)
        assert not p.tabs(url), url


def update(p):
    """A feature update opens the page once, behind the page of the person."""
    p.seed()
    version = p.browser.launch()["version"]
    bootstrap_start(p.browser, p.fixtures)
    p.browser.quit()
    p.last_version(OLD)
    p.browser.extra_args.append("--open-test-releases=" + notes(version))
    p.browser.relaunch()
    row = wait_until(lambda: (rows := p.tabs(NEWS)) and rows[0], timeout=15, what="the page of the update")
    start = p.fixtures.url("p/start")
    active = p.state()["content"]["tab"]
    assert p.call("tab.get", tab=active)["url"] == start, "the page of the person stays in front"
    unread = "!!document.querySelector('[data-open=tab][unread]')"
    wait_until(lambda: panel_read(p.browser, p.window, "sidebar", unread), what="the mark in the sidebar")
    p.picture("update-behind")
    p.call("tab.activate", window=p.window, tab=row["id"])
    wait_until(lambda: not panel_read(p.browser, p.window, "sidebar", unread), what="no mark after a look")
    wait_until(lambda: p.eval(row["id"], "document.querySelectorAll('.stop > .sail canvas').length") == 3, what="the stops")
    assert p.eval(row["id"], "document.title") == f"What’s new in Open {version}"
    # The address field shows the page's name, not its technical address.
    shown = p.call("ui.state", window=p.window)["urlbar"]
    assert shown["open"] or shown["query"] == "What’s new", shown
    p.picture("news")
    p.call("tab.close", tab=row["id"])
    wait_until(lambda: all(t["id"] != row["id"] for t in p.tabs()),
               timeout=10, what="closed news tab left the sidebar")
    # The same version again, also in a second window: nothing opens.
    p.browser.quit()
    assert p.last_version() == version
    p.browser.relaunch()
    p.call("window.new")
    time.sleep(3)
    assert not p.tabs(NEWS), "the same version opened the page twice"
    # Settings opens it at any time, and only one.
    p.call("settings.open", pane="general")
    for _ in range(2):
        assert p.call("page.eval", target={"surface": "settings", "window": p.window}, js="""(() => {
          Array.from(document.querySelectorAll('.setting-row button:not(.switch)'))
              .find(button => button.closest('.setting-row').textContent.includes('What’s new')).click();
          return true;
        })()""")
        wait_until(lambda: p.tabs(NEWS), what="the page from Settings")
        time.sleep(1)
    assert len(p.tabs(NEWS)) == 1, p.tabs(NEWS)


def menus(p):
    """Both menu entries open their page, and the browser lives on."""
    p.seed()
    p.browser.extra_args.append("--open-test-releases=" + notes("0.0.1"))
    p.browser.launch()
    bootstrap_start(p.browser, p.fixtures)
    for command in ["ui.app_menu"] + ["ui.menu_bar"] * (sys.platform == "darwin"):
        for item, url in (("basics", BASICS), ("news", NEWS)):
            p.call(command, window=p.window, item=item)
            row = wait_until(lambda: (rows := p.tabs(url)) and rows[0], what=f"{command} opens {url}")
            p.browser.wait_for_load(row["id"], expected_url=url)
            p.call("tab.close", tab=row["id"])


def empty(p):
    """Without a release the address has calm words, and the menu opens the web."""
    p.seed()
    p.browser.extra_args.append('--open-test-releases={"releases": []}')
    p.browser.launch()
    bootstrap_start(p.browser, p.fixtures)
    tab = p.call("tab.open", window=p.window, url=NEWS, foreground=True)["tab"]
    p.browser.wait_for_load(tab, expected_url=NEWS)
    wait_until(lambda: p.eval(tab, "document.querySelector('main a')?.href") == RELEASES, what="the way to the releases")
    p.picture("empty")
    p.call("ui.app_menu", window=p.window, item="news")
    wait_until(lambda: p.tabs(RELEASES), what="the releases on the web")


def guest(p):
    """A Guest window has no page of the app."""
    p.browser.extra_args += ["--guest", "--open-test-releases=" + notes("0.0.1")]
    p.browser.launch()
    p.call("ui.app_menu", window=p.window, item="news")
    wait_until(lambda: p.tabs(RELEASES), what="the releases on the web")
    assert not p.tabs(NEWS), "a page that does not open there"
    try:
        p.call("ui.app_menu", window=p.window, item="basics")
    except ProtocolError as error:
        assert error.code == "not_visible", error
    else:
        raise AssertionError("the menu of a Guest offers Open basics")


def quiet(p):
    """Small repairs and a setting that is off open nothing."""
    p.seed()
    version = p.browser.launch()["version"]
    bootstrap_start(p.browser, p.fixtures)
    p.browser.quit()
    p.last_version(OLD)
    p.browser.extra_args.append("--open-test-releases=" + notes(version, "fix"))
    p.browser.relaunch()
    time.sleep(3)
    assert not p.tabs(NEWS), "a small repair opened the page"
    p.browser.quit()
    assert p.last_version() == OLD, "a version counts when its page opens"
    p.browser.extra_args[-1] = "--open-test-releases=" + notes(version)
    path = p.browser.profile_dir / "Default" / "Preferences"
    prefs = json.loads(path.read_text())
    prefs["open"]["news"] = {"after_update": False}
    path.write_text(json.dumps(prefs))
    p.browser.relaunch()
    time.sleep(3)
    assert not p.tabs(NEWS), "the setting was off"
    # This run would open the page. The same check must see it.
    p.browser.quit()
    assert p.last_version() == OLD, "the setting of one profile hides the page from the others"
    prefs = json.loads(path.read_text())
    prefs["open"]["news"]["after_update"] = True
    path.write_text(json.dumps(prefs))
    p.browser.relaunch()
    wait_until(lambda: p.tabs(NEWS), timeout=15, what="the page with the setting on")


FLOWS = {flow.__name__: flow for flow in (setup, moves, web, update, quiet, menus, empty, guest)}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--open-binary", type=Path, required=True)
    parser.add_argument("--out-dir", type=Path, default=Path(tempfile.gettempdir()) / "open-pages-flows")
    parser.add_argument("--dark", action="store_true")
    parser.add_argument("flows", nargs="*")
    args = parser.parse_args()
    if not __debug__ or set(args.flows) - FLOWS.keys():
        parser.error("Enable assertions and select only named flows")
    failed = False
    for name in args.flows or FLOWS:
        fixtures = FixtureServer()
        out = args.out_dir / name
        out.mkdir(parents=True, exist_ok=True)
        # The balloon needs a GPU and motion. The Mac menu bar needs an
        # active browser window for its commands to be enabled.
        live = name == "setup" or (name == "menus" and sys.platform == "darwin")
        browser = OpenBackend(
            args.open_binary, fixture_origin=fixtures.origin, log_dir=out, dark_mode=args.dark,
            extra_args=[] if live else ["--headless", "--screen-info={1600x1000}"],
            omit_args=("--force-prefers-reduced-motion",) if name == "setup" else ())
        try:
            FLOWS[name](Pages(browser, fixtures, out))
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
