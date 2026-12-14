#!/usr/bin/env python3
"""Capture reference screenshots and chrome layout/style JSON from Zen 1.26b.

Runs Zen 1.26b under Xvfb with a fresh temporary profile and drives it over
Marionette in the chrome context. Serves deterministic local HTML pages from
an in-process loopback HTTP server (no external network requests during capture).

Outputs .re/zen-capture/<state>.{png,json} for 6 states:
  1. default       - Default window with sidebar and local tabs (light)
  2. default-dark  - Default window with OS and content color scheme set to dark
  3. compact-mode  - Compact Mode enabled (sidebar hidden)
  4. split-view    - Split View with two local pages side by side
  5. glance        - Glance overlay open on a local link
  6. space-switch  - Switched to a second Space with its own local tab
"""

from __future__ import annotations

import argparse
import base64
import configparser
import http.server
import io
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path
from typing import Any

from marionette_driver.marionette import Marionette
from PIL import Image

EXPECTED_ZEN_VERSION = "1.26b"
DEFAULT_ZEN_DIR = Path("/home/serge/.cache/open-desktop/zen-bin/zen")
DEFAULT_OUT_DIR = Path(".re/zen-capture")

LOGICAL_WIDTH = 1440
LOGICAL_HEIGHT = 900
DEFAULT_SCALE = 2

STATES = (
    "default",
    "default-dark",
    "compact-mode",
    "split-view",
    "glance",
    "space-switch",
)

CHROME_SELECTORS: list[tuple[str, str]] = [
    ("main_window", "#main-window"),
    ("browser", "#browser"),
    ("navigator_toolbox", "#navigator-toolbox"),
    ("titlebar", "#titlebar"),
    ("sidebar_top_buttons", "#zen-sidebar-top-buttons"),
    ("nav_bar", "#nav-bar"),
    ("urlbar", "#urlbar"),
    ("urlbar_background", "#urlbar-background"),
    ("urlbar_input_container", "#urlbar-input-container"),
    ("tabs_toolbar", "#TabsToolbar"),
    ("tabs_wrapper", "#zen-tabs-wrapper"),
    ("tabbrowser_tabs", "#tabbrowser-tabs"),
    ("active_tab", "zen-workspace[active='true'] .tabbrowser-tab[selected]"),
    ("active_tab_background", "zen-workspace[active='true'] .tabbrowser-tab[selected] .tab-background"),
    ("inactive_tab", "zen-workspace[active='true'] .tabbrowser-tab:not([selected]):not([zen-empty-tab='true'])"),
    ("newtab_button", "#tabs-newtab-button"),
    ("current_workspace_indicator", "zen-workspace[active='true'] .zen-current-workspace-indicator"),
    ("current_workspace_name", "zen-workspace[active='true'] .zen-current-workspace-indicator-name"),
    ("active_workspace", "zen-workspace[active='true']"),
    ("sidebar_foot_buttons", "#zen-sidebar-foot-buttons"),
    ("workspaces_button", "#zen-workspaces-button"),
    ("sidebar_splitter", "#zen-sidebar-splitter"),
    ("appcontent_wrapper", "#zen-appcontent-wrapper"),
    ("appcontent_navbar_wrapper", "#zen-appcontent-navbar-wrapper"),
    ("tabbrowser_tabbox", "#tabbrowser-tabbox"),
    ("tabbrowser_tabpanels", "#tabbrowser-tabpanels"),
    ("selected_browser_container", ".browserSidebarContainer.deck-selected"),
    ("browser_toolbar", ".browserSidebarContainer.deck-selected .zen-browser-toolbar"),
    ("split_view_group", "tab-group[split-view-group='true']"),
    ("split_view_splitter", ".zen-split-view-splitter"),
    ("glance_overlay", ".browserSidebarContainer.zen-glance-overlay"),
    ("glance_container", ".browserSidebarContainer.zen-glance-overlay .browserContainer"),
    ("glance_stack", ".browserSidebarContainer.zen-glance-overlay .browserStack"),
    ("glance_background", ".browserSidebarContainer.zen-glance-background"),
    ("glance_sidebar", ".zen-glance-sidebar-container"),
    ("glance_close_button", ".zen-glance-sidebar-close"),
    ("glance_expand_button", ".zen-glance-sidebar-expand"),
    ("glance_split_button", ".zen-glance-sidebar-split"),
]

MULTI_SELECTORS: list[tuple[str, str]] = [
    ("split_panes", ".browserSidebarContainer[zen-split='true']"),
    ("workspace_buttons", "#zen-workspaces-button > toolbarbutton"),
    ("visible_tabs", "zen-workspace[active='true'] .tabbrowser-tab:not([zen-empty-tab='true'])"),
]


def _page_html(title: str, badge: str, accent: str, bg: str, body: str) -> bytes:
    return f"""<!doctype html>
<html lang="en">
<head>
  <meta charset="utf-8" />
  <title>{title}</title>
  <style>
    :root {{
      color-scheme: light dark;
    }}
    * {{ box-sizing: border-box; }}
    html, body {{
      margin: 0;
      padding: 0;
      height: 100%;
      font-family: system-ui, -apple-system, "Segoe UI", sans-serif;
      background: {bg};
      color: #18181b;
    }}
    main {{
      max-width: 720px;
      margin: 64px auto;
      padding: 36px 40px;
      background: #ffffff;
      border-radius: 16px;
      border: 1px solid rgba(0, 0, 0, 0.08);
      box-shadow: 0 8px 30px rgba(0, 0, 0, 0.06);
    }}
    .badge {{
      display: inline-block;
      padding: 4px 12px;
      border-radius: 999px;
      font-size: 13px;
      font-weight: 600;
      color: #ffffff;
      background: {accent};
      margin-bottom: 16px;
    }}
    h1 {{
      margin: 0 0 12px 0;
      font-size: 28px;
      line-height: 1.25;
    }}
    p {{
      margin: 0 0 16px 0;
      font-size: 16px;
      line-height: 1.55;
      color: #3f3f46;
    }}
    a.glance-link {{
      display: inline-block;
      margin-top: 8px;
      padding: 10px 18px;
      border-radius: 10px;
      background: {accent};
      color: #ffffff;
      text-decoration: none;
      font-weight: 600;
    }}
    @media (prefers-color-scheme: dark) {{
      html, body {{
        background: #141417;
        color: #f4f4f5;
      }}
      main {{
        background: #1e1e23;
        border-color: rgba(255, 255, 255, 0.1);
        box-shadow: 0 8px 30px rgba(0, 0, 0, 0.35);
      }}
      p {{
        color: #d4d4d8;
      }}
    }}
  </style>
</head>
<body>
  <main>
    <div class="badge">{badge}</div>
    <h1>{title}</h1>
    {body}
  </main>
</body>
</html>
""".encode("utf-8")


