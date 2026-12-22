"""End-to-end checks of what happens while a tab, a pane or a window goes away.

Chromium deletes the data of a closing tab before it reports the tab as gone,
and it ends the renderers of the last window before that window is gone. Each flow
owns a fresh temporary profile and loopback fixture server. Motion is on, so the
closing animation runs. How the animation looks is judged by Desktop/tests/visual.
"""

import argparse
import json
import tempfile
import time
import traceback
from pathlib import Path

from PIL import Image

import peek_flows
from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import wait_until
from scenarios.p1 import set_click

RED, BLUE = (200, 0, 0), (0, 0, 200)


def share(path, color):
    """The part of the picture that has this color, whole or fading."""
    image = Image.open(path).convert("RGB").resize((400, 250))
    other = [i for i in range(3) if color[i] == 0]
    main = color.index(max(color))
    pixels = list(image.getdata())
    return sum(p[main] - max(p[i] for i in other) > 60 for p in pixels) / len(pixels)


class Flows(peek_flows.Flows):
    def close(self, tab):
        self.call("tab.close", tab=tab)
        wait_until(lambda: self.gone(tab), timeout=5, what="tab left the sidebar")

    def shows(self, *tabs):
        """These pages are on screen, and nothing else."""
        def panes():
            regions = self.call("ui.layout", window=self.window)["regions"]
            return {name.removeprefix("pane:") for name in regions if name.startswith("pane:")}
        wait_until(lambda: panes() == set(tabs), timeout=5, what=f"{len(tabs)} pages on screen")

    def painted(self, color):
        tab = self.source(path="p/plain")
        self.call("page.eval", target={"tab": tab},
                  js=f"document.body.innerHTML = ''; document.body.style.background = 'rgb{color}'; 0")
        return tab

    def check_shown(self):
        """The page on screen closes, with and without a page before it."""
        for _ in range(3):
            tab = self.source(path="p/shown")
            self.shows(tab)
            self.close(tab)
        self.shows(self.state()["content"]["tab"])

    def check_panes(self):
        """The active pane closes, then one that is not active."""
        tabs = [self.source(path=f"p/pane-{i}") for i in range(4)]
        self.call("split.create", tabs=tabs, layout="vsep")
        self.shows(*tabs)
        self.call("tab.activate", window=self.window, tab=tabs[1])
        self.close(tabs[1])
        self.shows(tabs[0], tabs[2], tabs[3])
        self.call("tab.activate", window=self.window, tab=tabs[0])
        self.close(tabs[3])
        self.shows(tabs[0], tabs[2])
        self.close(tabs[0])
        self.shows(tabs[2])

    def check_peek(self):
        """A Peek closes, and a source page closes together with its Peek."""
        source = self.source("essential")
        self.click(source, "#cross")
        self.close(self.peek(source, self.other + "/p/alt"))
        self.shows(source)
        self.click(source, "#cross")
        peek = self.peek(source, self.other + "/p/alt")
        self.call("tab.close", tab=source)
        wait_until(lambda: self.gone(source) and self.gone(peek), timeout=5, what="both tabs left")
        assert not self.state()["glance"], self.state()

    def check_asking(self):
        """A source page closes while its Peek, out of sight, still asks before it closes."""
        root, [peek] = self.stack(1)
        self.click(peek, "h1")  # Chromium asks only after a click in the page.
        self.call("page.eval", target={"tab": peek}, js="(onbeforeunload = event => event.preventDefault(), 1)")
        self.key("Escape")
        time.sleep(1)
        other = self.source(path="p/other")
        assert not self.gone(peek) and not self.undo_offers(), "the Peek did not wait for the answer"
        self.call("tab.close", tab=root)
        wait_until(lambda: self.gone(root) and self.gone(peek), timeout=5, what="both tabs left")
        self.shows(other)
        assert not self.undo_offers(), "Undo for a Peek without its source"

    def check_picture(self):
        """The page that closes is still visible while it leaves."""
        folder = Path(tempfile.mkdtemp(dir=self.browser.log_dir))

        def take(name):
            path = str(folder / f"{name}.png")
            self.call("capture.window", window=self.window, path=path)
            return path

        moving = 0
        for i in range(12):
            stays, leaves = self.painted(BLUE), self.painted(RED)
            self.call("split.create", tabs=[stays, leaves], layout="vsep")
            self.shows(stays, leaves)
            time.sleep(.5)
            before = share(take(f"{i}-before"), RED)
            assert before > .2, f"the page is not on screen: {before:.3f}"
            self.call("tab.close", tab=leaves)
            time.sleep(i % 6 * .015)
            during = share(take(f"{i}-during"), RED)
            moving += .01 < during < before - .01
            time.sleep(.5)
            after = share(take(f"{i}-after"), RED)
            assert after < .005, f"the closed page stays on screen: {after:.3f}"
            self.close(stays)
        assert moving >= 2, f"only {moving} captures in {folder} show the page while it leaves"

    def check_library(self):
        """The Library looks at the tabs again when one of them closes."""
        for section in ("spaces", "history", "archive"):
            tab, below = self.source("pinned", path="p/below"), self.source(path="p/library")
            self.call("library.toggle", window=self.window, tab=section)
            self.close(below)
            self.close(tab)
            self.call("library.toggle", window=self.window, tab=section)

    def check_quit(self):
        """The last window closes, with pages of the browser itself in it, and saves."""
        self.call("settings.open", pane="general")
        set_click(self.browser, self.window, "#pref-continue-left-off")
        self.call("settings.close")
        self.call("library.toggle", window=self.window)
        time.sleep(1)
        process, profile = self.browser._proc, self.browser.profile_dir
        self.browser.quit()
        assert process.returncode == 0, f"exit code {process.returncode}"
        prefs = json.loads((profile / "Default/Preferences").read_text())
        assert prefs["open"]["spaces"]["continue_where_left_off"] is True, prefs["open"]


def main():
    flows = {key.removeprefix("check_"): fn for key, fn in vars(Flows).items() if key.startswith("check_")}
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--out-dir", type=Path, default=Path(".re/removal-flows"))
    parser.add_argument("flows", nargs="*", help=", ".join(flows))
    args = parser.parse_args()
    results = {}
    for name in args.flows or flows:
        fixtures = FixtureServer()
        browser = OpenBackend(
            args.open_binary, extra_args=["--headless", "--screen-info={3200x2000}"],
            omit_args=("--force-prefers-reduced-motion",), fixture_origin=fixtures.origin,
            log_dir=args.out_dir / name)
        try:
            browser.launch()
            flows[name](Flows(browser, fixtures))
            results[name] = "PASS"
        except Exception:
            results[name] = "FAIL"
            traceback.print_exc()
        finally:
            browser.close()
            fixtures.close()
        print(name, results[name], flush=True)
    print(json.dumps(results))
    return int("FAIL" in results.values())


if __name__ == "__main__":
    raise SystemExit(main())
