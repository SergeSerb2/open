"""Verify sidebar Library download progress flows in the real Open Desktop app.

Run downloads_flows.py --open-binary /path/to/chrome [flow ...].
"""

from __future__ import annotations

import argparse
from contextlib import ExitStack
import json
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import socket
import sys
import threading
import time
import traceback
from pathlib import Path
from urllib.parse import parse_qs, urlparse

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import wait_until
from scenarios.p0 import bootstrap_start


READ_LIBRARY_JS = """(() => {
  const btn = document.querySelector("[data-open='library']");
  const ring = btn && btn.querySelector("[data-open='library-ring']");
  const dot = btn && btn.querySelector("[data-open='library-dot']");
  const live = document.querySelector("[data-open='download-status']");
  if (!btn || !ring || !dot) return null;
  const ringStyle = getComputedStyle(ring);
  const dotStyle = getComputedStyle(dot);
  const rootStyle = getComputedStyle(document.documentElement);
  const anims = btn.getAnimations({subtree: true}).map(a => ({
    name: a.animationName || '',
    playState: a.playState,
    duration: a.effect && a.effect.getTiming().duration,
  }));
  return {
    ring: btn.getAttribute('data-dl-ring'),
    indeterminate: btn.hasAttribute('data-dl-indeterminate'),
    badge: btn.getAttribute('data-dl-badge'),
    check: btn.hasAttribute('data-dl-check'),
    progress: btn.style.getPropertyValue('--dl-progress'),
    title: btn.getAttribute('title'),
    ariaLabel: btn.getAttribute('aria-label'),
    liveText: live ? live.textContent : null,
    ringOpacity: Number.parseFloat(ringStyle.opacity),
    dotBg: dotStyle.backgroundColor,
    flame: rootStyle.getPropertyValue('--open-flame').trim(),
    accent: rootStyle.getPropertyValue('--open-accent').trim(),
    anims,
  };
})()"""


class DownloadGate:
    """Per-request gate so tests control chunk pacing deterministically."""

    def __init__(self) -> None:
        self.mid = threading.Event()
        self.finish = threading.Event()
        self.started = threading.Event()

    def release_all(self) -> None:
        self.mid.set()
        self.finish.set()


