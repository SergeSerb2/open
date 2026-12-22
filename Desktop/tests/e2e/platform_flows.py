"""Run platform_flows.py --open-binary /path/to/browser [flow ...] on a real build.

The update flows need internet access. They send all traffic, except the
fixture hosts, through a local proxy that records every contacted host.
"""

import argparse
import contextlib
import json
import select
import socket
import socketserver
import sys
import tempfile
import threading
import time
import traceback
from pathlib import Path
from urllib.parse import urlsplit

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import PINNED_EXTENSION, wait_until
from scenarios.p0 import bootstrap_start
from scenarios.p1 import (active_tab_id, open_site, panel_click, panel_read, set_click,
                          set_element, site_click)

HEADLESS = ["--headless", "--screen-info={3200x2000}"]
# Components and extensions share these hosts. The gvt1.com hosts serve files.
UPDATE_HOSTS = {"update.googleapis.com", "clients2.google.com", "clients2.googleusercontent.com",
                "dl.google.com"}
COMPONENTS = {"CertificateRevocation", "PKIMetadata", "PKIMetadataFastpush", "FileTypePolicies"}


class RecordingProxy:
    """An HTTP proxy that forwards traffic and remembers the host names."""

    def __init__(self):
        self.hosts = []
        hosts = self.hosts

        class Handler(socketserver.StreamRequestHandler):
            def handle(self):
                line = self.rfile.readline()
                method, target, _ = line.decode("latin-1").split(" ", 2)
                headers = b""
                while (header := self.rfile.readline()) not in (b"\r\n", b""):
                    headers += header
                if method == "CONNECT":
                    host, port = target.rsplit(":", 1)
                    prefix = b""
                else:
                    host, _, path = target.removeprefix("http://").partition("/")
                    host, _, port = host.partition(":")
                    port = port or 80
                    length = next((int(h.split(b":")[1]) for h in headers.splitlines()
                                   if h.lower().startswith(b"content-length:")), 0)
                    prefix = (f"{method} /{path} HTTP/1.1\r\n".encode("latin-1") + headers
                              + b"Connection: close\r\n\r\n" + self.rfile.read(length))
                hosts.append(host)
                with socket.create_connection((host, int(port)), timeout=20) as upstream:
                    if method == "CONNECT":
                        self.wfile.write(b"HTTP/1.1 200 OK\r\n\r\n")
                    upstream.sendall(prefix)
                    peers = {self.connection: upstream, upstream: self.connection}
                    while True:
                        for ready in select.select(list(peers), [], [])[0]:
                            data = ready.recv(65536)
                            if not data:
                                return
                            peers[ready].sendall(data)

        class Server(socketserver.ThreadingTCPServer):
            daemon_threads = True

            def handle_error(self, request, client_address):
                pass  # The browser drops idle connections. The host is recorded.

        self._server = Server(("127.0.0.1", 0), Handler)
        threading.Thread(target=self._server.serve_forever, daemon=True).start()
        self.args = [f"--proxy-server=127.0.0.1:{self._server.server_address[1]}",
                     "--proxy-bypass-list=fixture.test;alt.test"]

    def unexpected(self):
        return {h for h in self.hosts if h not in UPDATE_HOSTS and not h.endswith(".gvt1.com")}

    def close(self):
        self._server.shutdown()
        self._server.server_close()


