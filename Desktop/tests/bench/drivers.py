"""CDP and Marionette drive only the instance started for this sample."""
import configparser
import json
import socket
import struct
import time
from urllib.request import ProxyHandler, build_opener

import websocket

SIZE = (1440, 840)
ZEN_PREFS = {
    "zen.welcome-screen.seen": True,
    "browser.shell.checkDefaultBrowser": False,
    "browser.startup.homepage_override.mstone": "ignore",
    "browser.aboutwelcome.enabled": False,
    "remote.prefs.recommended": False,
    "app.update.auto": False,
    "app.update.background.enabled": False,
    "app.update.checkInstallTime": False,
}


def configure(browser, profile, url, hidden, app):
    prefs = {}
    if browser in ("zen", "floorp"):
        with socket.socket() as sock:
            sock.bind(("127.0.0.1", 0))
            prefs = dict(ZEN_PREFS, **{"marionette.port": sock.getsockname()[1]})
        if browser == "zen":
            # What Zen writes after its welcome, so that no update notice shows.
            ini = configparser.ConfigParser()
            ini.read(app / "Contents/Resources/application.ini")
            prefs["zen.updates.last-build-id"] = ini["App"]["BuildID"]
            prefs["zen.updates.last-version"] = ini["App"]["Version"]
            # Zen's toolbar for developers, which only local addresses get. The
            # fixtures are local, the sites they stand for are not.
            prefs["zen.browser-toolbar.enabled"] = False
        if browser == "floorp":
            del prefs["zen.welcome-screen.seen"]
            prefs["startup.homepage_welcome_url"] = ""
            prefs["startup.homepage_welcome_url.additional"] = ""
            prefs["floorp.releaseNotes.mode"] = "disabled"
            prefs["floorp.releaseNotes.choiceConfirmed"] = True
        if hidden:
            prefs["zen.view.compact.enable-at-startup"] = True
        (profile / "user.js").write_text("".join(
            f"user_pref({json.dumps(k)}, {json.dumps(v)});\n" for k, v in prefs.items()))
        if browser == "zen":
            # Zen shows a link from outside in a small window of its own. This is
            # its setting for the main window: a stored block of mozLz4.
            route = b'{"routes":[],"defaultRouteExternal":"most-recent-space"}'
            (profile / "zen-space-routing.jsonlz4").write_bytes(
                b"mozLz40\0" + struct.pack("<IBB", len(route), 0xF0, len(route) - 15) + route)
            prefs["zen-space-routing.jsonlz4"] = json.loads(route)  # for the record
        args = ["--profile", str(profile), "--no-remote", "--new-instance", "--marionette",
                "--width", str(SIZE[0]), "--height", str(SIZE[1]), url]
    else:
        (profile / "DevToolsActivePort").unlink(missing_ok=True)
        if browser == "open":
            # Like Zen, Open routes external/CLI URLs to a Little window by default.
            # Set its own main-window routing pref so all browsers launch a main window.
            open_prefs = {"space_routing": {"default_external": "most-recent-space", "rules": []}}
            if hidden:
                open_prefs["compact"] = True
            prefs = {"open": open_prefs}
            pref_file = profile / "Default/Preferences"
            if not pref_file.exists():
                pref_file.parent.mkdir(parents=True, exist_ok=True)
                pref_file.write_text(json.dumps(prefs))
        args = [f"--user-data-dir={profile}", "--no-first-run", "--no-default-browser-check",
                "--use-mock-keychain", "--remote-debugging-port=0", "--window-position=0,33",
                f"--window-size={SIZE[0]},{SIZE[1]}", url]
    return args, prefs


def wait_for(probe, timeout=15):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        result = probe()
        if result:
            return result
        time.sleep(.05)
    raise TimeoutError(f"Timed out waiting for {probe.__name__}")