LOCAL_PAGES: dict[str, bytes] = {
    "/home.html": _page_html(
        title="Home — Zen Capture",
        badge="Local Fixture · Tab 1",
        accent="#2563eb",
        bg="#f4f6fb",
        body=(
            "<p>Primary local page for Zen 1.26b reference captures.</p>"
            '<a id="glance-link" class="glance-link" href="/glance.html">'
            "Open Local Glance Target</a>"
        ),
    ),
    "/notes.html": _page_html(
        title="Notes — Zen Capture",
        badge="Local Fixture · Tab 2",
        accent="#0f766e",
        bg="#f0fdfa",
        body="<p>Secondary local tab in the default Space.</p>",
    ),
    "/split-left.html": _page_html(
        title="Split Left — Pane A",
        badge="Split View · Left Pane",
        accent="#2563eb",
        bg="#eff6ff",
        body="<p>Left pane in a two-tab Zen 1.26b Split View.</p>",
    ),
    "/split-right.html": _page_html(
        title="Split Right — Pane B",
        badge="Split View · Right Pane",
        accent="#d97706",
        bg="#fffbeb",
        body="<p>Right pane in a two-tab Zen 1.26b Split View.</p>",
    ),
    "/glance.html": _page_html(
        title="Glance Target — Local Preview",
        badge="Glance Overlay",
        accent="#059669",
        bg="#ecfdf5",
        body="<p>Local page opened inside Zen Glance from a link on /home.html.</p>",
    ),
    "/work.html": _page_html(
        title="Work Space — Zen Capture",
        badge="Space 2 · Work",
        accent="#7c3aed",
        bg="#f5f3ff",
        body="<p>Active local tab inside the second Zen Space after switching.</p>",
    ),
}


class _FixtureHandler(http.server.BaseHTTPRequestHandler):
    def do_GET(self) -> None:
        path = self.path.split("?", 1)[0]
        if path == "/favicon.ico":
            self.send_response(204)
            self.end_headers()
            return
        body = LOCAL_PAGES.get(path)
        if body is None:
            self.send_response(404)
            self.end_headers()
            return
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, format: str, *args: Any) -> None:
        return


def start_local_server() -> tuple[http.server.ThreadingHTTPServer, str]:
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), _FixtureHandler)
    port = server.server_address[1]
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    return server, f"http://127.0.0.1:{port}"


def find_free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return int(s.getsockname()[1])


def find_free_display(start: int = 90) -> str:
    for num in range(start, start + 100):
        if not os.path.exists(f"/tmp/.X{num}-lock") and not os.path.exists(
            f"/tmp/.X11-unix/X{num}"
        ):
            return f":{num}"
    raise RuntimeError("No free Xvfb display number found in range :90..:189")


def verify_zen_binary(zen_dir: Path) -> tuple[Path, str]:
    zen_bin = zen_dir / "zen"
    app_ini = zen_dir / "application.ini"
    if not zen_bin.is_file():
        raise FileNotFoundError(f"Zen binary not found: {zen_bin}")
    if not app_ini.is_file():
        raise FileNotFoundError(f"Zen application.ini not found: {app_ini}")

    cfg = configparser.ConfigParser()
    cfg.read(app_ini, encoding="utf-8")
    version = cfg.get("App", "Version", fallback="").strip()
    if version != EXPECTED_ZEN_VERSION:
        raise RuntimeError(
            f"Expected Zen version {EXPECTED_ZEN_VERSION!r}, got {version!r} in {app_ini}"
        )
    return zen_bin, version


def write_profile_prefs(profile_dir: Path, marionette_port: int, scale: int) -> None:
    prefs = [
        f'user_pref("marionette.port", {marionette_port});',
        'user_pref("zen.welcome-screen.seen", true);',
        'user_pref("zen.welcome-screen.always-show", false);',
        'user_pref("zen.updates.show-update-notification", false);',
        f'user_pref("zen.updates.last-version", "{EXPECTED_ZEN_VERSION}");',
        'user_pref("browser.shell.checkDefaultBrowser", false);',
        'user_pref("browser.startup.homepage_override.mstone", "ignore");',
        'user_pref("browser.startup.page", 0);',
        'user_pref("browser.startup.homepage", "about:blank");',
        'user_pref("browser.newtabpage.enabled", false);',
        'user_pref("toolkit.telemetry.reportingpolicy.firstRun", false);',
        'user_pref("datareporting.policy.dataSubmissionPolicyBypassNotification", true);',
        'user_pref("datareporting.healthreport.uploadEnabled", false);',
        'user_pref("app.update.auto", false);',
        'user_pref("app.update.enabled", false);',
        'user_pref("extensions.getAddons.cache.enabled", false);',
        'user_pref("browser.uitour.enabled", false);',
        'user_pref("browser.chrome.disableRemoteControlCueForTests", true);',
        'user_pref("ui.prefersReducedMotion", 1);',
        'user_pref("ui.systemUsesDarkTheme", 0);',
        'user_pref("layout.css.prefers-color-scheme.content-override", 2);',
        f'user_pref("layout.css.devPixelsPerPx", "{float(scale):.1f}");',
    ]
    (profile_dir / "user.js").write_text("\n".join(prefs) + "\n", encoding="utf-8")


def start_xvfb(display: str, width: int, height: int, scale: int) -> subprocess.Popen[bytes]:
    phys_w = width * scale
    phys_h = height * scale
    dpi = 96 * scale
    proc = subprocess.Popen(
        [
            "Xvfb",
            display,
            "-screen",
            "0",
            f"{phys_w}x{phys_h}x24",
            "-dpi",
            str(dpi),
            "-nolisten",
            "tcp",
        ],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.PIPE,
    )
    socket_path = f"/tmp/.X11-unix/X{display.lstrip(':')}"
    deadline = time.monotonic() + 10.0
    while time.monotonic() < deadline:
        if proc.poll() is not None:
            err = proc.stderr.read().decode("utf-8", errors="replace") if proc.stderr else ""
            raise RuntimeError(f"Xvfb exited early ({proc.returncode}): {err}")
        if os.path.exists(socket_path):
            return proc
        time.sleep(0.05)
    proc.kill()
    raise RuntimeError(f"Timed out waiting for Xvfb socket {socket_path}")


