"""Protocol v1 backend for Zen 1.26b over Marionette chrome context.

Reuses launch/profile/Xvfb/capture helpers directly from
Desktop/tools/zen-capture/capture.py without copy-pasting them.
"""

from __future__ import annotations

import base64
import io
import json
import os
import secrets
import shutil
import signal
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from typing import Any

from marionette_driver.keys import Keys
from marionette_driver.marionette import Marionette
from PIL import Image

from protocol import (
    CLOSED_ERROR_CODES,
    PINNED_EXTENSION,
    ProtocolError,
    WaitTimeoutError,
    read_mozlz4_json,
    wait_until,
)

# Import helpers directly from Desktop/tools/zen-capture/capture.py
_REPO_ROOT = Path(__file__).resolve().parents[3]
_CAPTURE_DIR = _REPO_ROOT / "Desktop" / "tools" / "zen-capture"
if str(_CAPTURE_DIR) not in sys.path:
    sys.path.insert(0, str(_CAPTURE_DIR))

import capture as zen_capture  # noqa: E402

_SHIM_JS = (Path(__file__).resolve().parent / "zen_shim.js").read_text(encoding="utf-8")

_KEY_NAME_MAP: dict[str, str] = {
    "Accel": Keys.CONTROL,
    "Ctrl": Keys.CONTROL,
    "Control": Keys.CONTROL,
    "Alt": Keys.ALT,
    "Option": Keys.ALT,
    "Shift": Keys.SHIFT,
    "Meta": Keys.META,
    "Tab": Keys.TAB,
    "Enter": Keys.RETURN,
    "Return": Keys.RETURN,
    "Escape": Keys.ESCAPE,
    "ArrowLeft": Keys.LEFT,
    "ArrowRight": Keys.RIGHT,
    "ArrowUp": Keys.UP,
    "ArrowDown": Keys.DOWN,
    "Backspace": Keys.BACK_SPACE,
    "Delete": Keys.DELETE,
    "Home": Keys.HOME,
    "End": Keys.END,
    "PageUp": Keys.PAGE_UP,
    "PageDown": Keys.PAGE_DOWN,
    "Space": " ",
}

_MODIFIER_KEYS = frozenset({"Accel", "Ctrl", "Control", "Alt", "Option", "Shift", "Meta"})


def _parse_chord(chord: str) -> tuple[list[str], str]:
    """Split a Protocol v1 chord like 'Accel+Shift+D' into (modifiers, main_key)."""
    parts = chord.split("+")
    if not parts:
        raise ValueError(f"Empty chord: {chord!r}")
    mods: list[str] = []
    for p in parts[:-1]:
        if p not in _MODIFIER_KEYS:
            raise ValueError(f"Unknown modifier {p!r} in chord {chord!r}")
        mods.append(_KEY_NAME_MAP[p])
    raw_key = parts[-1]
    if raw_key in _KEY_NAME_MAP:
        main_key = _KEY_NAME_MAP[raw_key]
    elif len(raw_key) == 1:
        main_key = raw_key.lower()
    else:
        raise ValueError(f"Unknown key {raw_key!r} in chord {chord!r}")
    return mods, main_key


