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
PREFIX = 'a' * 3999
MIDDLE = '🦊' + 'b' * 3997
PAGING = f'<p>{PREFIX}{MIDDLE}</p><span hidden>private-marker</span><p>tail</p>'
LIMIT = '<p>' + 'x' * 99999 + '!</p><p>outside</p>'
DYNAMIC = """<!doctype html>
<button id="update">Update</button>
<input type="checkbox" aria-label="Enable">
<input type="radio" name="choice" aria-label="A" checked>
<input type="radio" name="choice" aria-label="B">
<form action="/private-marker"><button>Send</button></form>
<input type="text" aria-label="Find">
<button onclick="history.pushState({}, '', '/route')">Route</button>
<input type="checkbox" aria-label="All">
<div id="host"><button id="move">Move</button></div>
<p id="state">Ready</p>
<script>
document.querySelector('#update').onclick = () => setTimeout(() => {
  const inputs = document.querySelectorAll('input');
  inputs[0].checked = true;
  inputs[2].checked = true;
  document.forms[0].action = '/changed';
  inputs[3].replaceWith(inputs[3].cloneNode());
  inputs[4].indeterminate = true;
  const button = document.querySelector('#move');
  document.querySelector('#host').attachShadow({mode: 'open'}).append(button);
  document.querySelector('#state').textContent = 'Updated';
}, 25);
</script>"""
PAGES = {"/next": NEXT, "/paging": PAGING, "/limit": LIMIT, "/dynamic": DYNAMIC,
         # After a moment the page answers nobody for longer than the wait.
         "/busy": "<p>steady</p><script>setTimeout(() => { const x = new XMLHttpRequest();"
                  " x.open('GET', '/hold', false); x.send(); }, 700)</script>",
         "/label": '<button>' + 'x' * 99 + '🦊</button>'}