def wait_for_zen_ready(client: Marionette) -> None:
    client.execute_async_script(
        """
        const done = arguments[arguments.length - 1];
        (async () => {
          await delayedStartupPromise;
          if (typeof gZenWorkspaces !== "undefined" && gZenWorkspaces.promiseInitialized) {
            await gZenWorkspaces.promiseInitialized;
          }
          await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
          done({ ok: true });
        })().catch(err => done({ ok: false, error: err ? ((err.message || String(err)) + "\\n" + (err.stack || "")) : String(err) }));
        """,
        script_timeout=30000,
    )


def exec_async_checked(client: Marionette, script: str, args: list[Any] | None = None) -> Any:
    res = client.execute_async_script(
        script,
        script_args=args or [],
        script_timeout=30000,
    )
    if not isinstance(res, dict) or not res.get("ok"):
        raise RuntimeError(f"Chrome script failed: {res!r}")
    return res.get("value")


def open_and_load_tab(client: Marionette, url: str, select: bool = True) -> None:
    exec_async_checked(
        client,
        """
        const [url, select, done] = arguments;
        (async () => {
          const tab = gBrowser.addTrustedTab("about:blank", { skipAnimation: true });
          const browser = gBrowser.getBrowserForTab(tab);
          await new Promise((resolve, reject) => {
            const timer = setTimeout(() => {
              browser.webProgress.removeProgressListener(listener);
              reject(new Error("Timed out loading tab URL: " + url));
            }, 15000);
            const listener = {
              QueryInterface: ChromeUtils.generateQI([
                "nsIWebProgressListener",
                "nsISupportsWeakReference",
              ]),
              onStateChange(webProgress, request, stateFlags, status) {
                if (
                  webProgress.isTopLevel &&
                  (stateFlags & Ci.nsIWebProgressListener.STATE_STOP) &&
                  (stateFlags & Ci.nsIWebProgressListener.STATE_IS_NETWORK)
                ) {
                  const spec = browser.currentURI ? browser.currentURI.spec : "";
                  if (spec === url) {
                    clearTimeout(timer);
                    browser.webProgress.removeProgressListener(listener);
                    resolve();
                  }
                }
              },
            };
            browser.webProgress.addProgressListener(
              listener,
              Ci.nsIWebProgress.NOTIFY_STATE_NETWORK
            );
            browser.loadURI(Services.io.newURI(url), {
              triggeringPrincipal: Services.scriptSecurityManager.getSystemPrincipal(),
            });
          });
          if (select) {
            gBrowser.selectedTab = tab;
          }
          await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
          done({ ok: true, value: { url } });
        })().catch(err => done({ ok: false, error: err ? ((err.message || String(err)) + "\\n" + (err.stack || "")) : String(err) }));
        """,
        [url, select],
    )


def disable_local_developer_mode(client: Marionette, base_url: str) -> None:
    """Deny Zen's auto-enabled localhost Developer Mode for the loopback fixture origin.

    Zen 1.26b automatically enables `.zen-browser-toolbar[developer]` (navy striped bar)
    and `[zen-developer-mode]` (dashed orange tab outline) for `localhost`, `127.0.0.1`,
    and `::1` via `src/zen/browser-toolbar/ZenBrowserToolbar.sys.mjs`. Denying the
    `zen-developer-mode` permission for our local fixture server origin matches what a
    normal user sees on normal websites while leaving `zen.browser-toolbar.enabled` true
    so Split View keeps its real pane toolbar.
    """
    exec_async_checked(
        client,
        """
        const [baseUrl, done] = arguments;
        (async () => {
          const {
            setDeveloperModeAllowed,
            isDeveloperModeAllowed,
          } = ChromeUtils.importESModule(
            "resource:///modules/zen/browsertoolbar/ZenBrowserToolbar.sys.mjs"
          );
          const uri = Services.io.newURI(baseUrl);
          setDeveloperModeAllowed(uri, false);
          if (isDeveloperModeAllowed(uri)) {
            throw new Error("Failed to disable zen-developer-mode for " + baseUrl);
          }
          await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
          done({ ok: true, value: { origin: baseUrl } });
        })().catch(err => done({ ok: false, error: err ? ((err.message || String(err)) + "\\n" + (err.stack || "")) : String(err) }));
        """,
        [base_url],
    )


def prepare_for_capture(client: Marionette, *, allow_focus: bool = False) -> None:
    """Strip Marionette remote-control chrome cues and clear chrome focus before capture."""
    exec_async_checked(
        client,
        """
        const [allowFocus, done] = arguments;
        (async () => {
          const root = document.documentElement;
          root.removeAttribute("remotecontrol");

          if (!allowFocus) {
            const active = document.activeElement;
            if (
              active &&
              active !== root &&
              active !== document.body &&
              active !== gBrowser.selectedBrowser &&
              typeof active.blur === "function"
            ) {
              active.blur();
            }
            if (gBrowser.selectedBrowser) {
              gBrowser.selectedBrowser.focus();
            }
          }

          await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));

          if (root.hasAttribute("remotecontrol")) {
            throw new Error("Chrome root still has remotecontrol attribute before capture");
          }
          const remoteBox = document.getElementById("remote-control-box");
          if (remoteBox) {
            const cs = window.getComputedStyle(remoteBox);
            const rect = remoteBox.getBoundingClientRect();
            if (cs.visibility === "visible" && rect.width > 0 && rect.height > 0) {
              throw new Error(
                "Remote control icon #remote-control-box is still visible: " +
                JSON.stringify({ visibility: cs.visibility, width: rect.width, height: rect.height })
              );
            }
          }
          const devToolbars = document.querySelectorAll(".zen-browser-toolbar[developer]");
          if (devToolbars.length > 0) {
            throw new Error(
              "Unexpected .zen-browser-toolbar[developer] present before capture: count=" +
              devToolbars.length
            );
          }
          const devTabs = document.querySelectorAll(".tabbrowser-tab[zen-developer-mode]");
          if (devTabs.length > 0) {
            throw new Error(
              "Unexpected .tabbrowser-tab[zen-developer-mode] present before capture: count=" +
              devTabs.length
            );
          }
          if (!allowFocus) {
            const focusVisible = Array.from(document.querySelectorAll(":focus-visible")).filter(
              el => el.tagName.toLowerCase() !== "browser"
            );
            if (focusVisible.length > 0) {
              throw new Error(
                "Unexpected :focus-visible chrome elements before capture: " +
                focusVisible.map(el => el.tagName + (el.id ? "#" + el.id : "")).join(", ")
              );
            }
          }
          done({ ok: true, value: null });
        })().catch(err => done({ ok: false, error: err ? ((err.message || String(err)) + "\\n" + (err.stack || "")) : String(err) }));
        """,
        [allow_focus],
    )


