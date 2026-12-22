"""Run protected_media_flows.py --open-binary /path/to/browser [flow ...] on a real build.

These flows need internet access. They download Google's module into a
disposable profile and play a public Widevine test stream. No account is used.
They open real windows, like the component flow in platform_flows.py, so hold
the screen lock on a shared Mac.
The build needs enable_widevine = true, proprietary_codecs = true and
ffmpeg_branding = "Chrome". The spec is docs/desktop/spec/protected-media.md.
"""

import argparse
import contextlib
import http.server
import json
import threading
import time
import traceback
import urllib.error
import urllib.request
from pathlib import Path

from platform_flows import Flows, RecordingProxy
from protocol import wait_until
from scenarios.p0 import bootstrap_start
from scenarios.p1 import open_site, set_click, set_element, site_click, site_element

WIDEVINE_ID = b"oimompecagnajdejgnnjijobebaeigek"
STREAM = "https://storage.googleapis.com/shaka-demo-assets/sintel-widevine/v-0144p-0100k-libx264.mp4"
LICENSE = "https://cwip-shaka-proxy.appspot.com/no_auth"
MP4 = 'video/mp4; codecs="avc1.42c01e"'
# The services that Google's update answer names for the module.
GOOGLE_HOSTS = {"update.googleapis.com", "dl.google.com", "www.google.com"}

# The page's own EME call. It writes the answer to the document, because
# page.eval does not wait for promises.
ASK = """((keySystem) => {
  const out = document.documentElement.dataset;
  delete out.answer;
  navigator.requestMediaKeySystemAccess(keySystem, [{
    initDataTypes: ['cenc', 'keyids'],
    videoCapabilities: [{contentType: %s, robustness: %s}],
  }]).then(() => out.answer = 'granted', error => out.answer = error.name);
  return true;
})(%s)"""

PLAY = """((stream, license, type) => {
  const out = document.documentElement.dataset;
  const fail = where => error => { out.error = where + ': ' + error; };
  const video = document.createElement('video');
  video.id = 'protected';
  video.muted = true;
  document.body.append(video);
  (async () => {
    const access = await navigator.requestMediaKeySystemAccess('com.widevine.alpha', [{
      initDataTypes: ['cenc'],
      videoCapabilities: [{contentType: type, robustness: 'SW_SECURE_CRYPTO'}],
    }]);
    const keys = await access.createMediaKeys();
    await video.setMediaKeys(keys);
    video.addEventListener('encrypted', event => {
      if (out.session) return;
      out.session = 'created';
      const session = keys.createSession();
      session.addEventListener('message', async message => {
        const reply = await fetch(license, {method: 'POST', body: message.message});
        out.license = reply.status;
        await session.update(await reply.arrayBuffer());
      });
      session.addEventListener('keystatuseschange', () => {
        out.keys = [...session.keyStatuses.values()].join(',');
      });
      session.generateRequest(event.initDataType, event.initData).catch(fail('session'));
    });
    video.addEventListener('error', () => fail('video')(video.error.message));
    const source = new MediaSource();
    video.src = URL.createObjectURL(source);
    await new Promise(done => source.addEventListener('sourceopen', done, {once: true}));
    const buffer = source.addSourceBuffer(type);
    const data = await fetch(stream, {headers: {Range: 'bytes=0-1500000'}});
    buffer.appendBuffer(await data.arrayBuffer());
    await video.play();
  })().catch(fail('play'));
  return true;
})(%s)"""

PLAYER = """(() => {
  const video = document.querySelector('#protected');
  const out = document.documentElement.dataset;
  return {time: video.currentTime, frames: video.getVideoPlaybackQuality().totalVideoFrames,
          keys: out.keys || '', license: out.license || '', error: out.error || ''};
})()"""


class UpdateService:
    """Forwards the updater's requests to Google unchanged, and keeps their text."""

    def __init__(self):
        self.bodies = bodies = []
        self.down = False
        service = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_POST(self):
                body = self.rfile.read(int(self.headers["Content-Length"]))
                bodies.append(body)
                if service.down:
                    return self.answer(500, {}, b"")
                query = self.path.partition("?")[2]
                request = urllib.request.Request(
                    "https://update.googleapis.com/service/update2/json" + (f"?{query}" if query else ""),
                    data=body, headers={"Content-Type": "application/json"})
                try:
                    with urllib.request.urlopen(request, timeout=30) as reply:
                        self.answer(reply.status, reply.headers, reply.read())
                except urllib.error.HTTPError as error:
                    self.answer(error.code, error.headers, error.read())

            def answer(self, status, headers, data):
                self.send_response(status)
                # The browser checks Google's signature of the answer.
                for name in ("Content-Type", "ETag", "X-Cup-Server-Proof", "X-Retry-After"):
                    if headers.get(name):
                        self.send_header(name, headers[name])
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                self.wfile.write(data)

            def log_message(self, *args):
                pass

        self._server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self._server.daemon_threads = True
        threading.Thread(target=self._server.serve_forever, daemon=True).start()
        self.arg = ("--component-updater=fast-update,url-source="
                    f"http://127.0.0.1:{self._server.server_address[1]}/update")

    def asked(self):
        """The number of requests that name Google's module."""
        return sum(WIDEVINE_ID in body for body in self.bodies)

    def close(self):
        self._server.shutdown()
        self._server.server_close()


