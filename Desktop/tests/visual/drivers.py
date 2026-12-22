"""Launch and drive Open Desktop and a private Zen in real windows on macOS.

Both classes reuse the e2e backends for commands and state. They replace the
launch, because the e2e launch turns motion off and uses a virtual display."""

from __future__ import annotations

import json
import os
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from typing import Any

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE.parent / "e2e"), str(HERE.parents[1] / "tools" / "zen-capture")]

import backend_open  # noqa: E402
import backend_zen  # noqa: E402
import capture as zen_capture  # noqa: E402
from marionette_driver.keys import Keys  # noqa: E402
from marionette_driver.marionette import Marionette  # noqa: E402

WINDOW = (60, 53, 1280, 800)  # Screen points, top-left origin.


def ticks() -> int:
    """Nanoseconds on the clock that ScreenCaptureKit display times use."""
    return time.clock_gettime_ns(time.CLOCK_UPTIME_RAW)


class NotDriven(Exception):
    """This browser offers no way to do this step without the system mouse."""


class Shared:
    window: int

    def ui(self) -> dict[str, Any]:
        return self.call("ui.state", window=self.window)

    def layout(self) -> dict[str, Any]:
        return self.call("ui.layout", window=self.window)["regions"]

    def center(self, region: str) -> tuple[float, float]:
        r = self.layout().get(region)
        if not r or not r["visible"] or not r["width"]:
            raise NotDriven(f"region {region} is not on screen")
        return r["x"] + r["width"] / 2, r["y"] + r["height"] / 2

    def key(self, chord: str) -> None:
        self.call("input.key", window=self.window, chord=chord)

    def run(self, action: str) -> None:
        self.call("command.run", window=self.window, action=action)

    def tab(self, url: str, foreground: bool = True, **args: Any) -> str:
        tab = self.call("tab.open", window=self.window, url=url, foreground=foreground, **args)["tab"]
        if foreground:
            self.wait_for_load(tab, expected_url=url)
        return tab

    def first_window(self) -> None:
        self.window = next(w["id"] for w in self.call("window.list") if w["kind"] == "normal")


