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
from protocol import ProtocolError, choose_menu, wait_until
from scenarios.p0 import bootstrap_start, flatten_tree_tabs
from scenarios.p1 import panel_read, set_element


def _make_self_signed_cert(directory: Path) -> tuple[Path, Path]:
    cert = directory / "fake.crt"
    key = directory / "fake.key"
    subprocess.run(
        [
            "openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes",
            "-keyout", str(key), "-out", str(cert), "-days", "2",
            "-subj", "/CN=localhost",
            "-addext", "subjectAltName=DNS:calendar.google.com,DNS:github.com,DNS:meet.google.com,DNS:sso.example.com,IP:127.0.0.1",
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
        # "auth" | "empty" | "items" | "html" (github_html) | "redirect" | a status
        self.github_mode: str | int = "auth"
        self.github_html = ""
        self.requests: list[tuple[str, str, bool]] = []  # host, path, has cookies
        self.github_prs = [
            {"id": "pr-1", "title": "Fix sidebar spacing", "url": "https://github.com/open/desktop/pull/42", "repo": "open/desktop"},
            {"id": "pr-2", "title": "Add reminder badge", "url": "https://github.com/open/desktop/pull/43", "repo": "open/desktop"},
        ]
        self.github_issues = [
            {"id": "iss-1", "title": "Investigate focus ring", "url": "https://github.com/open/desktop/issues/99", "repo": "open/desktop"},
        ]
        self.rss1_xml = ""
        self.rss1_type = "application/rdf+xml; charset=utf-8"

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
                owner.requests.append((host, path, bool(self.headers.get("Cookie"))))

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
                    if path == "/cookie":
                        self.send_response(200)
                        self.send_header("Set-Cookie", "fake_session=1; Path=/; Secure; SameSite=Lax")
                        self.send_header("Content-Type", "text/html")
                        self.send_header("Content-Length", "0")
                        self.end_headers()
                        return
                    if path.startswith("/pulls") or path.startswith("/issues"):
                        if owner.github_mode == "redirect":
                            self.send_response(302)
                            self.send_header("Location", "https://sso.example.com/start")
                            self.send_header("Content-Length", "0")
                            self.end_headers()
                            return
                        if owner.github_mode == "html":
                            self._send(200, owner.github_html.encode("utf-8"), "text/html; charset=utf-8")
                            return
                        if isinstance(owner.github_mode, int):
                            self._send(owner.github_mode, b"No", "text/plain; charset=utf-8")
                            return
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
                    self._send(200, owner.rss1_xml.encode("utf-8"), owner.rss1_type)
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

    def hits(self, host: str, path: str = "/") -> int:
        return sum(1 for h, p, _ in list(self.requests) if h == host and p.startswith(path))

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

    def _tabs(self) -> list[dict]:
        return flatten_tree_tabs(self.call("sidebar.tree", window=self.window))

    def _open(self, url: str, **options) -> str:
        tab = self.call("tab.open", window=self.window, url=url, space=self.space, foreground=True, **options)["tab"]
        self.browser.wait_for_load(tab)
        return tab

    def _offer(self) -> str | None:
        return self._sb_eval("document.querySelector('[data-open=integration-offer][shown]')?.dataset?.service ?? null")

    def _folder(self, kind: str, url: str = "") -> str:
        """A new live folder after its first fetch."""
        fid = self.call("live_folder.create", window=self.window, type=kind, url=url, name=kind)["folder"]
        self._settled(fid)
        return fid

    def _settled(self, fid: str) -> dict:
        return wait_until(
            lambda: state if not (state := self.call("live_folder.get", folder=fid))["loading"] else None,
            timeout=8, what="live folder fetch finished",
        )

    def _refresh(self, fid: str) -> dict:
        self.call("live_folder.refresh", folder=fid)
        return self.call("live_folder.get", folder=fid)

    def _feed(self, names: list[str]) -> str:
        base = self.fake.http_origin
        items = "".join(
            f"<item><title>{n}</title><link>{base}/{n}</link><guid>{n}</guid>"
            "<pubDate>Tue, 22 Dec 2026 10:00:00 GMT</pubDate></item>" for n in names
        )
        self.fake.rss1_xml = f'<rss version="2.0"><channel><title>Feed</title><link>{base}/</link>{items}</channel></rss>'
        return f"{base}/rss1.rdf"

    def _calendar_section(self, day: datetime.date, index: int, rows: list[tuple[str, str, str]]) -> str:
        events = "".join(
            f'<tr class="event"><td class="event-time">{when}</td><td><a class="event-link" href="event?eid={eid}">{title}</a></td></tr>'
            for when, title, eid in rows
        )
        return (
            f'<div class="date-section date-section-{index}"><div class="date">{day:%a %b} {day.day}, {day.year}</div>'
            f'<table class="events">{events}</table></div>'
        )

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

        st = self.call("settings.filter", query="GitHub")
        assert st["filtering"] and st["visible_rows"] >= 1, st
        set_element(self.browser, "#row-integrations-github")
        assert self.call("settings.rendered", selector="#row-integrations-calendar") is None
        st = self.call("settings.filter", query="Calendar")
        assert st["filtering"] and st["visible_rows"] >= 1, st
        set_element(self.browser, "#row-integrations-calendar")
        assert self.call("settings.rendered", selector="#row-integrations-github") is None
        self.call("settings.filter", query="")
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
        sc = self.call("site_control.state", window=little["window"])
        assert sc["developer_toolbar_height"] == 0, sc
        self.call("window.close", window=little["window"])

        # Normal window: Developer Mode tab shows host name below title in sidebar.
        tab = self.call("tab.open", window=self.window, url=local_url, space=self.space, foreground=True)["tab"]
        self.browser.wait_for_load(tab, expected_url=local_url)
        wait_until(
            lambda: self._sb_eval(f"document.querySelector('[data-open=tab][data-id=\"{tab}\"][show-sublabel] [data-open=tab-sublabel]')?.textContent?.trim()") == "127.0.0.1",
            timeout=8, what="Developer Mode host sublabel shown in sidebar",
        )


    def unknown_page_keeps_tabs(self) -> None:
        self.fake.github_mode = "items"
        fid = self._folder("github:pull-requests")
        assert self.call("live_folder.get", folder=fid)["item_count"] == 2
        for page in (
            "<html><title>GitHub</title><body><h1>A new design</h1></body></html>",
            '<html><body><template><div class="blankslate">No results</div></template><main>A new design</main></body></html>',
            '<html><body><template><script></script><div class="blankslate">No results</div></template><main>A new design</main></body></html>',
            '<html><body><div class="blankslate">Loading</div>' + "x" * 900 + "<p>No results</p></body></html>",
        ):
            self.fake.github_mode, self.fake.github_html = "html", page
            state = self._refresh(fid)
            assert (state["error"], state["item_count"]) == ("failed-fetch", 2), state
        # GitHub says that there are none.
        self.fake.github_html = '<html><body><div class="blankslate"><h3 class="blankslate-heading">No results matched your search.</h3></div></body></html>'
        state = self._refresh(fid)
        assert (state["error"], state["item_count"]) == (None, 0), state

        feed = self._folder("rss", self._feed(["one", "two"]))
        assert self.call("live_folder.get", folder=feed)["item_count"] == 2
        for body, mime in (
            ("<html><body>Maintenance</body></html>", "text/html"),
            ('<rss version="2.0"></rss>', "application/rss+xml"),
            ("{}", "text/plain"),
        ):
            self.fake.rss1_xml, self.fake.rss1_type = body, mime
            state = self._refresh(feed)
            assert (state["error"], state["item_count"]) == ("failed-fetch", 2), (body, state)

    def titles_with_markup(self) -> None:
        self.fake.github_mode = "html"
        self.fake.github_html = """<html><body>
          <div id="issue_7"><a class="muted" href="/open/desktop">open/desktop</a>
            <a id="issue_7_open_desktop_link" class="Link" href="/open/desktop/pull/7">Fix <code>foo</code> &amp;amp; <b>bar</b></a></div>
          <li><a href="/open/desktop/pull/8" data-testid="issue-listitem-title-link"><span>Keep &lt;main&gt;</span></a></li>
          </body></html>"""
        fid = self._folder("github:pull-requests")
        state = self.call("live_folder.get", folder=fid)
        assert (state["error"], state["item_count"]) == (None, 2), state
        titles = [self.call("tab.get", tab=item["tab"])["title"] for item in state["items"]]
        assert sorted(titles) == ["Fix foo &amp; bar", "Keep <main>"], titles

    def turn_on_has_an_effect(self) -> None:
        self.fake.github_mode = "items"
        self._open("https://github.com/")
        wait_until(lambda: self._offer() == "github", timeout=8, what="GitHub offer")
        # The second click finds no offer.
        self._sb_eval("(b => { b.click(); b.click(); })(document.querySelector('[data-open=integration-offer-accept]')); true")
        names = lambda: self._sb_eval(
            "[...document.querySelectorAll('[data-open=folder][live-folder] [data-open=folder-name]')].map(e => e.textContent.trim())")
        wait_until(lambda: names() == ["Pull requests"], timeout=8, what="pull request folder")
        time.sleep(0.5)
        assert names() == ["Pull requests"], names()

        # The person looks at another Space when they answer.
        cal = self._open("https://calendar.google.com/calendar/u/0/r")
        wait_until(lambda: self._offer() == "google_calendar", timeout=8, what="Calendar offer")
        other = self.call("space.create", window=self.window, name="Other")["space"]
        self.call("space.activate", window=self.window, space=other)
        wait_until(lambda: self._offer() == "google_calendar", timeout=8, what="Calendar offer in the other Space")
        self._sb_eval("document.querySelector('[data-open=integration-offer-accept]').click(); true")
        wait_until(lambda: self.call("tab.get", tab=cal)["kind"] == "pinned", timeout=8, what="pinned Calendar tab")
        assert self.call("tab.get", tab=cal)["space"] == self.space

    def github_redirect_stops(self) -> None:
        self._open("https://github.com/cookie")
        self.fake.github_mode = "redirect"
        fid = self._folder("github:pull-requests")
        assert self.call("live_folder.get", folder=fid)["error"] == "github-no-auth"
        time.sleep(0.5)
        pulls = [cookies for host, path, cookies in self.fake.requests if (host, path) == ("github.com", "/pulls")]
        assert pulls and all(pulls), "the fetch uses the session of the person"
        assert self.fake.hits("sso.example.com") == 0, self.fake.requests

    def github_refresh_after_sign_in(self) -> None:
        self.fake.github_mode = "items"
        fid = self._folder("github:pull-requests")
        for status in (403, 429):
            self.fake.github_mode = status
            state = self._refresh(fid)
            assert (state["error"], state["item_count"]) == ("failed-fetch", 2), state
        self.fake.github_mode = "auth"
        assert self._refresh(fid)["error"] == "github-no-auth"
        tab = self._open("https://github.com/login")
        self.fake.github_mode = "items"
        before = self.fake.hits("github.com", "/pulls")
        # The next step of the sign-in is no end.
        self.call("tab.navigate", tab=tab, url="https://github.com/sessions/two-factor")
        self.browser.wait_for_load(tab, expected_url="https://github.com/sessions/two-factor")
        time.sleep(0.5)
        assert self.fake.hits("github.com", "/pulls") == before
        self.call("tab.navigate", tab=tab, url="https://github.com/")
        wait_until(
            lambda: (s := self.call("live_folder.get", folder=fid))["error"] is None and s["item_count"] == 2,
            timeout=8, what="folder refreshed after the sign-in",
        )

    def locked_space_no_fetch(self) -> None:
        """The refresh after the unlock needs the system prompt: check it by hand."""
        self.fake.github_mode = "items"
        folders = [self._folder("github:pull-requests"), self._folder("rss", self._feed(["one"]))]
        for command, state in (("toggle", "enabled"), ("now", "locked")):
            self.call("input.click", window=self.window, button="right",
                      target={"surface": "sidebar", "selector": "[data-open=space-header]"})
            choose_menu(self.call, self.window, f"space-lock-{command}")
            wait_until(lambda: self.call("ui.state", window=self.window)["space_lock"][state], timeout=5, what=f"{state} Space")
        fetches = lambda: self.fake.hits("github.com", "/pulls") + self.fake.hits("127.0.0.1", "/rss1.rdf")
        before = fetches()
        for fid in folders:
            try:
                self.call("live_folder.refresh", folder=fid)
            except ProtocolError as error:
                assert error.data["reason"] == "refresh-failed", error
            else:
                raise AssertionError("A folder of a locked Space was refreshed")
        time.sleep(0.5)
        assert fetches() == before, "a locked Space fetches nothing"

    def overdue_after_restart(self) -> None:
        """A fetch that is due at the start waits for the sidebar."""
        fid = self._folder("rss", self._feed(["one"]))
        self.browser.quit()
        path = self.browser.profile_dir / "Default" / "Preferences"
        prefs = json.loads(path.read_text())
        prefs["open"]["live_folders"]["folders"][fid]["last_fetched_ms"] = 0
        path.write_text(json.dumps(prefs))
        self._feed(["one", "two"])
        self.browser.relaunch()
        self.window = self.call("window.list")[0]["id"]
        wait_until(lambda: any(t["url"].endswith("/two") for t in self._tabs()), timeout=15, what="overdue folder refreshed")
        assert self._settled(fid)["error"] is None, "the start leaves no error"

    def refresh_keeps_used_tabs(self) -> None:
        fid = self._folder("rss", self._feed(["one", "two", "three", "four"]))
        tabs = {item["url"].rsplit("/", 1)[1]: item["tab"] for item in self.call("live_folder.get", folder=fid)["items"]}
        self.call("tab.activate", window=self.window, tab=tabs["two"])
        self.browser.wait_for_load(tabs["two"])
        self.call("page.eval", target={"tab": tabs["two"]}, js="addEventListener('beforeunload', e => e.preventDefault()); true")
        self.call("tab.activate", window=self.window, tab=tabs["one"])
        self.browser.wait_for_load(tabs["one"])

        def left() -> set[str]:
            self._refresh(fid)
            return {item["url"].rsplit("/", 1)[1] for item in self.call("live_folder.get", folder=fid)["items"]}

        self._feed(["three", "four"])
        assert left() == {"one", "two", "three", "four"}, "the active tab and the one with input stay"
        self._open(f"{self.fake.http_origin}/elsewhere")
        assert left() == {"two", "three", "four"}, "the tab that nobody uses goes"
        self.call("split.create", tabs=[tabs["three"], tabs["four"]], layout="vsep")
        self._feed(["five"])
        assert {"three", "four"} <= left(), "the panes of a split stay"

    def offer_comes_once(self) -> None:
        self._open("https://github.com/")
        wait_until(lambda: self._offer() == "github", timeout=8, what="GitHub offer")
        # Without an answer, it does not come back after a restart.
        self.browser.quit()
        self.browser.relaunch()
        self.window = self.call("window.list")[0]["id"]
        self.space = self.call("window.list")[0]["active_space"]
        self._open("https://github.com/pulls")
        time.sleep(1)
        assert self._offer() is None
        # The other service still has its own.
        self._open("https://calendar.google.com/calendar/u/0/r")
        wait_until(lambda: self._offer() == "google_calendar", timeout=8, what="Calendar offer")

    def reminders_of_other_spaces_and_runs(self) -> None:
        now = datetime.datetime.now()
        start = now + datetime.timedelta(minutes=4)
        end = start + datetime.timedelta(minutes=30)
        days = [now.date(), now.date() + datetime.timedelta(days=1)]
        rows = [(f"{_fmt_time(start)} - {_fmt_time(end)}", "Daily Sync", "ev1")]
        self.fake.calendar_html = "".join(
            self._calendar_section(day, i, rows if day == start.date() else []) for i, day in enumerate(days))
        for name in ("integrations.enabled", "integrations.google_calendar.enabled", "integrations.google_calendar.prompted"):
            self.call("pref.set", name=name, value=True)
        count = lambda: self.call("integrations.panel_state", window=self.window)["reminded_count"]
        cal = self.call("tab.open", window=self.window, url="https://calendar.google.com/calendar/u/0/r", space=self.space, foreground=False)["tab"]
        self.browser.wait_for_load(cal)
        other = self.call("space.create", window=self.window, name="Other")["space"]
        self.call("space.activate", window=self.window, space=other)
        self.call("window.new", synced=True)
        self.call("tab.set_kind", tab=cal, kind="pinned")
        wait_until(lambda: count() == 1, timeout=12, what="reminder of another Space")
        time.sleep(1)
        assert count() == 1, "two windows send one reminder"
        self.browser.quit()
        before = self.fake.hits("calendar.google.com", "/calendar/u/0/htmlembed")
        self.browser.relaunch()
        self.window = self.call("window.list")[0]["id"]
        wait_until(lambda: self.fake.hits("calendar.google.com", "/calendar/u/0/htmlembed") > before, timeout=20, what="agenda after the restart")
        time.sleep(1)
        assert count() == 1, "a restart repeats no reminder"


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
        hosts = ("calendar.google.com", "github.com", "meet.google.com", "sso.example.com")
        rules = [
            "MAP fixture.test 127.0.0.1",
            "MAP alt.test 127.0.0.1",
            *(f"MAP {host}:443 127.0.0.1:{fake.https_port}" for host in hosts),
            "MAP * ~NOTFOUND",
            "EXCLUDE 127.0.0.1",
            "EXCLUDE localhost",
        ]
        browser = OpenBackend(
            args.open_binary,
            fixture_origin=fixtures.origin,
            log_dir=args.out_dir / name,
            omit_args=("--host-resolver-rules",),
            extra_args=[
                "--headless",
                "--screen-info={3200x2000}",
                "--host-resolver-rules=" + ", ".join(rules),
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
