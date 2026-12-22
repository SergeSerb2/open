"""Protocol v1 backend for Open Desktop (NDJSON over Unix socket / named pipe).

Framing is derived from Unified/tests/e2e/open_client.py, rewritten for
Automation Socket Protocol v1 (docs/desktop/scenarios/PROTOCOL.md).
"""

from __future__ import annotations

import base64
import contextlib
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import urllib.request
import uuid
from pathlib import Path
from typing import Any
from urllib.parse import urlsplit

from protocol import (
    CLOSED_ERROR_CODES,
    PROTOCOL_VERSION,
    ProtocolError,
    WaitTimeoutError,
    wait_until,
)

MAX_LINE_BYTES = 16 * 1024 * 1024

# P1 protocol commands (PROTOCOL.md §12). When the connected Open Desktop binary
# does not advertise one of these in hello.implemented, OpenBackend.call fails
# with `not_implemented` (the declared red-for-the-right-reason verdict).
P1_COMMANDS = frozenset(
    {
        "archive.advance",
        "archive.wake",
        "archive.keeps",
        "archive.list",
        "archive.restore",
        "archive.delete",
        "archive.clear",
        "library.toggle",
        "library.state",
        "library.customize",
        "library.set_tab_hidden",
        "library.history_items",
        "library.history_restore",
        "little_window.open",
        "little_window.state",
        "little_window.open_in_space",
        "space_routing.set_rules",
        "space_routing.list_rules",
        "space_routing.match",
        "space_routing.open_external",
        "boosts.create",
        "boosts.update",
        "boosts.state",
        "boosts.import_shared",
        "live_folder.create",
        "live_folder.get",
        "live_folder.refresh",
        "site_control.open",
        "site_control.close",
        "site_control.state",
        "site_control.set_permission",
        "site_control.toggle_permission",
        "media.state",
        "media.action",
        "welcome.state",
        "welcome.advance",
        "settings.open",
        "settings.state",
        "settings.filter",
        "settings.select_layout",
        "settings.set_recommended_perf",
        "settings.close",
        "migration.import_bookmarks",
        "migration.import_arc_sidebar",
        "share.serialize_space",
        "share.parse_url",
        "share.validate_document",
        "share.overlay_state",
        "share.overlay_accept",
        "popover.open",
        "popover.state",
        "about.open",
        "about.state",
        "about.copy_info",
        "about.close",
        "window_drag.drag_content",
        "device_sync.project",
        "device_sync.apply",
        "essentials.list",
        "ui.rename_tab",
        "ui.loading_indicator",
        "ui.show_toast",
        "ui.menu_bar",
        "ui.app_menu",
        "integrations.show_panel",
        "integrations.panel_state",
        "integrations.panel_action",
        "integrations.set_pill",
        "perf.idle_state",
        "security.defaults",
    }
)

P1_PREFS = frozenset(
    {
        "archive.hours",
        "library.enabled",
        "library.history.closed_tabs",
        "boosts.enabled",
        "media.controls_enabled",
        "migration.bookmarks_as_pinned_folders",
        "migration.bookmarks_max_tabs",
        "share.base_url",
        "sidebar.on_right",
        "window_drag.enabled",
        "device_sync.normal_tabs",
        "spaces.separate_essentials",
        "tabs.rename_tabs",
        "view.enable_loading_indicator",
        "integrations.enabled",
        "integrations.google_calendar.enabled",
        "integrations.google_calendar.prompted",
        "privacy.global_privacy_control",
        "welcome.seen",
    }
)