def settle_ui(client: Marionette, delay_ms: int = 350) -> None:
    exec_async_checked(
        client,
        """
        const [delayMs, done] = arguments;
        setTimeout(() => {
          requestAnimationFrame(() => {
            requestAnimationFrame(() => done({ ok: true, value: null }));
          });
        }, delayMs);
        """,
        [delay_ms],
    )


def collect_chrome_metadata(
    client: Marionette, state: str, zen_version: str, expected_scale: int, state_details: dict[str, Any]
) -> dict[str, Any]:
    raw = client.execute_script(
        """
        const [singleSelectors, multiSelectors] = arguments;
        const dpr = window.devicePixelRatio;

        function serializeElement(el, selector) {
          const rect = el.getBoundingClientRect();
          const cs = window.getComputedStyle(el);
          const visible =
            cs.display !== "none" &&
            cs.visibility !== "hidden" &&
            parseFloat(cs.opacity) > 0 &&
            rect.width > 0 &&
            rect.height > 0;
          return {
            selector,
            tag: el.tagName,
            id: el.id || null,
            classes: Array.from(el.classList || []),
            visible,
            bbox_css: {
              x: Number(rect.x.toFixed(2)),
              y: Number(rect.y.toFixed(2)),
              width: Number(rect.width.toFixed(2)),
              height: Number(rect.height.toFixed(2)),
              right: Number(rect.right.toFixed(2)),
              bottom: Number(rect.bottom.toFixed(2)),
            },
            bbox_px: {
              x: Math.round(rect.x * dpr),
              y: Math.round(rect.y * dpr),
              width: Math.round(rect.width * dpr),
              height: Math.round(rect.height * dpr),
              right: Math.round(rect.right * dpr),
              bottom: Math.round(rect.bottom * dpr),
            },
            computed_style: {
              background: cs.background,
              backgroundColor: cs.backgroundColor,
              backgroundImage: cs.backgroundImage,
              borderRadius: cs.borderRadius,
              borderTopLeftRadius: cs.borderTopLeftRadius,
              borderTopRightRadius: cs.borderTopRightRadius,
              borderBottomRightRadius: cs.borderBottomRightRadius,
              borderBottomLeftRadius: cs.borderBottomLeftRadius,
              padding: cs.padding,
              paddingTop: cs.paddingTop,
              paddingRight: cs.paddingRight,
              paddingBottom: cs.paddingBottom,
              paddingLeft: cs.paddingLeft,
              font: cs.font,
              fontFamily: cs.fontFamily,
              fontSize: cs.fontSize,
              fontWeight: cs.fontWeight,
              lineHeight: cs.lineHeight,
              color: cs.color,
              border: cs.border,
              boxShadow: cs.boxShadow,
              opacity: cs.opacity,
              display: cs.display,
              visibility: cs.visibility,
              transform: cs.transform,
              gap: cs.gap,
            },
          };
        }

        const elements = {};
        for (const [name, selector] of singleSelectors) {
          const el = document.querySelector(selector);
          elements[name] = el ? serializeElement(el, selector) : null;
        }

        const elementLists = {};
        for (const [name, selector] of multiSelectors) {
          elementLists[name] = Array.from(document.querySelectorAll(selector)).map(el =>
            serializeElement(el, selector)
          );
        }

        const root = document.documentElement;
        const rootAttrs = {};
        for (const attr of [
          "zen-compact-mode",
          "zen-single-toolbar",
          "zen-sidebar-expanded",
          "zen-right-side",
          "zen-split-view",
          "zen-welcome-stage",
          "zen-workspace-id",
          "zen-should-be-dark-mode",
          "remotecontrol",
        ]) {
          if (root.hasAttribute(attr)) {
            rootAttrs[attr] = root.getAttribute(attr);
          }
        }

        return {
          devicePixelRatio: dpr,
          window: {
            outerWidth: window.outerWidth,
            outerHeight: window.outerHeight,
            innerWidth: window.innerWidth,
            innerHeight: window.innerHeight,
            screenWidth: window.screen.width,
            screenHeight: window.screen.height,
          },
          root_attributes: rootAttrs,
          elements,
          element_lists: elementLists,
        };
        """,
        script_args=[CHROME_SELECTORS, MULTI_SELECTORS],
    )

    if abs(float(raw["devicePixelRatio"]) - float(expected_scale)) > 0.01:
        raise RuntimeError(
            f"State {state!r}: expected devicePixelRatio={expected_scale}, "
            f"got {raw['devicePixelRatio']}"
        )

    return {
        "state": state,
        "zen_version": zen_version,
        "scale": raw["devicePixelRatio"],
        "window": raw["window"],
        "root_attributes": raw["root_attributes"],
        "state_details": state_details,
        "elements": raw["elements"],
        "element_lists": raw["element_lists"],
    }


def save_capture(
    client: Marionette,
    out_dir: Path,
    state: str,
    zen_version: str,
    expected_scale: int,
    state_details: dict[str, Any],
    *,
    allow_focus: bool = False,
) -> tuple[Path, Path, tuple[int, int]]:
    prepare_for_capture(client, allow_focus=allow_focus)
    metadata = collect_chrome_metadata(client, state, zen_version, expected_scale, state_details)
    b64 = client.screenshot(full=True)
    png_bytes = base64.b64decode(b64)
    im = Image.open(io.BytesIO(png_bytes))
    expected_w = LOGICAL_WIDTH * expected_scale
    expected_h = LOGICAL_HEIGHT * expected_scale
    if im.size != (expected_w, expected_h):
        raise RuntimeError(
            f"State {state!r}: expected PNG size {(expected_w, expected_h)}, got {im.size}"
        )

    metadata["screenshot"] = {
        "width_px": im.size[0],
        "height_px": im.size[1],
        "mode": im.mode,
        "bytes": len(png_bytes),
    }

    png_path = out_dir / f"{state}.png"
    json_path = out_dir / f"{state}.json"
    png_path.write_bytes(png_bytes)
    json_path.write_text(json.dumps(metadata, indent=2) + "\n", encoding="utf-8")
    return png_path, json_path, im.size


