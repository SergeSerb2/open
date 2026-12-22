"""Loopback HTTP + WebSocket (/ext) fixture server for P0 parity scenarios.

Serves deterministic local fixture pages (never containing banned brand strings)
and provides the RFC 6455 WebSocket channel (/ext) used by the MV3 test extension.
"""

from __future__ import annotations

import base64
import email.utils
import hashlib
import html
import http.server
import json
import math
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


def _make_sine_wav_bytes(duration_s: float = 5.0, freq_hz: float = 440.0, rate: int = 8000) -> bytes:
    """Build a valid uncompressed 16-bit mono PCM WAV tone for media tests."""
    num_samples = int(duration_s * rate)
    samples = bytearray()
    for i in range(num_samples):
        val = int(12000 * math.sin(2.0 * math.pi * freq_hz * i / rate))
        samples.extend(struct.pack("<h", val))
    data_size = len(samples)
    header = struct.pack(
        "<4sI4s4sIHHIIHH4sI",
        b"RIFF",
        36 + data_size,
        b"WAVE",
        b"fmt ",
        16,
        1,  # PCM
        1,  # mono
        rate,
        rate * 2,
        2,
        16,
        b"data",
        data_size,
    )
    return header + bytes(samples)


_SINE_WAV_BYTES = _make_sine_wav_bytes()


