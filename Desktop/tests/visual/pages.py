"""Fixture pages. Every page draws a magenta frame at its viewport edges, so the
detector can read from a captured frame where the painted content ends. No page
is white: a white area in a captured page is a flash."""

from __future__ import annotations

import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

COLORS = {"a": "#d9c8a8", "b": "#a8d9c0", "c": "#c3b1de", "d": "#e0b09c", "e": "#9cc4e0"}

PAGE = """<!doctype html><html><head><meta charset="utf-8"><title>Page {name}</title><style>
html {{ background: {color}; font: 16px -apple-system, sans-serif; color: #222; }}
body {{ margin: 0; padding: 40px; min-height: 100vh; box-sizing: border-box;
  background: repeating-linear-gradient(90deg, transparent 0 78px, #0002 78px 80px),
              repeating-linear-gradient(0deg, transparent 0 78px, #0002 78px 80px), {color}; }}
#edge {{ position: fixed; inset: 0; border: 6px solid #ff00ff; pointer-events: none; }}
#box {{ position: fixed; left: 60px; top: 300px; width: 220px; height: 160px; background: #305070; color: #fff; }}
</style></head><body><h1>Page {name}</h1><p>Lorem ipsum dolor sit amet, consectetur adipiscing elit.</p>
<p><a id="g" href="/c?glance">Open page c</a></p><div id="box">box {name}</div><div id="edge"></div></body></html>"""


class Handler(BaseHTTPRequestHandler):
    def do_GET(self) -> None:
        name = self.path.lstrip("/").split("?")[0]
        if name not in COLORS:
            self.send_error(404)
            return
        body = PAGE.format(name=name, color=COLORS[name]).encode()
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args: object) -> None:
        pass


def serve() -> str:
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return f"http://fixture.test:{server.server_port}"