class Page:
    """One tab on a local site. localhost and 127.0.0.1 are two secure sites."""

    def __init__(self, browser, window, fixtures, host, tab=None):
        self.browser, self.window = browser, window
        self.url = f"http://{host}:{fixtures.port}/p/protected"
        self.tab = tab or browser.call("tab.open", window=window, url=self.url)["tab"]
        browser.wait_for_load(self.tab, expected_url=self.url)

    def eval(self, js):
        return self.browser.call("page.eval", target={"tab": self.tab}, js=js)

    def answer(self, key_system="com.widevine.alpha"):
        robustness = "SW_SECURE_CRYPTO" if key_system == "com.widevine.alpha" else ""
        self.eval(ASK % (json.dumps(MP4), json.dumps(robustness), json.dumps(key_system)))
        return wait_until(lambda: self.eval("document.documentElement.dataset.answer"),
                          timeout=20, what=f"answer for {key_system}")

    def state(self):
        return self.browser.call("protected_media.state", tab=self.tab)

    def prompt(self):
        prompt = wait_until(lambda: (p := self.state()["prompt"])["visible"] and p, what="consent prompt")
        assert prompt["bounds"][2] > 200 and prompt["bounds"][3] > 80, prompt
        return prompt

    def no_prompt(self):
        time.sleep(1)
        assert not self.state()["prompt"]["visible"], self.state()

    def respond(self, button):
        self.browser.call("protected_media.respond", tab=self.tab, button=button)

    def wait_module(self, state, timeout=120):
        return wait_until(lambda: (m := self.state()["module"])["state"] == state and m,
                          timeout=timeout, interval=.2, what=f"module state {state}")

    def reload(self):
        self.browser.call("tab.navigate", tab=self.tab, url=self.url)
        self.browser.wait_for_load(self.tab, expected_url=self.url)

    def play(self):
        """Proof of protected playback: a usable key, decoded frames and a clock that runs."""
        assert self.eval(f"MediaSource.isTypeSupported({json.dumps(MP4)})"), "The build has no H.264"
        self.eval(PLAY % ", ".join(map(json.dumps, (STREAM, LICENSE, MP4))))

        def playing():
            player = self.eval(PLAYER)
            assert not player["error"], player
            return player["time"] > 3 and player
        first = wait_until(playing, timeout=60, what="protected playback")
        time.sleep(2)
        second = self.eval(PLAYER)
        assert first["keys"] and set(first["keys"].split(",")) <= {"usable"}, first
        assert second["time"] > first["time"] and second["frames"] > first["frames"] > 0, (first, second)
        print(f"protected playback: {second}", flush=True)


