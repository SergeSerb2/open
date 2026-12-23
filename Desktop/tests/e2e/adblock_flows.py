"""Run adblock_flows.py --open-binary /path/to/browser against a real build."""

from __future__ import annotations

import argparse
import itertools
import json
import tempfile
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlsplit

from backend_open import OpenBackend
from platform_flows import HEADLESS
from protocol import wait_until
from scenarios.p1 import open_site, set_click, set_element, site_click, site_element

RULES = {
    "/easylist.txt": """[Adblock Plus 2.0]
! Version: 202612220001
! Title: EasyList
/ads.js$script
@@/ads.js?allowed$script
/ad.png$image
/ad-frame$subdocument
fixture.test##.fixture-hide
##.generic-hide
""",
    "/easyprivacy.txt": """[Adblock Plus 1.1]
! Version: 202612220002
! Title: EasyPrivacy
/ad-fetch$xmlhttprequest
/ad-socket$websocket
/only-third$third-party
""",
}

# The id comes from the server, so every reload has a separate request ledger.
PAGE = """<!doctype html><title>Page</title>
<div class="fixture-hide">local</div><div class="generic-hide">generic</div>
<script>document.body.dataset.receipt = "ID"; document.body.dataset.scripts = "[]";</script>
<script src="/ads.js?ID"></script><script src="/ads.js?allowed-ID"></script>
<img src="/ad.png?ID"><iframe src="/ad-frame?ID"></iframe>
<script>
const socket = new WebSocket('ws://' + location.host + '/ad-socket?ID');
Promise.allSettled([fetch('/ad-fetch?ID'), fetch('/only-third?ID'),
  fetch('http://alt.test:PORT/only-third?ID'),
  new Promise(resolve => socket.onclose = resolve)
]).then(() => document.body.dataset.done = "yes");
</script>"""


class Pages(ThreadingHTTPServer):
    def __init__(self):
        super().__init__(("127.0.0.1", 0), Request)
        self.ids = itertools.count(1)
        self.hits = []
        self.list_headers = []
        self.broken = False
        self.origin = f"http://fixture.test:{self.server_port}"


class Request(BaseHTTPRequestHandler):
    server: Pages

    def do_GET(self):
        url = urlsplit(self.path)
        host = self.headers["Host"].split(":")[0]
        self.server.hits.append((host, url.path, url.query))
        mime = "text/plain"
        if url.path in RULES:
            self.server.list_headers.append(dict(self.headers.items()))
            data = RULES[url.path]
            if self.server.broken:
                # A good first file must never replace half of a working pair.
                data = data.replace("/ads.js", "/other.js") if url.path == "/easylist.txt" else "truncated"
        elif url.path == "/page":
            mime = "text/html"
            data = PAGE.replace("PORT", str(self.server.server_port)).replace("ID", str(next(self.server.ids)))
        elif url.path == "/ads.js":
            mime = "text/javascript"
            data = ("document.body.dataset.scripts = JSON.stringify("
                    f"[...JSON.parse(document.body.dataset.scripts), {json.dumps(url.query)}]);")
        elif url.path == "/ad-socket":
            # Refuse the upgrade. The ledger distinguishes this from a local block.
            self.send_error(403)
            return
        elif url.path == "/clean":
            mime = "text/html"
            data = '<!doctype html><p id="ok">Clean</p><script>ok.append(" page")</script>'
        else:
            data = "ok"
        body = data.encode()
        self.send_response(200)
        self.send_header("Content-Type", mime)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("Access-Control-Allow-Origin", "*")
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *_):
        pass