if sys.platform == "win32":
    import _winapi

    class WindowsPipe:
        """Byte-mode named pipe with bounded overlapped reads and writes."""

        def __init__(self, path: str) -> None:
            self.handle = _winapi.CreateFile(
                path, _winapi.GENERIC_READ | _winapi.GENERIC_WRITE,
                0, 0, _winapi.OPEN_EXISTING, _winapi.FILE_FLAG_OVERLAPPED, 0,
            )

        def settimeout(self, seconds: float) -> None:
            self.timeout = seconds

        def gettimeout(self) -> float:
            return self.timeout

        def close(self) -> None:
            if self.handle is not None:
                _winapi.CloseHandle(self.handle)
                self.handle = None

        def _finish(self, op: Any, status: int) -> int:
            try:
                if status == _winapi.ERROR_IO_PENDING:
                    result = _winapi.WaitForSingleObject(op.event, int(self.timeout * 1000))
                    if result == _winapi.WAIT_TIMEOUT:
                        raise TimeoutError("Open automation pipe timed out")
            except BaseException:
                op.cancel()
                raise
            finally:
                size, error = op.GetOverlappedResult(True)
            if error:
                raise OSError(f"Open automation pipe failed with Win32 error {error}")
            return size

        def recv(self, size: int) -> bytes:
            op, status = _winapi.ReadFile(self.handle, size, overlapped=True)
            self._finish(op, status)
            return op.getbuffer()

        def sendall(self, data: bytes) -> None:
            if self._finish(*_winapi.WriteFile(self.handle, data, overlapped=True)) != len(data):
                raise ConnectionError("Short write on Open automation pipe")


class OpenSocketClient:
    """Persistent Protocol v1 NDJSON connection over a Unix socket or Windows pipe."""

    def __init__(self, sock: socket.socket | WindowsPipe, timeout: float = 120.0) -> None:
        self._sock = sock
        self._sock.settimeout(timeout)
        self._buffer = b""
        self._next_id = 1
        self._events: list[dict[str, Any]] = []

    @classmethod
    def connect(cls, socket_path: str, timeout: float = 120.0) -> "OpenSocketClient":
        if sys.platform == "win32":
            return cls(WindowsPipe(socket_path), timeout=timeout)
        if not hasattr(socket, "AF_UNIX"):
            raise OSError("Python build lacks AF_UNIX support")
        sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        sock.settimeout(timeout)
        sock.connect(socket_path)
        return cls(sock, timeout=timeout)

    @classmethod
    def wait_for(
        cls,
        socket_path: str,
        *,
        deadline_s: float = 60.0,
        poll_s: float = 0.2,
        timeout: float = 120.0,
    ) -> "OpenSocketClient":
        end = time.monotonic() + deadline_s
        last_error: BaseException | None = None
        while time.monotonic() < end:
            client: OpenSocketClient | None = None
            try:
                client = cls.connect(socket_path, timeout=10.0)
                hello = client.call("hello")
                if hello.get("protocol") != PROTOCOL_VERSION:
                    raise ProtocolError(
                        "hello",
                        "internal",
                        f"Expected protocol {PROTOCOL_VERSION}, got {hello.get('protocol')!r}",
                    )
                client._sock.settimeout(timeout)
                return client
            except (OSError, ConnectionError, ProtocolError, json.JSONDecodeError) as e:
                if client is not None:
                    client.close()
                last_error = e
                time.sleep(poll_s)
        raise WaitTimeoutError(f"Open automation socket at {socket_path}", last_error)

    def close(self) -> None:
        try:
            self._sock.close()
        except OSError:
            pass

    def _read_line(self) -> dict[str, Any]:
        while b"\n" not in self._buffer:
            chunk = self._sock.recv(1 << 20)
            if not chunk:
                raise ConnectionError("Open automation socket closed")
            self._buffer += chunk
            if len(self._buffer) > MAX_LINE_BYTES:
                raise ConnectionError("Protocol v1 line exceeded 16 MiB limit")
        line, self._buffer = self._buffer.split(b"\n", 1)
        if len(line) > MAX_LINE_BYTES:
            raise ConnectionError("Protocol v1 line exceeded 16 MiB limit")
        return json.loads(line.decode("utf-8"))

    def request(
        self,
        cmd: str,
        args: dict[str, Any] | None = None,
        *,
        timeout: float | None = None,
    ) -> dict[str, Any]:
        req_id = self._next_id
        self._next_id += 1
        message = {"id": req_id, "cmd": cmd, "args": args or {}}
        raw = (json.dumps(message, separators=(",", ":")) + "\n").encode("utf-8")
        if len(raw) > MAX_LINE_BYTES:
            raise ValueError("Outbound Protocol v1 message exceeded 16 MiB")

        prev_timeout = self._sock.gettimeout()
        if timeout is not None:
            self._sock.settimeout(timeout)
        try:
            self._sock.sendall(raw)
            while True:
                obj = self._read_line()
                if "event" in obj and "id" not in obj:
                    self._events.append(obj)
                    continue
                if obj.get("id") != req_id:
                    raise ConnectionError(
                        f"Out-of-order response id {obj.get('id')!r} for request {req_id}"
                    )
                return obj
        finally:
            self._sock.settimeout(prev_timeout)

    def call(self, cmd: str, _timeout: float | None = None, **args: Any) -> Any:
        resp = self.request(cmd, args, timeout=_timeout)
        if not resp.get("ok"):
            err = resp.get("error") or {}
            code = str(err.get("code", "internal"))
            if code not in CLOSED_ERROR_CODES:
                code = "internal"
            raise ProtocolError(
                cmd,
                code,
                str(err.get("message", "")),
                err.get("data") if isinstance(err.get("data"), dict) else {},
            )
        return resp.get("result")

    def drain_events(self) -> list[dict[str, Any]]:
        out = list(self._events)
        self._events.clear()
        return out

    def wait_for_event(self, name: str, *, timeout: float = 30.0) -> dict[str, Any]:
        for i, ev in enumerate(self._events):
            if ev.get("event") == name:
                return self._events.pop(i)
        deadline = time.monotonic() + timeout
        prev_timeout = self._sock.gettimeout()
        try:
            while True:
                rem = deadline - time.monotonic()
                if rem <= 0:
                    raise WaitTimeoutError(f"event {name}", list(self._events))
                self._sock.settimeout(rem)
                obj = self._read_line()
                if "event" in obj and "id" not in obj:
                    if obj.get("event") == name:
                        return obj
                    self._events.append(obj)
        finally:
            self._sock.settimeout(prev_timeout)