class FixtureServer:
    """Loopback HTTP fixture server + /ext WebSocket bridge for the test extension."""

    def __init__(self, host: str = "127.0.0.1", port: int = 0) -> None:
        self._lock = threading.Lock()
        self._ws_sock: socket.socket | None = None
        self._ws_connected = threading.Event()
        self._ws_next_id = 1
        self._pending: dict[int, queue.Queue[dict[str, Any]]] = {}
        self._temp_dirs: list[Path] = []
        self.rss_drop_ids: set[str] = set()
        self.rss_flaky_fail: bool = False
        self.share_store: dict[str, dict[str, Any]] = {}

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

            def do_POST(self) -> None:
                if self.path != "/route-post":
                    self.send_error(404)
                    return
                body = self.rfile.read(int(self.headers["Content-Length"])).decode("utf-8")
                self._send_html(_html_doc("POST received", f"<p id='received'>{html.escape(body)}</p>"))

            def do_GET(self) -> None:
                parsed = urlparse(self.path)
                path = parsed.path
                qs = parse_qs(parsed.query)

                if path == "/ext" and (self.headers.get("Upgrade") or "").lower() == "websocket":
                    self._handle_websocket()
                    return

                if path == "/cookie-seed":
                    self._send_html(_html_doc("Seed", "Seed"), [
                        ("Set-Cookie", "probe=present; SameSite=None; Secure; Path=/"),
                    ])
                    return

                if path == "/cookie-probe":
                    cookies = self.headers.get("Cookie", "").split("; ")
                    status = "received" if "probe=present" in cookies else "absent"
                    self._send_html(_html_doc("Probe", (
                        f'<script>parent.postMessage("{status}", "*")</script>'
                    )))
                    return

                if path == "/favicon.ico":
                    self.send_response(204)
                    self.send_header("Content-Length", "0")
                    self.end_headers()
                    return

                if path == "/receipt.txt":
                    data = b"Page receipt"
                    self.send_response(200)
                    self.send_header("Content-Type", "text/plain; charset=utf-8")
                    self.send_header("Content-Length", str(len(data)))
                    self.end_headers()
                    self.wfile.write(data)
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
                    if name == "little-1":
                        body += '<a id="save" href="/receipt.txt" download="receipt.txt">Save receipt</a>'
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

                if path == "/peek-src":
                    # Links to this site, to another site and to its sign-in page.
                    other = f"http://alt.test:{server_ref.port}"
                    body = (
                        "<h1>Peek Source</h1>"
                        f'<p><a id="cross" href="{other}/p/alt">Other site</a></p>'
                        '<p><a id="same" href="/p/same">This site</a></p>'
                        f'<p><a id="signin" href="{other}/p/oauth/authorize">Sign in</a></p>'
                        f'<p><a id="blank" target="_blank" href="{other}/p/blank">Other site, new tab</a></p>'
                        '<p><a id="size" href="/peek-size">Page that notes its sizes</a></p>'
                    )
                    self._send_html(_html_doc("Peek Source", body))
                    return

                if path == "/to-signin":
                    self.send_response(302)
                    self.send_header("Location", "/p/oauth/authorize")
                    self.send_header("Content-Length", "0")
                    self.end_headers()
                    return

                if path.startswith("/checkout/"):
                    self._send_html(_html_doc("Checkout", "<h1>Checkout</h1>"))
                    return

                if path == "/peek-frame":
                    # A click anywhere in this frame is a click on the link.
                    self._send_html(_html_doc("Peek Frame", (
                        '<a href="/p/glance-target" style="position:fixed;inset:0">Open Preview</a>')))
                    return

                if path == "/peek-size":
                    # Automation scripts run in their own world, so the page keeps its sizes in the DOM.
                    body = """<h1>Peek Size</h1><a id="g" href="/p/glance-target">Open Preview</a><script>
const sizes = [];
function note() {
  const size = innerWidth + "x" + innerHeight;
  if (sizes.at(-1) !== size) sizes.push(size);
  document.documentElement.dataset.sizes = JSON.stringify(sizes);
}
note();
addEventListener("resize", note);
</script>"""
                    self._send_html(_html_doc("Peek Size", body))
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

                if path == "/boost-zap":
                    body = (
                        "<h1>Boost Zap Fixture</h1>"
                        '<div id="ad-banner" style="padding:12px;background:#e11d48;color:#fff">Promo Banner</div>'
                        '<div id="keep-me">Main Content</div>'
                    )
                    self._send_html(_html_doc("Boost Zap Fixture", body))
                    return

                if path in ("/route-start", "/route-middle"):
                    dest = "b.test:{}/route-middle" if path == "/route-start" else "a.test:{}/p/route-end"
                    self.send_response(302)
                    self.send_header("Location", "http://" + dest.format(server_ref.port))
                    self.send_header("Content-Length", "0")
                    self.end_headers()
                    return

                if path == "/permission-frame":
                    self._send_html(_html_doc("Embedded permission", """
<script>
navigator.permissions.query({name: "notifications"}).then(status => {
    parent.postMessage(status.state, "http://localhost:PORT");
});
</script>""".replace("PORT", str(server_ref.port))))
                    return

                if path == "/permission-worker.js":
                    body = b"""
self.onmessage = event => event.source.postMessage(Notification.permission);
"""
                    self.send_response(200)
                    self.send_header("Content-Type", "text/javascript")
                    self.send_header("Content-Length", str(len(body)))
                    self.end_headers()
                    self.wfile.write(body)
                    return

                if path == "/route-origin":
                    alt_dest = f"http://alt.test:{server_ref.port}/p/route-dest"
                    body = (
                        "<h1>Route Origin</h1>"
                        f'<a id="ext-alt" href="{html.escape(alt_dest)}">Go Alt</a>'
                    )
                    self._send_html(_html_doc("Route Origin", body))
                    return

                if path == "/tone.wav":
                    self.send_response(200)
                    self.send_header("Content-Type", "audio/wav")
                    self.send_header("Content-Length", str(len(_SINE_WAV_BYTES)))
                    self.send_header("Cache-Control", "no-store")
                    self.end_headers()
                    self.wfile.write(_SINE_WAV_BYTES)
                    return

                if path == "/media":
                    title = (qs.get("title") or ["Fixture Track"])[0]
                    artist = (qs.get("artist") or ["Fixture Artist"])[0]
                    minimal = (qs.get("minimal") or ["0"])[0] == "1"
                    seek = (qs.get("seek") or ["0"])[0] == "1"
                    pip = (qs.get("pip") or ["0"])[0] == "1"
                    pip_markup = (
                        '<canvas id="pip-canvas" width="64" height="64"></canvas>'
                        '<video id="pip-video" muted playsinline width="64" height="64"></video>'
                        '<button id="enter-pip" type="button">Enter PiP</button>'
                        '<button id="exit-pip" type="button">Exit PiP</button>'
                        if pip
                        else ""
                    )
                    body = f"""<h1>{html.escape(title)}</h1>
<audio id="player" src="/tone.wav" loop controls></audio>
<button id="play" type="button">Play</button>
<div id="next-count">0</div>
{pip_markup}
<script>
(function() {{
  document.addEventListener("check-worker", () => {{
    navigator.serviceWorker.onmessage = e => {{ document.body.dataset.worker = e.data }};
    navigator.serviceWorker.register("/permission-worker.js")
      .then(() => navigator.serviceWorker.ready)
      .then(reg => reg.active.postMessage("read"))
      .catch(e => {{ document.body.dataset.worker = e.message }});
  }});
  const player = document.getElementById("player");
  const minimal = {json.dumps(minimal)};
  const enableSeek = {json.dumps(seek)};
  const enablePip = {json.dumps(pip)};
  let nextCount = 0;
  function syncPosition() {{
    if (!enableSeek || !("mediaSession" in navigator) || !Number.isFinite(player.duration) || player.duration <= 0) {{
      return;
    }}
    navigator.mediaSession.setPositionState({{
      duration: player.duration,
      playbackRate: player.playbackRate,
      position: Math.min(player.currentTime, player.duration),
    }});
  }}
  if (enableSeek) {{
    player.addEventListener("loadedmetadata", syncPosition);
    player.addEventListener("seeked", syncPosition);
    player.addEventListener("play", syncPosition);
  }}
  document.getElementById("play").addEventListener("click", async () => {{
    await player.play();
    if ("mediaSession" in navigator) {{
      navigator.mediaSession.metadata = new MediaMetadata({{
        title: {json.dumps(title)},
        artist: {json.dumps(artist)},
      }});
      navigator.mediaSession.setActionHandler("play", () => player.play());
      navigator.mediaSession.setActionHandler("pause", () => player.pause());
      if (!minimal) {{
        navigator.mediaSession.setActionHandler("nexttrack", () => {{
          nextCount += 1;
          document.getElementById("next-count").textContent = String(nextCount);
        }});
        navigator.mediaSession.setActionHandler("previoustrack", () => {{}});
      }}
      if (enableSeek) {{
        navigator.mediaSession.setActionHandler("seekto", details => {{
          if (details && typeof details.seekTime === "number") {{
            player.currentTime = details.seekTime;
            syncPosition();
          }}
        }});
        syncPosition();
      }}
    }}
  }});
  if (enablePip) {{
    const canvas = document.getElementById("pip-canvas");
    const ctx2d = canvas.getContext("2d");
    let tick = 0;
    const draw = () => {{
      ctx2d.fillStyle = (tick++ % 2 === 0) ? "#2563eb" : "#16a34a";
      ctx2d.fillRect(0, 0, 64, 64);
    }};
    draw();
    window.setInterval(draw, 250);
    const video = document.getElementById("pip-video");
    document.getElementById("enter-pip").addEventListener("click", async () => {{
      if (!video.srcObject) {{
        video.srcObject = canvas.captureStream(5);
      }}
      await video.play();
      await video.requestPictureInPicture();
    }});
    document.getElementById("exit-pip").addEventListener("click", async () => {{
      if (document.pictureInPictureElement) {{
        await document.exitPictureInPicture();
      }}
    }});
  }}
}})();
</script>"""
                    self._send_html(_html_doc(title, body))
                    return

                if path == "/download-trigger":
                    body = (
                        "<h1>Download Fixture</h1>"
                        '<a id="start-download" href="/download-slow" download="slow-fixture.bin">Start Download</a>'
                    )
                    self._send_html(_html_doc("Download Fixture", body))
                    return

                if path == "/download-slow":
                    chunk_size = 16384
                    chunks = min(100, max(5, int((qs.get("chunks") or ["40"])[0])))
                    delay_ms = min(1000, max(20, int((qs.get("delay_ms") or ["150"])[0])))
                    total_size = chunk_size * chunks
                    start = 0
                    range_hdr = self.headers.get("Range")
                    if range_hdr and range_hdr.startswith("bytes="):
                        try:
                            start = int(range_hdr[len("bytes="):].split("-")[0] or "0")
                        except ValueError:
                            start = 0
                    start = max(0, min(start, total_size))
                    remaining = total_size - start
                    if start > 0:
                        self.send_response(206)
                        self.send_header("Content-Range", f"bytes {start}-{total_size - 1}/{total_size}")
                    else:
                        self.send_response(200)
                    self.send_header("Content-Type", "application/octet-stream")
                    self.send_header("Content-Disposition", 'attachment; filename="slow-fixture.bin"')
                    self.send_header("Accept-Ranges", "bytes")
                    self.send_header("Content-Length", str(remaining))
                    self.send_header("Cache-Control", "no-store")
                    self.end_headers()
                    payload_chunk = b"O" * chunk_size
                    sent = 0
                    try:
                        while sent < remaining:
                            n = min(chunk_size, remaining - sent)
                            self.wfile.write(payload_chunk[:n])
                            self.wfile.flush()
                            sent += n
                            time.sleep(delay_ms / 1000.0)
                    except OSError:
                        pass
                    return

                if path == "/slow":
                    delay_ms = min(10000, max(100, int((qs.get("ms") or ["3600"])[0])))
                    head_chunk = b"<!doctype html><html><head><title>Slow Page</title></head><body><h1>Loading...</h1>"
                    tail_chunk = b"<p id='done'>Finished</p></body></html>"
                    total_len = len(head_chunk) + len(tail_chunk)
                    self.send_response(200)
                    self.send_header("Content-Type", "text/html; charset=utf-8")
                    self.send_header("Content-Length", str(total_len))
                    self.send_header("Cache-Control", "no-store")
                    self.end_headers()
                    self.wfile.write(head_chunk)
                    self.wfile.flush()
                    time.sleep(delay_ms / 1000.0)
                    try:
                        self.wfile.write(tail_chunk)
                        self.wfile.flush()
                    except OSError:
                        pass
                    return

                if path == "/anim":
                    head_extra = (
                        "<style>"
                        "@keyframes spin { from { transform: rotate(0deg); } to { transform: rotate(360deg); } }"
                        "#spinner { width: 48px; height: 48px; background: #2563eb; animation: spin 0.5s linear infinite; }"
                        "</style>"
                    )
                    self._send_html(_html_doc("Animated Page", '<div id="spinner"></div>', head_extra=head_extra))
                    return

                if path == "/headers":
                    hdrs = {k.lower(): v for k, v in self.headers.items()}
                    hdrs_json = json.dumps(hdrs)
                    body = f"""<h1>Headers</h1>
<pre id="headers">{html.escape(hdrs_json)}</pre>
<script>
document.documentElement.dataset.headers = {json.dumps(hdrs_json)};
document.documentElement.dataset.gpc = String(Boolean(navigator.globalPrivacyControl));
</script>"""
                    self._send_html(_html_doc("Headers", body))
                    return

                if path == "/window-drag-plain":
                    self._send_html(_html_doc(
                        "Default selection",
                        '<div style="position:fixed;left:310px;top:0;font:24px monospace">Selectable text</div>'
                        '<div role="BUTTON" style="position:fixed;left:120px;top:0;width:60px;height:30px"></div>'
                        '<div onmousedown="event.preventDefault()" style="position:fixed;left:210px;top:0;width:60px;height:30px"></div>',
                    ))
                    return

                if path == "/window-drag":
                    head_extra = (
                        "<style>"
                        "html, body { margin: 0; padding: 0; width: 100%; height: 100%; user-select: none; }"
                        "#top-link { position: fixed; left: 320px; top: 4px; padding: 4px 10px; margin: 0; }"
                        "</style>"
                    )
                    body = '<a id="top-link" href="/p/drag-link-clicked">Top Link</a>'
                    self._send_html(_html_doc("Window Drag Fixture", body, head_extra=head_extra))
                    return

                if path == "/rss.xml":
                    pub = email.utils.formatdate(usegmt=True)
                    base = f"http://fixture.test:{server_ref.port}"
                    entries = [
                        ("rss-1", "RSS Item 1", f"{base}/p/rss-1"),
                        ("rss-2", "RSS Item 2", f"{base}/p/rss-2"),
                        ("rss-3", "RSS Item 3", f"{base}/p/rss-3"),
                        ("rss-bad", "Unsafe Item", "javascript:alert(1)"),
                    ]
                    items_xml = []
                    for guid, title, link in entries:
                        if guid in server_ref.rss_drop_ids:
                            continue
                        items_xml.append(
                            f"<item><title>{html.escape(title)}</title>"
                            f"<link>{html.escape(link)}</link>"
                            f"<guid>{html.escape(guid)}</guid>"
                            f"<pubDate>{pub}</pubDate></item>"
                        )
                    xml = (
                        '<?xml version="1.0" encoding="UTF-8"?>'
                        '<rss version="2.0"><channel>'
                        "<title>Fixture Feed</title>"
                        f"<link>{base}/</link>"
                        "<description>Local fixture feed</description>"
                        + "".join(items_xml)
                        + "</channel></rss>"
                    ).encode("utf-8")
                    self.send_response(200)
                    self.send_header("Content-Type", "application/rss+xml; charset=utf-8")
                    self.send_header("Content-Length", str(len(xml)))
                    self.send_header("Cache-Control", "no-store")
                    self.end_headers()
                    self.wfile.write(xml)
                    return

                if path == "/rss-flaky":
                    if server_ref.rss_flaky_fail:
                        err_body = b"<!doctype html><html><body><h1>503 Service Unavailable</h1></body></html>"
                        self.send_response(503)
                        self.send_header("Content-Type", "text/html; charset=utf-8")
                        self.send_header("Content-Length", str(len(err_body)))
                        self.end_headers()
                        self.wfile.write(err_body)
                        return
                    pub = email.utils.formatdate(usegmt=True)
                    base = f"http://fixture.test:{server_ref.port}"
                    xml = (
                        '<?xml version="1.0" encoding="UTF-8"?>'
                        '<rss version="2.0"><channel>'
                        "<title>Flaky Feed</title>"
                        f"<link>{base}/</link>"
                        f"<item><title>Flaky 1</title><link>{base}/p/flaky-1</link><guid>flaky-1</guid><pubDate>{pub}</pubDate></item>"
                        f"<item><title>Flaky 2</title><link>{base}/p/flaky-2</link><guid>flaky-2</guid><pubDate>{pub}</pubDate></item>"
                        "</channel></rss>"
                    ).encode("utf-8")
                    self.send_response(200)
                    self.send_header("Content-Type", "application/rss+xml; charset=utf-8")
                    self.send_header("Content-Length", str(len(xml)))
                    self.send_header("Cache-Control", "no-store")
                    self.end_headers()
                    self.wfile.write(xml)
                    return

                if path == "/rss-icon.svg":
                    svg = (
                        b'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16">'
                        b'<rect width="16" height="16" rx="3" fill="#e8590c"/>'
                        b'<circle cx="8" cy="8" r="4" fill="#fff"/>'
                        b"</svg>"
                    )
                    self.send_response(200)
                    self.send_header("Content-Type", "image/svg+xml")
                    self.send_header("Content-Length", str(len(svg)))
                    self.send_header("Cache-Control", "no-store")
                    self.end_headers()
                    self.wfile.write(svg)
                    return

                if path == "/rss-rich.xml":
                    now_ts = time.time()
                    pub_now = email.utils.formatdate(now_ts, usegmt=True)
                    pub_old = email.utils.formatdate(now_ts - 7200, usegmt=True)
                    base = f"http://fixture.test:{server_ref.port}"
                    items_xml = []
                    for i in range(1, 6):
                        items_xml.append(
                            f"<item><title>Rich Story {i}</title>"
                            f"<link>{base}/p/rich-{i}</link>"
                            f"<guid>rich-{i}</guid>"
                            f"<author>Reporter A</author>"
                            f"<pubDate>{pub_now}</pubDate></item>"
                        )
                    items_xml.append(
                        f"<item><title>Old Story 6</title>"
                        f"<link>{base}/p/rich-old</link>"
                        f"<guid>rich-old</guid>"
                        f"<author>Reporter B</author>"
                        f"<pubDate>{pub_old}</pubDate></item>"
                    )
                    xml = (
                        '<?xml version="1.0" encoding="UTF-8"?>'
                        '<rss version="2.0"><channel>'
                        "<title>Rich Desk Feed</title>"
                        f"<link>{base}/</link>"
                        f"<image><url>{base}/rss-icon.svg</url></image>"
                        "<description>Rich fixture feed</description>"
                        + "".join(items_xml)
                        + "</channel></rss>"
                    ).encode("utf-8")
                    self.send_response(200)
                    self.send_header("Content-Type", "application/rss+xml; charset=utf-8")
                    self.send_header("Content-Length", str(len(xml)))
                    self.send_header("Cache-Control", "no-store")
                    self.end_headers()
                    self.wfile.write(xml)
                    return

                if path == "/rss-alt.xml":
                    pub_now = email.utils.formatdate(usegmt=True)
                    base = f"http://fixture.test:{server_ref.port}"
                    xml = (
                        '<?xml version="1.0" encoding="UTF-8"?>'
                        '<rss version="2.0"><channel>'
                        "<title>Alt Desk Feed</title>"
                        f"<link>{base}/</link>"
                        f"<item><title>Alt Story 1</title><link>{base}/p/alt-1</link><guid>alt-1</guid><pubDate>{pub_now}</pubDate></item>"
                        f"<item><title>Alt Story 2</title><link>{base}/p/alt-2</link><guid>alt-2</guid><pubDate>{pub_now}</pubDate></item>"
                        "</channel></rss>"
                    ).encode("utf-8")
                    self.send_response(200)
                    self.send_header("Content-Type", "application/rss+xml; charset=utf-8")
                    self.send_header("Content-Length", str(len(xml)))
                    self.send_header("Cache-Control", "no-store")
                    self.end_headers()
                    self.wfile.write(xml)
                    return

                if path == "/rss-slow.xml":
                    delay_ms = min(5000, max(100, int((qs.get("delay") or ["1200"])[0])))
                    time.sleep(delay_ms / 1000.0)
                    pub_now = email.utils.formatdate(usegmt=True)
                    base = f"http://fixture.test:{server_ref.port}"
                    xml = (
                        '<?xml version="1.0" encoding="UTF-8"?>'
                        '<rss version="2.0"><channel>'
                        "<title>Slow Old Feed</title>"
                        f"<link>{base}/</link>"
                        f"<item><title>Slow Story 1</title><link>{base}/p/slow-1</link><guid>slow-1</guid><pubDate>{pub_now}</pubDate></item>"
                        "</channel></rss>"
                    ).encode("utf-8")
                    self.send_response(200)
                    self.send_header("Content-Type", "application/rss+xml; charset=utf-8")
                    self.send_header("Content-Length", str(len(xml)))
                    self.send_header("Cache-Control", "no-store")
                    self.end_headers()
                    self.wfile.write(xml)
                    return

                if path == "/rss-error":
                    err_body = b"<!doctype html><html><body>Not an RSS feed</body></html>"
                    self.send_response(200)
                    self.send_header("Content-Type", "text/html; charset=utf-8")
                    self.send_header("Content-Length", str(len(err_body)))
                    self.end_headers()
                    self.wfile.write(err_body)
                    return

                if path.startswith("/api/shares/"):
                    share_id = path[len("/api/shares/"):].strip("/").upper()
                    rec = server_ref.share_store.get(share_id)
                    if rec is None:
                        self.send_response(404)
                        self.send_header("Content-Length", "0")
                        self.end_headers()
                        return
                    payload = json.dumps(rec).encode("utf-8")
                    self.send_response(200)
                    self.send_header("Content-Type", "application/json; charset=utf-8")
                    self.send_header("Content-Length", str(len(payload)))
                    self.send_header("Cache-Control", "no-store")
                    self.end_headers()
                    self.wfile.write(payload)
                    return

                if path.startswith("/space/") or path.startswith("/folder/") or path.startswith("/split/"):
                    self._send_html(_html_doc("Share Page", "<h1>Shared Item</h1>"))
                    return

                self.send_response(404)
                self.send_header("Content-Length", "0")
                self.end_headers()

        self._httpd = http.server.ThreadingHTTPServer((host, port), Handler)
        self.port = int(self._httpd.server_address[1])
        self.base_url = f"http://fixture.test:{self.port}/"
        self.origin = f"http://fixture.test:{self.port}"
        self.alt_origin = f"http://alt.test:{self.port}"
        # Secure-context APIs are available over HTTP on loopback.
        self.loopback_origin = f"http://127.0.0.1:{self.port}"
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