class Chromium:
    def __init__(self, profile, url, browser):
        self.shell = set()
        if browser == "open":
            # The sidebar and overlay WebUIs also register as CDP pages.
            self.shell = {"chrome://open-sidebar/" + path
                          for path in ("", "page.html", "panels.html")}
        active = profile / "DevToolsActivePort"
        wait_for(active.exists)
        self.port, path = active.read_text().splitlines()
        self.base = f"127.0.0.1:{int(self.port)}"
        self.http = build_opener(ProxyHandler({}))
        self.serial = 0
        self.browser = self.connect(f"ws://{self.base}{path}")
        tabs = self.tabs()
        if len(tabs) != 1 or tabs[0]["url"] != url:
            raise RuntimeError("Unexpected startup tabs or wall")
        self.page = self.connect(tabs[0]["webSocketDebuggerUrl"])
        self.target = tabs[0]["id"]

    def connect(self, url):
        if not url.startswith(f"ws://{self.base}/"):
            raise RuntimeError("Unexpected debugger host")
        return websocket.create_connection(url, timeout=15, suppress_origin=True)

    def tabs(self):
        with self.http.open(f"http://{self.base}/json/list", timeout=5) as response:
            return [t for t in json.load(response) if t["type"] == "page"
                    and t["url"] not in self.shell]

    def call(self, method, page=False, **params):
        link = self.page if page else self.browser
        self.serial += 1
        link.send(json.dumps(dict(id=self.serial, method=method, params=params)))
        while True:
            msg = json.loads(link.recv())
            if msg.get("id") == self.serial:
                if "error" in msg:
                    raise RuntimeError(msg["error"])
                return msg["result"]

    def js(self, script):
        result = self.call("Runtime.evaluate", page=True,
                           expression=f"(() => {{ {script} }})()", returnByValue=True)
        if "exceptionDetails" in result:
            raise RuntimeError(result["exceptionDetails"].get("exception", {}).get("description", "JS error"))
        return result["result"].get("value")

    def resize(self):
        window = self.call("Browser.getWindowForTarget", targetId=self.target)
        self.call("Browser.setWindowBounds", windowId=window["windowId"],
                  bounds=dict(left=0, top=33, width=SIZE[0], height=SIZE[1]))

    def background(self, url):
        self.call("Target.createTarget", url=url, background=True)

    def count(self):
        return len(self.tabs())

    def clear_priming(self):
        # Close the priming tab before Browser.close so browsers that default to
        # restoring the last session (Open, Brave, Vivaldi) do not reopen the
        # dead priming URL alongside the warm-start fixture.
        self.call("Target.closeTarget", targetId=self.target)
        time.sleep(0.3)

    def close(self):
        self.call("Browser.close")
        self.browser.close()
        self.page.close()


class Zen:
    def __init__(self, port, url, pid):
        from marionette_driver.marionette import Marionette
        self.client = m = Marionette(host="127.0.0.1", port=port, socket_timeout=20)
        m.start_session(timeout=15)
        self.front = m.current_window_handle
        if m.session["moz:processID"] != pid or m.get_url() != url:
            raise RuntimeError("Unexpected instance or wall")
        # Zen keeps hidden empty tabs of its own, in every fresh profile.
        self.own = set(m.window_handles) - {self.front}
        for handle in self.own:
            m.switch_to_window(handle, focus=False)
            if m.get_url() != "about:blank" or len(self.own) > 2:
                raise RuntimeError("Unexpected startup tabs")
        m.switch_to_window(self.front, focus=False)

    def js(self, script):
        return self.client.execute_script(script, sandbox=None)

    def resize(self):
        self.client.set_window_rect(x=0, y=33, width=SIZE[0], height=SIZE[1])

    def background(self, url):
        m = self.client
        handle = m.open(type="tab", focus=False)["handle"]
        m.switch_to_window(handle, focus=False)
        m.navigate(url)
        m.switch_to_window(self.front)

    def count(self):
        return len(set(self.client.window_handles) - self.own)

    def clear_priming(self):
        pass

    def close(self):
        # The high-level quit() requires a mozrunner-owned process.
        self.client._send_message("Marionette:Quit", {"flags": ["eForceQuit"]})