class ProtectedMediaFlows(Flows):
    @contextlib.contextmanager
    def start(self, name):
        service, proxy = UpdateService(), RecordingProxy()
        try:
            # --test-type stays off, as in the other update flows.
            with self.open(name, *proxy.args, service.arg, headless=False,
                           omit_args=("--test-type",)) as (browser, fixtures):
                window, _, _ = bootstrap_start(browser, fixtures)
                self.folder = browser.profile_dir / "WidevineCdm"
                yield browser, fixtures, window, service, proxy
        finally:
            proxy.close()
            service.close()

    def private_window(self, browser, window):
        before = {item["id"] for item in browser.call("window.list")}
        browser.call("input.key", window=window, chord="Accel+Shift+P")
        return wait_until(lambda: {item["id"] for item in browser.call("window.list")} - before,
                          what="private window").pop()

    def module_files(self):
        return list(self.folder.glob("**/*widevinecdm.*"))

    def check_consent_and_playback(self):
        """No request before Allow, then download, play, block one site and turn it off."""
        with self.start("protected-media") as (browser, fixtures, window, service, proxy):
            one = Page(browser, window, fixtures, "localhost")
            assert one.state()["module"]["supported"], one.state()
            assert one.state()["site"] == "none"
            # The updater must have asked for its other components by now.
            # Otherwise the count of zero below proves nothing.
            wait_until(lambda: service.bodies, timeout=60, what="an update request of the other components")

            # The site is told that Widevine is missing. ClearKey needs no module.
            assert one.answer() == "NotSupportedError"
            assert one.answer("org.w3.clearkey") == "granted"
            prompt = one.prompt()
            assert "localhost" in prompt["title"] and prompt["buttons"] == ["Allow", "Not now"], prompt
            assert "Google" in prompt["text"] and "20 MB" in prompt["text"], prompt
            time.sleep(20)  # Longer than one fast update cycle.
            assert service.asked() == 0 and not self.folder.exists()

            # Not now: no second question in this session, also after a reload.
            one.respond("cancel")
            one.no_prompt()
            one.reload()
            assert one.answer() == "NotSupportedError"
            one.no_prompt()
            assert service.asked() == 0 and not self.folder.exists()

            # Allow on another site.
            two = Page(browser, window, fixtures, "127.0.0.1")
            assert two.answer() == "NotSupportedError"
            two.prompt()
            two.respond("accept")
            two.wait_module("ready")
            assert service.asked() > 0 and self.module_files()
            hosts = {h for h in proxy.hosts if h in GOOGLE_HOSTS or h.endswith(".gvt1.com")}
            assert hosts, proxy.hosts
            assert two.prompt()["buttons"] == ["Reload page", "Later"], two.state()
            two.respond("accept")
            wait_until(lambda: not two.eval("'answer' in document.documentElement.dataset"),
                       what="reload of the page")
            browser.wait_for_load(two.tab, expected_url=two.url)
            assert two.answer() == "granted"
            two.no_prompt()
            two.play()

            # The first site still has no permission.
            assert one.answer() == "NotSupportedError"
            assert one.state()["site"] == "block"

            # Site Control: block the second site, then allow it again.
            browser.call("tab.activate", tab=two.tab, window=window)
            row = "#permission-protected-media"
            open_site(browser, window, two.tab)
            assert "Allow" in site_element(browser, window, row)["text"]
            site_click(browser, window, two.tab, row)
            wait_until(lambda: two.state()["site"] == "block", what="blocked site")
            browser.call("site_control.close", window=window)
            two.reload()
            assert two.answer() == "NotSupportedError"
            two.no_prompt()
            browser.call("site_control.set_permission", tab=two.tab, permission="protected-media", state="allow")
            two.respond("cancel")
            two.reload()
            assert two.answer() == "granted"

            # After a restart the installed module works without a question.
            browser.quit()
            browser.relaunch()
            window = browser.call("window.list")[0]["id"]
            two = Page(browser, window, fixtures, "127.0.0.1")
            assert two.answer() == "granted"
            two.no_prompt()

            # The Settings switch turns it off and deletes the files.
            browser.call("settings.open", pane="advanced")
            switch = "#pref-protected-media"
            assert set_element(browser, switch)["checked"]
            set_click(browser, window, switch)
            wait_until(lambda: not self.folder.exists(), timeout=30, what="removal of the module")
            browser.call("settings.close")
            assert two.state()["module"]["state"] == "off"
            assert two.answer() == "NotSupportedError"
            assert two.answer("org.w3.clearkey") == "granted"
            # The updater reports the removal once. After that it stays silent.
            time.sleep(15)
            asked, others = service.asked(), len(service.bodies)
            wait_until(lambda: len(service.bodies) > others, timeout=120, what="a later update request")
            assert service.asked() == asked and not self.folder.exists()

    def check_error_and_retry(self):
        """A failed download shows an error, and Retry finishes it."""
        with self.start("protected-media-retry") as (browser, fixtures, window, service, _):
            page = Page(browser, window, fixtures, "localhost")
            page.answer()
            page.prompt()
            service.down = True
            page.respond("accept")
            assert page.wait_module("failed")["error"]
            prompt = page.prompt()
            assert prompt["buttons"] == ["Retry", "Close"] and "error" in prompt["text"], prompt
            assert not self.module_files() and page.answer() == "NotSupportedError"
            service.down = False
            page.respond("accept")
            page.wait_module("ready")
            page.respond("accept")
            wait_until(lambda: not page.eval("'answer' in document.documentElement.dataset"),
                       what="reload of the page")
            browser.wait_for_load(page.tab, expected_url=page.url)
            assert page.answer() == "granted"

    def check_private_windows(self):
        """A private window asks again. Its choice and its module leave with it."""
        with self.start("protected-media-private") as (browser, fixtures, window, _, _):
            normal = Page(browser, window, fixtures, "localhost")
            private = self.private_window(browser, window)
            page = Page(browser, private, fixtures, "localhost")
            assert page.answer() == "NotSupportedError"
            assert "private windows" in page.prompt()["text"]
            page.respond("accept")
            page.wait_module("ready")
            page.reload()
            assert page.answer() == "granted"
            # The normal window has no consent, and Settings stays off.
            assert not normal.state()["module"]["enabled"]
            browser.call("tab.activate", tab=normal.tab, window=window)
            assert normal.answer() == "NotSupportedError"
            normal.prompt()
            normal.respond("cancel")
            browser.call("window.close", window=private)
            wait_until(lambda: not self.folder.exists(), timeout=30, what="removal of the module")
            browser.quit()
            state = (browser.profile_dir / "Local State").read_bytes()
            assert b"updateclientdata" in state and WIDEVINE_ID not in state
            browser.relaunch()
            window = browser.call("window.list")[0]["id"]
            normal = Page(browser, window, fixtures, "localhost")

            # Now the normal window allows the site. A private window still asks.
            browser.call("protected_media.set_enabled", enabled=True)
            browser.call("site_control.set_permission", tab=normal.tab, permission="protected-media", state="allow")
            normal.wait_module("ready")
            normal.reload()
            assert normal.answer() == "granted"
            page = Page(browser, self.private_window(browser, window), fixtures, "localhost")
            assert page.answer() == "NotSupportedError"
            page.prompt()

    def check_small_windows(self):
        """A popup shows the prompt. Picture-in-picture refuses without one."""
        with self.start("protected-media-windows") as (browser, fixtures, window, _, _):
            opener = Page(browser, window, fixtures, "localhost")

            def click(script):
                """Runs the script in a real click and returns the window that it opens."""
                before = {item["id"] for item in browser.call("window.list")}
                opener.eval("document.body.innerHTML = '<button id=\"b\">open</button>';"
                            "document.querySelector('#b').onclick = async () => {" + script + "}; true")
                browser.call("input.click", window=window,
                             target={"surface": "page", "tab": opener.tab, "selector": "#b"})
                return wait_until(lambda: [item for item in browser.call("window.list")
                                           if item["id"] not in before and item["active_tab"]],
                                  what="small window")[0]

            address = opener.url.replace("localhost", "127.0.0.1")
            small = click(f"window.open('{address}', '', 'popup,width=500,height=400')")
            assert small["kind"] == "popup", small
            popup = Page(browser, small["id"], fixtures, "127.0.0.1", tab=small["active_tab"])
            assert popup.answer() == "NotSupportedError"
            assert popup.prompt()["buttons"] == ["Allow", "Not now"]
            popup.respond("cancel")
            popup.no_prompt()
            # The window goes away with its prompt open.
            popup.browser.call("site_control.set_permission", tab=popup.tab,
                               permission="protected-media", state="allow")
            popup.prompt()
            browser.call("window.close", window=small["id"])
            wait_until(lambda: small["id"] not in {item["id"] for item in browser.call("window.list")},
                       what="closed popup")

            small = click("const pip = await documentPictureInPicture.requestWindow();"
                          "pip.navigator.requestMediaKeySystemAccess('com.widevine.alpha', [{"
                          "initDataTypes: ['cenc'], videoCapabilities: [{"
                          f"contentType: {json.dumps(MP4)}, robustness: 'SW_SECURE_CRYPTO'}}]}}])"
                          ".then(() => 'granted', error => error.name)"
                          ".then(answer => document.documentElement.dataset.answer = answer);")
            assert wait_until(lambda: opener.eval("document.documentElement.dataset.answer"),
                              what="answer in picture-in-picture") == "NotSupportedError"
            time.sleep(1)
            state = browser.call("protected_media.state", tab=small["active_tab"])
            assert not state["prompt"]["visible"], state

    def check_direct_request(self):
        """Without the test service, the request goes to Google and to nobody else."""
        proxy = RecordingProxy()
        try:
            with self.open("protected-media-direct", *proxy.args, "--component-updater=fast-update",
                           headless=False, omit_args=("--test-type",)) as (browser, fixtures):
                window, _, _ = bootstrap_start(browser, fixtures)
                page = Page(browser, window, fixtures, "localhost")
                page.answer()
                page.prompt()
                page.respond("accept")
                page.wait_module("ready", timeout=180)
                assert "update.googleapis.com" in proxy.hosts, proxy.hosts
                others = {h for h in proxy.hosts if h not in GOOGLE_HOSTS and not h.endswith(".gvt1.com")}
                assert not others, others
        finally:
            proxy.close()


def main():
    flows = {key.removeprefix("check_"): fn for key, fn in vars(ProtectedMediaFlows).items()
             if key.startswith("check_")}
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--out-dir", type=Path, default=Path(".re/protected-media-flows"))
    parser.add_argument("flows", nargs="*", help=", ".join(flows))
    args = parser.parse_args()
    failed = False
    for name in args.flows or flows:
        try:
            flows[name](ProtectedMediaFlows(args.open_binary, args.out_dir))
            print(name, "PASS", flush=True)
        except Exception:
            failed = True
            print(name, "FAIL", flush=True)
            traceback.print_exc()
    return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())
