"""Drive the packaged open-agent and its real sibling browser over stdin/stdout."""
import argparse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import statistics
import subprocess
import tempfile
import threading
import time

HOME = """<!doctype html><meta charset=utf-8>
<h1>Agent fixture</h1><span id="state"></span>
<input type="search" aria-label="Find"><button>Apply</button>
<a href="/next?private-marker">Next</a>
<input type=password value="private-marker"><input name=token value="private-marker">
<input type=file><input type=hidden value="private-marker">
<form action="javascript:void(0)"><button>Unsafe</button></form>
<textarea>private-marker</textarea><span hidden>private-marker</span>
<span style="display:none">private-marker</span>
<a href="javascript:void(0)">Unsafe</a>
<script>
const state = document.querySelector('#state');
state.innerText = localStorage.visited || 'fresh';
localStorage.visited = 'returning';
document.querySelector('button').onclick = () => {
  const q = document.querySelector('input').value;
  setTimeout(() => state.innerText = 'Matches ' + q, 50);
};
</script>"""
NEXT = '<h1>Second page</h1><p>' + 'x' * 4400 + ' done</p>'


class Fixture(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        body = (NEXT if self.path.startswith("/next") else HOME).encode()
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


def check(condition, message):
    if not condition:
        raise RuntimeError(message)


def verify(cli, origin, tmp):
    env = dict(os.environ, TMPDIR=tmp, TEMP=tmp, TMP=tmp)
    url = origin + "/?private-marker#private-marker"

    def invoke(*args, data="", code=0):
        proc = subprocess.run([cli, *args], input=data.encode(), capture_output=True,
                              env=env, timeout=30)
        check(proc.returncode == code, f"unexpected exit {proc.returncode}")
        check(not proc.stderr and b"private-marker" not in proc.stdout,
              "unexpected diagnostics or private data")
        return proc.stdout

    check(b"--isolated" in invoke("--help"), "missing help")
    for args in (["read", url], ["--isolated", "read", "file:///private-marker"],
                 ["--isolated", "read", "http://user:private-marker@127.0.0.1"],
                 ["--isolated", "run", "--user-data-dir=private-marker"]):
        check("error" in json.loads(invoke(*args, code=2)), "unsafe launch allowed")
    check("error" in json.loads(invoke("--isolated", "run", code=2)), "empty run")
    for line in ('["page.eval","private-marker"]', '["open","javascript:void(0)"]',
                 '["open","chrome://version"]', '{"cmd":"Browser.getVersion"}',
                 '["read"]', 'invalid'):
        check("error" in json.loads(invoke("--isolated", "run", data=line+"\n", code=1)),
              "invalid input accepted")

    check("error" in json.loads(invoke("--isolated", "run", data="x"*17000, code=2)),
          "oversized input")
    batch = json.dumps(["open", url]) + '\n["read"]\n'
    outputs = invoke("--isolated", "run", data=batch).splitlines()
    check(len(outputs) == 2 and "fresh" in json.loads(outputs[1])["text"], "batch")
    check(invoke("--isolated", "run", data='["fill","@1",null]\n'+batch, code=1)
          == b'{"error":"invalid_command"}\n', "continued after invalid input")

    start = time.perf_counter()
    proc = subprocess.Popen([cli, "--isolated", "run"], stdin=subprocess.PIPE,
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env)
    watchdog = threading.Timer(45, proc.kill)
    watchdog.start()
    count = size = 0

    def command(*args):
        nonlocal count, size
        proc.stdin.write((json.dumps(args) + "\n").encode())
        proc.stdin.flush()
        reply = proc.stdout.readline()
        check(reply and b"private-marker" not in reply, "missing or unsafe reply")
        count += 1
        size += len(reply)
        return json.loads(reply)

    try:
        check(command("open", url) == {"origin": origin}, "navigation")
        cold = time.perf_counter() - start
        profiles = list(Path(tmp).glob("open-agent-*"))
        check(len(profiles) == 1, "expected one disposable profile")
        check(not (profiles[0] / "DevToolsActivePort").exists(), "debugging port")
        check("fresh" in command("read")["text"], "first visit")
        controls = command("snapshot")["controls"]
        check([c["name"] for c in controls] == ["Find", "Apply", "Next"], "controls")
        field, button, link = (c["ref"] for c in controls)
        query = 'café "quoted" 🦊'
        check(command("fill", field, query) == {"ok": True}, "fill")
        check(query not in command("read")["text"], "field value disclosed")
        check(command("click", button) == {"ok": True}, "click")
        check(command("wait", "Matches " + query) == {"ok": True}, "dynamic text")
        samples = []
        before_reads = size
        for _ in range(30):
            before = time.perf_counter()
            check(query in command("read")["text"], "warm read")
            samples.append(time.perf_counter() - before)
        full_bytes = size
        for _ in range(30):
            check(command("changes") == {"unchanged": True}, "redundant text")
        delta_bytes = size - full_bytes
        check(command("click", link) == {"ok": True}, "link")
        check(command("wait", "Second page") == {"ok": True}, "follow link")
        first = command("changes")
        check(len(first["text"]) == 4000, "read budget")
        check(command("read", str(first["next"]))["text"].endswith("done"), "paging")
        check(command("open", url) == {"origin": origin}, "return")
        check("returning" in command("read")["text"], "lost in-run storage")
        check(command("click", button) == {"error": "stale_ref"}, "stale ref")
        proc.stdin.close()
        check(proc.wait(timeout=10) == 1, "stream error status")
        check(not proc.stderr.read() and not proc.stdout.read(), "unexpected output")
    finally:
        watchdog.cancel()
        if proc.poll() is None:
            proc.kill()
            proc.wait()
    check(not profiles[0].exists(), "profile not removed")
    check("fresh" in json.loads(invoke("--isolated", "read", url))["text"],
          "cross-run storage")
    check(len(json.loads(invoke("--isolated", "snapshot", url))["controls"]) == 3,
          "one-shot snapshot")
    check(not list(Path(tmp).glob("open-agent-*")), "leftover profiles")
    print(json.dumps(dict(commands=count, bytes_out=size, full_bytes=full_bytes-before_reads, delta_bytes=delta_bytes, cold_open_ms=round(cold*1000, 2),
                          warm_reads=len(samples), median_ms=round(statistics.median(samples)*1000, 2),
                          p95_ms=round(sorted(samples)[28]*1000, 2))))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli", type=Path)
    args = parser.parse_args()
    with ThreadingHTTPServer(("127.0.0.1", 0), Fixture) as server, tempfile.TemporaryDirectory() as tmp:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        try:
            verify(args.cli.resolve(strict=True), f"http://127.0.0.1:{server.server_port}", tmp)
        finally:
            server.shutdown()
