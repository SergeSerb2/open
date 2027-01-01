"""End-to-end flows for small daily-use features on the Mac build lane.

Run: daily_small_flows.py --open-binary /path/to/chrome [flow ...]
"""

import argparse
import json
import sys
import time
import traceback
from pathlib import Path

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import wait_until
from scenarios.p0 import bootstrap_start
from scenarios.p1 import panel_read


def _install_video(browser, window, tab, *, width=320, height=180, muted=False):
    """Record a local clip and start audible or muted playback with a real click."""
    js = f"""(() => {{
      const canvas = document.createElement('canvas');
      canvas.width = {width};
      canvas.height = {height};
      const ctx = canvas.getContext('2d');
      let tick = 0;
      const drawTimer = setInterval(() => {{
        ctx.fillStyle = tick++ % 2 ? '#336699' : '#994422';
        ctx.fillRect(0, 0, canvas.width, canvas.height);
      }}, 100);
      const video = document.createElement('video');
      video.id = 'auto-pip-video';
      video.width = {width};
      video.height = {height};
      video.style.width = '{width}px';
      video.style.height = '{height}px';
      video.muted = {'true' if muted else 'false'};
      video.playsInline = true;
      const btn = document.createElement('button');
      btn.id = 'start-video';
      btn.textContent = 'Play';
      btn.onclick = async () => {{
        const stream = canvas.captureStream(15);
        const ac = new AudioContext();
        const osc = ac.createOscillator();
        const gain = ac.createGain();
        gain.gain.value = 0.05;
        const dest = ac.createMediaStreamDestination();
        osc.connect(gain);
        gain.connect(dest);
        osc.start();
        for (const t of dest.stream.getAudioTracks()) stream.addTrack(t);
        // Chromium classifies a MediaStream as one-shot. Record more than
        // five seconds for a persistent media session eligible for auto PiP.
        const recorder = new MediaRecorder(stream);
        const blob = new Promise(resolve => recorder.ondataavailable = e => resolve(e.data));
        recorder.start();
        setTimeout(() => recorder.stop(), 6500);
        video.src = URL.createObjectURL(await blob);
        video.loop = true;
        clearInterval(drawTimer);
        stream.getTracks().forEach(track => track.stop());
        await ac.close();
        await video.play();
        video.dataset.started = "true";
      }};
      document.body.replaceChildren(btn, video);
      return true;
    }})()"""
    browser.call("page.eval", target={"tab": tab}, js=js)
    browser.call("tab.activate", window=window, tab=tab)
    browser.call("input.click", window=window,
                 target={"surface": "page", "tab": tab, "selector": "#start-video"})
    wait_until(
        lambda: browser.call("page.eval", target={"tab": tab},
                             js="document.querySelector('video').dataset.started === 'true'"),
        timeout=8, what="6.5 second recording complete and video started",
    )