class DownloadFixtureServer:
    """Loopback HTTP server for slow, unknown-size, failing, retryable, and dangerous downloads."""

    def __init__(self) -> None:
        self._lock = threading.Lock()
        self._gates: dict[str, DownloadGate] = {}
        self._fail_hits: dict[str, int] = {}
        self._retry_hits: dict[str, int] = {}
        self.allow_retry = threading.Event()
        self._fast_completed: set[str] = set()
        outer = self

        class Handler(BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"

            def log_message(self, format, *args):
                pass

            def do_GET(self):
                parsed = urlparse(self.path)
                path = parsed.path
                if path == "/trigger":
                    qs = parse_qs(parsed.query)
                    file_path = qs.get("file", ["/slow/default"])[0]
                    name = qs.get("name", ["report.bin"])[0]
                    body = (
                        "<!doctype html><meta charset=utf-8>"
                        "<style>a{display:block;width:240px;height:60px;"
                        "font:20px sans-serif;}</style>"
                        f"<a id='dl' href='{file_path}' download='{name}'>"
                        f"Download {name}</a>"
                    ).encode("utf-8")
                    self.send_response(200)
                    self.send_header("Content-Type", "text/html; charset=utf-8")
                    self.send_header("Content-Length", str(len(body)))
                    self.send_header("Cache-Control", "no-store")
                    self.end_headers()
                    self.wfile.write(body)
                    return

                if path.startswith("/fast/"):
                    key = path.removeprefix("/fast/")
                    payload = b"OK" * 2048
                    self.send_response(200)
                    self.send_header("Content-Type", "application/octet-stream")
                    self.send_header(
                        "Content-Disposition",
                        f'attachment; filename="{key}.bin"',
                    )
                    self.send_header("Content-Length", str(len(payload)))
                    self.send_header("Cache-Control", "no-store")
                    self.end_headers()
                    self.wfile.write(payload)
                    self.wfile.flush()
                    with outer._lock:
                        outer._fast_completed.add(key)
                    return

                if path.startswith("/dangerous/"):
                    filename = path.removeprefix("/dangerous/")
                    payload = b"#!/bin/sh\necho test\n"
                    self.send_response(200)
                    self.send_header("Content-Type", "application/x-sh")
                    self.send_header(
                        "Content-Disposition",
                        f'attachment; filename="{filename}"',
                    )
                    self.send_header("Content-Length", str(len(payload)))
                    self.send_header("Cache-Control", "no-store")
                    self.end_headers()
                    self.wfile.write(payload)
                    self.wfile.flush()
                    return

                if path.startswith("/slow/"):
                    key = path.removeprefix("/slow/")
                    gate = outer.gate(key)
                    total = 256 * 1024
                    chunk = b"A" * (64 * 1024)
                    rng = self.headers.get("Range")
                    start = 0
                    if rng and rng.startswith("bytes="):
                        spec = rng.removeprefix("bytes=").split(",", 1)[0]
                        first = spec.split("-", 1)[0]
                        if first.isdigit():
                            start = min(int(first), total)
                    remaining = total - start
                    if start > 0:
                        self.send_response(206)
                        self.send_header(
                            "Content-Range", f"bytes {start}-{total - 1}/{total}"
                        )
                    else:
                        self.send_response(200)
                    self.send_header("Content-Type", "application/octet-stream")
                    self.send_header(
                        "Content-Disposition",
                        f'attachment; filename="{key}.bin"',
                    )
                    self.send_header("Accept-Ranges", "bytes")
                    self.send_header("ETag", f'"etag-{key}"')
                    self.send_header("Content-Length", str(remaining))
                    self.send_header("Cache-Control", "no-store")
                    self.end_headers()
                    gate.started.set()
                    try:
                        sent = 0
                        first_part = min(len(chunk), remaining)
                        if first_part > 0:
                            self.wfile.write(chunk[:first_part])
                            self.wfile.flush()
                            sent += first_part
                        if sent < remaining:
                            gate.mid.wait(timeout=20)
                            second_part = min(len(chunk), remaining - sent)
                            if second_part > 0:
                                self.wfile.write(chunk[:second_part])
                                self.wfile.flush()
                                sent += second_part
                        if sent < remaining:
                            gate.finish.wait(timeout=20)
                            while sent < remaining:
                                part = min(len(chunk), remaining - sent)
                                self.wfile.write(chunk[:part])
                                self.wfile.flush()
                                sent += part
                    except (BrokenPipeError, ConnectionResetError, OSError):
                        self.close_connection = True
                    return

                if path.startswith("/unknown/"):
                    key = path.removeprefix("/unknown/")
                    gate = outer.gate(key)
                    self.send_response(200)
                    self.send_header("Content-Type", "application/octet-stream")
                    self.send_header(
                        "Content-Disposition",
                        f'attachment; filename="{key}.bin"',
                    )
                    self.send_header("Transfer-Encoding", "chunked")
                    self.send_header("Cache-Control", "no-store")
                    self.end_headers()
                    gate.started.set()
                    piece = b"U" * (16 * 1024)
                    try:
                        self._write_chunk(piece)
                        gate.finish.wait(timeout=20)
                        self._write_chunk(piece)
                        self.wfile.write(b"0\r\n\r\n")
                        self.wfile.flush()
                    except (BrokenPipeError, ConnectionResetError, OSError):
                        self.close_connection = True
                    return

                if path.startswith("/fail/"):
                    key = path.removeprefix("/fail/")
                    with outer._lock:
                        hits = outer._fail_hits.get(key, 0) + 1
                        outer._fail_hits[key] = hits
                    if hits > 1:
                        self.close_connection = True
                        try:
                            self.connection.shutdown(socket.SHUT_RDWR)
                        except OSError:
                            pass
                        return
                    self.send_response(200)
                    self.send_header("Content-Type", "application/octet-stream")
                    self.send_header(
                        "Content-Disposition",
                        f'attachment; filename="{key}.bin"',
                    )
                    self.send_header("Content-Length", str(256 * 1024))
                    self.send_header("Cache-Control", "no-store")
                    self.end_headers()
                    try:
                        self.wfile.write(b"F" * (16 * 1024))
                        self.wfile.flush()
                        time.sleep(0.2)
                        self.close_connection = True
                        self.connection.shutdown(socket.SHUT_RDWR)
                    except OSError:
                        self.close_connection = True
                    return

                if path.startswith("/retryable/"):
                    key = path.removeprefix("/retryable/")
                    with outer._lock:
                        hits = outer._retry_hits.get(key, 0) + 1
                        outer._retry_hits[key] = hits
                    # Chromium automatically resumes a truncated response.
                    # Refuse those requests until the test clicks Retry.
                    if hits > 1 and not outer.allow_retry.is_set():
                        self.send_error(403)
                        return
                    if hits == 1:
                        self.send_response(200)
                        self.send_header("Content-Type", "application/octet-stream")
                        self.send_header(
                            "Content-Disposition",
                            f'attachment; filename="{key}.bin"',
                        )
                        self.send_header("Content-Length", str(256 * 1024))
                        self.send_header("Cache-Control", "no-store")
                        self.end_headers()
                        try:
                            self.wfile.write(b"R" * (16 * 1024))
                            self.wfile.flush()
                            time.sleep(0.2)
                            self.close_connection = True
                            self.connection.shutdown(socket.SHUT_RDWR)
                        except OSError:
                            self.close_connection = True
                        return
                    payload = b"OK" * 4096
                    self.send_response(200)
                    self.send_header("Content-Type", "application/octet-stream")
                    self.send_header(
                        "Content-Disposition",
                        f'attachment; filename="{key}.bin"',
                    )
                    self.send_header("Content-Length", str(len(payload)))
                    self.send_header("Cache-Control", "no-store")
                    self.end_headers()
                    self.wfile.write(payload)
                    self.wfile.flush()
                    with outer._lock:
                        outer._fast_completed.add(key)
                    return

                self.send_response(404)
                self.send_header("Content-Length", "0")
                self.end_headers()

            def _write_chunk(self, data: bytes) -> None:
                self.wfile.write(f"{len(data):x}\r\n".encode("ascii"))
                self.wfile.write(data)
                self.wfile.write(b"\r\n")
                self.wfile.flush()

        self._server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self._thread = threading.Thread(
            target=self._server.serve_forever, daemon=True
        )
        self._thread.start()

    @property
    def origin(self) -> str:
        host, port = self._server.server_address
        return f"http://{host}:{port}"

    def gate(self, key: str) -> DownloadGate:
        with self._lock:
            gate = self._gates.get(key)
            if gate is None:
                gate = DownloadGate()
                self._gates[key] = gate
            return gate

    def trigger_url(self, file_path: str, name: str) -> str:
        return f"{self.origin}/trigger?file={file_path}&name={name}"

    def fast_completed_count(self, prefix: str) -> int:
        with self._lock:
            return sum(1 for k in self._fast_completed if k.startswith(prefix))

    def close(self) -> None:
        with self._lock:
            for gate in self._gates.values():
                gate.release_all()
        self._server.shutdown()
        self._server.server_close()


class Flows:
    def __init__(self, browser, fixtures, dl_server: DownloadFixtureServer):
        self.browser = browser
        self.call = browser.call
        self.fixtures = fixtures
        self.dl = dl_server
        self.window, _, _ = bootstrap_start(browser, fixtures)

    def read_library(self, window=None):
        win = self.window if window is None else window
        return self.call(
            "page.eval",
            target={"surface": "sidebar", "window": win},
            js=READ_LIBRARY_JS,
        )

    def start_download(self, file_path: str, name: str, window=None, *, private_files=None):
        win = self.window if window is None else window
        url = self.dl.trigger_url(file_path, name)
        tab = self.call("tab.open", window=win, url=url)["tab"]
        self.browser.wait_for_load(tab, expected_url=url)
        if private_files is not None:
            # Chromium always asks Private windows where to save. Choose the
            # test folder for this fixture page before the real link click.
            page = private_files.enter_context(self.browser.devtools(url))
            page("Page.setDownloadBehavior", behavior="allow",
                 downloadPath=str(self.browser.profile_dir / "TestDownloads"))
        self.call(
            "input.click",
            window=win,
            target={"surface": "page", "tab": tab, "selector": "#dl"},
        )
        return tab

    def click_library(self, window=None):
        win = self.window if window is None else window
        self.call(
            "input.click",
            window=win,
            button="left",
            target={"surface": "sidebar", "selector": "[data-open='library']"},
        )

    def close_library(self, window=None):
        win = self.window if window is None else window
        if self.call("library.state", window=win)["open"]:
            self.call("library.toggle", window=win)
            wait_until(
                lambda: not self.call("library.state", window=win)["open"],
                timeout=5,
                what="Library closed",
            )

    def active_tab_id(self, window=None):
        win = self.window if window is None else window
        row = next((w for w in self.call("window.list") if w["id"] == win), None)
        return row.get("active_tab") if row else None

    def active_tab_url(self, window=None):
        tab_id = self.active_tab_id(window)
        return (self.call("tab.get", tab=tab_id).get("url") or "") if tab_id else ""

    def open_private(self):
        before = {row["id"] for row in self.call("window.list")}
        self.call("command.run", window=self.window, action="key_privatebrowsing")

        def new_window():
            for row in self.call("window.list"):
                if row["id"] not in before:
                    return row["id"]
            return None

        private = wait_until(new_window, timeout=10, what="Private window open")
        wait_until(
            lambda: self.call("ui.state", window=private)["start_page"]["private_note"],
            timeout=10,
            what="Private start page",
        )
        wait_until(
            lambda: self.call("ui.state", window=private)["sidebar"]["visible"],
            timeout=10,
            what="Private sidebar visible",
        )
        wait_until(
            lambda: self.read_library(private) is not None,
            timeout=10,
            what="Private Library button ready",
        )
        return private

    def check_slow_local_file_and_shared_profile(self):
        """Running ring, shared state across windows, click opens Downloads, check then dot."""
        peer = self.call("window.new", synced=False)["window"]
        wait_until(
            lambda: self.read_library(peer) is not None,
            timeout=10,
            what="second window sidebar ready",
        )

        gate = self.dl.gate("report")
        try:
            self.start_download("/slow/report", "report.bin")
            wait_until(lambda: gate.started.is_set(), timeout=10, what="slow download started")

            s1 = wait_until(
                lambda: (s := self.read_library())
                and s["ring"] == "running"
                and not s["indeterminate"]
                and s["progress"]
                and float(s["progress"]) >= 0.15
                and s,
                timeout=10,
                what="running determinate ring on primary window",
            )
            assert "Library" in (s1["ariaLabel"] or ""), s1
            assert "download" in (s1["ariaLabel"] or "").lower(), s1
            assert s1["title"] == s1["ariaLabel"], s1
            assert "started" in (s1["liveText"] or "").lower(), s1

            s1_peer = wait_until(
                lambda: (s := self.read_library(peer))
                and s["ring"] == "running"
                and not s["indeterminate"]
                and s,
                timeout=10,
                what="second window mirrors running ring",
            )
            assert abs(float(s1_peer["progress"]) - float(s1["progress"])) <= 0.1, (
                s1,
                s1_peer,
            )

            gate.mid.set()
            wait_until(
                lambda: (s := self.read_library())
                and s["progress"]
                and float(s["progress"]) >= 0.45,
                timeout=10,
                what="ring progress advanced",
            )

            self.click_library()
            wait_until(
                lambda: (st := self.call("library.state", window=self.window))["open"]
                and st["active_tab"] == "downloads",
                timeout=5,
                what="Library opens at Downloads while running",
            )
            self.close_library()

            gate.finish.set()
            done = wait_until(
                lambda: (s := self.read_library())
                and s["ring"] is None
                and not s["check"]
                and s["badge"] == "done"
                and s,
                timeout=10,
                what="done accent dot after check mark",
            )
            assert "download finished" in (done["ariaLabel"] or "").lower(), done
            assert "report.bin" in (done["ariaLabel"] or ""), done
            assert "finished" in (done["liveText"] or "").lower(), done

            wait_until(
                lambda: (s := self.read_library(peer)) and s["badge"] == "done",
                timeout=5,
                what="second window shows done dot",
            )

            self.click_library()
            wait_until(
                lambda: (st := self.call("library.state", window=self.window))["open"]
                and st["active_tab"] == "downloads",
                timeout=5,
                what="Library opens at Downloads for done dot",
            )
            wait_until(
                lambda: (s := self.read_library()) and s["badge"] is None,
                timeout=5,
                what="primary window dot cleared",
            )
            wait_until(
                lambda: (s := self.read_library(peer)) and s["badge"] is None,
                timeout=5,
                what="second window dot cleared",
            )
            self.close_library()

            self.call("library.toggle", window=self.window, tab="history")
            wait_until(
                lambda: (st := self.call("library.state", window=self.window))["open"]
                and st["active_tab"] == "history",
                timeout=5,
                what="Library switched to history",
            )
            self.close_library()
            self.click_library()
            wait_until(
                lambda: (st := self.call("library.state", window=self.window))["open"]
                and st["active_tab"] == "history",
                timeout=5,
                what="idle click reopens last Library tab",
            )
            self.close_library()
        finally:
            gate.release_all()
            self.call("window.close", window=peer)

    def check_unknown_size(self):
        """A download with no Content-Length shows the 1.2s turning quarter arc."""
        gate = self.dl.gate("stream")
        try:
            self.start_download("/unknown/stream", "stream.bin")
            wait_until(lambda: gate.started.is_set(), timeout=10, what="unknown-size download started")

            state = wait_until(
                lambda: (s := self.read_library())
                and s["ring"] == "running"
                and s["indeterminate"]
                and s,
                timeout=10,
                what="indeterminate quarter arc active",
            )
            spin = [a for a in state["anims"] if a["duration"] == 1200]
            assert spin and spin[0]["playState"] == "running", state

            gate.finish.set()
            wait_until(
                lambda: (s := self.read_library())
                and s["ring"] is None
                and not s["check"]
                and s["badge"] == "done",
                timeout=10,
                what="unknown-size download completed",
            )
            self.click_library()
            wait_until(
                lambda: (s := self.read_library()) and s["badge"] is None,
                timeout=5,
                what="done badge cleared",
            )
            self.close_library()
        finally:
            gate.release_all()

    def check_pause_and_cancel(self):
        """Pause dims the ring to 45% opacity at its place; cancel clears to idle."""
        gate = self.dl.gate("pauseme")
        try:
            self.start_download("/slow/pauseme", "pauseme.bin")
            wait_until(lambda: gate.started.is_set(), timeout=10, what="pause download started")

            running = wait_until(
                lambda: (s := self.read_library())
                and s["ring"] == "running"
                and s["progress"]
                and float(s["progress"]) >= 0.15
                and s,
                timeout=10,
                what="running ring before pause",
            )

            self.click_library()
            wait_until(
                lambda: self.call(
                    "page.eval",
                    target={"surface": "library", "window": self.window},
                    js="Boolean(document.querySelector('.dl-pause'))",
                ),
                timeout=10,
                what="pause button visible in Library Downloads",
            )
            self.call(
                "input.click",
                window=self.window,
                target={"surface": "library", "selector": ".dl-pause"},
            )

            paused = wait_until(
                lambda: (s := self.read_library()) and s["ring"] == "paused" and s,
                timeout=10,
                what="paused ring state",
            )
            assert abs(paused["ringOpacity"] - 0.45) <= 0.05, paused
            assert paused["progress"] == running["progress"], (running, paused)
            assert not [a for a in paused["anims"] if a["duration"] == 1200], paused

            wait_until(
                lambda: self.call(
                    "page.eval",
                    target={"surface": "library", "window": self.window},
                    js="Boolean(document.querySelector('.dl-cancel'))",
                ),
                timeout=5,
                what="cancel button visible",
            )
            self.call(
                "input.click",
                window=self.window,
                target={"surface": "library", "selector": ".dl-cancel"},
            )
            idle = wait_until(
                lambda: (s := self.read_library())
                and s["ring"] is None
                and s["badge"] is None
                and not s["check"]
                and s,
                timeout=10,
                what="idle after cancel",
            )
            assert idle["ariaLabel"] == "Library", idle
            self.close_library()
        finally:
            gate.release_all()

    def check_failure_retry_and_seen_while_open(self):
        """Item 7: failure dot, retry acknowledges failed item, results while Downloads open count as seen."""
        tab = self.start_download("/retryable/flaky", "flaky.bin")
        failed = wait_until(
            lambda: (s := self.read_library())
            and s["ring"] is None
            and s["badge"] == "warning"
            and s,
            timeout=15,
            what="warning dot after download failure",
        )
        assert "failed" in (failed["ariaLabel"] or "").lower(), failed
        assert "failed" in (failed["liveText"] or "").lower(), failed

        # Click Library -> opens Downloads and clears warning dot.
        self.click_library()
        wait_until(
            lambda: (st := self.call("library.state", window=self.window))["open"]
            and st["active_tab"] == "downloads",
            timeout=5,
            what="Library opens at Downloads for failure",
        )
        wait_until(
            lambda: (s := self.read_library()) and s["badge"] is None,
            timeout=5,
            what="failure dot cleared",
        )

        # Retry succeeds; the original failed item stays acknowledged and does
        # not leave a stale warning dot. Because Downloads is already visible,
        # the retry completion also counts as seen (no dot left behind).
        wait_until(
            lambda: self.call(
                "page.eval",
                target={"surface": "library", "window": self.window},
                js="Boolean(document.querySelector('.dl-retry'))",
            ),
            timeout=10,
            what="retry button visible",
        )
        self.dl.allow_retry.set()
        self.call(
            "input.click",
            window=self.window,
            target={"surface": "library", "selector": ".dl-retry"},
        )
        wait_until(
            lambda: self.call(
                "page.eval",
                target={"surface": "library", "window": self.window},
                js="""(() => {
                  const badges = [...document.querySelectorAll('.dl-badge')];
                  return badges.some(b => b.dataset.state === 'complete');
                })()""",
            ),
            timeout=15,
            what="retry download completed in Library",
        )
        time.sleep(0.5)
        after_retry = self.read_library()
        assert after_retry["badge"] is None, after_retry

        # A new failure that arrives while Downloads is visible also counts as seen.
        # Switching tabs dismisses the Library. Use the same fixture page.
        self.call("downloads.allow_automatic", window=self.window, url=self.dl.origin)
        self.call(
            "page.eval",
            target={"tab": tab},
            js="""(() => {
              const link = document.getElementById('dl');
              link.href = '/fail/seenfail';
              link.download = 'seenfail.bin';
              link.click();
              return true;
            })()""",
        )
        wait_until(
            lambda: self.call(
                "page.eval",
                target={"surface": "library", "window": self.window},
                js="""[...document.querySelectorAll('.download-row')].some(row =>
                      row.innerText.includes('seenfail.bin') &&
                      row.querySelector('.dl-badge')?.dataset.state === 'interrupted')""",
            ),
            timeout=15,
            what="seenfail row appeared in open Downloads",
        )
        time.sleep(0.5)
        after_seen_fail = self.read_library()
        assert after_seen_fail["badge"] is None, after_seen_fail
        self.close_library()

    def check_hidden_downloads_visit(self):
        """Item 8: clicking indicator when Downloads is hidden opens Downloads for this visit only."""
        self.call("library.toggle", window=self.window, tab="history")
        wait_until(
            lambda: self.call("library.state", window=self.window)["open"],
            timeout=5,
            what="Library open on history",
        )
        self.call("library.customize", window=self.window, enabled=True)
        self.call(
            "library.set_tab_hidden",
            window=self.window,
            tab="downloads",
            hidden=True,
        )
        self.call("library.customize", window=self.window, enabled=False)
        st = self.call("library.state", window=self.window)
        assert "downloads" in st["hidden_tabs"], st
        self.close_library()

        self.start_download("/fast/hiddenvisit", "hiddenvisit.bin")
        wait_until(
            lambda: (s := self.read_library())
            and s["ring"] is None
            and not s["check"]
            and s["badge"] == "done",
            timeout=10,
            what="done dot while Downloads is hidden",
        )

        # Indicator click opens Downloads for this visit and clears the dot.
        self.click_library()
        opened = wait_until(
            lambda: (s := self.call("library.state", window=self.window))["open"]
            and s["active_tab"] == "downloads"
            and s,
            timeout=5,
            what="hidden Downloads opened for indicator click",
        )
        assert "downloads" in opened["hidden_tabs"], opened
        wait_until(
            lambda: (s := self.read_library()) and s["badge"] is None,
            timeout=5,
            what="done dot cleared after visiting hidden Downloads",
        )
        self.close_library()

        # Setting stays hidden and idle click reopens History.
        self.click_library()
        reopened = wait_until(
            lambda: (s := self.call("library.state", window=self.window))["open"]
            and s,
            timeout=5,
            what="idle click reopens Library",
        )
        assert reopened["active_tab"] == "history", reopened
        assert "downloads" in reopened["hidden_tabs"], reopened
        self.close_library()

    def check_little_window_excluded(self):
        """Items 1 & 9: Little downloads stay out of sidebar, get updates, and survive external removal."""
        gate = self.dl.gate("littlefile")
        little_url = self.dl.trigger_url("/slow/littlefile", "littlefile.bin")
        little_win = self.call("little_window.open", url=little_url)["window"]
        try:
            little_tab = next(
                row["active_tab"]
                for row in self.call("window.list")
                if row["id"] == little_win
            )
            self.browser.wait_for_load(little_tab, expected_url=little_url)
            self.call(
                "input.click",
                window=little_win,
                target={"surface": "page", "tab": little_tab, "selector": "#dl"},
            )
            wait_until(lambda: gate.started.is_set(), timeout=10, what="Little download started")
            time.sleep(0.6)
            normal_during = self.read_library(self.window)
            assert normal_during["ring"] is None and normal_during["badge"] is None, normal_during

            # Advance bytes so LittleDownloads receives progress updates.
            gate.mid.set()
            time.sleep(0.4)
            normal_mid = self.read_library(self.window)
            assert normal_mid["ring"] is None and normal_mid["badge"] is None, normal_mid

            # Finding 1: cancel and remove the Little download from Library in
            # the normal window, then update the Little window — no dangling
            # pointer crash and normal sidebar stays idle.
            self.call("library.toggle", window=self.window, tab="downloads")
            wait_until(
                lambda: self.call(
                    "page.eval",
                    target={"surface": "library", "window": self.window},
                    js="document.body.innerText.includes('littlefile.bin')",
                ),
                timeout=10,
                what="littlefile row visible in Library Downloads",
            )
            self.call(
                "page.eval",
                target={"surface": "library", "window": self.window},
                js="""(() => {
                  const row = [...document.querySelectorAll('.download-row')]
                      .find(r => r.innerText.includes('littlefile.bin'));
                  row?.querySelector('.dl-cancel')?.click();
                  return Boolean(row);
                })()""",
            )
            wait_until(
                lambda: self.call(
                    "page.eval",
                    target={"surface": "library", "window": self.window},
                    js="""(() => {
                  const row = [...document.querySelectorAll('.download-row')]
                      .find(r => r.innerText.includes('littlefile.bin'));
                  return Boolean(row?.querySelector('.dl-remove'));
                })()""",
                ),
                timeout=10,
                what="littlefile removable after cancel",
            )
            self.call(
                "page.eval",
                target={"surface": "library", "window": self.window},
                js="""(() => {
                  const row = [...document.querySelectorAll('.download-row')]
                      .find(r => r.innerText.includes('littlefile.bin'));
                  row?.querySelector('.dl-remove')?.click();
                  return Boolean(row);
                })()""",
            )
            self.close_library()

            # Focus Little window to force Panel::Update() after item destruction.
            self.call("window.focus", window=little_win)
            state = self.call("little_window.state", window=little_win)
            assert state, state
            normal_after = self.read_library(self.window)
            assert (
                normal_after["ring"] is None
                and normal_after["badge"] is None
                and not normal_after["check"]
            ), normal_after
        finally:
            gate.release_all()
            self.call("window.close", window=little_win)

    def check_dangerous_warning_bubble(self):
        """Items 3, 4 & 7: real warning bubble opens once with matching GUID; click re-opens it."""
        ext = "exe" if sys.platform == "win32" else ("dmg" if sys.platform == "darwin" else "sh")
        name = f"warning-test.{ext}"
        self.start_download(f"/dangerous/{name}", name)
        warn = wait_until(
            lambda: (s := self.read_library())
            and s["badge"] == "warning"
            and "needs attention" in (s["ariaLabel"] or "").lower()
            and s,
            timeout=15,
            what="dangerous download warning dot",
        )
        assert name in (warn["ariaLabel"] or ""), warn

        # Auto-prompt opens the real Chromium warning bubble once for this GUID.
        auto_bubble = wait_until(
            lambda: (b := self.call("downloads.bubble_state", window=self.window))
            and b["open"]
            and b["guids"]
            and b,
            timeout=10,
            what="automatic warning bubble opened",
        )
        warn_guid = auto_bubble["security_guid"] or auto_bubble["guids"][0]
        assert warn_guid in auto_bubble["guids"], auto_bubble

        # Close the bubble; warning dot must stay and bubble must not auto-reopen.
        self.call("input.key", window=self.window, chord="Escape")
        wait_until(
            lambda: not self.call("downloads.bubble_state", window=self.window)["open"],
            timeout=5,
            what="warning bubble dismissed",
        )
        time.sleep(0.6)
        assert not self.call("downloads.bubble_state", window=self.window)["open"]
        assert self.read_library()["badge"] == "warning"

        # Opening Library directly at Downloads does NOT clear an unresolved warning dot.
        self.call("library.toggle", window=self.window, tab="downloads")
        wait_until(
            lambda: (st := self.call("library.state", window=self.window))["open"]
            and st["active_tab"] == "downloads",
            timeout=5,
            what="Library opened directly",
        )
        time.sleep(0.4)
        assert self.read_library()["badge"] == "warning"
        self.close_library()

        # Clicking the sidebar Library button re-opens the real warning bubble
        # on the security page for the exact GUID, NOT the Library.
        self.click_library()
        reopened = wait_until(
            lambda: (b := self.call("downloads.bubble_state", window=self.window))
            and b["open"]
            and b["security_page"]
            and b["security_guid"] == warn_guid
            and b,
            timeout=10,
            what="warning bubble re-opened on click with matching GUID",
        )
        assert not self.call("library.state", window=self.window)["open"]
        assert warn_guid in reopened["guids"], reopened

    def check_warning_bubble_fallback_to_library(self):
        """Item 2: when a warned item ages out of the 30-item bubble list, click opens Library Downloads."""
        ext = "exe" if sys.platform == "win32" else ("dmg" if sys.platform == "darwin" else "sh")
        name = f"evicted-warning.{ext}"
        self.start_download(f"/dangerous/{name}", name)
        wait_until(
            lambda: (s := self.read_library())
            and s["badge"] == "warning"
            and name in (s["ariaLabel"] or ""),
            timeout=15,
            what="warned download registered before eviction",
        )
        # Dismiss any auto-opened bubble.
        if self.call("downloads.bubble_state", window=self.window)["open"]:
            self.call("input.key", window=self.window, chord="Escape")

        # Allow automatic multiple downloads for our test server so all 31
        # filler downloads run without a multi-download permission prompt.
        self.call(
            "downloads.allow_automatic",
            window=self.window,
            url=self.dl.origin,
        )

        # Complete 31 tiny local downloads so Chromium's 30-item bubble cache
        # evicts the warned download.
        tab = self.call(
            "tab.open",
            window=self.window,
            url=self.dl.trigger_url("/fast/evict-0", "evict-0.bin"),
        )["tab"]
        self.browser.wait_for_load(tab)
        for i in range(31):
            self.call(
                "page.eval",
                target={"tab": tab},
                js=f"""(() => {{
                  const a = document.createElement('a');
                  a.href = '/fast/evict-{i}';
                  a.download = 'evict-{i}.bin';
                  document.body.appendChild(a);
                  a.click();
                  a.remove();
                  return true;
                }})()""",
            )
            # Blink drops link downloads after ten in one second.
            time.sleep(0.12)

        wait_until(
            lambda: self.dl.fast_completed_count("evict-") == 31,
            timeout=20,
            what="all 31 filler downloads served",
        )
        wait_until(
            lambda: (s := self.read_library())
            and s["ring"] is None
            and s["badge"] == "warning"
            and name in (s["ariaLabel"] or ""),
            timeout=20,
            what="warning dot persists after 31 completed downloads",
        )

        # Clicking the sidebar button falls back to Library Downloads with
        # Review and Delete controls (and never a Keep button).
        self.click_library()
        opened = wait_until(
            lambda: (st := self.call("library.state", window=self.window))["open"]
            and st["active_tab"] == "downloads"
            and st,
            timeout=10,
            what="fallback opened Library on Downloads",
        )
        assert opened["open"] and opened["active_tab"] == "downloads", opened
        wait_until(
            lambda: self.call(
                "page.eval",
                target={"surface": "library", "window": self.window},
                js=f"""(() => {{
                  const rows = [...document.querySelectorAll('.download-row')];
                  const doneCount = rows.filter(
                      r => r.dataset.state === 'complete' && r.innerText.includes('evict-')).length;
                  const row = rows.find(r => r.innerText.includes('{name}'));
                  return doneCount >= 31 &&
                      Boolean(row?.querySelector('.dl-review') && row?.querySelector('.dl-discard'));
                }})()""",
            ),
            timeout=15,
            what="31 completed downloads and Review/Delete buttons shown in Library",
        )
        # A completed row shows the icon that the system gives this file.
        wait_until(
            lambda: self.call(
                "page.eval",
                target={"surface": "library", "window": self.window},
                js="""[...document.querySelectorAll(
                          ".download-row[data-state='complete'] .dl-file img")]
                      .some(i => i.complete && i.naturalWidth >= 32)""",
            ),
            timeout=10,
            what="a file icon in a completed Library row",
        )
        # Library must offer no Keep button anywhere.
        has_keep = self.call(
            "page.eval",
            target={"surface": "library", "window": self.window},
            js="""(() => {
              if (document.querySelector('.dl-keep')) return true;
              return [...document.querySelectorAll('button')]
                  .some(b => (b.textContent || '').trim().toLowerCase() === 'keep');
            })()""",
        )
        assert not has_keep, "Library must not offer a Keep button"

        # The open Library has its own "Close Library" button at that place, so
        # a second click closes it. The next click shows the file again.
        self.click_library()
        time.sleep(0.5)  # library.state fails while its page goes away.
        assert not self.call("library.state", window=self.window)["open"]
        self.click_library()
        wait_until(
            lambda: (st := self.call("library.state", window=self.window))["open"]
            and st["active_tab"] == "downloads"
            and self.call(
                "page.eval",
                target={"surface": "library", "window": self.window},
                js=f"""[...document.querySelectorAll('.download-row')].some(
                    r => r.innerText.includes('{name}') && r.querySelector('.dl-review'))""",
            ),
            timeout=10,
            what="the file that needs an answer shows again",
        )

        # Review opens chrome://downloads in a tab of this window, and the
        # warned file remains unresolved.
        self.call(
            "page.eval",
            target={"surface": "library", "window": self.window},
            js=f"""(() => {{
              const row = [...document.querySelectorAll('.download-row')]
                  .find(r => r.innerText.includes('{name}'));
              const review = row?.querySelector('.dl-review');
              setTimeout(() => review?.click());  // The page goes away with this click.
              return Boolean(row);
            }})()""",
        )
        wait_until(
            lambda: self.active_tab_url().startswith("chrome://downloads"),
            timeout=10,
            what="Review opened chrome://downloads tab",
        )
        review_tab = self.active_tab_id()
        time.sleep(0.3)
        still_unresolved = self.read_library()
        assert still_unresolved["badge"] == "warning" and name in (
            still_unresolved["ariaLabel"] or ""
        ), still_unresolved

        # With Library turned off in settings, clicking the sidebar button
        # opens chrome://downloads directly so the click always shows the item.
        if review_tab:
            self.call("tab.close", tab=review_tab)
        wait_until(
            lambda: not self.active_tab_url().startswith("chrome://downloads"),
            timeout=10,
            what="closed Review chrome://downloads tab",
        )
        try:
            self.call("pref.set", name="library.enabled", value=False)
            wait_until(
                lambda: not self.call("library.state", window=self.window)["open"],
                timeout=10,
                what="Library closed when disabled",
            )
            self.click_library()
            wait_until(
                lambda: self.active_tab_url().startswith("chrome://downloads"),
                timeout=10,
                what="fallback opened chrome://downloads with Library disabled",
            )
            assert not self.call("library.state", window=self.window)["open"]
            disabled_tab = self.active_tab_id()
            if disabled_tab:
                self.call("tab.close", tab=disabled_tab)
        finally:
            self.call("pref.set", name="library.enabled", value=True)

        # Click Library button again -> opens Library Downloads fallback -> Delete clears warning.
        self.click_library()
        wait_until(
            lambda: (st := self.call("library.state", window=self.window))["open"]
            and st["active_tab"] == "downloads",
            timeout=10,
            what="Library Downloads re-opened after Review",
        )
        self.call(
            "page.eval",
            target={"surface": "library", "window": self.window},
            js=f"""(() => {{
              const row = [...document.querySelectorAll('.download-row')]
                  .find(r => r.innerText.includes('{name}'));
              row?.querySelector('.dl-discard')?.click();
              return Boolean(row);
            }})()""",
        )
        wait_until(
            lambda: (s := self.read_library()) and s["badge"] is None,
            timeout=10,
            what="warning dot cleared after Delete in Library",
        )
        self.close_library()

    def check_private_window_isolation(self):
        """Item 2: Private windows show only their own downloads and never normal-profile downloads."""
        private = self.open_private()
        priv_gate = self.dl.gate("privfile")
        norm_gate = self.dl.gate("normfile")
        with ExitStack() as files:
            files.callback(self.call, "window.close", window=private)
            files.callback(norm_gate.release_all)
            files.callback(priv_gate.release_all)
            self.start_download("/slow/privfile", "privfile.bin", window=private, private_files=files)
            wait_until(lambda: priv_gate.started.is_set(), timeout=10, what="Private download started")

            wait_until(
                lambda: (s := self.read_library(private)) and s["ring"] == "running",
                timeout=10,
                what="Private window shows running ring",
            )
            normal_state = self.read_library(self.window)
            assert normal_state["ring"] is None and normal_state["badge"] is None, normal_state

            priv_gate.release_all()
            saved = self.browser.profile_dir / "TestDownloads" / "privfile.bin"
            wait_until(saved.is_file, timeout=10, what="Private download saved in the test folder")
            wait_until(
                lambda: (s := self.read_library(private))
                and s["ring"] is None
                and not s["check"]
                and s["badge"] == "done",
                timeout=10,
                what="Private window shows done dot",
            )
            normal_after = self.read_library(self.window)
            assert normal_after["ring"] is None and normal_after["badge"] is None, normal_after

            self.click_library(private)
            wait_until(
                lambda: (s := self.read_library(private)) and s["badge"] is None,
                timeout=5,
                what="Private done dot cleared",
            )
            self.close_library(private)

            # Reverse check: normal download (and normal warning) must not appear in Private window.
            self.start_download("/slow/normfile", "normfile.bin", window=self.window)
            wait_until(lambda: norm_gate.started.is_set(), timeout=10, what="normal download started")
            wait_until(
                lambda: (s := self.read_library(self.window)) and s["ring"] == "running",
                timeout=10,
                what="normal window shows running ring",
            )
            private_idle = self.read_library(private)
            assert private_idle["ring"] is None and private_idle["badge"] is None, private_idle

            norm_gate.release_all()
            wait_until(
                lambda: (s := self.read_library(self.window)) and s["badge"] == "done",
                timeout=10,
                what="normal download done",
            )
            private_still_idle = self.read_library(private)
            assert private_still_idle["ring"] is None and private_still_idle["badge"] is None, private_still_idle
            self.click_library(self.window)
            wait_until(
                lambda: (s := self.read_library(self.window)) and s["badge"] is None,
                timeout=5,
                what="normal done dot cleared",
            )
            self.close_library(self.window)

    def check_restored_history_download_resumed(self):
        """Item 5: restored resumable downloads stay silent on restart until resumed."""
        gate = self.dl.gate("resume1")
        try:
            self.start_download("/slow/resume1", "resume1.bin")
            wait_until(lambda: gate.started.is_set(), timeout=10, what="resume1 started")
            wait_until(
                lambda: (s := self.read_library()) and s["ring"] == "running",
                timeout=10,
                what="resume1 running",
            )
            self.click_library()
            wait_until(
                lambda: self.call(
                    "page.eval",
                    target={"surface": "library", "window": self.window},
                    js="Boolean(document.querySelector('.dl-pause'))",
                ),
                timeout=10,
                what="pause button visible",
            )
            self.call(
                "input.click",
                window=self.window,
                target={"surface": "library", "selector": ".dl-pause"},
            )
            wait_until(
                lambda: (s := self.read_library()) and s["ring"] == "paused",
                timeout=10,
                what="resume1 paused",
            )

            # Confirming a normal quit on Mac cancels the download. Simulate
            # an interruption with the paused file still on disk instead.
            partial = self.browser.profile_dir / "TestDownloads" / "resume1.bin.crdownload"
            wait_until(lambda: partial.is_file() and partial.stat().st_size > 0,
                       timeout=10, what="paused partial file")
            self.browser.kill()
            self.browser.relaunch()
            self.window = wait_until(
                # The start page can have a working sidebar but no active tab.
                lambda: next((w["id"] for w in self.call("window.list")), None),
                timeout=15,
                what="restarted window ready",
            )
            wait_until(
                lambda: self.read_library(self.window) is not None,
                timeout=10,
                what="restarted sidebar ready",
            )

            # Restored history item stays silent until resumed.
            time.sleep(0.5)
            restored = self.read_library(self.window)
            assert restored["ring"] is None and restored["badge"] is None, restored

            # Resume from Library Downloads; ring enters running state and completes.
            self.call("library.toggle", window=self.window, tab="downloads")
            wait_until(
                lambda: self.call(
                    "page.eval",
                    target={"surface": "library", "window": self.window},
                    js="Boolean(document.querySelector('.dl-resume'))",
                ),
                timeout=10,
                what="resume button visible for restored download",
            )
            gate.mid.set()
            self.call(
                "input.click",
                window=self.window,
                target={"surface": "library", "selector": ".dl-resume"},
            )
            self.close_library()
            wait_until(
                lambda: (s := self.read_library(self.window)) and s["ring"] == "running",
                timeout=10,
                what="restored download entered tracker when resumed",
            )
            gate.finish.set()
            wait_until(
                lambda: (s := self.read_library(self.window))
                and s["ring"] is None
                and not s["check"]
                and s["badge"] == "done",
                timeout=10,
                what="resumed restored download finished",
            )
        finally:
            gate.release_all()

    def check_running_download_survives_removal(self):
        """Removing a selection from the list leaves a running download alone."""
        gate = self.dl.gate("keepme")

        def rows():
            return self.call(
                "page.eval",
                target={"surface": "library", "window": self.window},
                js="[...document.querySelectorAll('.download-row')].map(r => [r.dataset.state, r.dataset.selected])",
            )

        try:
            self.start_download("/fast/doneone", "doneone.bin")
            wait_until(lambda: self.dl.fast_completed_count("doneone") == 1, timeout=10, what="first download served")
            self.start_download("/slow/keepme", "keepme.bin")
            wait_until(lambda: gate.started.is_set(), timeout=10, what="slow download started")
            self.call("library.toggle", window=self.window, tab="downloads")
            wait_until(lambda: sorted(r[0] for r in rows()) == ["complete", "in_progress"],
                       timeout=10, what="both downloads in the Library")
            for state in ("complete", "in_progress"):
                self.call(
                    "input.click", window=self.window, modifiers=["Accel"],
                    target={"surface": "library", "selector": f".download-row[data-state='{state}'] .row-main"},
                )
            wait_until(lambda: [r[1] for r in rows()] == ["true", "true"], timeout=5, what="both rows selected")
            self.call("input.click", window=self.window,
                      target={"surface": "library", "selector": ".selection-delete-btn"})
            wait_until(lambda: [r[0] for r in rows()] == ["in_progress"], timeout=5,
                       what="only the running download is left")
            gate.release_all()
            wait_until(lambda: [r[0] for r in rows()] == ["complete"], timeout=15,
                       what="the running download finishes")
        finally:
            gate.release_all()


def main() -> int:
    flows = {
        k.removeprefix("check_"): fn
        for k, fn in vars(Flows).items()
        if k.startswith("check_")
    }
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--out-dir", type=Path, default=Path(".re/downloads-e2e"))
    parser.add_argument("flows", nargs="*", help=", ".join(flows))
    args = parser.parse_args()
    args.out_dir.mkdir(parents=True, exist_ok=True)
    failed = False
    windowed_flows = {"dangerous_warning_bubble"}
    for name in args.flows or flows:
        flow = flows[name]
        fixtures = FixtureServer()
        dl_server = DownloadFixtureServer()
        extra_args = (
            []
            if name in windowed_flows
            else ["--headless", "--screen-info={1600x1000}"]
        )
        if name == "private_window_isolation":
            extra_args.append("--remote-debugging-port=0")
        browser = OpenBackend(
            args.open_binary,
            extra_args=extra_args,
            # The unknown-size test checks the real 1.2 s CSS animation.
            omit_args=("--force-prefers-reduced-motion",) if name == "unknown_size" else (),
            fixture_origin=fixtures.origin,
            log_dir=args.out_dir / name,
        )
        try:
            downloads = browser.profile_dir / "TestDownloads"
            downloads.mkdir()
            prefs = browser.profile_dir / "Default" / "Preferences"
            prefs.parent.mkdir(exist_ok=True)
            with prefs.open("x") as f:
                json.dump({"download": {"default_directory": str(downloads),
                                       "prompt_for_download": False}}, f)
            browser.launch()
            flow(Flows(browser, fixtures, dl_server))
            print(name, "PASS", flush=True)
        except Exception:
            failed = True
            print(name, "FAIL", flush=True)
            traceback.print_exc()
        finally:
            browser.close()
            dl_server.close()
            fixtures.close()
    return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())
