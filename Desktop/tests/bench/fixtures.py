"""Serve one sample at a time on a new loopback origin."""
import functools
import http.server
import json
import math
import queue
import secrets
import subprocess
import threading
import time
from pathlib import Path
from urllib.parse import urlsplit

# WebKit release/3.1, JetStream3.0 and release/MotionMark1.3.1 respectively.
SUITES = {
    "speedometer": ("Speedometer", "1386415be8fef2f6b6bbdbe1828872471c5d802a",
                    ".start-tests-button", "#result-number"),
    "jetstream": ("JetStream", "06785cf861ac44855f168cbbe829278c2802e6de",
                  "#status a.button", "#result-summary .score"),
    "motionmark": ("MotionMark", "be2a5fea89b6ef411b053ebeb95a6302b3dc0ecb",
                   "#start-button", "#results .score"),
}


def prepare(base):
    for name, commit, *_ in SUITES.values():
        dest = base / name
        dest.mkdir(parents=True, exist_ok=False)
        subprocess.run(["git", "init", "-q", dest], check=True)
        subprocess.run(["git", "-C", dest, "fetch", "--depth=1",
                        f"https://github.com/WebKit/{name}.git", commit], check=True)
        subprocess.run(["git", "-C", dest, "checkout", "--detach", commit], check=True)


def suite_root(base, metric):
    name, commit, *_ = SUITES[metric]
    path = base / name

    def git(*args):
        return subprocess.check_output(["git", "-C", path, *args], text=True).strip()

    if git("rev-parse", "HEAD") != commit or git("status", "--porcelain", "--ignored"):
        raise RuntimeError(f"Expected clean {name} at {commit}")
    return path / "MotionMark" if metric == "motionmark" else path


PAGE = """<!doctype html><meta charset=utf-8><title>Fixture</title>
<style>body {background:#eef;color:#123;font:24px system-ui}</style>
<h1>Local benchmark</h1><p>Same document in every tab.</p>
<script>
const now = () => performance.timeOrigin + performance.now();
const report = (event, extra={}) => fetch('/report', {
  method:'POST', body:JSON.stringify({path:location.pathname, event,
    visible:!document.hidden, width:innerWidth, height:innerHeight,
    scale:devicePixelRatio, ...extra})
});
addEventListener('pagehide', () => navigator.sendBeacon('/report',
  JSON.stringify({path:location.pathname, event:'left'})));
addEventListener('load', () => {
  report('loaded');
  requestAnimationFrame(() => requestAnimationFrame(() => {
    const start = Number(location.search.slice(1));
    report('paint', {elapsed:start ? now() - start : null});
  }));
});
</script>"""


class Handler(http.server.SimpleHTTPRequestHandler):
    extensions_map = {**http.server.SimpleHTTPRequestHandler.extensions_map,
                      ".mjs": "text/javascript", ".wasm": "application/wasm"}

    def log_message(self, *args):
        pass

    def do_POST(self):
        received = time.monotonic()
        size = int(self.headers.get("Content-Length", 0))
        if (self.path != "/report" or self.headers.get("Origin") != self.server.origin
                or not 0 < size < 2048):
            return self.send_error(400)
        event = json.loads(self.rfile.read(size))
        if event.get("event") == "left":
            self.server.left.append(event["path"])
        self.server.events.put((received, event))
        self.send_response(204)
        self.end_headers()

    def do_GET(self):
        path = urlsplit(self.path).path
        if path.startswith(self.server.prefix):
            if path.endswith("/target"):
                time.sleep(self.server.delay / 1000)
            data = PAGE.encode()
            self.send_response(200)
            self.send_header("Content-Type", "text/html")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
        elif path == "/favicon.ico":
            self.send_response(204)
            self.end_headers()
        elif self.directory and self.server.suite:
            file = Path(self.translate_path(self.path)).resolve()
            if not file.is_relative_to(self.server.suite) or ".git" in file.parts:
                return self.send_error(403)
            super().do_GET()
        else:
            self.send_error(404)

    def send_error(self, code, *args):
        self.server.errors.append(code)
        super().send_error(code, *args)


class Site(http.server.ThreadingHTTPServer):
    request_queue_size = 128

    def __init__(self, suite=None, delay=0):
        super().__init__(("127.0.0.1", 0), functools.partial(Handler, directory=suite))
        self.suite, self.delay = suite, delay
        self.left = []
        self.events, self.errors = queue.Queue(), []
        self.origin = f"http://127.0.0.1:{self.server_port}"
        self.prefix = f"/{secrets.token_hex(12)}/"
        self.url = self.origin + self.prefix
        threading.Thread(target=self.serve_forever, args=(0.05,), daemon=True).start()

    def __exit__(self, *args):
        self.shutdown()
        super().__exit__(*args)

    def wait(self, name, kind="paint", timeout=30):
        end = time.monotonic() + timeout
        while True:
            try:
                received, event = self.events.get(timeout=max(0, end - time.monotonic()))
            except queue.Empty:
                raise TimeoutError(f"No {kind} from {name}. Check for first-run or account wall")
            if event["path"] == self.prefix + name and event["event"] == kind:
                if kind == "paint" and not event["visible"]:
                    raise RuntimeError("Fixture hidden")
                return received, event

    def navigate(self, driver):
        # Stamp in the page so driver round trips cannot bias one engine.
        dest = json.dumps(self.url + "target?")
        driver.js(f"setTimeout(() => location.assign({dest} + (performance.timeOrigin + performance.now())), 0);")
        _, event = self.wait("target")
        if not event["elapsed"] or event["elapsed"] <= 0:
            raise RuntimeError("Missing navigation timestamp")
        return {"navigation_ms": event["elapsed"]}

    def suite_score(self, driver, metric, sample):
        _, _, button, score = SUITES[metric]
        driver.js(f"setTimeout(() => location.assign('{self.origin}/index.html'), 0);")
        time.sleep(1)
        for _ in range(60):
            if driver.js(f"""
                const b = document.querySelector('{button}');
                if (!b || b.disabled || document.readyState !== 'complete') return false;
                if (document.hidden || !document.hasFocus()) throw Error('Not foreground');
                window.addEventListener('blur', () => {{ if (!document.hasFocus()) window.lostFocus = true; }});
                document.addEventListener('visibilitychange', () => window.lostFocus = true);
                b.click(); return true;"""):
                break
            time.sleep(1)
        else:
            raise RuntimeError("Suite start unavailable")
        for _ in range(180):
            time.sleep(5)
            result = driver.js(f"""
                if (window.lostFocus || document.hidden) throw Error('Lost focus');
                return document.querySelector('{score}')?.textContent.trim() || '';""")
            if result:
                sample["displayed_score"] = result
                value = float(result.split()[0])
                if self.errors or not math.isfinite(value) or value <= 0:
                    raise RuntimeError(f"Invalid suite result, HTTP errors {self.errors[:10]}")
                return {"score": value}
        raise TimeoutError("No final suite score in 15 minutes")