class Flows:
    def __init__(self, browser, fixtures):
        self.browser = browser
        self.call = browser.call
        self.fixtures = fixtures
        self.window, self.space, self.root = bootstrap_start(browser, fixtures)

    def _open_loopback(self, path, *, window=None, space=None, foreground=True):
        url = f"{self.fixtures.loopback_origin}/{path}"
        args = {"window": window or self.window, "url": url, "foreground": foreground}
        if space:
            args["space"] = space
        tab = self.call("tab.open", **args)["tab"]
        self.browser.wait_for_load(tab, expected_url=url)
        return tab

    def _in_pip(self, tab):
        return bool(self.call("page.eval", target={"tab": tab},
                              js="Boolean(document.pictureInPictureElement)"))

    def auto_pip(self):
        # 1. Audible 320x180 video playing >= 3s enters PiP on tab switch and closes on return.
        tab_v = self._open_loopback("p/auto-pip-main", space=self.space, foreground=True)
        tab_other = self._open_loopback("p/auto-pip-other", space=self.space, foreground=False)
        _install_video(self.browser, self.window, tab_v, width=320, height=180, muted=False)
        time.sleep(3.5)
        self.call("tab.activate", window=self.window, tab=tab_other)
        wait_until(lambda: self._in_pip(tab_v), timeout=8, what="auto PiP opened on tab switch")
        self.call("tab.activate", window=self.window, tab=tab_v)
        wait_until(lambda: not self._in_pip(tab_v), timeout=8, what="auto PiP closed on return")

        # 2. Split pane that stays visible does NOT trigger auto-PiP.
        self.call("split.create", tabs=[tab_v, tab_other], layout="vsep")
        time.sleep(3.5)
        self.call("tab.activate", window=self.window, tab=tab_other)
        time.sleep(1.0)
        assert not self._in_pip(tab_v), "split pane stayed visible but opened PiP"
        self.call("command.run", window=self.window, action="split-view-unsplit")

        # 3. Muted video and ad-size (<200x120) video do NOT trigger auto-PiP.
        tab_muted = self._open_loopback("p/auto-pip-muted", space=self.space, foreground=True)
        _install_video(self.browser, self.window, tab_muted, width=320, height=180, muted=True)
        time.sleep(3.5)
        self.call("tab.activate", window=self.window, tab=tab_other)
        time.sleep(1.0)
        assert not self._in_pip(tab_muted), "muted video opened auto PiP"

        tab_ad = self._open_loopback("p/auto-pip-ad", space=self.space, foreground=True)
        _install_video(self.browser, self.window, tab_ad, width=160, height=90, muted=False)
        time.sleep(3.5)
        self.call("tab.activate", window=self.window, tab=tab_other)
        time.sleep(1.0)
        assert not self._in_pip(tab_ad), "ad-size video opened auto PiP"

        # 4. Turning off the setting disables auto-PiP.
        self.call("pref.set", name="media.auto_pip", value=False)
        self.call("tab.activate", window=self.window, tab=tab_v)
        time.sleep(3.5)
        self.call("tab.activate", window=self.window, tab=tab_other)
        time.sleep(1.0)
        assert not self._in_pip(tab_v), "auto PiP opened while pref disabled"
        self.call("pref.set", name="media.auto_pip", value=True)

    def downloads_deleted(self):
        dl_dir = self.browser.profile_dir / "dl-test"
        tab = self._open_loopback("p/little-1")
        self.call("input.click", window=self.window,
                  target={"surface": "page", "tab": tab, "selector": "#save"})
        dl_file = dl_dir / "receipt.txt"
        wait_until(lambda: dl_file.exists() and dl_file.stat().st_size > 0, timeout=10,
                   what="download finished on disk")
        # Remove the file externally before opening Library Downloads.
        dl_file.unlink()
        self.call("library.toggle", window=self.window, tab="downloads")
        wait_until(
            lambda: panel_read(
                self.browser, self.window, "library",
                """(() => {
                  const row = [...document.querySelectorAll('.download-row')]
                    .find(r => r.textContent.includes('receipt.txt'));
                  return row ? row.querySelector('.dl-badge')?.textContent?.trim() : '';
                })()""",
            ) == "Deleted",
            timeout=10,
            what="Deleted badge shown after background existence check",
        )
        self.call("library.toggle", window=self.window)

    def library_multiselect(self):
        for i in range(4):
            tab = self._open_loopback(f"p/ms-{i}", space=self.space, foreground=True)
            self.call("tab.close", tab=tab)
        self.call("library.toggle", window=self.window, tab="history")
        wait_until(
            lambda: panel_read(self.browser, self.window, "library",
                               "document.querySelectorAll('.history-row').length") >= 4,
            timeout=10, what="history rows rendered",
        )
        # Cmd+click row 0 and Shift+click row 2 -> 3 selected · Delete -> Escape -> re-select -> Delete.
        summary = panel_read(
            self.browser, self.window, "library",
            """(() => {
              const rows = document.querySelectorAll('.history-row .row-main');
              rows[0].dispatchEvent(new MouseEvent('click', {bubbles: true, metaKey: true}));
              rows[2].dispatchEvent(new MouseEvent('click', {bubbles: true, shiftKey: true}));
              return document.querySelector('#history-footer .selection-summary')?.textContent?.trim() || '';
            })()""",
        )
        assert summary == "3 selectedDelete", summary
        self.call("input.key", window=self.window, chord="Escape")
        wait_until(
            lambda: not panel_read(self.browser, self.window, "library",
                                   "Boolean(document.querySelector('#history-footer .selection-summary'))"),
            timeout=5, what="Escape cleared history selection",
        )
        panel_read(
            self.browser, self.window, "library",
            """(() => {
              const rows = document.querySelectorAll('.history-row .row-main');
              rows[0].dispatchEvent(new MouseEvent('click', {bubbles: true, metaKey: true}));
              rows[2].dispatchEvent(new MouseEvent('click', {bubbles: true, shiftKey: true}));
              document.querySelector('#history-footer .selection-delete-btn').click();
              return true;
            })()""",
        )
        self.call("library.toggle", window=self.window)

    def collapsed_folder_hover(self):
        t1 = self._open_loopback("p/fold-a", space=self.space, foreground=False)
        t2 = self._open_loopback("p/fold-b", space=self.space, foreground=False)
        folder = self.call("folder.create", tabs=[t1, t2], name="Reading")["folder"]
        self.call("folder.set_collapsed", folder=folder, collapsed=True)
        # Verify hover preview opens after 400ms and clicking activates t2.
        wait_until(
            lambda: self.call(
                "page.eval",
                target={"surface": "sidebar", "window": self.window},
                js=f"""(() => {{
                  const f = document.querySelector('[data-open="folder"][data-id="{folder}"]');
                  return Boolean(f && f.hasAttribute('collapsed'));
                }})()""",
            ),
            timeout=5, what="folder collapsed",
        )
        self.call(
            "page.eval",
            target={"surface": "sidebar", "window": self.window},
            js=f"""(() => {{
              const label = document.querySelector('[data-open="folder"][data-id="{folder}"] > [data-open="folder-label"]');
              label.dispatchEvent(new PointerEvent('pointerover', {{bubbles: true}}));
              return true;
            }})()""",
        )
        wait_until(
            lambda: self.call(
                "page.eval",
                target={"surface": "sidebar", "window": self.window},
                js="Boolean(document.querySelector('[data-open=\"folder-preview\"]:not([hidden])'))",
            ),
            timeout=5, what="folder hover preview visible",
        )
        self.call(
            "page.eval",
            target={"surface": "sidebar", "window": self.window},
            js=f"""(() => {{
              document.querySelector('[data-open="folder-preview-item"][data-id="{t2}"]').click();
              return true;
            }})()""",
        )
        wait_until(
            lambda: self.call("tab.get", tab=t2)["active"],
            timeout=5, what="clicking preview item activated tab",
        )

    def little_window_details(self):
        # 1. Developer toolbar never shows in a Little window even on localhost/127.0.0.1.
        local_url = f"{self.fixtures.loopback_origin}/p/local-dev"
        little = self.call("little_window.open", url=local_url)
        little_win = little["window"]
        little_tab = wait_until(
            lambda: self.call("ui.state", window=little_win)["content"]["tab"], what="page of the Little window",
        )
        self.browser.wait_for_load(little_tab, expected_url=local_url)
        ui = self.call("site_control.state", window=little_win)
        assert ui["developer_toolbar_height"] == 0, f"dev toolbar shown in Little window: {ui}"

        # 2. Importing a shared Space from a Little window closes it and shows the Space in main.
        share_id = "AAAA-BBBB-CCCC-DDDD"
        self.fixtures.share_store[share_id] = {
            "id": share_id,
            "name": "Tester",
            "data": {
                "version": "1",
                "shared": {
                    "type": "space",
                    "name": "From Little",
                    "items": [{"type": "tab", "url": self.fixtures.url("p/shared-page"),
                               "label": "Shared Page", "isPinned": False}],
                },
            },
        }
        self.call("pref.set", name="share.base_url", value=self.fixtures.origin)
        share_url = self.fixtures.url(f"space/{share_id}")
        self.call("tab.navigate", tab=little_tab, url=share_url)
        wait_until(
            lambda: self.call("share.overlay_state", tab=little_tab)["visible"],
            timeout=8, what="share overlay visible in Little window",
        )
        self.call("share.overlay_accept", tab=little_tab)
        wait_until(
            lambda: all(w["id"] != little_win for w in self.call("window.list")),
            timeout=8, what="Little window closed after shared Space import",
        )

        def imported_space_active():
            tree = self.call("sidebar.tree", window=self.window)
            return any(sp["name"] == "From Little" and sp["id"] == tree["active_space"]
                       for sp in tree["spaces"])

        wait_until(
            imported_space_active,
            timeout=8, what="imported Space active in main window",
        )


