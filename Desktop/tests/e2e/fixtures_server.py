"""Loopback HTTP + WebSocket (/ext) fixture server for P0 parity scenarios.

Serves deterministic local fixture pages (never containing banned brand strings)
and provides the RFC 6455 WebSocket channel (/ext) used by the MV3 test extension.
"""

from __future__ import annotations

import base64
import hashlib
import html
import http.server
import json
import queue
import shutil
import socket
import struct
import tempfile
import threading
import time
from pathlib import Path
from typing import Any
from urllib.parse import parse_qs, urlparse

from protocol import wait_until

_WS_MAGIC = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
_TESTEXT_SRC = Path(__file__).resolve().parent / "fixtures" / "testext"


def _html_doc(title: str, body: str, *, head_extra: str = "") -> bytes:
    return f"""<!doctype html>
<html lang="en">
<head>
  <meta charset="utf-8" />
  <title>{html.escape(title)}</title>
  <style>
    :root {{ color-scheme: light dark; }}
    * {{ box-sizing: border-box; }}
    html, body {{
      margin: 0; padding: 0; width: 100%; height: 100%;
      font-family: system-ui, -apple-system, sans-serif;
      background: #f5f6fa; color: #18181b;
    }}
    main {{ padding: 24px 32px; }}
    a {{ display: inline-block; padding: 10px 16px; margin: 8px 8px 8px 0;
         background: #2563eb; color: #ffffff; text-decoration: none; border-radius: 8px; }}
    input {{ padding: 8px 12px; font-size: 14px; border: 1px solid #cbd5e1; border-radius: 6px; }}
    @media (prefers-color-scheme: dark) {{
      html, body {{ background: #141417; color: #f4f4f5; }}
    }}
  </style>
  {head_extra}
</head>
<body>
  <main>
    {body}
  </main>
</body>
</html>
""".encode("utf-8")


def _ws_read_exact(sock: socket.socket, n: int) -> bytes:
    buf = bytearray()
    while len(buf) < n:
        chunk = sock.recv(n - len(buf))
        if not chunk:
            raise ConnectionError("WebSocket closed")
        buf.extend(chunk)
    return bytes(buf)


def _ws_recv_frame(sock: socket.socket) -> tuple[int, bytes]:
    hdr = _ws_read_exact(sock, 2)
    opcode = hdr[0] & 0x0F
    masked = bool(hdr[1] & 0x80)
    length = hdr[1] & 0x7F
    if length == 126:
        length = struct.unpack("!H", _ws_read_exact(sock, 2))[0]
    elif length == 127:
        length = struct.unpack("!Q", _ws_read_exact(sock, 8))[0]
    mask = _ws_read_exact(sock, 4) if masked else b""
    payload = _ws_read_exact(sock, length)
    if masked:
        payload = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
    return opcode, payload


def _ws_send_text(sock: socket.socket, text: str) -> None:
    payload = text.encode("utf-8")
    n = len(payload)
    if n < 126:
        header = bytes([0x81, n])
    elif n < 65536:
        header = struct.pack("!BBH", 0x81, 126, n)
    else:
        header = struct.pack("!BBQ", 0x81, 127, n)
    sock.sendall(header + payload)


def _ws_send_pong(sock: socket.socket, payload: bytes) -> None:
    n = len(payload)
    header = bytes([0x8A, n])
    sock.sendall(header + payload)