class Open(Shared, backend_open.OpenBackend):
    def __init__(self, app: Path, origin: str, log_dir: Path) -> None:
        binary = next((app / "Contents" / "MacOS").glob("Chromium*"))
        super().__init__(binary, fixture_origin=origin, log_dir=log_dir)
        self.pointer_path = str(self.profile_dir / "pointer.sock")

    def start(self) -> None:
        """Start the process and return at once, so a launch can be recorded."""
        for path in (self.socket_path, self.pointer_path):
            Path(path).unlink(missing_ok=True)
        x, y, w, h = WINDOW
        self.argv = [
            str(self.binary_path), f"--user-data-dir={self.profile_dir}",
            "-ApplePersistenceIgnoreState", "YES",
            f"--automation-socket={self.socket_path}", "--test-type", "--no-first-run",
            "--no-default-browser-check", "--disable-search-engine-choice-screen",
            "--use-mock-keychain", "--host-resolver-rules=MAP fixture.test 127.0.0.1", f"--window-position={x},{y}", f"--window-size={w},{h}",
        ]
        env = dict(os.environ)
        if "OPEN_VISUAL_DYLIB" in env:
            env |= {"DYLD_INSERT_LIBRARIES": env["OPEN_VISUAL_DYLIB"], "OPEN_VISUAL_POINTER": self.pointer_path}
        self.log_dir.mkdir(parents=True, exist_ok=True)
        log = open(self.log_dir / "open-stderr.log", "ab")
        self._proc = subprocess.Popen(self.argv, stdout=log, stderr=log, env=env)

    def attach(self) -> None:
        self._client = backend_open.OpenSocketClient.wait_for(self.socket_path, deadline_s=40, poll_s=0.05)
        self._hello_cache = self._client.call("hello")
        self.version = f"Open Desktop {self._hello_cache['version']} (Chromium {self._hello_cache['engine']['version']})"
        end = time.monotonic() + 20
        while not self.call("window.list") and time.monotonic() < end:
            time.sleep(0.05)
        self.first_window()
        if "OPEN_VISUAL_DYLIB" not in os.environ:
            return
        self.pointer = socket.socket(socket.AF_UNIX)
        self.pointer.settimeout(20)
        self.pointer.connect(self.pointer_path)

    def point(self, command: str) -> None:
        self.pointer.sendall((command + "\n").encode())
        answer = self.pointer.recv(100)
        if not answer.startswith(b"ok"):
            raise RuntimeError(f"pointer: {answer!r}")

    def move(self, x: float, y: float, ms: int = 0) -> None:
        self.point(f"path {x} {y} {ms}")

    def drag(self, points: list[tuple[float, float]], ms: int) -> None:
        self.move(*points[0])
        self.point("down")
        time.sleep(0.05)
        for p in points[1:]:
            self.move(*p, ms)
        self.point("up")

    def close_page(self, tab: str) -> None:
        """The page itself ends, without the wait for Undo."""
        self.call("page.eval", target={"tab": tab}, js="setTimeout(() => window.close()); true")

    def unsplit(self) -> None:
        self.key("Accel+Alt+U")

    def frame(self, x: int, y: int, w: int, h: int, ms: int) -> None:
        self.point(f"frame {x} {y} {w} {h} {ms}")

    def sidebar_edge(self) -> tuple[float, float]:
        # The drag strip lies inside the sidebar, 2 to 4 points from its edge.
        r = self.layout()["sidebar"]
        return r["x"] + r["width"] - 3, 420

    def split_edge(self) -> tuple[float, float]:
        panes = sorted((r["x"], r) for n, r in self.layout().items() if n.startswith("pane:") and r["visible"])
        return (panes[0][1]["x"] + panes[0][1]["width"] + panes[1][0]) / 2, 420


ZEN_PREFS = {
    # Quiet first-run screens and network noise. Nothing here changes motion.
    "zen.welcome-screen.seen": True,
    "zen.updates.show-update-notification": False,
    "browser.shell.checkDefaultBrowser": False,
    "browser.startup.homepage_override.mstone": "ignore",
    "browser.startup.page": 3,
    "browser.startup.homepage": "about:blank",
    "browser.sessionstore.resume_from_crash": True,
    "browser.tabs.warnOnClose": False,
    "browser.uitour.enabled": False,
    "browser.chrome.disableRemoteControlCueForTests": True,
    "datareporting.policy.dataSubmissionPolicyBypassNotification": True,
    "datareporting.healthreport.uploadEnabled": False,
    "app.update.auto": False,
    "app.update.disabledForTesting": True,
    "extensions.getAddons.cache.enabled": False,
    "ui.prefersReducedMotion": 0,
    # Resolve the fixture pages like the e2e suite does.
    "network.dns.localDomains": "fixture.test",
    "dom.security.https_first": False,
    "dom.security.https_first_schemeless": False,
}