def capture_default(client: Marionette, base_url: str) -> dict[str, Any]:
    open_and_load_tab(client, f"{base_url}/home.html", select=True)
    open_and_load_tab(client, f"{base_url}/notes.html", select=False)
    settle_ui(client)
    details = client.execute_script(
        """
        gBrowser.selectedBrowser.focus();
        const toolbox = document.getElementById("navigator-toolbox");
        const rect = toolbox ? toolbox.getBoundingClientRect() : null;
        if (!rect || rect.width < 100) {
          throw new Error("Default state: sidebar #navigator-toolbox is not visible");
        }
        const selectedTab = gBrowser.selectedTab;
        if (selectedTab.hasAttribute("zen-empty-tab")) {
          throw new Error("Default state: selected tab is still zen-empty-tab");
        }
        const realTabs = gBrowser.tabs.filter(t => !t.hasAttribute("zen-empty-tab"));
        if (realTabs.length < 2) {
          throw new Error("Default state: expected at least 2 real tabs, got " + realTabs.length);
        }
        return {
          active_url: gBrowser.selectedBrowser.currentURI.spec,
          tab_count: realTabs.length,
          compact_mode: gZenCompactModeManager.preference,
          sidebar_width_css: Number(rect.width.toFixed(2)),
          active_workspace_uuid: gZenWorkspaces.activeWorkspace,
        };
        """
    )
    return details


def capture_default_dark(client: Marionette) -> dict[str, Any]:
    chrome_info = exec_async_checked(
        client,
        """
        const [done] = arguments;
        (async () => {
          Services.prefs.setIntPref("ui.systemUsesDarkTheme", 1);
          Services.prefs.setIntPref("layout.css.prefers-color-scheme.content-override", 0);
          const deadline = Date.now() + 5000;
          while (Date.now() < deadline) {
            const mqlDark = window.matchMedia("(prefers-color-scheme: dark)").matches;
            const themeDark = typeof gZenThemePicker !== "undefined" ? gZenThemePicker.isDarkMode : mqlDark;
            const rootScheme = window.getComputedStyle(document.documentElement).colorScheme;
            if (mqlDark && themeDark && rootScheme.includes("dark")) {
              break;
            }
            await new Promise(r => setTimeout(r, 50));
          }
          await new Promise(r => setTimeout(r, 350));
          await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));

          const mqlDark = window.matchMedia("(prefers-color-scheme: dark)").matches;
          const themeDark = typeof gZenThemePicker !== "undefined" ? gZenThemePicker.isDarkMode : null;
          const rootScheme = window.getComputedStyle(document.documentElement).colorScheme;
          const toolboxBg = window.getComputedStyle(
            document.getElementById("main-window")
          ).backgroundColor;
          if (!mqlDark) {
            throw new Error("default-dark: chrome prefers-color-scheme: dark did not become true");
          }
          if (themeDark !== true) {
            throw new Error("default-dark: gZenThemePicker.isDarkMode is not true: " + themeDark);
          }
          if (!rootScheme.includes("dark")) {
            throw new Error("default-dark: chrome root color-scheme is not dark: " + rootScheme);
          }
          const toolbox = document.getElementById("navigator-toolbox");
          const rect = toolbox ? toolbox.getBoundingClientRect() : null;
          if (!rect || rect.width < 100) {
            throw new Error("default-dark: sidebar #navigator-toolbox is not visible");
          }
          const realTabs = gBrowser.tabs.filter(t => !t.hasAttribute("zen-empty-tab"));
          done({
            ok: true,
            value: {
              active_url: gBrowser.selectedBrowser.currentURI.spec,
              tab_count: realTabs.length,
              compact_mode: gZenCompactModeManager.preference,
              sidebar_width_css: Number(rect.width.toFixed(2)),
              active_workspace_uuid: gZenWorkspaces.activeWorkspace,
              chrome_prefers_dark: mqlDark,
              theme_picker_dark: themeDark,
              root_color_scheme: rootScheme,
              main_window_bg: toolboxBg,
            },
          });
        })().catch(err => done({ ok: false, error: err ? ((err.message || String(err)) + "\\n" + (err.stack || "")) : String(err) }));
        """,
    )

    # Verify the selected tab's web content also observes prefers-color-scheme: dark.
    expected_url = chrome_info["active_url"]
    client.set_context(client.CONTEXT_CONTENT)
    try:
        content_info = None
        for handle in client.window_handles:
            client.switch_to_window(handle)
            info = client.execute_script(
                """
                return {
                  href: window.location.href,
                  content_prefers_dark: window.matchMedia("(prefers-color-scheme: dark)").matches,
                  content_body_bg: window.getComputedStyle(document.body).backgroundColor,
                };
                """
            )
            if info.get("href") == expected_url:
                content_info = info
                break
    finally:
        client.set_context(client.CONTEXT_CHROME)

    if content_info is None:
        raise RuntimeError(
            f"default-dark: could not locate content window for {expected_url!r}"
        )
    if not content_info.get("content_prefers_dark"):
        raise RuntimeError(
            f"default-dark: content prefers-color-scheme: dark is false: {content_info!r}"
        )
    if content_info.get("content_body_bg") != "rgb(20, 20, 23)":
        raise RuntimeError(
            f"default-dark: content page did not apply dark background rgb(20, 20, 23): {content_info!r}"
        )
    settle_ui(client)
    chrome_info.update(
        {
            "content_prefers_dark": content_info["content_prefers_dark"],
            "content_body_bg": content_info["content_body_bg"],
        }
    )
    return chrome_info


def exit_default_dark(client: Marionette) -> None:
    exec_async_checked(
        client,
        """
        const [done] = arguments;
        (async () => {
          Services.prefs.setIntPref("ui.systemUsesDarkTheme", 0);
          Services.prefs.setIntPref("layout.css.prefers-color-scheme.content-override", 2);
          const deadline = Date.now() + 5000;
          while (Date.now() < deadline) {
            const mqlDark = window.matchMedia("(prefers-color-scheme: dark)").matches;
            const themeDark = typeof gZenThemePicker !== "undefined" ? gZenThemePicker.isDarkMode : mqlDark;
            if (!mqlDark && !themeDark) {
              break;
            }
            await new Promise(r => setTimeout(r, 50));
          }
          await new Promise(r => setTimeout(r, 350));
          await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
          if (window.matchMedia("(prefers-color-scheme: dark)").matches) {
            throw new Error("exit_default_dark: chrome is still in dark mode");
          }
          if (typeof gZenThemePicker !== "undefined" && gZenThemePicker.isDarkMode) {
            throw new Error("exit_default_dark: gZenThemePicker.isDarkMode is still true");
          }
          done({ ok: true, value: null });
        })().catch(err => done({ ok: false, error: err ? ((err.message || String(err)) + "\\n" + (err.stack || "")) : String(err) }));
        """,
    )


