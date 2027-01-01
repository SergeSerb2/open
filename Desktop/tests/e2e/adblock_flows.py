"""Run adblock_flows.py --open-binary /path/to/browser against a real build."""

from __future__ import annotations

import argparse
import itertools
import json
import tempfile
import threading
import time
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

# Frames of every kind: with sizes, so that a collapsed one is not just empty,
# and with an opaque or inherited origin, whose requests have no web address.
FRAMES = """<!doctype html><title>Frames</title>
<img src="/ad.png?ID" width="50" height="40">
<iframe src="/ad-frame?ID" width="300" height="100"></iframe>
<iframe src="/to-ad-frame?ID" width="300" height="100"></iframe>
<iframe src="/plain?ID" width="300" height="100"></iframe>
<script>
document.body.dataset.receipt = "ID";
const wait = [new Promise(resolve => onload = resolve)];
const frame = (name, script, sandbox) => {
  const element = document.createElement('iframe');
  wait.push(new Promise(resolve => addEventListener('message', e => e.data === name && resolve())));
  const html = `<script>(async () => { ${script} })().finally(() => parent.postMessage('${name}', '*'))</` + 'script>';
  if (sandbox) element.sandbox = sandbox;
  if (name === 'blob') element.src = URL.createObjectURL(new Blob([html], {type: 'text/html'}));
  else if (name !== 'blank') element.srcdoc = html;
  document.body.append(element);
  if (name === 'blank') element.contentWindow.eval(html.slice(8, -9));
};
const socket = name => `await new Promise(r => new WebSocket('ws://' + '${location.host}' + '/ad-socket?ID-${name}').onclose = r)`;
for (const name of ['srcdoc', 'blank', 'blob']) frame(name, socket(name));
frame('sandbox', `await fetch('http://alt.test:PORT/only-third?ID-sandbox', {mode: 'no-cors'}).catch(() => {});
  await fetch('${location.origin}/only-third?ID-sandbox', {mode: 'no-cors'})`, 'allow-scripts');
Promise.all(wait).then(() => document.body.dataset.done = "yes");
</script>"""

# The server adds "Content-Security-Policy: sandbox" to this page.
SANDBOXED = """<!doctype html><title>Sandboxed</title><div class="generic-hide">generic</div>
<script>document.body.dataset.receipt = "ID"; document.body.dataset.scripts = "[]";</script>
<script src="/ads.js?ID"></script><script>document.body.dataset.done = "yes";</script>"""

# This page and /quiet can wait in the back/forward cache. It asks for one more
# ad while it goes away.
COUNTED = """<!doctype html><title>Counted</title><img src="/ad.png?ID"><script>
addEventListener('pageshow', e => document.body.dataset.persisted = e.persisted);
addEventListener('pagehide', () => { fetch('/ad-fetch?ID', {keepalive: true}).catch(() => {}); });
</script>"""


PAGES = {"/page": PAGE, "/frames": FRAMES, "/sandboxed": SANDBOXED, "/counted": COUNTED,
         "/quiet": "<!doctype html><title>Quiet</title><p>Nothing to block</p>"}


class Pages(ThreadingHTTPServer):
    def __init__(self):
        super().__init__(("127.0.0.1", 0), Request)
        self.ids = itertools.count(1)
        self.hits = []
        self.list_headers = []
        self.broken = False
        self.older = False
        self.origin = f"http://fixture.test:{self.server_port}"