def exercise(b: OpenBackend, pages: Pages, root: Path):
    log = root / "open-stderr.log"
    cache = b.profile_dir / "Default" / "AdBlockTest.dat"
    call = b.call

    def visit(window, path="/page"):
        origin = pages.origin.replace("fixture.test", "alt.test") if path == "/clean" else pages.origin
        url = origin + path
        tab = call("tab.open", window=window, url=url, foreground=True)["tab"]
        b.wait_for_load(tab, expected_url=url)
        return tab

    def read(tab, js):
        return call("page.eval", target={"tab": tab}, js=js)

    def check(window, tab, enabled):
        wait_until(lambda: read(tab, "document.body?.dataset.done === 'yes'"), what="fetch and socket finished")
        key = read(tab, "document.body.dataset.receipt")
        scripts = read(tab, "JSON.parse(document.body.dataset.scripts)")
        assert scripts == ([] if enabled else [key]) + ["allowed-" + key], scripts
        hits = {(host, path) for host, path, query in pages.hits if query == key}
        expected = {("fixture.test", "/only-third")}
        if not enabled:
            expected.update(("fixture.test", path) for path in
                            ("/ads.js", "/ad.png", "/ad-frame", "/ad-fetch", "/ad-socket"))
            expected.add(("alt.test", "/only-third"))
        assert hits == expected, (hits, expected)
        for selector in (".fixture-hide", ".generic-hide"):
            wait_until(lambda: read(tab, f"getComputedStyle(document.querySelector('{selector}')).display === 'none'")
                       == enabled, what=f"element hiding for {selector}")
        count = 6 if enabled else 0
        wait_until(lambda: call("site_control.state", window=window)["blocked_count"] == count,
                   what=f"{count} blocked on this page")
        return key

    def toggle(window, tab, enabled):
        before = pages.hits.count(("fixture.test", "/page", ""))
        open_site(b, window, tab)
        count = site_element(b, window, "#adblock-count")
        assert count["text"] == f"{0 if enabled else 6} blocked on this page", count
        site_click(b, window, tab, "#adblock")
        wait_until(lambda: pages.hits.count(("fixture.test", "/page", "")) > before, what="site reload")
        b.wait_for_load(tab, expected_url=pages.origin + "/page")
        check(window, tab, enabled)

    b.launch()
    window = call("window.list")[0]["id"]
    wait_until(cache.exists, what="first local rules saved")
    saved = cache.read_bytes()
    assert len(pages.list_headers) == 2
    for headers in pages.list_headers:
        assert {"cookie", "authorization", "referer", "if-none-match"}.isdisjoint(k.lower() for k in headers)
    clean = visit(window, "/clean")
    assert read(clean, "document.body.innerText") == "Clean page"
    assert call("site_control.state", window=window)["blocked_count"] == 0
    tab = visit(window)
    check(window, tab, True)
    assert b"AdBlock: attached factory" in log.read_bytes()
    print("PASS network types, exception, third party, cosmetics, clean page and count")

    ext = root / "extension"
    ext.mkdir()
    (ext / "manifest.json").write_text(json.dumps({
        "manifest_version": 3, "name": "Fixture", "version": "1",
        "host_permissions": ["http://fixture.test/*"], "background": {"service_worker": "bg.js"},
    }))
    (ext / "bg.js").write_text(
        f"chrome.runtime.onInstalled.addListener(() => fetch('{pages.origin}/ad-fetch?extension'));")
    call("extensions.load_unpacked", path=str(ext))
    wait_until(lambda: ("fixture.test", "/ad-fetch", "extension") in pages.hits, what="extension fetch")
    toggle(window, tab, False)
    toggle(window, tab, True)
    assert pages.hits.count(("alt.test", "/clean", "")) == 1
    print("PASS extension and per-site off/on without reloading other tabs")

    call("command.run", window=window, action="key_privatebrowsing")
    private = wait_until(lambda: next((w["id"] for w in call("window.list") if w["id"] != window), None),
                         what="private window")
    private_tab = visit(private)
    check(private, private_tab, True)
    assert len(pages.list_headers) == 2
    call("window.close", window=private)
    toggle(window, tab, False)
    b.quit()
    pages.broken = True
    offset = log.stat().st_size
    b.relaunch()
    wait_until(lambda: b"list update failed, keeping current rules" in log.read_bytes()[offset:],
               what="bad second list rejected")
    assert cache.read_bytes() == saved
    assert len(pages.list_headers) == 4
    window = call("window.list")[0]["id"]
    tab = visit(window)
    check(window, tab, False)
    toggle(window, tab, True)
    print("PASS private uses parent list, persisted exception and failed update keeps both rulesets")

    call("settings.open", pane="general")
    assert set_element(b, "#pref-adblock")["checked"]
    set_click(b, window, "#pref-adblock")
    wait_until(lambda: not set_element(b, "#pref-adblock")["checked"], what="master switch off")
    call("settings.close")
    b.quit()
    offset = log.stat().st_size
    b.relaunch()
    window = call("window.list")[0]["id"]
    check(window, visit(window), False)
    assert not call("site_control.state", window=window)["adblock_available"]
    b.quit()
    assert b"AdBlock: attached factory" not in log.read_bytes()[offset:]
    assert len(pages.list_headers) == 4
    print("PASS master off, no proxy attachment and no list download")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", type=Path, required=True)
    args = parser.parse_args()
    with Pages() as pages, tempfile.TemporaryDirectory(prefix="open-adblock-") as folder:
        worker = threading.Thread(target=pages.serve_forever)
        worker.start()
        browser = OpenBackend(args.open_binary, fixture_origin=pages.origin, log_dir=Path(folder),
                              extra_args=[*HEADLESS, "--enable-logging=stderr", "--vmodule=hooks=1,lists=1",
                                          f"--open-adblock-test-source=http://127.0.0.1:{pages.server_port}/"])
        try:
            exercise(browser, pages, Path(folder))
        finally:
            browser.close()
            pages.shutdown()
            worker.join()


if __name__ == "__main__":
    main()