class Zen(Shared, backend_zen.ZenBackend):
    def __init__(self, app: Path, origin: str, log_dir: Path) -> None:
        if app.resolve() == Path("/Applications/Zen.app"):
            raise SystemExit("Refusing to drive the installed Zen")
        self.fixture_origin = self.alt_origin = origin
        self.zen_bin = app / "Contents" / "MacOS" / "zen"
        self.log_dir = log_dir
        self.marionette_port = zen_capture.find_free_port()
        self.profile_dir = Path(tempfile.mkdtemp(prefix="open-visual-zen-"))
        self._xvfb = self._proc = self._client = self._stderr_file = None
        prefs = ZEN_PREFS | {"marionette.port": self.marionette_port}
        (self.profile_dir / "user.js").write_text(
            "".join(f"user_pref({json.dumps(k)}, {json.dumps(v)});\n" for k, v in prefs.items()))
        backend_zen._KEY_NAME_MAP["Accel"] = Keys.META

    def start(self) -> None:
        self.argv = [str(self.zen_bin), "--profile", str(self.profile_dir), "--marionette",
                     "--no-remote", "--new-instance"]
        self.log_dir.mkdir(parents=True, exist_ok=True)
        self._stderr_file = open(self.log_dir / "zen-stderr.log", "ab")
        self._proc = subprocess.Popen(
            self.argv, stdout=self._stderr_file, stderr=self._stderr_file,
            env=dict(os.environ, MOZ_REMOTE_ALLOW_SYSTEM_ACCESS="1"))

    def attach(self) -> None:
        client = Marionette(host="127.0.0.1", port=self.marionette_port)
        client.raise_for_port(timeout=40)
        client.start_session()
        client.set_context(client.CONTEXT_CHROME)
        self._client = client
        zen_capture.wait_for_zen_ready(client)
        self.version = "Zen " + client.execute_script("return Services.appinfo.version + ' / ' + AppConstants.ZEN_FIREFOX_VERSION")
        # Unlike Chromium, Firefox does not come to the front when a shell starts it.
        self.js("Cc['@mozilla.org/widget/macdocksupport;1'].getService(Ci.nsIMacDockSupport).activateApplication(true);")
        self._ensure_shim()
        self.first_window()

    def place(self) -> None:
        self.js("window.moveTo(arguments[0], arguments[1]); window.resizeTo(arguments[2], arguments[3]);", *WINDOW)

    def js(self, script: str, *args: Any) -> Any:
        self._client.set_context(self._client.CONTEXT_CHROME)
        return self._client.execute_script(script, script_args=list(args))

    def move(self, x: float, y: float, ms: int = 0) -> None:
        mouse = self._client.actions.sequence("pointer", "mouse", {"pointerType": "mouse"})
        mouse.pointer_move(int(x), int(y), origin="viewport", duration=ms)
        self._client.actions.perform([mouse.dict])

    def drag(self, points: list[tuple[float, float]], ms: int) -> None:
        mouse = self._client.actions.sequence("pointer", "mouse", {"pointerType": "mouse"})
        mouse.pointer_move(*map(int, points[0]), origin="viewport")
        mouse.pointer_down(button=0)
        for p in points[1:]:
            mouse.pointer_move(*map(int, p), origin="viewport", duration=ms)
        mouse.pointer_up(button=0)
        self._client.actions.perform([mouse.dict])

    def close_page(self, tab: str) -> None:
        self.call("tab.close", tab=tab)

    def unsplit(self) -> None:
        # On a Mac, Accel+Alt+U is Firefox's View Source.
        self.run("cmd_zenSplitViewUnsplit")

    def frame(self, x: int, y: int, w: int, h: int, ms: int) -> None:
        self._client.execute_async_script(
            """const [x, y, w, h, ms, done] = arguments, start = performance.now();
            const from = [screenX, screenY, outerWidth, outerHeight], to = [x, y, w, h];
            requestAnimationFrame(function step(now) {
              const p = Math.min(1, Math.max(0, now - start) / ms);
              const at = from.map((v, i) => Math.round(v + (to[i] - v) * p));
              moveTo(at[0], at[1]); resizeTo(at[2], at[3]);
              p < 1 ? requestAnimationFrame(step) : done();
            });""", script_args=[x, y, w, h, ms], script_timeout=ms + 10000)

    def _box(self, selector: str) -> tuple[float, float]:
        r = self.js("const e = document.querySelector(arguments[0]); if (!e) return null;"
                    "const r = e.getBoundingClientRect(); return [r.x + r.width / 2, r.y + r.height / 2, r.width];", selector)
        if not r or not r[2]:
            raise NotDriven(f"{selector} is not on screen")
        return r[0], r[1]

    def sidebar_edge(self) -> tuple[float, float]:
        return self._box("#zen-sidebar-splitter")

    def split_edge(self) -> tuple[float, float]:
        return self._box(".zen-split-view-splitter")