class Request(BaseHTTPRequestHandler):
    server: Pages

    def do_GET(self):
        url = urlsplit(self.path)
        host = self.headers["Host"].split(":")[0]
        self.server.hits.append((host, url.path, url.query))
        mime = "text/plain"
        headers = {"Cache-Control": "no-store"}
        if url.path in RULES:
            self.server.list_headers.append(dict(self.headers.items()))
            data = RULES[url.path]
            if self.server.broken:
                # A good first file must never replace half of a working pair.
                data = data.replace("/ads.js", "/other.js") if url.path == "/easylist.txt" else "truncated"
            if self.server.older:
                data = data.replace("/ads.js", "/other.js").replace("! Version: 2026", "! Version: 2025")
        elif url.path in PAGES:
            mime = "text/html"
            data = PAGES[url.path].replace("PORT", str(self.server.server_port))
            data = data.replace("ID", str(next(self.server.ids)))
            if url.path == "/sandboxed":
                headers["Content-Security-Policy"] = "sandbox allow-scripts"
            if url.path in ("/counted", "/quiet"):
                headers = {}
        elif url.path == "/to-ad-frame":
            self.send_response(302)
            self.send_header("Location", f"/ad-frame?{url.query}-redirect")
            self.end_headers()
            return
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
        for name, value in headers.items():
            self.send_header(name, value)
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
        assert count["text"] == ("Off for this site" if enabled else "6 blocked on this page"), count
        site_click(b, window, tab, "#adblock")
        wait_until(lambda: pages.hits.count(("fixture.test", "/page", "")) > before, what="site reload")
        b.wait_for_load(tab, expected_url=pages.origin + "/page")
        check(window, tab, enabled)

    def frames(window, enabled):
        tab = visit(window, "/frames")
        wait_until(lambda: read(tab, "document.body.dataset.done === 'yes'"), what="every frame answered")
        key = read(tab, "document.body.dataset.receipt")
        hits = {(host, path, query) for host, path, query in pages.hits if query.split("-")[0] == key}
        expected = {("fixture.test", "/to-ad-frame", key), ("fixture.test", "/plain", key),
                    ("fixture.test", "/only-third", key + "-sandbox")}
        if not enabled:
            expected |= {("fixture.test", "/ad.png", key), ("fixture.test", "/ad-frame", key),
                         ("fixture.test", "/ad-frame", key + "-redirect"),
                         ("alt.test", "/only-third", key + "-sandbox"),
                         *(("fixture.test", "/ad-socket", f"{key}-{name}") for name in ("srcdoc", "blank", "blob"))}
        assert hits == expected, hits ^ expected
        widths = read(tab, "[...document.querySelectorAll('img, iframe[width]')].map(e => e.getBoundingClientRect().width)")
        # Frames have a 2 px border on each side. The last one is a plain frame.
        assert widths == ([0, 0, 0, 304] if enabled else [50, 304, 304, 304]), widths
        count = 7 if enabled else 0
        wait_until(lambda: call("site_control.state", window=window)["blocked_count"] == count,
                   what=f"{count} blocked on the page with frames")
        return tab

    def sandboxed(tab, enabled):
        wait_until(lambda: read(tab, "document.body?.dataset.done === 'yes'"), what="sandboxed page finished")
        assert read(tab, "self.origin") == "null"
        key = read(tab, "document.body.dataset.receipt")
        assert (("fixture.test", "/ads.js", key) in pages.hits) != enabled
        wait_until(lambda: read(tab, "getComputedStyle(document.querySelector('.generic-hide')).display === 'none'")
                   == enabled, what="element hiding in a sandboxed page")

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
    other = visit(window)
    call("tab.activate", window=window, tab=tab)
    toggle(window, tab, False)
    call("tab.activate", window=window, tab=other)
    state = call("site_control.state", window=window)
    assert not state["adblock"] and state["adblock_reload"], "the other tab still hides elements"
    open_site(b, window, other)
    assert site_element(b, window, "#adblock-count")["text"] == "Reload to turn off"
    call("tab.close", tab=other)
    call("tab.activate", window=window, tab=tab)
    frames(window, False)
    call("tab.activate", window=window, tab=tab)
    toggle(window, tab, True)
    assert pages.hits.count(("alt.test", "/clean", "")) == 1
    print("PASS extension and per-site off/on without reloading other tabs, which say so")

    frames(window, True)
    print("PASS blocked frames and images collapse, sandboxed and inherited origins have a site")

    sandbox_tab = visit(window, "/sandboxed")
    sandboxed(sandbox_tab, True)
    for enabled in (False, True):
        loads = pages.hits.count(("fixture.test", "/sandboxed", ""))
        open_site(b, window, sandbox_tab)
        site_click(b, window, sandbox_tab, "#adblock")
        wait_until(lambda: pages.hits.count(("fixture.test", "/sandboxed", "")) > loads, what="sandboxed page reload")
        b.wait_for_load(sandbox_tab, expected_url=pages.origin + "/sandboxed")
        sandboxed(sandbox_tab, enabled)
    print("PASS the site switch works on a page with a CSP sandbox header")

    def blocked():
        return call("site_control.state", window=window)["blocked_count"]

    counted_tab = visit(window, "/counted")
    wait_until(lambda: blocked() == 1, what="one blocked image")
    read(counted_tab, "void (location.href = '/quiet')")
    b.wait_for_load(counted_tab, expected_url=pages.origin + "/quiet")
    time.sleep(.5)  # Late stops of the old page arrive within 100 ms.
    assert blocked() == 0, blocked()
    read(counted_tab, "void history.back()")
    b.wait_for_load(counted_tab, expected_url=pages.origin + "/counted")
    assert read(counted_tab, "document.body.dataset.persisted") == "true", "not from the back/forward cache"
    assert pages.hits.count(("fixture.test", "/counted", "")) == 1
    assert blocked() in (1, 2), blocked()
    print("PASS counts stay with their page over back/forward")

    call("command.run", window=window, action="key_privatebrowsing")
    private = wait_until(lambda: next((w["id"] for w in call("window.list") if w["id"] != window), None),
                         what="private window")
    private_tab = visit(private)
    check(private, private_tab, True)
    assert len(pages.list_headers) == 2
    call("window.close", window=private)
    call("tab.activate", window=window, tab=tab)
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
    b.quit()
    pages.broken, pages.older = False, True
    offset = log.stat().st_size
    b.relaunch()
    wait_until(lambda: b"refused lists older than the ones in use" in log.read_bytes()[offset:],
               what="older lists refused")
    assert cache.read_bytes() == saved
    window = call("window.list")[0]["id"]
    print("PASS private uses parent list, persisted exception, failed or older update keeps both rulesets")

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
    assert len(pages.list_headers) == 6
    print("PASS master off, no proxy attachment and no list download")