def capture_compact_mode(client: Marionette) -> dict[str, Any]:
    exec_async_checked(
        client,
        """
        const [done] = arguments;
        (async () => {
          Services.prefs.setBoolPref("zen.view.compact.hide-tabbar", true);
          Services.prefs.setBoolPref("zen.view.compact.hide-toolbar", true);
          gZenCompactModeManager.preference = true;
          gZenCompactModeManager._ignoreNextHover = true;
          const toolbox = document.getElementById("navigator-toolbox");
          for (const attr of [
            "zen-has-hover",
            "zen-has-implicit-hover",
            "zen-user-show",
            "flash-popup",
            "has-popup-menu",
            "zen-compact-mode-active",
          ]) {
            toolbox?.removeAttribute(attr);
          }
          gBrowser.selectedBrowser.focus();
          await new Promise(r => setTimeout(r, 450));
          await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
          const attr = document.documentElement.getAttribute("zen-compact-mode");
          if (attr !== "true" || !gZenCompactModeManager.preference) {
            throw new Error("Failed to enable Compact Mode: zen-compact-mode=" + attr);
          }
          const tabbox = document.getElementById("tabbrowser-tabbox").getBoundingClientRect();
          if (tabbox.left > 40) {
            throw new Error("Compact Mode content did not expand to left edge: left=" + tabbox.left);
          }
          const tbRect = toolbox.getBoundingClientRect();
          const titlebar = document.getElementById("titlebar");
          const titlebarVis = titlebar ? window.getComputedStyle(titlebar).visibility : null;
          if (tbRect.right > 20 && titlebarVis !== "hidden") {
            const attrs = Array.from(toolbox.attributes).map(a => `${a.name}=${a.value}`);
            throw new Error(
              "Compact Mode sidebar is still visible: toolbox.right=" +
              tbRect.right + ", titlebar.visibility=" + titlebarVis + ", attrs=" + JSON.stringify(attrs)
            );
          }
          done({
            ok: true,
            value: {
              compact_mode: gZenCompactModeManager.preference,
              hide_tabbar: Services.prefs.getBoolPref("zen.view.compact.hide-tabbar"),
              hide_toolbar: Services.prefs.getBoolPref("zen.view.compact.hide-toolbar"),
              toolbox_right_css: Number(tbRect.right.toFixed(2)),
              titlebar_visibility: titlebarVis,
              tabbox_left_css: Number(tabbox.left.toFixed(2)),
              tabbox_width_css: Number(tabbox.width.toFixed(2)),
              active_url: gBrowser.selectedBrowser.currentURI.spec,
            },
          });
        })().catch(err => done({ ok: false, error: err ? ((err.message || String(err)) + "\\n" + (err.stack || "")) : String(err) }));
        """,
    )
    settle_ui(client)
    return client.execute_script(
        """
        const tabbox = document.getElementById("tabbrowser-tabbox").getBoundingClientRect();
        const toolbox = document.getElementById("navigator-toolbox").getBoundingClientRect();
        const titlebar = document.getElementById("titlebar");
        return {
          compact_mode: gZenCompactModeManager.preference,
          toolbox_right_css: Number(toolbox.right.toFixed(2)),
          titlebar_visibility: titlebar ? window.getComputedStyle(titlebar).visibility : null,
          tabbox_left_css: Number(tabbox.left.toFixed(2)),
          tabbox_width_css: Number(tabbox.width.toFixed(2)),
          active_url: gBrowser.selectedBrowser.currentURI.spec,
        };
        """
    )


def exit_compact_mode(client: Marionette) -> None:
    exec_async_checked(
        client,
        """
        const [done] = arguments;
        (async () => {
          gZenCompactModeManager.preference = false;
          await new Promise(r => setTimeout(r, 350));
          await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
          if (gZenCompactModeManager.preference) {
            throw new Error("Failed to exit Compact Mode");
          }
          done({ ok: true, value: null });
        })().catch(err => done({ ok: false, error: err ? ((err.message || String(err)) + "\\n" + (err.stack || "")) : String(err) }));
        """,
    )


def capture_split_view(client: Marionette, base_url: str) -> dict[str, Any]:
    left_url = f"{base_url}/split-left.html"
    right_url = f"{base_url}/split-right.html"
    open_and_load_tab(client, left_url, select=True)
    open_and_load_tab(client, right_url, select=False)
    details = exec_async_checked(
        client,
        """
        const [leftUrl, rightUrl, done] = arguments;
        (async () => {
          const tabs = Array.from(gBrowser.tabs);
          const leftTab = tabs.find(t => gBrowser.getBrowserForTab(t).currentURI.spec === leftUrl);
          const rightTab = tabs.find(t => gBrowser.getBrowserForTab(t).currentURI.spec === rightUrl);
          if (!leftTab || !rightTab) {
            throw new Error("Split view tabs not found");
          }
          const activated = new Promise((resolve, reject) => {
            const timer = setTimeout(() => reject(new Error("Timed out waiting for SplitViewActivated")), 10000);
            window.addEventListener("ZenViewSplitter:SplitViewActivated", () => {
              clearTimeout(timer);
              resolve();
            }, { once: true });
          });
          gZenViewSplitter.splitTabs([leftTab, rightTab], "vsep");
          await activated;
          await new Promise(r => setTimeout(r, 350));
          await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
          const panes = Array.from(document.querySelectorAll(".browserSidebarContainer[zen-split='true']"));
          if (panes.length !== 2) {
            throw new Error("Expected 2 split view panes, found " + panes.length);
          }
          const rects = panes.map(p => {
            const r = p.getBoundingClientRect();
            return { x: Number(r.x.toFixed(2)), y: Number(r.y.toFixed(2)), width: Number(r.width.toFixed(2)), height: Number(r.height.toFixed(2)) };
          });
          if (rects.some(r => r.width < 200 || r.height < 200)) {
            throw new Error("Split panes have invalid dimensions: " + JSON.stringify(rects));
          }
          done({
            ok: true,
            value: {
              split_type: "vsep",
              pane_urls: [leftUrl, rightUrl],
              pane_count: panes.length,
              pane_rects_css: rects,
            },
          });
        })().catch(err => done({ ok: false, error: err ? ((err.message || String(err)) + "\\n" + (err.stack || "")) : String(err) }));
        """,
        [left_url, right_url],
    )
    settle_ui(client)
    return details


def exit_split_view(client: Marionette, base_url: str) -> None:
    home_url = f"{base_url}/home.html"
    exec_async_checked(
        client,
        """
        const [homeUrl, done] = arguments;
        (async () => {
          const homeTab = Array.from(gBrowser.tabs).find(
            t => gBrowser.getBrowserForTab(t).currentURI.spec === homeUrl
          );
          if (!homeTab) {
            throw new Error("Home tab not found when exiting Split View");
          }
          gBrowser.selectedTab = homeTab;
          await new Promise(r => setTimeout(r, 250));
          await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
          done({ ok: true, value: null });
        })().catch(err => done({ ok: false, error: err ? ((err.message || String(err)) + "\\n" + (err.stack || "")) : String(err) }));
        """,
        [home_url],
    )