class Fixture(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        if self.path == "/hold":
            time.sleep(12)
        if self.path == "/slow":
            self.close_connection = True
            self.send_response(200)
            self.send_header("Content-Type", "text/html")
            self.end_headers()
            self.wfile.write(b"<p>first part</p>" + b" " * 2000)
            self.wfile.flush()
            return time.sleep(22)
        body = PAGES.get(self.path.partition("?")[0], HOME).encode()
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


def check(condition, message):
    if not condition:
        raise RuntimeError(message)


def verify(cli, origin, tmp):
    # An empty agent folder keeps this test away from the person's browser.
    env = dict(os.environ, TMPDIR=tmp, TEMP=tmp, TMP=tmp, OPEN_AGENT_DIR=tmp)
    url = origin + "/?private-marker#private-marker"

    def invoke(*args, data="", code=0):
        proc = subprocess.run([cli, *args], input=data.encode(), capture_output=True,
                              env=env, timeout=30)
        check(proc.returncode == code, f"unexpected exit {proc.returncode}: {args} {data[-200:]} {proc.stdout[-300:]}")
        check(not proc.stderr and b"private-marker" not in proc.stdout,
              "unexpected diagnostics or private data")
        return proc.stdout

    check(b"--isolated" in invoke("--help"), "missing help")
    check(json.loads(invoke("read", url, code=1)) == {"error": "not_running"},
          "connected mode without a browser")
    for args in (["read", "file:///private-marker"], ["--isolated"],
                 ["--isolated", "--file", tmp + "/missing", "run"],
                 ["--isolated", "read", "file:///private-marker"],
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

    def stream(path, *commands, code=0):
        data = ''.join(json.dumps(cmd) + '\n' for cmd in (["open", origin + path], *commands))
        lines = invoke("--isolated", "run", data=data, code=code).splitlines()
        check(len(lines) == len(commands) + 1 and json.loads(lines[0]) == {"origin": origin},
              f"unexpected replies for {path}: {lines}")
        return [json.loads(line) for line in lines[1:]]

    # The emoji straddles the first boundary. The line break before "tail" is
    # the last unit of the second chunk.
    pages = stream("/paging", ["read"], ["read", "3999"], ["read", "7999"],
                   ["changes"], ["read", "8003"], ["read", "8004"], code=1)
    check(pages == [{"text": PREFIX, "next": 3999}, {"text": MIDDLE + "\n", "next": 7999},
                    {"text": "tail"}, {"unchanged": True}, {"text": ""},
                    {"error": "invalid_offset"}], "UTF-16 paging or EOF")
    check(stream("/paging", ["read", "4000"], code=1) == [{"error": "invalid_offset"}],
          "read started inside a surrogate pair")
    check(stream("/label", ["snapshot"])[0]["controls"][0]["name"] == "x" * 99 + "…",
          "snapshot split a surrogate pair")
    check(stream("/limit", ["wait", "outside"], ["wait", "missing"], code=1) ==
          [{"ok": True}, {"error": "wait_timeout"}], "wait in a long page")

    began = time.monotonic()
    check(stream("/busy", ["wait", "never"], code=1) == [{"error": "wait_timeout"}], "wait on a busy page")
    check(time.monotonic() - began < 11, "a wait of 5 seconds passed its limit")
    slow = invoke("--isolated", "run", data=json.dumps(["open", origin + "/slow"]) + '\n["read"]\n').splitlines()
    check([json.loads(line) for line in slow] == [{"origin": origin, "loading": True}, {"text": "first part"}],
          f"slow page: {slow}")

    update = (["snapshot"], ["click", "@1"], ["wait", "Updated"])
    stale = {"error": "stale_ref"}
    # @9 only moved into a shadow root. It is the same button.
    check(stream("/dynamic", *update, ["click", "@9"])[-1] == {"ok": True}, "moved control")
    for action in (["click", "@2"], ["click", "@3"], ["click", "@4"],
                   ["click", "@5"], ["fill", "@6", "test"], ["click", "@8"]):
        replies = stream("/dynamic", *update, action, code=1)
        check(replies[1:] == [{"ok": True}, {"ok": True}, stale],
              f"stale action after page update: {action}")
    old, before, _, _, changed, after, click, final, expired = stream(
        "/dynamic", ["read"], *update, ["changes"], ["snapshot"], ["click", "@2"],
        ["snapshot"], ["click", "@6"], code=1)
    check(old["text"].split() == ["Update", "Send", "Route", "Move", "Ready"] and
          changed["text"].split() == ["Update", "Send", "Route", "Move", "Updated"],
          "live text after update")
    # A control that stays keeps its reference. A replaced one gets a new one.
    check([c["ref"] for c in before["controls"]] == [f"@{n}" for n in range(1, 10)] and
          [c["ref"] for c in after["controls"]] ==
          ["@1", "@2", "@3", "@4", "@5", "@10", "@7", "@8", "@9"], "stable references")
    for snapshot, expected in ((before, [False, True, False, False]),
                               (after, [True, False, True, False]),
                               (final, [False, False, True, False])):
        check([c["checked"] for c in snapshot["controls"] if "checked" in c] == expected,
              "snapshot did not reflect live control state")
    check(click == {"ok": True} and expired == stale, "snapshot reference lifetime")
    check(stream("/dynamic", ["snapshot"], ["click", "@7"], ["click", "@1"], code=1)[-1]
          == stale, "ref survived same-document navigation")

    check(stream("/", ["snapshot"], ["fill", "@4", "guess"], code=1)[-1] ==
          {"error": "protected_field"}, "typed into a password field")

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
        check([(c["role"], c["name"]) for c in controls] ==
              [("textbox", "Find"), ("button", "Apply"), ("link", "Next"),
               ("textbox", ""), ("textbox", ""), ("button", "Choose File"),
               ("button", "Unsafe"), ("textbox", ""), ("link", "Unsafe")], "controls")
        field, button, link = (c["ref"] for c in controls[:3])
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
    check(len(json.loads(invoke("--isolated", "snapshot", url))["controls"]) == 9,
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