class FixtureServer:
    """Loopback HTTP fixture server + /ext WebSocket bridge for the test extension."""

    def __init__(self, host: str = "127.0.0.1", port: int = 0) -> None:
        self._lock = threading.Lock()
        self._ws_sock: socket.socket | None = None
        self._ws_connected = threading.Event()
        self._ws_next_id = 1
        self._pending: dict[int, queue.Queue[dict[str, Any]]] = {}
        self._temp_dirs: list[Path] = []

        server_ref = self

        class Handler(http.server.BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"

            def log_message(self, format: str, *args: Any) -> None:
                return

            def _send_html(self, body: bytes, extra_headers: list[tuple[str, str]] | None = None) -> None:
                self.send_response(200)
                self.send_header("Content-Type", "text/html; charset=utf-8")
                self.send_header("Content-Length", str(len(body)))
                self.send_header("Cache-Control", "no-store")
                if extra_headers:
                    for k, v in extra_headers:
                        self.send_header(k, v)
                self.end_headers()
                self.wfile.write(body)

            def _handle_websocket(self) -> None:
                key = self.headers.get("Sec-WebSocket-Key")
                if not key:
                    self.send_response(400)
                    self.end_headers()
                    return
                accept = base64.b64encode(
                    hashlib.sha1((key + _WS_MAGIC).encode("ascii")).digest()
                ).decode("ascii")
                resp = (
                    "HTTP/1.1 101 Switching Protocols\r\n"
                    "Upgrade: websocket\r\n"
                    "Connection: Upgrade\r\n"
                    f"Sec-WebSocket-Accept: {accept}\r\n\r\n"
                )
                self.connection.sendall(resp.encode("ascii"))
                self.close_connection = True
                server_ref._attach_ws(self.connection)
                try:
                    while True:
                        opcode, payload = _ws_recv_frame(self.connection)
                        if opcode == 0x8:  # close
                            break
                        if opcode == 0x9:  # ping
                            _ws_send_pong(self.connection, payload)
                            continue
                        if opcode == 0x1:  # text
                            msg = json.loads(payload.decode("utf-8"))
                            server_ref._on_ws_message(msg)
                except (OSError, ConnectionError, json.JSONDecodeError):
                    pass
                finally:
                    server_ref._detach_ws(self.connection)

            def do_GET(self) -> None:
                parsed = urlparse(self.path)
                path = parsed.path
                qs = parse_qs(parsed.query)

                if path == "/ext" and (self.headers.get("Upgrade") or "").lower() == "websocket":
                    self._handle_websocket()
                    return

                if path == "/favicon.ico":
                    self.send_response(204)
                    self.send_header("Content-Length", "0")
                    self.end_headers()
                    return

                if path.startswith("/p/"):
                    name = path[len("/p/"):]
                    next_href = f"/p/{name}-2"
                    body = (
                        f"<h1>Page {html.escape(name)}</h1>"
                        f'<input id="draft" type="text" value="" />'
                        f'<div><a id="next" href="{html.escape(next_href)}">Next Page</a>'
                        f'<a id="g" href="/p/glance-target">Preview Target</a></div>'
                    )
                    self._send_html(_html_doc(f"Page {name}", body))
                    return

                if path.startswith("/h/"):
                    raw_n = path[len("/h/"):]
                    try:
                        n = int(raw_n)
                    except ValueError:
                        self.send_response(400)
                        self.send_header("Content-Length", "0")
                        self.end_headers()
                        return
                    body = (
                        f"<h1>History {n}</h1>"
                        f'<a id="next" href="/h/{n + 1}">Step {n + 1}</a>'
                    )
                    self._send_html(_html_doc(f"History {n}", body))
                    return

                if path == "/login":
                    acct = (qs.get("acct") or [""])[0]
                    body = (
                        f"<h1>Sign In</h1>"
                        f'<div id="status">signed-in:{html.escape(acct)}</div>'
                        f"<script>localStorage.setItem('acct', {json.dumps(acct)});</script>"
                    )
                    self._send_html(
                        _html_doc(f"Login {acct}", body),
                        extra_headers=[
                            ("Set-Cookie", f"acct={acct}; Path=/; Max-Age=86400; SameSite=Lax")
                        ],
                    )
                    return

                if path == "/whoami":
                    body = """<h1>Identity</h1>
<div id="cookie"></div>
<div id="storage"></div>
<script>
(function() {
  const m = document.cookie.match(/(?:^|;\\s*)acct=([^;]*)/);
  const c = m ? decodeURIComponent(m[1]) : "";
  const s = localStorage.getItem("acct") || "";
  document.getElementById("cookie").textContent = c;
  document.getElementById("storage").textContent = s;
  document.documentElement.dataset.cookie = c;
  document.documentElement.dataset.storage = s;
})();
</script>"""
                    self._send_html(_html_doc("Identity", body))
                    return

                if path == "/keys":
                    body = """<h1>Key Capture</h1>
<p>Press a modified key chord while this page has focus.</p>
<script>
(function() {
  const recorded = [];
  document.documentElement.dataset.keys = "[]";
  window.addEventListener("keydown", function(e) {
    if (e.ctrlKey || e.altKey || e.metaKey) {
      e.preventDefault();
      const parts = [];
      if (e.ctrlKey) parts.push("Ctrl");
      if (e.altKey) parts.push("Alt");
      if (e.shiftKey) parts.push("Shift");
      if (e.metaKey) parts.push("Meta");
      parts.push(e.key.length === 1 ? e.key.toUpperCase() : e.key);
      recorded.push(parts.join("+"));
      document.documentElement.dataset.keys = JSON.stringify(recorded);
    }
  }, true);
})();
</script>"""
                    self._send_html(_html_doc("Key Capture", body))
                    return

                if path == "/glance-src":
                    body = (
                        "<h1>Preview Source</h1>"
                        '<a id="g" href="/p/glance-target">Open Preview</a>'
                        '<a id="next" href="/glance-src-2">Next Source</a>'
                    )
                    self._send_html(_html_doc("Preview Source", body))
                    return

                if path == "/glance-src-2":
                    body = (
                        "<h1>Preview Source 2</h1>"
                        '<a id="g" href="/p/glance-target">Open Preview</a>'
                    )
                    self._send_html(_html_doc("Preview Source 2", body))
                    return

                self.send_response(404)
                self.send_header("Content-Length", "0")
                self.end_headers()

        self._httpd = http.server.ThreadingHTTPServer((host, port), Handler)
        self.port = int(self._httpd.server_address[1])
        self.base_url = f"http://fixture.test:{self.port}/"
        self.origin = f"http://fixture.test:{self.port}"
        self.alt_origin = f"http://alt.test:{self.port}"
        self._thread = threading.Thread(target=self._httpd.serve_forever, daemon=True)
        self._thread.start()

    def url(self, path: str) -> str:
        path = path.lstrip("/")
        return f"{self.base_url}{path}"

    def _attach_ws(self, sock: socket.socket) -> None:
        with self._lock:
            self._ws_sock = sock
            self._ws_connected.set()

    def _detach_ws(self, sock: socket.socket) -> None:
        with self._lock:
            if self._ws_sock is sock:
                self._ws_sock = None
                self._ws_connected.clear()

    def _on_ws_message(self, msg: dict[str, Any]) -> None:
        req_id = msg.get("req_id")
        with self._lock:
            q = self._pending.pop(req_id, None)
        if q is not None:
            q.put(msg)

    def wait_for_ext(self, timeout: float = 15.0) -> None:
        if not self._ws_connected.wait(timeout=timeout):
            raise TimeoutError("Test extension did not connect to /ext WebSocket")

    def reset_ext_connection(self) -> None:
        with self._lock:
            if self._ws_sock is not None:
                try:
                    self._ws_sock.close()
                except OSError:
                    pass
                self._ws_sock = None
            self._ws_connected.clear()

    def ext_query(self, payload: dict[str, Any], timeout: float = 15.0) -> Any:
        self.wait_for_ext(timeout=timeout)
        with self._lock:
            sock = self._ws_sock
            if sock is None:
                raise ConnectionError("Test extension WebSocket disconnected")
            req_id = self._ws_next_id
            self._ws_next_id += 1
            q: queue.Queue[dict[str, Any]] = queue.Queue(maxsize=1)
            self._pending[req_id] = q
            msg = dict(payload)
            msg["req_id"] = req_id
            _ws_send_text(sock, json.dumps(msg))
        try:
            reply = q.get(timeout=timeout)
        except queue.Empty:
            with self._lock:
                self._pending.pop(req_id, None)
            raise TimeoutError(f"Test extension did not reply to {payload!r}")
        if not reply.get("ok"):
            raise RuntimeError(f"Test extension error on {payload!r}: {reply.get('error')}")
        return reply.get("result")

    def wait_for_ext_events(self, count: int) -> list[dict[str, Any]]:
        events = []

        def received() -> bool:
            events.extend(self.ext_query({"q": "events"}))
            return len(events) >= count

        wait_until(received, timeout=5, what=f"{count} extension events")
        # Round-trip through the browser before draining the tail of the batch.
        self.ext_query({"q": "tabs"})
        events.extend(self.ext_query({"q": "events"}))
        return events

    def prepare_test_extension(self, *, drop: str | None = None) -> Path:
        """Create a temp copy of fixtures/testext/ configured with this server's port."""
        tmp = Path(tempfile.mkdtemp(prefix="open-e2e-testext-"))
        self._temp_dirs.append(tmp)
        ext_dir = tmp / "testext"
        shutil.copytree(_TESTEXT_SRC, ext_dir)
        cfg = {
            "ws_url": f"ws://fixture.test:{self.port}/ext",
            "drop": drop,
        }
        (ext_dir / "config.json").write_text(json.dumps(cfg, indent=2) + "\n", encoding="utf-8")
        return ext_dir

    def close(self) -> None:
        self.reset_ext_connection()
        self._httpd.shutdown()
        self._httpd.server_close()
        for d in self._temp_dirs:
            shutil.rmtree(d, ignore_errors=True)
        self._temp_dirs.clear()