FLOWS = [name for name in vars(Flows) if not name.startswith("_")]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--out-dir", type=Path, default=Path(".re/daily-small-flows"))
    parser.add_argument("flows", nargs="*", help=", ".join(FLOWS))
    args = parser.parse_args()
    if unknown := set(args.flows) - set(FLOWS):
        parser.error(f"unknown flows: {', '.join(sorted(unknown))}")
    failed = False
    for name in args.flows or FLOWS:
        fixtures = FixtureServer()
        browser = OpenBackend(
            args.open_binary, fixture_origin=fixtures.origin, log_dir=args.out_dir / name,
            extra_args=["--headless", "--screen-info={3200x2000}",
                        "--use-fake-device-for-media-stream", "--use-fake-ui-for-media-stream"],
        )
        try:
            if name == "downloads_deleted":
                downloads = browser.profile_dir / "dl-test"
                downloads.mkdir()
                prefs = browser.profile_dir / "Default" / "Preferences"
                prefs.parent.mkdir(exist_ok=True)
                prefs.write_text(json.dumps({"download": {
                    "default_directory": str(downloads), "prompt_for_download": False,
                }}))
            browser.launch()
            getattr(Flows(browser, fixtures), name)()
            print(name, "PASS", flush=True)
        except Exception:
            failed = True
            print(name, "FAIL", flush=True)
            traceback.print_exc()
        finally:
            browser.close()
            fixtures.close()
    return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())