class ZenBackend:
    """Protocol v1 backend driving Zen 1.26b under a private Xvfb display."""

    name = "zen"

    def __init__(
        self,
        *,
        fixture_origin: str,
        alt_origin: str,
        zen_dir: Path = zen_capture.DEFAULT_ZEN_DIR,
        scale: int = zen_capture.DEFAULT_SCALE,
        session_restore: bool = True,
        dark_mode: bool = False,
        initial_raw_prefs: dict[str, Any] | None = None,
        log_dir: Path | None = None,
    ) -> None:
        self.fixture_origin = fixture_origin
        self.alt_origin = alt_origin
        self.zen_dir = zen_dir
        self.scale = scale
        self.session_restore = session_restore
        self.dark_mode = dark_mode
        self.initial_raw_prefs = dict(initial_raw_prefs or {})
        self.log_dir = log_dir

        self.zen_bin, self.zen_version = zen_capture.verify_zen_binary(self.zen_dir)
        self.display = zen_capture.find_free_display()
        self.marionette_port = zen_capture.find_free_port()
        self.profile_dir = Path(tempfile.mkdtemp(prefix="open-e2e-zen-profile-"))

        self._xvfb: subprocess.Popen[bytes] | None = None
        self._proc: subprocess.Popen[bytes] | None = None
        self._client: Marionette | None = None
        self._stderr_file: Any = None
        self._initialized_profile = False
        self._launch_count = 0

    def _write_initial_profile(self) -> None:
        zen_capture.write_profile_prefs(
            self.profile_dir,
            self.marionette_port,
            self.scale,
            reduced_motion=True,
        )
        # Override capture.py prefs as required by P0.md §3.3:
        # - Session restore ON (browser.startup.page = 3) unless disabled.
        # - Local domains for fixture.test and alt.test.
        # - Dark mode when requested.
        extra = [
            f'user_pref("browser.startup.page", {3 if self.session_restore else 0});',
            'user_pref("network.dns.localDomains", "fixture.test,alt.test");',
            'user_pref("browser.sessionstore.resume_from_crash", true);',
            'user_pref("browser.sessionstore.max_resumed_crashes", -1);',
            'user_pref("toolkit.startup.max_resumed_crashes", -1);',
            # Allow Marionette actions and prevent first-run/restore prompts
            'user_pref("browser.tabs.warnOnClose", false);',
            'user_pref("browser.tabs.warnOnCloseOtherTabs", false);',
            # Prevent HTTPS-First / mixed-content upgrade on local loopback ws://fixture.test/ext
            'user_pref("dom.security.https_first", false);',
            'user_pref("dom.security.https_first_schemeless", false);',
            'user_pref("security.mixed_content.upgrade_display_content", false);',
            'user_pref("network.websocket.allowInsecureFromHTTPS", true);',
        ]
        for k, v in self.initial_raw_prefs.items():
            extra.append(f'user_pref({json.dumps(k)}, {json.dumps(v)});')
        if self.dark_mode:
            extra.extend(
                [
                    'user_pref("ui.systemUsesDarkTheme", 1);',
                    'user_pref("layout.css.prefers-color-scheme.content-override", 0);',
                ]
            )
        user_js = self.profile_dir / "user.js"
        with user_js.open("a", encoding="utf-8") as f:
            f.write("\n" + "\n".join(extra) + "\n")
        self._initialized_profile = True

    def _prepare_relaunch_profile(self, *, dark_mode: bool | None = None) -> None:
        # Remove user.js overrides from initial launch so runtime prefs saved in
        # prefs.js survive restarts, keeping only marionette.port (and dark mode
        # if explicitly toggled on relaunch for P0-10).
        lines = [f'user_pref("marionette.port", {self.marionette_port});']
        if dark_mode is not None:
            self.dark_mode = dark_mode
            if dark_mode:
                lines.append('user_pref("ui.systemUsesDarkTheme", 1);')
                lines.append('user_pref("layout.css.prefers-color-scheme.content-override", 0);')
            else:
                lines.append('user_pref("ui.systemUsesDarkTheme", 0);')
                lines.append('user_pref("layout.css.prefers-color-scheme.content-override", 2);')
        (self.profile_dir / "user.js").write_text("\n".join(lines) + "\n", encoding="utf-8")

    def _ensure_xvfb(self) -> None:
        if self._xvfb is None or self._xvfb.poll() is not None:
            self._xvfb = zen_capture.start_xvfb(
                self.display,
                zen_capture.LOGICAL_WIDTH,
                zen_capture.LOGICAL_HEIGHT,
                self.scale,
            )

    def launch(self, *, dark_mode: bool | None = None) -> dict[str, Any]:
        if dark_mode is not None:
            self.dark_mode = dark_mode
        if not self._initialized_profile:
            self._write_initial_profile()
        else:
            self._prepare_relaunch_profile(dark_mode=dark_mode)

        self._ensure_xvfb()
        self._launch_count += 1

        env = os.environ.copy()
        env["DISPLAY"] = self.display
        env["MOZ_ENABLE_WAYLAND"] = "0"
        env["GDK_BACKEND"] = "x11"
        env["GDK_SCALE"] = str(self.scale)
        env["MOZ_REMOTE_ALLOW_SYSTEM_ACCESS"] = "1"
        env["XDG_CONFIG_HOME"] = str(self.profile_dir / "xdg-config")
        env["XDG_CACHE_HOME"] = str(self.profile_dir / "xdg-cache")
        env["XDG_DATA_HOME"] = str(self.profile_dir / "xdg-data")

        if self.log_dir is not None:
            self.log_dir.mkdir(parents=True, exist_ok=True)
            self._stderr_file = open(
                self.log_dir / f"zen-stderr-{self._launch_count}.log", "wb"
            )
            stderr_target: Any = self._stderr_file
        else:
            stderr_target = subprocess.DEVNULL

        self._proc = subprocess.Popen(
            [
                str(self.zen_bin),
                "--profile",
                str(self.profile_dir),
                "--marionette",
                "--no-remote",
                "--new-instance",
            ],
            env=env,
            stdout=subprocess.DEVNULL,
            stderr=stderr_target,
        )

        client = Marionette(host="127.0.0.1", port=self.marionette_port)
        client.raise_for_port(timeout=45)
        client.start_session()
        client.set_context(client.CONTEXT_CHROME)
        zen_capture.wait_for_zen_ready(client)

        # Wait for SessionStore.promiseAllWindowsRestored as specified in P0.md §3.3
        zen_capture.exec_async_checked(
            client,
            """
            const [done] = arguments;
            (async () => {
              const { SessionStore } = ChromeUtils.importESModule(
                "moz-src:///browser/components/sessionstore/SessionStore.sys.mjs"
              );
              await SessionStore.promiseAllWindowsRestored;
              if (typeof gZenWorkspaces !== "undefined" && gZenWorkspaces.promiseInitialized) {
                await gZenWorkspaces.promiseInitialized;
              }
              await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
              done({ ok: true, value: true });
            })().catch(err => done({ ok: false, error: err ? String(err.message || err) : String(err) }));
            """,
            timeout_ms=30000,
        )

        # Remove user.js immediately after startup so runtime pref changes persist cleanly
        user_js = self.profile_dir / "user.js"
        if user_js.exists():
            user_js.unlink()

        zen_capture.disable_local_developer_mode(client, self.fixture_origin)
        zen_capture.disable_local_developer_mode(client, self.alt_origin)
        client.set_window_rect(
            x=0,
            y=0,
            width=zen_capture.LOGICAL_WIDTH,
            height=zen_capture.LOGICAL_HEIGHT,
        )
        zen_capture.settle_ui(client, delay_ms=400)

        self._client = client
        self._ensure_shim()
        return self.call("hello")

    def _ensure_shim(self) -> None:
        assert self._client is not None
        self._client.set_context(self._client.CONTEXT_CHROME)
        self._client.execute_script(_SHIM_JS)

    def _shim_call(self, cmd: str, args: dict[str, Any] | None = None, timeout_ms: int = 30000) -> Any:
        assert self._client is not None
        self._client.set_context(self._client.CONTEXT_CHROME)
        try:
            has_shim = bool(self._client.execute_script("return Boolean(window.__openZenShim);"))
        except Exception:
            # Current chrome window may have closed (e.g. Escape dismissing Little Open);
            # switch Marionette to a surviving chrome window.
            handles = self._client.chrome_window_handles
            if not handles:
                raise
            self._client.switch_to_window(handles[0], focus=False)
            has_shim = bool(self._client.execute_script("return Boolean(window.__openZenShim);"))
        if not has_shim:
            self._client.execute_script(_SHIM_JS)
        res = self._client.execute_async_script(
            """
            const [cmd, args, done] = arguments;
            (async () => {
              const out = await window.__openZenShim.call(cmd, args);
              done(out);
            })().catch(err => done({
              ok: false,
              error: {
                code: "internal",
                message: err ? String(err.message || err) : String(err),
                data: { stack: err && err.stack ? String(err.stack) : "" },
              },
            }));
            """,
            script_args=[cmd, args or {}],
            script_timeout=timeout_ms,
        )
        if not isinstance(res, dict):
            raise ProtocolError(cmd, "internal", f"Non-dict shim response: {res!r}")
        if not res.get("ok"):
            err = res.get("error") or {}
            code = str(err.get("code", "internal"))
            if code not in CLOSED_ERROR_CODES:
                code = "internal"
            raise ProtocolError(
                cmd,
                code,
                str(err.get("message", "")),
                err.get("data") if isinstance(err.get("data"), dict) else {},
            )
        return res.get("result")

    def _switch_chrome_window(self, win_id: int) -> str:
        assert self._client is not None
        self._client.set_context(self._client.CONTEXT_CHROME)
        # Avoid redundant switch_to_window(focus=True) when already targeting win_id,
        # because Marionette's window focus blurs an open floating #urlbar.
        try:
            cur_id = self._client.execute_script("return window.docShell.outerWindowID;")
            if cur_id == win_id:
                return self._client.current_chrome_window_handle
        except Exception:
            pass
        for handle in self._client.chrome_window_handles:
            self._client.switch_to_window(handle, focus=False)
            cur_id = self._client.execute_script("return window.docShell.outerWindowID;")
            if cur_id == win_id:
                self._client.switch_to_window(handle, focus=True)
                return handle
        raise ProtocolError("window", "no_such_window", f"No chrome window {win_id}", {"window": win_id})

    def _decode_session_status(self, tab_id: str) -> dict[str, Any]:
        """Decode sessionstore-backups/recovery.jsonlz4 and zen-sessions.jsonlz4 (P0.md §3.2)."""
        meta = self._shim_call("_meta.save_seq")
        save_seq = int(meta["save_seq"])
        tab_info = self._shim_call("tab.get", {"tab": tab_id, "history": True})
        target_urls = {tab_info.get("url", "")}
        for entry in (tab_info.get("history") or {}).get("entries", []):
            if entry.get("url"):
                target_urls.add(entry["url"])
        target_urls.discard("")

        def _find_in_tabs(tabs_list: list[dict[str, Any]]) -> dict[str, Any] | None:
            for t in tabs_list:
                entries = t.get("entries") or []
                if not entries:
                    continue
                idx = max(0, (int(t.get("index", 1))) - 1)
                cur_url = entries[min(idx, len(entries) - 1)].get("url", "")
                if cur_url in target_urls or any(e.get("url") in target_urls for e in entries):
                    return {
                        "entries": [{"url": e.get("url", "")} for e in entries],
                        "index": idx,
                    }
            return None

        saved = None
        # Check Firefox SessionStore recovery.jsonlz4 first (P0.md §3.2)
        recovery_path = self.profile_dir / "sessionstore-backups" / "recovery.jsonlz4"
        if recovery_path.is_file():
            try:
                data = read_mozlz4_json(recovery_path)
                for w in data.get("windows") or []:
                    found = _find_in_tabs(w.get("tabs") or [])
                    if found is not None:
                        saved = found
                        break
            except (OSError, ValueError, json.JSONDecodeError):
                pass

        # Also check zen-sessions.jsonlz4 if recovery.jsonlz4 did not have the tab
        if saved is None:
            zen_sess_path = self.profile_dir / "zen-sessions.jsonlz4"
            if zen_sess_path.is_file():
                try:
                    zdata = read_mozlz4_json(zen_sess_path)
                    sidebar = zdata.get("sidebar") or {}
                    found = _find_in_tabs(sidebar.get("tabs") or [])
                    if found is not None:
                        saved = found
                except (OSError, ValueError, json.JSONDecodeError):
                    pass

        return {"save_seq": save_seq, "saved": saved}

    def _input_key(self, win_id: int, chord: str, repeat: int = 1) -> dict[str, Any]:
        assert self._client is not None
        self._switch_chrome_window(win_id)
        mods, main_key = _parse_chord(chord)
        closed_mid_key = False
        for _ in range(repeat):
            seq = self._client.actions.sequence("key", "keyboard")
            for m in mods:
                seq.key_down(m)
            seq.key_down(main_key)
            seq.key_up(main_key)
            for m in reversed(mods):
                seq.key_up(m)
            try:
                self._client.actions.perform([seq.dict])
            except Exception:
                # Key press (e.g. Escape on urlbar-only Little Open) may close win_id mid-action.
                handles = self._client.chrome_window_handles
                if handles:
                    self._client.switch_to_window(handles[0], focus=True)
                    closed_mid_key = True
                    break
                raise
            time.sleep(0.05)
        try:
            self._client.actions.release()
        except Exception:
            pass
        # The key press may also have closed win_id right after perform() returned.
        try:
            zen_capture.settle_ui(self._client, delay_ms=150)
        except Exception:
            handles = self._client.chrome_window_handles
            if handles:
                self._client.switch_to_window(handles[0], focus=True)
                zen_capture.settle_ui(self._client, delay_ms=150)
        return {"window": win_id, "chord": chord, "repeat": repeat, "window_closed": closed_mid_key}

    def _input_type(self, win_id: int, text: str) -> dict[str, Any]:
        assert self._client is not None
        self._switch_chrome_window(win_id)
        seq = self._client.actions.sequence("key", "keyboard")
        seq.send_keys(text)
        self._client.actions.perform([seq.dict])
        self._client.actions.release()
        zen_capture.settle_ui(self._client, delay_ms=150)
        return {"window": win_id, "text": text}

    def _input_click(
        self,
        win_id: int,
        target: dict[str, Any],
        modifiers: list[str] | None = None,
        button: str = "left",
        count: int = 1,
    ) -> dict[str, Any]:
        assert self._client is not None
        btn_code = {"left": 0, "middle": 1, "right": 2}.get(button, 0)
        mod_keys = [_KEY_NAME_MAP[m] for m in (modifiers or [])]
        surface = target.get("surface")

        if surface in ("sidebar", "pane"):
            self._switch_chrome_window(win_id)
            pt = self._shim_call("_meta.get_click_point", {"window": win_id, "target": target})
            x, y = int(pt["x"]), int(pt["y"])
            mouse = self._client.actions.sequence("pointer", "mouse", {"pointerType": "mouse"})
            mouse.pointer_move(x, y, origin="viewport")
            if mod_keys:
                kbd = self._client.actions.sequence("key", "keyboard")
                kbd.pause(0)
                for m in mod_keys:
                    kbd.key_down(m)
                    mouse.pause(0)
                for _ in range(count):
                    mouse.pointer_down(button=btn_code)
                    kbd.pause(0)
                    mouse.pointer_up(button=btn_code)
                    kbd.pause(0)
                for m in reversed(mod_keys):
                    kbd.key_up(m)
                    mouse.pause(0)
                self._client.actions.perform([kbd.dict, mouse.dict])
            else:
                for _ in range(count):
                    mouse.pointer_down(button=btn_code)
                    mouse.pointer_up(button=btn_code)
                self._client.actions.perform([mouse.dict])
            self._client.actions.release()
            zen_capture.settle_ui(self._client, delay_ms=200)
            return {"x": x, "y": y}

        if surface == "page":
            tab_id = target.get("tab")
            selector = target.get("selector")
            if not tab_id or not selector:
                raise ProtocolError("input.click", "invalid_args", "page target needs tab and selector")
            info = self._shim_call("_meta.get_tab_browser_info", {"tab": tab_id, "window": win_id})
            target_url = info["url"]

            # Activate/switch to the chrome window first
            self._switch_chrome_window(info["window_id"])
            # Make sure the tab's content handle is found in CONTEXT_CONTENT
            self._client.set_context(self._client.CONTEXT_CONTENT)
            try:
                found_handle = None
                for h in self._client.window_handles:
                    self._client.switch_to_window(h, focus=False)
                    href = self._client.execute_script("return window.location.href;")
                    if href == target_url:
                        found_handle = h
                        break
                if found_handle is None:
                    raise ProtocolError(
                        "input.click",
                        "no_such_tab",
                        f"Could not find content window handle for {target_url}",
                    )
                self._client.switch_to_window(found_handle, focus=True)
                rect = self._client.execute_script(
                    """
                    const el = document.querySelector(arguments[0]);
                    if (!el) return null;
                    el.scrollIntoView({block: "center", inline: "center"});
                    const r = el.getBoundingClientRect();
                    return { x: Math.round(r.x + r.width / 2), y: Math.round(r.y + r.height / 2), w: r.width, h: r.height };
                    """,
                    script_args=[selector],
                )
                if rect is None:
                    raise ProtocolError(
                        "input.click", "no_such_element", f"No element {selector!r}", {"selector": selector}
                    )
                if rect["w"] <= 0 or rect["h"] <= 0:
                    raise ProtocolError(
                        "input.click", "not_visible", f"Element {selector!r} has zero size", {"selector": selector}
                    )
                x, y = int(rect["x"]), int(rect["y"])
                mouse = self._client.actions.sequence("pointer", "mouse", {"pointerType": "mouse"})
                mouse.pointer_move(x, y, origin="viewport")
                if mod_keys:
                    kbd = self._client.actions.sequence("key", "keyboard")
                    kbd.pause(0)
                    for m in mod_keys:
                        kbd.key_down(m)
                        mouse.pause(0)
                    for _ in range(count):
                        mouse.pointer_down(button=btn_code)
                        kbd.pause(0)
                        mouse.pointer_up(button=btn_code)
                        kbd.pause(0)
                    for m in reversed(mod_keys):
                        kbd.key_up(m)
                        mouse.pause(0)
                    self._client.actions.perform([kbd.dict, mouse.dict])
                else:
                    for _ in range(count):
                        mouse.pointer_down(button=btn_code)
                        mouse.pointer_up(button=btn_code)
                    self._client.actions.perform([mouse.dict])
                self._client.actions.release()
            finally:
                self._client.set_context(self._client.CONTEXT_CHROME)
            zen_capture.settle_ui(self._client, delay_ms=200)
            return {"x": x, "y": y}

        raise ProtocolError("input.click", "invalid_args", f"Unknown surface: {surface!r}")

    def _window_drag_content(
        self, win_id: int, tab_id: str, x: int, y: int, dx: int, dy: int
    ) -> dict[str, Any]:
        assert self._client is not None
        info = self._shim_call("_meta.get_tab_browser_info", {"tab": tab_id, "window": win_id})
        target_url = info["url"]
        self._switch_chrome_window(info["window_id"])
        self._shim_call("_meta.window_drag_arm", {"window": info["window_id"]})
        self._client.set_context(self._client.CONTEXT_CONTENT)
        try:
            found_handle = None
            for h in self._client.window_handles:
                self._client.switch_to_window(h, focus=False)
                href = self._client.execute_script("return window.location.href;")
                if href == target_url:
                    found_handle = h
                    break
            if found_handle is None:
                raise ProtocolError(
                    "window_drag.drag_content",
                    "no_such_tab",
                    f"Could not find content window handle for {target_url}",
                )
            self._client.switch_to_window(found_handle, focus=True)
            mouse = self._client.actions.sequence("pointer", "mouse", {"pointerType": "mouse"})
            mouse.pointer_move(x, y, origin="viewport")
            mouse.pointer_down(button=0)
            # Wait for ZenWindowDragChild's async ZenWindowDrag:IsSnapped query to resolve.
            mouse.pause(200)
            steps = 5
            for s in range(1, steps + 1):
                mx = x + round(dx * s / steps)
                my = y + round(dy * s / steps)
                mouse.pointer_move(mx, my, origin="viewport", duration=30)
            mouse.pointer_up(button=0)
            self._client.actions.perform([mouse.dict])
            self._client.actions.release()
        finally:
            self._client.set_context(self._client.CONTEXT_CHROME)
        zen_capture.settle_ui(self._client, delay_ms=200)
        return self._shim_call("_meta.window_drag_check", {"window": info["window_id"]})

    def _capture_window(self, win_id: int, out_path: str) -> dict[str, Any]:
        assert self._client is not None
        self._switch_chrome_window(win_id)
        zen_capture.prepare_for_capture(self._client, allow_focus=True)
        layout = self._shim_call("ui.layout", {"window": win_id})
        b64 = self._client.screenshot(full=True)
        png_bytes = base64.b64decode(b64)
        im = Image.open(io.BytesIO(png_bytes))
        dest = Path(out_path)
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(png_bytes)
        return {
            "path": str(dest),
            "scale": layout["scale"],
            "width_px": im.size[0],
            "height_px": im.size[1],
            "layout": layout,
        }

    def call(self, cmd: str, _timeout: float | None = None, **args: Any) -> Any:
        if self._client is None:
            raise RuntimeError("ZenBackend is not launched")

        timeout_ms = int((_timeout or 30.0) * 1000)

        if cmd == "app.quit":
            self.quit()
            return {"quit": True}

        if cmd == "session.status":
            return self._decode_session_status(args["tab"])

        if cmd == "page.nonce.set":
            nonce = secrets.token_hex(12)
            self._shim_call(
                "_meta.eval_in_tab",
                {
                    "tab": args["tab"],
                    "js": f'(document.documentElement.dataset.openNonce = {json.dumps(nonce)}, {json.dumps(nonce)})',
                },
                timeout_ms=timeout_ms,
            )
            return {"nonce": nonce}

        if cmd == "page.nonce.get":
            val = self._shim_call(
                "_meta.eval_in_tab",
                {
                    "tab": args["tab"],
                    "js": "document.documentElement.dataset.openNonce || null",
                },
                timeout_ms=timeout_ms,
            )
            return {"nonce": val} if val is not None else None

        if cmd == "page.eval":
            target = args.get("target") or {}
            js = args.get("js")
            if "tab" in target:
                return self._shim_call(
                    "_meta.eval_in_tab", {"tab": target["tab"], "js": js}, timeout_ms=timeout_ms
                )
            if "popup" in target:
                return self._shim_call(
                    "_meta.eval_in_popup", {"popup": target["popup"], "js": js}, timeout_ms=timeout_ms
                )
            raise ProtocolError("page.eval", "invalid_args", f"Unsupported eval target: {target!r}")

        if cmd == "input.key":
            return self._input_key(args["window"], args["chord"], int(args.get("repeat", 1)))

        if cmd == "input.type":
            return self._input_type(args["window"], args["text"])

        if cmd == "input.click":
            return self._input_click(
                args["window"],
                args["target"],
                modifiers=args.get("modifiers"),
                button=args.get("button", "left"),
                count=int(args.get("count", 1)),
            )

        if cmd == "extensions.install_from_store":
            # Zen reference mapping (P0-05): install pinned AMO XPI instead of Chrome Web Store.
            return self._shim_call(
                "extensions.install_from_store",
                {"id": args.get("id"), "amo_xpi_url": PINNED_EXTENSION["amo_xpi_url"]},
                timeout_ms=60000,
            )

        if cmd == "capture.window":
            return self._capture_window(args["window"], args["path"])

        if cmd == "window_drag.drag_content":
            return self._window_drag_content(
                args["window"],
                args["tab"],
                int(args["x"]),
                int(args["y"]),
                int(args["dx"]),
                int(args["dy"]),
            )

        if cmd == "window.focus":
            self._switch_chrome_window(args["window"])
            return self._shim_call("window.focus", args, timeout_ms=timeout_ms)

        if cmd == "window.close":
            # Switch Marionette to a surviving chrome window BEFORE closing args["window"]
            # so our execute_async_script context is not unloaded mid-call.
            target_win = args["window"]
            self._client.set_context(self._client.CONTEXT_CHROME)
            for h in self._client.chrome_window_handles:
                self._client.switch_to_window(h, focus=False)
                cur_id = self._client.execute_script("return window.docShell.outerWindowID;")
                if cur_id != target_win:
                    break
            res = self._shim_call("window.close", args, timeout_ms=timeout_ms)
            handles = self._client.chrome_window_handles
            if handles:
                self._client.switch_to_window(handles[0], focus=True)
            return res

        return self._shim_call(cmd, args, timeout_ms=timeout_ms)

    def set_raw_zen_pref(self, name: str, value: Any) -> None:
        self._shim_call("_meta.set_raw_pref", {"name": name, "value": value})

    def set_perturbation(self, name: str, value: Any) -> None:
        self._shim_call("_meta.set_perturbation", {"name": name, "value": value})

    def quit(self) -> None:
        if self._client is not None:
            try:
                self._shim_call("app.quit")
            finally:
                try:
                    self._client.delete_session()
                except Exception:
                    pass
                self._client = None
        if self._proc is not None:
            try:
                self._proc.wait(timeout=30.0)
            except subprocess.TimeoutExpired:
                self._proc.kill()
                self._proc.wait(timeout=10.0)
                raise RuntimeError("Zen did not exit cleanly after in-app quit")
            self._proc = None
        if self._stderr_file is not None:
            self._stderr_file.close()
            self._stderr_file = None

    def kill(self) -> None:
        if self._client is not None:
            try:
                self._client.delete_session()
            except Exception:
                pass
            self._client = None
        if self._proc is not None:
            os.kill(self._proc.pid, signal.SIGKILL)
            self._proc.wait(timeout=15.0)
            self._proc = None
        if self._stderr_file is not None:
            self._stderr_file.close()
            self._stderr_file = None

    def relaunch(self, *, dark_mode: bool | None = None) -> dict[str, Any]:
        return self.launch(dark_mode=dark_mode)

    def wait_for_load(
        self, tab: str, *, expected_url: str | None = None, timeout: float = 15.0
    ) -> dict[str, Any]:
        def _check() -> dict[str, Any] | None:
            info = self.call("tab.get", tab=tab)
            if not info.get("loaded") or info.get("loading"):
                return None
            if expected_url is not None and info.get("url") != expected_url:
                return None
            return info

        return wait_until(_check, timeout=timeout, interval=0.1, what=f"tab {tab} load ({expected_url})")

    def close(self) -> None:
        if self._client is not None:
            try:
                self._client.delete_session()
            except Exception:
                pass
            self._client = None
        if self._proc is not None:
            try:
                self._proc.terminate()
                self._proc.wait(timeout=5.0)
            except Exception:
                try:
                    self._proc.kill()
                    self._proc.wait(timeout=5.0)
                except Exception:
                    pass
            self._proc = None
        if self._stderr_file is not None:
            self._stderr_file.close()
            self._stderr_file = None
        if self._xvfb is not None:
            try:
                self._xvfb.terminate()
                self._xvfb.wait(timeout=5.0)
            except Exception:
                try:
                    self._xvfb.kill()
                    self._xvfb.wait(timeout=5.0)
                except Exception:
                    pass
            self._xvfb = None
        shutil.rmtree(self.profile_dir, ignore_errors=True)