def setup(b: OpenBackend, pages: Pages, block: bool):
    """The lists wait for the answer in the setup. After "No" nobody fetches them."""
    profile = b.profile_dir / "Default"
    profile.mkdir()
    (profile / "Preferences").write_text(json.dumps({"open": {"welcome": {"seen": False}}}))
    pages.broken = pages.older = False
    before = len(pages.list_headers)
    b.launch()
    window = b.call("window.list")[0]["id"]

    def advance_to(page):
        wait_until(lambda: b.call("welcome.state", window=window)["active"], what="the setup")
        while (state := b.call("welcome.state", window=window))["page_id"] != page:
            b.call("welcome.advance", window=window)
            wait_until(lambda: b.call("welcome.state", window=window) != state, what="the next question")

    advance_to("block-ads")
    time.sleep(2)  # Without the setup the local lists are fetched at once.
    assert len(pages.list_headers) == before, "lists fetched before the answer"
    b.call("welcome.activate", window=window, id="block" if block else "allow")
    advance_to("finish")
    assert b.call("welcome.state", window=window)["ads_blocked"] == block
    if block:
        wait_until(lambda: len(pages.list_headers) == before + len(RULES), what="lists fetched after yes")
    else:
        time.sleep(2)
        assert len(pages.list_headers) == before, "lists fetched after no"
    print(f"PASS setup: no list download before the answer, {'then both lists' if block else 'and none after no'}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", type=Path, required=True)
    args = parser.parse_args()
    with Pages() as pages, tempfile.TemporaryDirectory(prefix="open-adblock-") as folder:
        worker = threading.Thread(target=pages.serve_forever)
        worker.start()
        try:
            for name, run in (("main", lambda b: exercise(b, pages, Path(folder) / "main")),
                              ("setup-no", lambda b: setup(b, pages, False)),
                              ("setup-yes", lambda b: setup(b, pages, True))):
                browser = OpenBackend(
                    args.open_binary, fixture_origin=pages.origin, log_dir=Path(folder) / name,
                    extra_args=[*HEADLESS, "--enable-logging=stderr", "--vmodule=hooks=1,lists=1",
                                f"--open-adblock-test-source=http://127.0.0.1:{pages.server_port}/"])
                try:
                    run(browser)
                finally:
                    browser.close()
        finally:
            pages.shutdown()
            worker.join()


if __name__ == "__main__":
    main()