def capture_glance(client: Marionette, base_url: str) -> dict[str, Any]:
    home_url = f"{base_url}/home.html"
    glance_url = f"{base_url}/glance.html"
    details = exec_async_checked(
        client,
        """
        const [homeUrl, glanceUrl, done] = arguments;
        (async () => {
          const homeTab = Array.from(gBrowser.tabs).find(
            t => gBrowser.getBrowserForTab(t).currentURI.spec === homeUrl
          );
          if (!homeTab) {
            throw new Error("Home tab not found for Glance capture");
          }
          gBrowser.selectedTab = homeTab;
          await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));

          const parentRect = gBrowser.getBrowserForTab(homeTab).getBoundingClientRect();
          const glanceTab = await gZenGlanceManager.openGlance({
            url: glanceUrl,
            clientX: Math.round(parentRect.left + parentRect.width / 2),
            clientY: Math.round(parentRect.top + parentRect.height / 2),
            width: 180,
            height: 40,
            triggeringPrincipal: Services.scriptSecurityManager.getSystemPrincipal(),
          });
          if (!glanceTab) {
            throw new Error("gZenGlanceManager.openGlance returned null");
          }

          const glanceBrowser = gBrowser.getBrowserForTab(glanceTab);
          const deadline = Date.now() + 15000;
          while (Date.now() < deadline) {
            const spec = glanceBrowser.currentURI ? glanceBrowser.currentURI.spec : "";
            const loading = glanceBrowser.webProgress && glanceBrowser.webProgress.isLoadingDocument;
            const overlay = document.querySelector(".browserSidebarContainer.zen-glance-overlay");
            const container = overlay && overlay.querySelector(".browserContainer");
            const finished = container && container.getAttribute("has-finished-animation") === "true";
            if (spec === glanceUrl && !loading && finished) {
              break;
            }
            await new Promise(r => setTimeout(r, 100));
          }

          const overlay = document.querySelector(".browserSidebarContainer.zen-glance-overlay");
          const container = overlay && overlay.querySelector(".browserContainer");
          const sidebar = document.querySelector(".zen-glance-sidebar-container");
          if (!overlay || !container) {
            throw new Error("Glance overlay DOM not present after openGlance");
          }
          if (glanceBrowser.currentURI.spec !== glanceUrl) {
            throw new Error("Glance did not load expected URL: " + glanceBrowser.currentURI.spec);
          }
          if (container.getAttribute("has-finished-animation") !== "true") {
            throw new Error("Glance opening animation did not finish");
          }
          const cRect = container.getBoundingClientRect();
          if (cRect.width < 300 || cRect.height < 300) {
            throw new Error("Glance container rect too small: " + JSON.stringify(cRect));
          }
          await new Promise(r => setTimeout(r, 300));
          await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
          done({
            ok: true,
            value: {
              source_url: homeUrl,
              glance_url: glanceBrowser.currentURI.spec,
              has_finished_animation: container.getAttribute("has-finished-animation"),
              has_sidebar_controls: Boolean(sidebar),
              glance_rect_css: {
                x: Number(cRect.x.toFixed(2)),
                y: Number(cRect.y.toFixed(2)),
                width: Number(cRect.width.toFixed(2)),
                height: Number(cRect.height.toFixed(2)),
              },
            },
          });
        })().catch(err => done({ ok: false, error: err ? ((err.message || String(err)) + "\\n" + (err.stack || "")) : String(err) }));
        """,
        [home_url, glance_url],
    )
    settle_ui(client)
    return details


def exit_glance(client: Marionette) -> None:
    exec_async_checked(
        client,
        """
        const [done] = arguments;
        (async () => {
          await gZenGlanceManager.closeGlance({ onTabClose: true, skipPermitUnload: true });
          const deadline = Date.now() + 5000;
          while (Date.now() < deadline) {
            if (!document.querySelector(".browserSidebarContainer.zen-glance-overlay")) {
              break;
            }
            await new Promise(r => setTimeout(r, 50));
          }
          await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
          if (document.querySelector(".browserSidebarContainer.zen-glance-overlay")) {
            throw new Error("Glance overlay still present after closeGlance");
          }
          done({ ok: true, value: null });
        })().catch(err => done({ ok: false, error: err ? ((err.message || String(err)) + "\\n" + (err.stack || "")) : String(err) }));
        """,
    )


def capture_space_switch(client: Marionette, base_url: str) -> dict[str, Any]:
    work_url = f"{base_url}/work.html"
    switch_info = exec_async_checked(
        client,
        """
        const [done] = arguments;
        (async () => {
          const initialUUID = gZenWorkspaces.activeWorkspace;
          const initialWorkspaces = gZenWorkspaces.getWorkspaces();
          const initialName = initialWorkspaces.find(w => w.uuid === initialUUID)?.name || null;

          const workSpace = await gZenWorkspaces.createAndSaveWorkspace("Work", "💼", false);
          if (!workSpace || !workSpace.uuid) {
            throw new Error("createAndSaveWorkspace failed to create Work space");
          }
          // Apply a distinct gradient theme so the space switch is visually unmistakable.
          workSpace.theme = {
            type: "gradient",
            gradientColors: [
              { c: [124, 58, 237], isCustom: false, algorithm: "analogous", isPrimary: true, lightness: 55, position: { x: 180, y: 120 }, type: "explicit-lightness" },
              { c: [59, 130, 246], isCustom: false, algorithm: "analogous", isPrimary: false, lightness: 60, position: { x: 260, y: 220 }, type: "explicit-lightness" },
            ],
            opacity: 0.65,
            rotation: 45,
            texture: 0,
            textureType: "grain",
          };
          gZenWorkspaces.saveWorkspace(workSpace);

          // Explicitly switch back to initial space, then switch forward to Work space
          // to exercise the real Space switch path.
          const firstSpace = gZenWorkspaces.getWorkspaces().find(w => w.uuid === initialUUID);
          await gZenWorkspaces.changeWorkspace(firstSpace);
          await new Promise(r => setTimeout(r, 200));
          await gZenWorkspaces.changeWorkspace(workSpace);
          await new Promise(r => setTimeout(r, 350));
          await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));

          if (gZenWorkspaces.activeWorkspace !== workSpace.uuid) {
            throw new Error(
              "Active workspace did not switch to Work: expected " +
              workSpace.uuid + ", got " + gZenWorkspaces.activeWorkspace
            );
          }

          done({
            ok: true,
            value: {
              from_workspace_uuid: initialUUID,
              from_workspace_name: initialName,
              to_workspace_uuid: workSpace.uuid,
              to_workspace_name: workSpace.name,
              to_workspace_icon: workSpace.icon,
              workspace_count: gZenWorkspaces.getWorkspaces().length,
            },
          });
        })().catch(err => done({ ok: false, error: err ? ((err.message || String(err)) + "\\n" + (err.stack || "")) : String(err) }));
        """,
    )
    open_and_load_tab(client, work_url, select=True)
    client.execute_script("gBrowser.selectedBrowser.focus();")
    settle_ui(client)
    final_check = client.execute_script(
        """
        const indicator = document.querySelector(
          "zen-workspace[active='true'] .zen-current-workspace-indicator-name"
        );
        return {
          active_workspace_uuid: gZenWorkspaces.activeWorkspace,
          indicator_text: indicator ? indicator.textContent.trim() : null,
          active_url: gBrowser.selectedBrowser.currentURI.spec,
          workspace_button_count: document.querySelectorAll("#zen-workspaces-button > toolbarbutton").length,
        };
        """
    )
    if final_check["active_workspace_uuid"] != switch_info["to_workspace_uuid"]:
        raise RuntimeError(
            f"Workspace changed unexpectedly after loading tab: {final_check!r}"
        )
    if final_check["indicator_text"] != "Work":
        raise RuntimeError(
            f"Expected active workspace indicator text 'Work', got {final_check['indicator_text']!r}"
        )
    switch_info.update(final_check)
    return switch_info