class Flows:
    def __init__(self, binary: Path, out_dir: Path):
        self.binary = binary
        self.out_dir = out_dir

    @contextlib.contextmanager
    def open(self, name, *args, headless=True, **options):
        fixtures = FixtureServer()
        browser = OpenBackend(self.binary, extra_args=[*(HEADLESS if headless else []), *args],
                              fixture_origin=fixtures.origin, log_dir=self.out_dir / name, **options)
        try:
            browser.launch()
            yield browser, fixtures
        finally:
            browser.close()
            fixtures.close()

    def mac_little_clicks(self):
        """Exercise the real field, Views caption and inset Little WebUI."""
        with self.open("mac_little_clicks", headless=False) as (browser, fixtures):
            regular, _, _ = bootstrap_start(browser, fixtures)
            call = browser.call
            work = call("space.create", window=regular, name="Work")["space"]
            box = call("container.create", name="Reading")["container"]

            def closed(window):
                wait_until(lambda: all(w["id"] != window for w in call("window.list")),
                           what="Little window closed")

            field = call("little_window.open")["window"]
            size = call("little_window.state", window=field)
            assert (size["width"], size["height"]) == (490, 66), size
            call("input.click", window=field, target={
                "surface": "little-close", "tab": active_tab_id(browser, field)})
            closed(field)

            url = fixtures.url("p/little-controls")
            window = call("little_window.open", url=url)["window"]
            tab = active_tab_id(browser, window)
            browser.wait_for_load(tab, expected_url=url)

            def read(js):
                return panel_read(browser, window, "little", js)

            def click(selector):
                panel_click(browser, window, "little", selector)

            click(".intro button")
            wait_until(lambda: read("!document.querySelector('.intro')"), what="intro dismissed")
            assert read("!document.querySelector('.container')"), "Default has no pill"
            assert read("document.querySelector('kbd').textContent") == "⌘O"
            frame = call("ui.layout", window=window)
            assert frame["page_corners"] == [10] * 4, frame
            regions = frame["regions"]
            assert regions["content"]["y"] == 52, frame
            address = regions["urlbar"]
            assert max(b["x"] + b["width"] for b in frame["buttons"]) <= address["x"], frame
            # In the gap between the field and the action group, away from
            # the resize edge. The socket supplies the window manager delta.
            drag = call("input.caption_drag", window=window,
                        x=address["x"] + address["width"] + 2,
                        y=address["y"] + address["height"] // 2, dx=-10, dy=8)
            assert drag == {"dx": -10, "dy": 8}, drag
            call("input.click", window=window, target={"surface": "urlbar", "tab": tab})
            wait_until(lambda: call("ui.state", window=window)["focus"]["area"] == "urlbar",
                       what="address field focus")
            call("input.key", window=window, chord="Escape")

            call("input.click", window=window,
                 target={"surface": "page", "tab": tab, "selector": "#next"})
            browser.wait_for_load(tab, expected_url=url + "-2")
            click(".back-button")
            browser.wait_for_load(tab, expected_url=url)
            click(".choose-container")
            click(f'.containers:popover-open [data-id="container:{box}"]')
            wait_until(lambda: active_tab_id(browser, window) != tab, what="container changed")
            tab = active_tab_id(browser, window)
            browser.wait_for_load(tab, expected_url=url)
            click(".container")
            click('.containers:popover-open [data-id="container:"]')
            wait_until(lambda: active_tab_id(browser, window) != tab, what="default restored")
            tab = active_tab_id(browser, window)
            browser.wait_for_load(tab, expected_url=url)
            choose = '[aria-label="Choose Space"]'
            read("""document.addEventListener('dblclick', e => {
                window.spaceDoubleClick = !!e.target.closest('[aria-label="Choose Space"]');
            }, {once: true}); true""")
            call("input.click", window=window, count=2,
                 target={"surface": "little", "tab": tab, "selector": choose})
            wait_until(lambda: read("window.spaceDoubleClick === true"), what="Space double click")
            if not read("!!document.querySelector('.picker:popover-open [data-space]')"):
                click(choose)
            click(f'.picker:popover-open [data-space="{work}"]')
            closed(window)
            browser.wait_for_load(active_tab_id(browser, regular), expected_url=url)

            # Promotion is a separate terminating action.
            last = fixtures.url("p/little-promote")
            window = call("little_window.open", url=last)["window"]
            browser.wait_for_load(active_tab_id(browser, window), expected_url=last)
            click(".promote")
            closed(window)
            browser.wait_for_load(active_tab_id(browser, regular), expected_url=last)

    def mac_dialogs(self):
        """Compare rendered WebUI and AppKit bounds on the same desktop and fullscreen Space."""
        with self.open("mac_dialogs", headless=False) as (browser, fixtures):
            window, _, _ = bootstrap_start(browser, fixtures)
            call = browser.call

            def settled(full):
                frame = call("ui.layout", window=window)
                screen = frame["screen"]
                return (not screen["transitioning"] and frame["fullscreen"] == full
                        and screen["native_fullscreen"] == full)

            def front(kind):
                state = call(kind + ".state")
                native = state.get("native", {})
                if native.get("key") and native["opacity"] == 1:
                    return state

            def show(kind):
                # The open reply samples the widget before waiting for WebUI.
                initial = call(kind + ".open")["native"]
                assert not initial["key"] or initial["opacity"] == 1, initial
                state = wait_until(lambda: front(kind), what=f"{kind} drawn and key")
                native = state["native"]
                print(kind, native, flush=True)
                assert all(native[k] for k in ("on_space", "titled", "full_size",
                                                "transparent", "shadow")), native
                buttons = native["buttons"]
                assert [b["enabled"] for b in buttons] == [True, False, False], native
                assert all(b["visible"] and b["width"] > 0 and b["height"] > 0
                           for b in buttons), native
                assert 0 <= buttons[0]["x"] < state["width"] / 2, native
                dom = panel_read(browser, window, kind, """({
                    width: innerWidth, height: innerHeight,
                    top: document.querySelector('#settings-filter-box, .mark').getBoundingClientRect().top,
                    close: !!document.querySelector('#settings-close-btn, .close')?.checkVisibility(),
                    last: document.querySelector('footer a:last-child')?.getBoundingClientRect().bottom || 0
                })""")
                assert not dom["close"] and dom["width"] == state["width"], (state, dom)
                assert dom["height"] == state["height"], (state, dom)
                assert dom["top"] == ((native["titlebar_height"] + 7) // 8 + 1) * 8, (native, dom)
                assert all(b["y"] + b["height"] < dom["top"] for b in buttons), (native, dom)
                if kind == "about":
                    assert 0 < dom["last"] <= dom["height"], dom
                return native

            def close(kind, chord=None):
                if chord:
                    call("input.key", window=window, surface=kind, chord=chord)
                else:
                    call(kind + ".close", native_button=True)
                wait_until(lambda: not call(kind + ".state")["open"], what=f"{kind} closed by {chord}")

            for full in (False, True):
                if full:
                    call("input.key", window=window, chord="Ctrl+Accel+F")
                wait_until(lambda: settled(full), what=f"browser fullscreen {full}")
                settings = show("settings")
                about = show("about")
                assert settings["number"] != about["number"]
                assert not call("settings.state")["native"]["key"]
                assert show("settings")["number"] == settings["number"]
                assert show("about")["number"] == about["number"]
                close("about")
                show("settings")
                close("settings")
                for kind in ("settings", "about"):
                    for chord in ("Escape", "Accel+W"):
                        restored = show(kind)
                        if kind == "settings":
                            assert all(restored[k] == settings[k] for k in ("x", "y")), restored
                        close(kind, chord)
                assert settled(full)
            call("input.key", window=window, chord="Ctrl+Accel+F")
            wait_until(lambda: settled(False), what="exit fullscreen")

    def check_components(self):
        """Only the allowed components arrive, and nothing else contacts a host."""
        proxy = RecordingProxy()
        try:
            with self.open("components", *proxy.args, "--component-updater=fast-update",
                           headless=False, omit_args=("--test-type",)) as (browser, fixtures):
                bootstrap_start(browser, fixtures)

                def installed():
                    return {path.parent.parent.name for path in browser.profile_dir.glob("*/*/manifest.json")}

                required = {"CertificateRevocation", "PKIMetadata", "FileTypePolicies"}
                wait_until(lambda: required <= installed(), timeout=180, interval=1,
                           what=f"components {sorted(required)}")
                # Other services start their first request within some minutes.
                time.sleep(180)
                assert installed() <= COMPONENTS, installed()
                assert not (browser.profile_dir / "WidevineCdm").exists()
                assert "update.googleapis.com" in proxy.hosts, proxy.hosts
                assert not proxy.unexpected(), proxy.unexpected()
        finally:
            proxy.close()

    def update_check(self, name, *args):
        """Verify actual requests even when HTTP/2 reuses the install connection."""
        extension = PINNED_EXTENSION["chrome_store_id"]
        with (tempfile.TemporaryDirectory(prefix="open-e2e-update-") as temp,
              contextlib.closing(RecordingProxy()) as proxy):
            log = Path(temp) / "net.json"
            with self.open(name, *proxy.args, "--disable-component-update",
                           f"--log-net-log={log}", *args) as (browser, fixtures):
                window, _, _ = bootstrap_start(browser, fixtures)
                dialog = browser.call("extensions.install_from_store", id=extension)["dialog"]
                browser.call("dialog.respond", dialog=dialog, button="accept")
                wait_until(lambda: extension in [e["id"] for e in browser.call("extensions.list")],
                           timeout=60, what="extension from the store")
                tab = browser.call("tab.open", window=window, url="chrome://extensions/")["tab"]
                button = ("document.querySelector('extensions-manager')?.shadowRoot"
                          "?.querySelector('extensions-toolbar')?.shadowRoot?.querySelector('#updateNow')")
                wait_until(lambda: browser.call("page.eval", target={"tab": tab}, js=f"!!{button}"),
                           timeout=15, what="Update button")
                time.sleep(5)
                before = len(proxy.hosts)
                clicked_ms = time.time_ns() // 1_000_000
                browser.call("page.eval", target={"tab": tab}, js=f"{button}.click(); true")
                time.sleep(20)
                browser.quit()  # Flush NetLog before reading it.
            new_hosts = set(proxy.hosts[before:]) & UPDATE_HOSTS
            trace = json.loads(log.read_text())

        # Match the request, extension ID and response on the same URLRequest.
        types = trace["constants"]["logEventTypes"]
        offset = int(trace["constants"]["timeTickOffset"])
        requests = {}
        checks = {}
        success = set()
        for event in trace["events"]:
            source = event["source"]["id"]
            params = event.get("params", {})
            if event["type"] == types["URL_REQUEST_START_JOB"] and params.get("method") == "POST":
                if urlsplit(params["url"]).hostname in UPDATE_HOSTS:
                    requests[source] = int(event["time"]) + offset
            if source not in requests:
                continue
            headers = params.get("headers", [])
            if event["type"] == types["HTTP_TRANSACTION_READ_RESPONSE_HEADERS"]:
                if headers and headers[0].split()[1] == "200":
                    success.add(source)
            elif event["type"] in (types["HTTP_TRANSACTION_SEND_REQUEST_HEADERS"],
                                   types["HTTP_TRANSACTION_HTTP2_SEND_REQUEST_HEADERS"],
                                   types["HTTP_TRANSACTION_QUIC_SEND_REQUEST_HEADERS"]):
                fields = dict(h.lower().split(": ", 1) for h in headers if ": " in h)
                if extension in fields.get("x-goog-update-appid", "").split(","):
                    checks[source] = fields["x-goog-update-interactivity"]
        if "--disable-background-networking" in args:
            assert not requests and not new_hosts, (requests, new_hosts)
            return
        assert any(checks.get(i) == "bg" for i in success), "No successful background update check"
        assert any(checks.get(i) == "fg" and requests[i] >= clicked_ms for i in success), (
            "No successful update check after the click", checks, requests, success)

    def check_extension_updates(self):
        self.update_check("extension-updates")
        self.update_check("extension-updates-control", "--disable-background-networking")

    def check_container_session_cookies(self):
        """Containers follow the default container's rule in both startup modes."""
        with self.open("container-session-cookies") as (browser, fixtures):
            call = browser.call
            url = fixtures.url("p/session")

            def cookie(window, container, value=None):
                tab = call("tab.open", window=window, url=url, container=container)["tab"]
                assert browser.wait_for_load(tab, expected_url=url)["container"] == container
                if value:
                    # Without Max-Age or Expires this is a session cookie.
                    call("page.eval", target={"tab": tab}, js=f"document.cookie = 'who={value}; path=/'; true")
                return call("page.eval", target={"tab": tab}, js="document.cookie")

            def visited(container):
                return container in json.dumps(call("sidebar.tree", window=window))

            def restart(stop=browser.quit):
                time.sleep(35)  # The cookie store writes its queue every 30 seconds.
                stop()
                browser.relaunch()
                return call("window.list")[0]["id"]

            window, _, _ = bootstrap_start(browser, fixtures)
            jar = call("container.create", name="Session")["container"]
            other = call("container.create", name="Other")["container"]
            assert cookie(window, "", "default") == "who=default"
            assert cookie(window, jar, "jar") == "who=jar"

            call("settings.open", pane="general")
            restore = "#pref-restore-session"
            assert set_element(browser, restore)["checked"], "This flow starts with session restore on"
            call("settings.close")
            window = restart()
            assert cookie(window, "") == "who=default"
            assert cookie(window, jar) == "who=jar"
            assert cookie(window, other) == ""

            # Negative control: without session restore, both lose the cookie.
            call("settings.open", pane="general")
            set_click(browser, window, restore)
            wait_until(lambda: not set_element(browser, restore)["checked"], what="session restore off")
            call("settings.close")
            window = restart()
            assert cookie(window, "") == ""
            assert cookie(window, jar) == ""

            # A container that nobody opens after the clean quit loses it too.
            # A crash restores cookies, so it would bring back a kept one.
            assert cookie(window, jar, "ended") == "who=ended"
            assert visited(jar)
            window = restart()
            assert not visited(jar), "This step needs a session that does not open the container"
            window = restart(browser.kill)
            assert cookie(window, jar) == ""

            # Negative control: a crash keeps the cookies of the crashed session.
            for container in ("", jar, other):
                assert cookie(window, container, "crashed") == "who=crashed"
            window = restart(browser.kill)
            assert cookie(window, "") == "who=crashed"
            assert cookie(window, other) == "who=crashed"

            # The last normal window closes while a private window keeps the app
            # alive. On a Mac the default container keeps its cookies then.
            assert not visited(jar), "This step needs a container that is not loaded"
            windows = {item["id"] for item in call("window.list")}
            call("input.key", window=window, chord="Accel+Shift+P")
            wait_until(lambda: {item["id"] for item in call("window.list")} - windows, what="private window")
            for item in windows:
                call("window.close", window=item)
            wait_until(lambda: not windows & {item["id"] for item in call("window.list")},
                       what="closed normal windows")
            window = call("window.new")["window"]
            kept = "who=crashed" if sys.platform == "darwin" else ""
            for container in ("", other, jar):
                assert cookie(window, container) == kept, (container, kept)

    def check_native_messaging(self):
        """Hosts that apps installed for Chrome or Chromium also work in Open."""
        if sys.platform == "win32":
            print("native_messaging: Windows reads the registry, not folders", flush=True)
            return
        with tempfile.TemporaryDirectory(prefix="open-e2e-hosts-") as temp:
            root = Path(temp)
            # Point the per-user folder of other browsers at a temporary one.
            if sys.platform == "darwin":
                config = root / "Library" / "Application Support"
                env, chrome = {"CFFIXED_USER_HOME": temp}, "Google/Chrome"
            else:
                config = root / "config"
                env, chrome = {"XDG_CONFIG_HOME": str(config)}, "google-chrome"
            chromium = "Chromium" if sys.platform == "darwin" else "chromium"
            extension_dir = root / "extension"
            extension_dir.mkdir()
            (extension_dir / "manifest.json").write_text(json.dumps({
                "manifest_version": 3, "name": "Native host probe", "version": "1",
                "permissions": ["nativeMessaging"]}))
            (extension_dir / "probe.html").write_text("<!doctype html><script src='probe.js'></script>")
            (extension_dir / "probe.js").write_text("""
                chrome.runtime.sendNativeMessage(location.hash.slice(1), {}, reply => {
                  document.documentElement.dataset.reply =
                      reply ? reply.from : 'error: ' + chrome.runtime.lastError.message;
                });""")
            with self.open("native-messaging", env=env) as (browser, fixtures):
                window, _, _ = bootstrap_start(browser, fixtures)
                extension = browser.call("extensions.load_unpacked", path=str(extension_dir))["id"]

                def add_host(folder, name):
                    folder = folder / "NativeMessagingHosts"
                    folder.mkdir(parents=True, exist_ok=True)
                    script = folder / f"{name}.py"
                    script.write_text(f"#!{sys.executable}\n" + f"""
import json, struct, sys
sys.stdin.buffer.read(struct.unpack("=I", sys.stdin.buffer.read(4))[0])
reply = json.dumps({{"from": {folder.parent.name!r}}}).encode()
sys.stdout.buffer.write(struct.pack("=I", len(reply)) + reply)
""")
                    script.chmod(0o755)
                    (folder / f"{name}.json").write_text(json.dumps({
                        "name": name, "description": "Probe", "path": str(script), "type": "stdio",
                        "allowed_origins": [f"chrome-extension://{extension}/"]}))

                def ask(name):
                    url = f"chrome-extension://{extension}/probe.html#{name}"
                    tab = browser.call("tab.open", window=window, url=url)["tab"]
                    browser.wait_for_load(tab, expected_url=url)
                    return wait_until(lambda: browser.call(
                        "page.eval", target={"tab": tab}, js="document.documentElement.dataset.reply"),
                        timeout=15, what=f"reply from {name}")

                add_host(config / chrome, "test.only_chrome")
                add_host(config / chromium, "test.only_chromium")
                add_host(config / chromium, "test.both")
                add_host(config / chrome, "test.both")
                add_host(browser.profile_dir, "test.own")
                add_host(config / chrome, "test.own")
                add_host(config / "Unknown Browser", "test.unsearched")
                assert ask("test.only_chrome") == Path(chrome).name
                assert ask("test.only_chromium") == chromium
                assert ask("test.both") == Path(chrome).name
                assert ask("test.own") == browser.profile_dir.name
                # Negative control: a folder that Open does not search.
                assert "not found" in ask("test.unsearched")

    def check_no_api_key_bar(self):
        """A normal start shows no bar. The control proves that a bar is visible."""
        def bar(name, omit):
            with self.open(name, omit_args=omit) as (browser, _):
                window = browser.call("window.list")[0]["id"]
                time.sleep(5)
                region = browser.call("ui.layout", window=window)["regions"]["infobar"]
                return region["visible"]

        # --test-type hides every startup bar, so neither start uses it.
        assert not bar("no-bar", ("--test-type", "--host-resolver-rules"))
        # Chromium warns about --host-resolver-rules in the same startup code.
        assert bar("no-bar-control", ("--test-type",))

    def check_third_party_cookies(self):
        """A normal window allows third-party cookies. A private window blocks them."""
        with self.open("third-party-cookies") as (browser, fixtures):
            call = browser.call
            window, _, _ = bootstrap_start(browser, fixtures)

            def windows():
                return {item["id"] for item in call("window.list")}

            def cross_site(target):
                # localhost and 127.0.0.1 are different sites. Seed a cookie as
                # first party, then load the same host in a frame.
                url = f"http://localhost:{fixtures.port}/cookie-seed"
                tab = call("tab.open", window=target, url=url)["tab"]
                browser.wait_for_load(tab, expected_url=url)
                cookie = call("page.eval", target={"tab": tab}, js="document.cookie")
                assert cookie == "probe=present", cookie
                url = f"http://127.0.0.1:{fixtures.port}/media"
                call("tab.navigate", tab=tab, url=url)
                browser.wait_for_load(tab, expected_url=url)
                call("page.eval", target={"tab": tab}, js=f"""(() => {{
                  const frame = document.createElement('iframe');
                  addEventListener('message', event => {{
                    if (event.source === frame.contentWindow) document.body.dataset.cookieProbe = event.data;
                  }});
                  frame.src = 'http://localhost:{fixtures.port}/cookie-probe';
                  document.body.append(frame);
                }})(); true""")
                return wait_until(lambda: call("page.eval", target={"tab": tab},
                                               js="document.body.dataset.cookieProbe"),
                                  what="cross-site cookie probe")

            assert cross_site(window) == "received"
            before = windows()
            call("input.key", window=window, chord="Accel+Shift+P")
            private = wait_until(lambda: windows() - before, what="private window").pop()
            assert cross_site(private) == "absent"

    def check_side_panel(self):
        """An open side panel changes only the page edge that it touches."""
        gap = 8  # DIP between Open's page and the window
        with (tempfile.TemporaryDirectory(prefix="open-e2e-panel-") as temp,
              # Request Chromium's global automation bar across tab changes.
              self.open("side-panel", "--enable-automation") as (browser, fixtures)):
            call = browser.call
            Path(temp, "manifest.json").write_text(json.dumps({
                "manifest_version": 3, "name": "Side panel probe", "version": "1",
                "permissions": ["sidePanel"], "action": {"default_title": "Panel"},
                "side_panel": {"default_path": "panel.html"},
                "background": {"service_worker": "worker.js"}}))
            Path(temp, "panel.html").write_text("<!doctype html><title>Panel</title>Panel")
            Path(temp, "worker.js").write_text(
                "chrome.sidePanel.setPanelBehavior({openPanelOnActionClick: true});")
            window, space, tab = bootstrap_start(browser, fixtures)
            extension = call("extensions.load_unpacked", path=temp)["id"]
            time.sleep(1)  # The worker sets the click behavior.

            def layout():
                regions = call("ui.layout", window=window)["regions"]
                page, bar = regions["content"], regions["infobar"]
                assert bar["visible"], "This flow needs a visible bar"
                # The split host adds 7 DIP right of its panes.
                panes = [key for key, box in regions.items() if key.startswith("pane:") and box["visible"]]
                gutter = 7 if len(panes) > 1 else 0
                assert (bar["x"], bar["width"]) == (page["x"], page["width"] - gutter), (bar, page)
                return page, regions.get("side_panel", {"visible": False})

            def settled():
                last = layout()
                while True:
                    time.sleep(.5)
                    if (now := layout()) == last:
                        return now
                    last = now

            def toggle(visible):
                open_site(browser, window, tab)
                site_click(browser, window, tab, "#addon-" + extension)
                wait_until(lambda: layout()[1]["visible"] == visible, what=f"side panel visible: {visible}")
                return settled()

            def right(box):
                return box["x"] + box["width"]

            def bottom(box):
                return box["y"] + box["height"]

            def compare(name, *, next_to_sidebar=False, split=False):
                before, panel = settled()
                assert not panel["visible"]
                page, panel = toggle(True)
                state = f"{name}: {before} -> {page}, panel {panel}"
                for edge in ("x", "y", "height"):
                    assert page[edge] == before[edge], state
                # The control: the panel must really take room from the page.
                assert before["width"] - page["width"] > 200, state
                # The split host adds 9 DIP above and 7 DIP right of its panes.
                assert panel["y"] == before["y"] + (9 if split else 0), state
                assert bottom(panel) == bottom(before) + gap, state
                assert right(page) == panel["x"] + (7 if split else 0), state
                assert right(panel) == right(before) + (0 if split or next_to_sidebar else gap), state
                assert toggle(False)[0] == before, state

            compare("sidebar left")
            call("pref.set", name="sidebar.on_right", value=True)
            compare("sidebar right", next_to_sidebar=True)
            call("pref.set", name="sidebar.on_right", value=False)
            url = fixtures.url("p/split")
            other = call("tab.open", window=window, url=url, space=space)["tab"]
            browser.wait_for_load(other, expected_url=url)
            call("split.create", tabs=[tab, other], layout="vsep")
            call("tab.activate", window=window, tab=tab)
            compare("split", split=True)

            # A wide saved panel in a narrow window. Beside the sidebar it must
            # shrink. The Compact Mode sidebar floats and takes no width.
            wide = 640
            browser.quit()
            path = browser.profile_dir / "Default" / "Preferences"
            prefs = json.loads(path.read_text())
            prefs.setdefault("side_panel", {}).setdefault("id_to_width", {})["kExtension"] = wide
            path.write_text(json.dumps(prefs))
            browser.extra_args.append("--window-size=1000,700")
            browser.relaunch()
            window = call("window.list")[0]["id"]
            tab = call("tab.open", window=window, url=url)["tab"]
            browser.wait_for_load(tab, expected_url=url)
            call("tab.activate", window=window, tab=tab)  # Leave the restored split.
            time.sleep(1)  # The worker sets the click behavior.
            page, panel = toggle(True)
            assert panel["width"] < wide, (page, panel)
            call("command.run", window=window, action="compact-mode-toggle")
            wait_until(lambda: call("ui.state", window=window)["compact"]["enabled"], what="Compact Mode")
            page, panel = settled()
            assert panel["width"] == wide, (page, panel)


def main():
    flows = {key.removeprefix("check_"): fn for key, fn in vars(Flows).items() if key.startswith("check_")}
    if sys.platform == "darwin":
        flows["mac_little_clicks"] = Flows.mac_little_clicks
        flows["mac_dialogs"] = Flows.mac_dialogs
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--out-dir", type=Path, default=Path(".re/platform-flows"))
    parser.add_argument("flows", nargs="*", help=", ".join(flows))
    args = parser.parse_args()
    failed = False
    for name in args.flows or flows:
        try:
            flows[name](Flows(args.open_binary, args.out_dir))
            print(name, "PASS", flush=True)
        except Exception:
            failed = True
            print(name, "FAIL", flush=True)
            traceback.print_exc()
    return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())