class PartialRead(dict[str, Any]):
    """Turn access to a declared missing field into the v1 red verdict."""

    def __init__(self, cmd: str, result: dict[str, Any], missing: list[str]) -> None:
        super().__init__(result)
        self.cmd = cmd
        self.missing = missing
        for key, value in result.items():
            prefix = key + "."
            paths = [path[len(prefix):] for path in missing if path.startswith(prefix)]
            if paths and isinstance(value, dict):
                self[key] = PartialRead(cmd, value, paths)

    def __missing__(self, key: str) -> Any:
        if key in self.missing:
            raise ProtocolError(self.cmd, "not_implemented", f"Missing field {key}")
        raise KeyError(key)


class OpenBackend:
    """Lifecycle + Protocol v1 backend for Open Desktop."""

    name = "open"

    def __init__(
        self,
        binary_path: Path,
        *,
        fixture_origin: str,
        scale: int = 2,
        dark_mode: bool = False,
        extra_args: list[str] | None = None,
        omit_args: tuple[str, ...] = (),
        env: dict[str, str] | None = None,
        log_dir: Path | None = None,
    ) -> None:
        self.binary_path = binary_path
        self.fixture_origin = fixture_origin
        self.scale = scale
        self.dark_mode = dark_mode
        self.extra_args = list(extra_args or [])
        # Default switches to leave out, by name, for example "--test-type".
        self.omit_args = omit_args
        self.env = env
        self.log_dir = log_dir

        self.profile_dir = Path(tempfile.mkdtemp(prefix="open-e2e-profile-"))
        self.socket_path = (
            rf"\\.\pipe\open-e2e-{uuid.uuid4().hex}"
            if sys.platform == "win32" else str(self.profile_dir / "automation.sock")
        )
        self._proc: subprocess.Popen[bytes] | None = None
        self._client: OpenSocketClient | None = None
        self._event_client: OpenSocketClient | None = None
        self._hello_cache: dict[str, Any] | None = None

    def launch(self, *, dark_mode: bool | None = None) -> dict[str, Any]:
        if dark_mode is not None:
            self.dark_mode = dark_mode
        if not self.binary_path.is_file():
            raise FileNotFoundError(f"Open Desktop binary not found: {self.binary_path}")

        if sys.platform != "win32" and os.path.exists(self.socket_path):
            os.unlink(self.socket_path)

        # Headless Windows includes the native resize frame in --window-size.
        # At the reference 2x scale it consumes 8 DIP on each side and below.
        size = "1440,900"
        if sys.platform == "win32" and "--headless" in self.extra_args and self.scale == 2:
            size = "1456,908"
        cmd = [
            str(self.binary_path),
            f"--user-data-dir={self.profile_dir}",
            f"--automation-socket={self.socket_path}",
            "--host-resolver-rules=MAP fixture.test 127.0.0.1, MAP alt.test 127.0.0.1",
            "--test-type",
            "--no-first-run",
            "--no-default-browser-check",
            "--disable-search-engine-choice-screen",
            "--use-mock-keychain",
            "--force-prefers-reduced-motion",
            f"--force-device-scale-factor={self.scale}",
            f"--window-size={size}",
        ]
        if self.dark_mode:
            cmd.append("--force-dark-mode")
        cmd = [arg for arg in cmd if arg.split("=", 1)[0] not in self.omit_args]
        cmd.extend(self.extra_args)

        stderr_target: Any = subprocess.PIPE
        if self.log_dir is not None:
            self.log_dir.mkdir(parents=True, exist_ok=True)
            stderr_target = open(self.log_dir / "open-stderr.log", "ab")

        self._proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=stderr_target,
                                      env={**os.environ, **self.env} if self.env else None)
        self._client = OpenSocketClient.wait_for(self.socket_path, deadline_s=60.0)
        self._hello_cache = self._client.call("hello")
        self._event_client = OpenSocketClient.connect(self.socket_path, timeout=60.0)
        names = ["app.ready", "tab.load_finished"]
        if "dialog.opened" in self._hello_cache["implemented"]:
            names.append("dialog.opened")
        self._event_client.call("events.subscribe", names=names)
        self._event_client.wait_for_event("app.ready", timeout=30.0)
        return self._hello_cache

    def call(self, cmd: str, _timeout: float | None = None, **args: Any) -> Any:
        if self._client is None:
            raise RuntimeError("OpenBackend is not launched")
        implemented = set((self._hello_cache or {}).get("implemented") or [])
        if cmd in P1_COMMANDS and cmd not in implemented:
            raise ProtocolError(
                cmd,
                "not_implemented",
                f"P1 command {cmd!r} is not implemented in this Open Desktop build",
                {"cmd": cmd},
            )
        if cmd == "pref.set" and args.get("name") in P1_PREFS:
            try:
                return self._client.call(cmd, _timeout=_timeout, **args)
            except ProtocolError as pe:
                if pe.code == "invalid_args":
                    raise ProtocolError(
                        cmd,
                        "not_implemented",
                        f"P1 pref {args.get('name')!r} is not implemented in this Open Desktop build",
                        {"arg": "name", "value": args.get("name")},
                    ) from pe
                raise
        if cmd in ("device_sync.project", "device_sync.apply") and "profile" not in args:
            # The profile that a caller without one means is the one in front.
            store = wait_until(lambda: (s := self._client.call("sidebar.store"))["settled"] and s,
                               what="sidebar loaded")
            result = self._client.call(cmd, _timeout=_timeout, profile=store["id"], **args)
            assert result.pop("profile") == store["id"]
            return result
        result = self._client.call(cmd, _timeout=_timeout, **args)
        if cmd in ("tab.get", "sidebar.tree", "ui.state", "ui.layout") and result.get("missing"):
            return PartialRead(cmd, result, result["missing"])
        return result

    def quit(self, *, via_devtools: bool = False) -> None:
        if self._client is not None:
            try:
                if via_devtools:
                    with self.devtools() as browser:
                        browser("Browser.close")
                else:
                    self._client.call("app.quit")
            finally:
                self._client.close()
                self._client = None
        if self._event_client is not None:
            self._event_client.close()
            self._event_client = None
        if self._proc is not None:
            self._proc.wait(timeout=30.0)
            self._proc = None

    def kill(self) -> None:
        if self._client is not None:
            self._client.close()
            self._client = None
        if self._event_client is not None:
            self._event_client.close()
            self._event_client = None
        if self._proc is not None:
            # In crash flows poll() may already have reaped this child.
            # Popen.kill() checks that the process is still ours.
            self._proc.kill()
            self._proc.wait(timeout=15.0)
            self._proc = None

    def relaunch(self, *, dark_mode: bool | None = None) -> dict[str, Any]:
        return self.launch(dark_mode=dark_mode)

    def set_raw_zen_pref(self, name: str, value: Any) -> None:
        raise ProtocolError(
            "set_raw_zen_pref",
            "not_implemented",
            f"Raw Zen pref {name!r} is Zen-backend only",
        )

    def set_perturbation(self, name: str, value: Any) -> None:
        raise ProtocolError(
            "set_perturbation",
            "not_implemented",
            f"Zen shim perturbation {name!r} is Zen-backend only",
        )

    def wait_for_load(self, tab: str, *, expected_url: str | None = None, timeout: float = 15.0) -> dict[str, Any]:
        def _check() -> dict[str, Any] | None:
            info = self.call("tab.get", tab=tab)
            if not info.get("loaded") or info.get("loading"):
                return None
            if expected_url is not None and info.get("url") != expected_url:
                return None
            return info

        return wait_until(_check, timeout=timeout, interval=0.1, what=f"tab {tab} load ({expected_url})")

    @contextlib.contextmanager
    def devtools(self, url: str | None = None):
        """Connect to this test browser or a fixture page in it."""
        port, browser_path = (self.profile_dir / "DevToolsActivePort").read_text().splitlines()
        if url is None:
            address = urlsplit(f"ws://127.0.0.1:{port}{browser_path}")
        else:
            with urllib.request.urlopen(f"http://127.0.0.1:{port}/json/list", timeout=10) as reply:
                target = next(t for t in json.load(reply) if t["url"] == url)
            address = urlsplit(target["webSocketDebuggerUrl"])
        with socket.create_connection((address.hostname, address.port), timeout=10) as link:
            key = base64.b64encode(os.urandom(16)).decode()
            link.sendall(f"GET {address.path} HTTP/1.1\r\nHost: {address.netloc}\r\nUpgrade: websocket\r\n"
                         f"Connection: Upgrade\r\nSec-WebSocket-Key: {key}\r\n"
                         "Sec-WebSocket-Version: 13\r\n\r\n".encode())
            stream = link.makefile("rb")
            assert b" 101 " in stream.readline()
            while stream.readline().strip():
                pass

            def method(name, **params):
                body = json.dumps({"id": 1, "method": name, "params": params}).encode()
                # A client must mask its frames. A mask of zeros changes nothing.
                link.sendall(b"\x81\xfe" + len(body).to_bytes(2, "big") + bytes(4) + body)
                while True:
                    size = stream.read(2)[1]
                    if size >= 126:
                        size = int.from_bytes(stream.read(2 if size == 126 else 8), "big")
                    message = json.loads(stream.read(size))
                    if message.get("id") == 1:
                        assert "error" not in message, message
                        return message["result"]

            # The caller can still hold method after the context exits.
            # Its buffered reader keeps the debugger attached until closed.
            try:
                yield method
            finally:
                stream.close()

    def close(self) -> None:
        if self._proc is not None:
            try:
                self.kill()
            except Exception:
                pass
        shutil.rmtree(self.profile_dir, ignore_errors=True)