def run_capture(zen_dir: Path, out_dir: Path, scale: int) -> None:
    zen_bin, zen_version = verify_zen_binary(zen_dir)
    out_dir.mkdir(parents=True, exist_ok=True)

    server, base_url = start_local_server()
    display = find_free_display()
    marionette_port = find_free_port()
    profile_dir = Path(tempfile.mkdtemp(prefix="zen-capture-profile-"))

    xvfb: subprocess.Popen[bytes] | None = None
    zen_proc: subprocess.Popen[bytes] | None = None
    client: Marionette | None = None

    try:
        write_profile_prefs(profile_dir, marionette_port, scale)
        xvfb = start_xvfb(display, LOGICAL_WIDTH, LOGICAL_HEIGHT, scale)

        env = os.environ.copy()
        env["DISPLAY"] = display
        env["MOZ_ENABLE_WAYLAND"] = "0"
        env["GDK_BACKEND"] = "x11"
        env["GDK_SCALE"] = str(scale)
        env["MOZ_REMOTE_ALLOW_SYSTEM_ACCESS"] = "1"
        # Ensure we never inherit any real XDG/profile overrides.
        env["XDG_CONFIG_HOME"] = str(profile_dir / "xdg-config")
        env["XDG_CACHE_HOME"] = str(profile_dir / "xdg-cache")
        env["XDG_DATA_HOME"] = str(profile_dir / "xdg-data")

        zen_proc = subprocess.Popen(
            [
                str(zen_bin),
                "--profile",
                str(profile_dir),
                "--marionette",
                "--no-remote",
                "--new-instance",
            ],
            env=env,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.PIPE,
        )

        client = Marionette(host="127.0.0.1", port=marionette_port)
        client.raise_for_port(timeout=45)
        client.start_session()
        client.set_context(client.CONTEXT_CHROME)
        wait_for_zen_ready(client)
        disable_local_developer_mode(client, base_url)
        client.set_window_rect(x=0, y=0, width=LOGICAL_WIDTH, height=LOGICAL_HEIGHT)
        settle_ui(client, delay_ms=500)

        results: list[tuple[str, Path, Path, tuple[int, int]]] = []

        # 1. Default window with sidebar (light)
        details = capture_default(client, base_url)
        png, js, size = save_capture(client, out_dir, "default", zen_version, scale, details)
        results.append(("default", png, js, size))

        # 2. Default window with OS and content color scheme set to dark
        details = capture_default_dark(client)
        png, js, size = save_capture(client, out_dir, "default-dark", zen_version, scale, details)
        results.append(("default-dark", png, js, size))
        exit_default_dark(client)

        # 3. Compact Mode
        details = capture_compact_mode(client)
        png, js, size = save_capture(client, out_dir, "compact-mode", zen_version, scale, details)
        results.append(("compact-mode", png, js, size))
        exit_compact_mode(client)

        # 4. Split View with two local pages
        details = capture_split_view(client, base_url)
        png, js, size = save_capture(client, out_dir, "split-view", zen_version, scale, details)
        results.append(("split-view", png, js, size))
        exit_split_view(client, base_url)

        # 5. Glance open on a local link
        details = capture_glance(client, base_url)
        png, js, size = save_capture(client, out_dir, "glance", zen_version, scale, details)
        results.append(("glance", png, js, size))
        exit_glance(client)

        # 6. Space switch
        details = capture_space_switch(client, base_url)
        png, js, size = save_capture(client, out_dir, "space-switch", zen_version, scale, details)
        results.append(("space-switch", png, js, size))

        print(f"Captured {len(results)} states from Zen {zen_version} at {scale}x scale:")
        for state, png_path, json_path, size in results:
            print(f"  {state:14s} -> {png_path} ({size[0]}x{size[1]}), {json_path}")

    finally:
        if client is not None:
            try:
                client.delete_session()
            except Exception:
                pass
        if zen_proc is not None:
            zen_proc.terminate()
            try:
                zen_proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                zen_proc.kill()
                zen_proc.wait(timeout=5)
        if xvfb is not None:
            xvfb.terminate()
            try:
                xvfb.wait(timeout=5)
            except subprocess.TimeoutExpired:
                xvfb.kill()
                xvfb.wait(timeout=5)
        server.shutdown()
        server.server_close()
        shutil.rmtree(profile_dir, ignore_errors=True)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--zen-dir",
        type=Path,
        default=DEFAULT_ZEN_DIR,
        help=f"Directory containing extracted Zen 1.26b binary (default: {DEFAULT_ZEN_DIR})",
    )
    parser.add_argument(
        "--out-dir",
        type=Path,
        default=DEFAULT_OUT_DIR,
        help=f"Output directory for PNG and JSON captures (default: {DEFAULT_OUT_DIR})",
    )
    parser.add_argument(
        "--scale",
        type=int,
        choices=(1, 2),
        default=DEFAULT_SCALE,
        help=f"HiDPI scale factor under Xvfb (default: {DEFAULT_SCALE})",
    )
    args = parser.parse_args()
    run_capture(args.zen_dir, args.out_dir, args.scale)
    return 0


if __name__ == "__main__":
    sys.exit(main())
