"""End-to-end flows for Integrations and Live Folders (second round).

Uses only local fake HTTP/HTTPS services; never makes a request to real
Google Calendar or GitHub.

Run: integration_flows.py --open-binary /path/to/chrome [flow ...]

NOT VERIFIED: written for the Mac build lane; not run on this Linux VM.
"""

from __future__ import annotations

import argparse
import datetime
import http.server
import json
import socket
import ssl
import subprocess
import tempfile
import threading
import time
import traceback
from pathlib import Path
from urllib.parse import urlparse

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import wait_until
from scenarios.p0 import bootstrap_start, flatten_tree_tabs
from scenarios.p1 import panel_read


def _make_self_signed_cert(directory: Path) -> tuple[Path, Path]:
    cert = directory / "fake.crt"
    key = directory / "fake.key"
    subprocess.run(
        [
            "openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes",
            "-keyout", str(key), "-out", str(cert), "-days", "2",
            "-subj", "/CN=localhost",
            "-addext", "subjectAltName=DNS:calendar.google.com,DNS:github.com,DNS:meet.google.com,IP:127.0.0.1",
        ],
        check=True,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    return cert, key


class FakeIntegrationsServer:
    """Local fake HTTPS (Google Calendar, GitHub, Meet) and HTTP (RSS 1.0) server."""

    def __init__(self) -> None:
        self._dir = Path(tempfile.mkdtemp(prefix="open-fake-int-"))
        self.calendar_html = ""
        self.github_mode = "auth"  # "auth" | "empty" | "items"
        self.github_prs = [
            {"id": "pr-1", "title": "Fix sidebar spacing", "url": "https://github.com/open/desktop/pull/42", "repo": "open/desktop"},
            {"id": "pr-2", "title": "Add reminder badge", "url": "https://github.com/open/desktop/pull/43", "repo": "open/desktop"},
        ]
        self.github_issues = [
            {"id": "iss-1", "title": "Investigate focus ring", "url": "https://github.com/open/desktop/issues/99", "repo": "open/desktop"},
        ]
        self.rss1_xml = ""

        cert, key = _make_self_signed_cert(self._dir)
        owner = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def log_message(self, fmt, *args):
                return

            def _send(self, code: int, body: bytes, content_type: str) -> None:
                self.send_response(code)
                self.send_header("Content-Type", content_type)
                self.send_header("Content-Length", str(len(body)))
                self.send_header("Cache-Control", "no-store")
                self.end_headers()
                self.wfile.write(body)

            def do_GET(self) -> None:
                parsed = urlparse(self.path)
                path = parsed.path
                host = (self.headers.get("Host") or "").split(":")[0].lower()

                if host == "calendar.google.com":
                    if path.endswith("/htmlembed"):
                        self._send(200, owner.calendar_html.encode("utf-8"), "text/html; charset=utf-8")
                        return
                    html = '<!doctype html><html><body><a aria-label="Google Account: Test (test@example.com)">Calendar</a></body></html>'
                    self._send(200, html.encode("utf-8"), "text/html; charset=utf-8")
                    return

                if host == "meet.google.com":
                    self._send(200, b"<!doctype html><html><title>Fake Meeting</title><body>Meeting room</body></html>", "text/html; charset=utf-8")
                    return

                if host == "github.com":
                    if path.startswith("/login"):
                        self._send(200, b"<!doctype html><html><title>Sign in to GitHub</title><body>Login</body></html>", "text/html; charset=utf-8")
                        return
                    if path.startswith("/pulls") or path.startswith("/issues"):
                        if owner.github_mode == "auth":
                            self._send(404, b"Not Found", "text/plain; charset=utf-8")
                            return
                        items = []
                        if owner.github_mode == "items":
                            items = owner.github_prs if path.startswith("/pulls") else owner.github_issues
                        payload = json.dumps({"payload": {"pullsDashboardSurfaceContentRoute": {"results": items}}}).encode("utf-8")
                        self._send(200, payload, "application/json; charset=utf-8")
                        return
                    self._send(200, b"<!doctype html><html><title>GitHub</title><body>GitHub home</body></html>", "text/html; charset=utf-8")
                    return

                if path == "/rss1.rdf":
                    self._send(200, owner.rss1_xml.encode("utf-8"), "application/rdf+xml; charset=utf-8")
                    return

                self._send(200, b"<!doctype html><html><title>Fake Service</title><body>ok</body></html>", "text/html; charset=utf-8")

        self._https = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.load_cert_chain(certfile=str(cert), keyfile=str(key))
        self._https.socket = ctx.wrap_socket(self._https.socket, server_side=True)
        self.https_port = self._https.server_address[1]

        self._http = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.http_port = self._http.server_address[1]

        threading.Thread(target=self._https.serve_forever, daemon=True).start()
        threading.Thread(target=self._http.serve_forever, daemon=True).start()

    @property
    def http_origin(self) -> str:
        return f"http://127.0.0.1:{self.http_port}"

    def close(self) -> None:
        self._https.shutdown()
        self._https.server_close()
        self._http.shutdown()
        self._http.server_close()
        for child in self._dir.iterdir():
            child.unlink(missing_ok=True)
        self._dir.rmdir()


def _closed_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def _fmt_time(dt: datetime.datetime) -> str:
    h = dt.hour % 12 or 12
    period = "pm" if dt.hour >= 12 else "am"
    return f"{h}:{dt.minute:02d}{period}"


class Flows:
    def __init__(self, browser: OpenBackend, fixtures: FixtureServer, fake: FakeIntegrationsServer) -> None:
        self.browser = browser
        self.call = browser.call
        self.fixtures = fixtures
        self.fake = fake
        self.window, self.space, self.root = bootstrap_start(browser, fixtures)

    def _sb_eval(self, js: str, window: int | None = None):
        return self.call("page.eval", target={"surface": "sidebar", "window": window or self.window}, js=js)

    def settings_integrations(self) -> None:
        self.call("settings.open")
        wait_until(
            lambda: bool(panel_read(self.browser, self.window, "settings", "Boolean(document.querySelector('#settings-categories .cat-btn'))")),
            timeout=8, what="settings categories rendered",
        )
        nav = panel_read(
            self.browser, self.window, "settings",
            "[...document.querySelectorAll('#settings-categories .cat-btn')].map(b => b.dataset.pane)",
        )
        assert nav.index("integrations") == nav.index("search") + 1, nav
        assert nav.index("language") == nav.index("integrations") + 1, nav
        tabs_has = panel_read(
            self.browser, self.window, "settings",
            "Boolean(document.querySelector('#pane-tabs #pref-integrations, #pane-tabs #pref-integrations-calendar'))",
        )
        assert not tabs_has, "Tabs pane still has integration rows"

        self.call("settings.filter", query="GitHub")
        st = self.call("settings.state")
        assert any(i["id"] == "integrations-github" for i in st["items"]), st["items"]
        self.call("settings.filter", query="Calendar")
        st = self.call("settings.state")
        assert any(i["id"] == "integrations-calendar" for i in st["items"]), st["items"]
        self.call("settings.close")

    def defaults_and_first_visit_offer(self) -> None:
        # Private window visit must never show an offer.
        before = {w["id"] for w in self.call("window.list")}
        self.call("input.key", window=self.window, chord="Accel+Shift+P")
        priv = wait_until(lambda: {w["id"] for w in self.call("window.list")} - before, timeout=8, what="private window").pop()
        priv_tab = self.call("tab.open", window=priv, url="https://calendar.google.com/calendar/u/0/r", foreground=True)["tab"]
        self.browser.wait_for_load(priv_tab)
        time.sleep(0.4)
        assert not self._sb_eval("Boolean(document.querySelector('[data-open=integration-offer][shown]'))", window=priv)
        self.call("window.close", window=priv)

        # First visit in normal profile shows quiet offer once.
        cal_tab = self.call("tab.open", window=self.window, url="https://calendar.google.com/calendar/u/0/r", space=self.space, foreground=True)["tab"]
        self.browser.wait_for_load(cal_tab)
        wait_until(
            lambda: self._sb_eval("document.querySelector('[data-open=integration-offer][shown] [data-open=integration-offer-text]')?.textContent?.trim()") == "Show your next meeting here?",
            timeout=8, what="calendar sidebar offer shown",
        )
        # Click "Not Now" -> hides and never shows again on revisit.
        self._sb_eval("document.querySelector('[data-open=integration-offer-dismiss]').click(); true")
        wait_until(
            lambda: not self._sb_eval("Boolean(document.querySelector('[data-open=integration-offer][shown]'))"),
            timeout=5, what="calendar offer dismissed",
        )
        cal_tab2 = self.call("tab.open", window=self.window, url="https://calendar.google.com/calendar/u/0/r/week", space=self.space, foreground=True)["tab"]
        self.browser.wait_for_load(cal_tab2)
        time.sleep(0.4)
        assert not self._sb_eval("Boolean(document.querySelector('[data-open=integration-offer][shown]'))")

        # First visit to GitHub shows offer; "Turn On" enables it.
        gh_tab = self.call("tab.open", window=self.window, url="https://github.com/pulls", space=self.space, foreground=True)["tab"]
        self.browser.wait_for_load(gh_tab)
        wait_until(
            lambda: self._sb_eval("document.querySelector('[data-open=integration-offer][shown]')?.dataset?.service") == "github",
            timeout=8, what="github sidebar offer shown",
        )
        self._sb_eval("document.querySelector('[data-open=integration-offer-accept]').click(); true")
        wait_until(
            lambda: not self._sb_eval("Boolean(document.querySelector('[data-open=integration-offer][shown]'))"),
            timeout=5, what="github offer accepted",
        )

    def calendar_reminder_and_join(self) -> None:
        now = datetime.datetime.now()
        soon_start = now + datetime.timedelta(minutes=4)
        soon_end = now + datetime.timedelta(minutes=34)
        self.fake.calendar_html = f"""
          <div class="date-section">
            <table>
              <tr class="event">
                <td class="event-time">{_fmt_time(soon_start)} - {_fmt_time(soon_end)}</td>
                <td class="event-summary">
                  <a class="event-link" href="/calendar/event?eid=ev1">Daily Sync</a>
                  <a href="https://meet.google.com/abc-defg-hij">Join Meet</a>
                </td>
              </tr>
            </table>
          </div>"""
        self.call("pref.set", name="integrations.enabled", value=True)
        self.call("pref.set", name="integrations.google_calendar.enabled", value=True)
        self.call("pref.set", name="integrations.google_calendar.prompted", value=True)
        cal_tab = self.call("tab.open", window=self.window, url="https://calendar.google.com/calendar/u/0/r", space=self.space, foreground=False)["tab"]
        self.call("tab.set_kind", tab=cal_tab, kind="pinned")

        wait_until(
            lambda: self.call("integrations.panel_state", window=self.window)["reminded_count"] == 1,
            timeout=12, what="one reminder notification sent for upcoming event",
        )
        time.sleep(0.5)
        assert self.call("integrations.panel_state", window=self.window)["reminded_count"] == 1, "must only remind once per event"

        self.call("integrations.show_panel", window=self.window, tab=cal_tab)
        wait_until(
            lambda: self._sb_eval("Boolean(document.querySelector('#calendar-preview button.calendar-join svg'))"),
            timeout=8, what="Join button with video icon rendered",
        )
        self._sb_eval("document.querySelector('#calendar-preview button.calendar-join').click(); true")
        wait_until(
            lambda: any(
                "meet.google.com/abc-defg-hij" in t["url"]
                for t in flatten_tree_tabs(self.call("sidebar.tree", window=self.window))
            ),
            timeout=8, what="Join opened meeting link in a tab",
        )

    def github_live_folders_and_states(self) -> None:
        # 1. Signed-out state (HTTP 404 -> "Sign in to GitHub").
        self.fake.github_mode = "auth"
        fid = self.call("live_folder.create", window=self.window, type="github:pull-requests", url="", name="GitHub Pull Requests")["folder"]
        wait_until(
            lambda: self.call("live_folder.get", folder=fid)["error"] == "github-no-auth",
            timeout=8, what="GitHub PR folder signed-out error",
        )
        self.call("folder.set_collapsed", folder=fid, collapsed=False)
        wait_until(
            lambda: self._sb_eval(f"document.querySelector('[data-open=folder][data-id=\"{fid}\"] [data-open=live-folder-state-action]')?.textContent?.trim()") == "Sign in to GitHub",
            timeout=5, what="Sign in to GitHub state rendered",
        )

        # 2. Empty state.
        self.fake.github_mode = "empty"
        self.call("live_folder.refresh", folder=fid)
        wait_until(
            lambda: (st := self.call("live_folder.get", folder=fid))["error"] is None and st["item_count"] == 0,
            timeout=8, what="GitHub PR folder empty state",
        )
        wait_until(
            lambda: self._sb_eval(f"document.querySelector('[data-open=folder][data-id=\"{fid}\"] [data-open=live-folder-state]')?.dataset?.state") == "empty",
            timeout=5, what="empty state row rendered",
        )

        # 3. Populated PRs and Issues.
        self.fake.github_mode = "items"
        self.call("live_folder.refresh", folder=fid)
        wait_until(
            lambda: self.call("live_folder.get", folder=fid)["item_count"] == 2,
            timeout=8, what="GitHub PR items fetched",
        )
        iss_fid = self.call("live_folder.create", window=self.window, type="github:issues", url="", name="GitHub Issues")["folder"]
        wait_until(
            lambda: self.call("live_folder.get", folder=iss_fid)["item_count"] == 1,
            timeout=8, what="GitHub Issues items fetched",
        )

        # 4. Offline state (closed local port -> "offline").
        dead_port = _closed_port()
        off_fid = self.call("live_folder.create", window=self.window, type="rss", url=f"http://127.0.0.1:{dead_port}/feed.xml", name="Offline Feed")["folder"]
        wait_until(
            lambda: self.call("live_folder.get", folder=off_fid)["error"] == "offline",
            timeout=8, what="offline state detected",
        )

    def rss1_dc_date_sort(self) -> None:
        base = self.fake.http_origin
        self.fake.rss1_xml = f"""<?xml version="1.0" encoding="UTF-8"?>
        <rdf:RDF xmlns:rdf="http://www.w3.org/1999/02/22-rdf-syntax-ns#"
                 xmlns="http://purl.org/rss/1.0/"
                 xmlns:dc="http://purl.org/dc/elements/1.1/">
          <channel rdf:about="{base}/">
            <title>RSS 1.0 Feed</title>
            <link>{base}/</link>
          </channel>
          <item rdf:about="{base}/oldest">
            <title>Oldest</title>
            <link>{base}/oldest</link>
            <dc:date>2026-12-20T09:00:00Z</dc:date>
          </item>
          <item rdf:about="{base}/newest">
            <title>Newest</title>
            <link>{base}/newest</link>
            <dc:date>2026-12-22T15:00:00Z</dc:date>
          </item>
          <item rdf:about="{base}/middle">
            <title>Middle</title>
            <link>{base}/middle</link>
            <dc:date>2026-12-21T12:00:00Z</dc:date>
          </item>
        </rdf:RDF>"""
        fid = self.call("live_folder.create", window=self.window, type="rss", url=f"{base}/rss1.rdf", name="RSS 1.0")["folder"]
        wait_until(
            lambda: self.call("live_folder.get", folder=fid)["item_count"] == 3,
            timeout=8, what="RSS 1.0 items parsed via dc:date",
        )
        urls = [item["url"] for item in self.call("live_folder.get", folder=fid)["items"]]
        assert urls == [f"{base}/newest", f"{base}/middle", f"{base}/oldest"], urls

    def little_window_and_dev_sublabel(self) -> None:
        local_url = f"{self.fixtures.loopback_origin}/p/dev-mode"
        # Little window: no Developer toolbar.
        little = self.call("little_window.open", url=local_url)
        tab = wait_until(
            lambda: self.call("ui.state", window=little["window"])["content"]["tab"], timeout=8, what="page of the Little window",
        )
        self.browser.wait_for_load(tab, expected_url=local_url)
        ui = self.call("ui.state", window=little["window"])
        assert ui["developer_toolbar_height"] == 0, ui
        self.call("window.close", window=little["window"])

        # Normal window: Developer Mode tab shows host name below title in sidebar.
        tab = self.call("tab.open", window=self.window, url=local_url, space=self.space, foreground=True)["tab"]
        self.browser.wait_for_load(tab, expected_url=local_url)
        wait_until(
            lambda: self._sb_eval(f"document.querySelector('[data-open=tab][data-id=\"{tab}\"][show-sublabel] [data-open=tab-sublabel]')?.textContent?.trim()") == "127.0.0.1",
            timeout=8, what="Developer Mode host sublabel shown in sidebar",
        )


FLOWS = [name for name in vars(Flows) if not name.startswith("_")]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--out-dir", type=Path, default=Path(".re/integration-flows"))
    parser.add_argument("flows", nargs="*", help=", ".join(FLOWS))
    args = parser.parse_args()
    if unknown := set(args.flows) - set(FLOWS):
        parser.error(f"unknown flows: {', '.join(sorted(unknown))}")
    failed = False
    for name in args.flows or FLOWS:
        fixtures = FixtureServer()
        fake = FakeIntegrationsServer()
        host_rules = (
            f"MAP calendar.google.com:443 127.0.0.1:{fake.https_port},"
            f"MAP github.com:443 127.0.0.1:{fake.https_port},"
            f"MAP meet.google.com:443 127.0.0.1:{fake.https_port}"
        )
        browser = OpenBackend(
            args.open_binary,
            fixture_origin=fixtures.origin,
            log_dir=args.out_dir / name,
            extra_args=[
                "--headless",
                "--screen-info={3200x2000}",
                f"--host-rules={host_rules}",
                "--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE 127.0.0.1, EXCLUDE localhost",
                "--ignore-certificate-errors",
            ],
        )
        try:
            browser.launch()
            getattr(Flows(browser, fixtures, fake), name)()
            print(name, "PASS", flush=True)
        except Exception:
            failed = True
            print(name, "FAIL", flush=True)
            traceback.print_exc()
        finally:
            browser.close()
            fake.close()
            fixtures.close()
    return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())
