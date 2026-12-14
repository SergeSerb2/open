#!/usr/bin/env python3
"""Capture reference screenshots and chrome layout/style JSON from Zen 1.26b.

Runs Zen 1.26b under Xvfb with a fresh temporary profile and drives it over
Marionette in the chrome context. Serves deterministic local HTML pages from
an in-process loopback HTTP server (no external network requests during capture).

Outputs .re/zen-capture/<state>.{png,json} for 14 states:
  1. default         - Default window with sidebar and local tabs (light)
  2. default-dark    - Default window with OS and content color scheme set to dark
  3. compact-mode    - Compact Mode enabled (sidebar hidden)
  4. split-view      - Split View with two local pages side by side
  5. glance          - Glance overlay open on a local link
  6. space-switch    - Switched to a second Space with its own local tab
  7. essentials      - Default tabs plus six Essentials (and -dark)
  8. pinned          - Three pinned tabs (the middle one selected), separator,
                       two normal tabs (and -dark)
  9. pinned-changed  - As pinned, with the first pinned tab navigated away
                       from its pinned URL (reset-pin box shown) (and -dark)
 10. hover           - Default tabs with the pointer on the inactive tab
                       (synthesized inside Zen) (and -dark)
States 1-6 share one Zen session; 7-10 each start a fresh session.
"""

from __future__ import annotations

import argparse
import base64
import configparser
from contextlib import contextmanager
import http.server
import io
import json
import math
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
from collections.abc import Iterator
from pathlib import Path
from typing import Any

from marionette_driver.marionette import Marionette
from PIL import Image

EXPECTED_ZEN_VERSION = "1.26b"
DEFAULT_ZEN_DIR = Path("/home/serge/.cache/open-desktop/zen-bin/zen")
DEFAULT_OUT_DIR = Path(".re/zen-capture")

FIXTURE_PORT = 45199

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
    "essentials",
    "essentials-dark",
    "pinned",
    "pinned-dark",
    "pinned-changed",
    "pinned-changed-dark",
    "hover",
    "hover-dark",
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
    ("essentials_container", ".zen-essentials-container:not([hidden='true'])"),
    ("pinned_section", "zen-workspace[active='true'] .zen-workspace-pinned-tabs-section"),
    ("pinned_separator", "zen-workspace[active='true'] .pinned-tabs-container-separator"),
    ("hovered_tab", ".tabbrowser-tab:hover"),
    ("hovered_tab_background", ".tabbrowser-tab:hover .tab-background"),
    ("hovered_close_button", ".tabbrowser-tab:hover .tab-close-button"),
    ("reset_pin_button", ".tabbrowser-tab[zen-pinned-changed='true'] .tab-reset-pin-button"),
    ("selected_reset_button", ".tabbrowser-tab[selected][pinned] .tab-reset-button"),
    ("urlbar_input", "#urlbar-input"),
    ("copy_url_button", "#zen-copy-url-button"),
    ("identity_box", "#identity-box"),
    ("identity_icon_box", "#identity-icon-box"),
    ("identity_permission_box", "#identity-permission-box"),
    ("page_action_buttons", "#page-action-buttons"),
    ("pinned_separator_line", "zen-workspace[active='true'] .pinned-tabs-container-separator toolbarseparator"),
    ("clear_tabs_button", "zen-workspace[active='true'] .zen-workspace-close-unpinned-tabs-button"),
    ("clear_tabs_button_text", "zen-workspace[active='true'] .zen-workspace-close-unpinned-tabs-button .toolbarbutton-text"),
    ("urlbar_search_mode_indicator", "#urlbar-search-mode-indicator"),
    ("urlbar_search_mode_indicator_title", "#urlbar-search-mode-indicator-title"),
    ("urlbar_view", "#urlbar > .urlbarView"),
    ("urlbar_results", "#urlbar-results"),
    ("urlbar_notification", "#zen-urlbar-notification"),
    ("urlbar_underlay", "#zen-urlbar-underlay"),
    ("compact_toolbar_background", "#titlebar > .zen-toolbar-background"),
    ("toast_container", "#zen-toast-container"),
    ("toast", "#zen-toast-container > .zen-toast"),
    ("toast_label", "#zen-toast-container > .zen-toast label:not(.description)"),
    ("toast_shortcut", "#zen-toast-container > .zen-toast label span"),
    ("toast_description", "#zen-toast-container > .zen-toast .description"),
    ("toast_button", "#zen-toast-container > .zen-toast button"),
]

MULTI_SELECTORS: list[tuple[str, str]] = [
    ("split_panes", ".browserSidebarContainer[zen-split='true']"),
    ("workspace_buttons", "#zen-workspaces-button > toolbarbutton"),
    ("visible_tabs", "zen-workspace[active='true'] .tabbrowser-tab:not([zen-empty-tab='true'])"),
    ("essential_tiles", ".zen-essentials-container:not([hidden='true']) .tabbrowser-tab[zen-essential='true']"),
    ("essential_tile_backgrounds", ".zen-essentials-container:not([hidden='true']) .tabbrowser-tab[zen-essential='true'] .tab-background"),
    ("pinned_tabs", "zen-workspace[active='true'] .zen-workspace-pinned-tabs-section .tabbrowser-tab"),
    ("normal_tabs", "zen-workspace[active='true'] .zen-workspace-normal-tabs-section .tabbrowser-tab:not([zen-empty-tab='true'])"),
    ("urlbar_rows", "#urlbar-results > .urlbarView-row"),
    ("toasts", "#zen-toast-container > .zen-toast"),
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
    # Fixed port: the URL field shows "127.0.0.1:<port>/…", and the sidebar kit
    # draws that text, so the port must be the same in every run. Binding fails
    # loudly (OSError) when the port is busy.
    server = http.server.ThreadingHTTPServer(("127.0.0.1", FIXTURE_PORT), _FixtureHandler)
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


def write_profile_prefs(
    profile_dir: Path,
    marionette_port: int,
    scale: int,
    *,
    reduced_motion: bool = True,
) -> None:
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
        f'user_pref("ui.prefersReducedMotion", {1 if reduced_motion else 0});',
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


def exec_async_checked(
    client: Marionette,
    script: str,
    args: list[Any] | None = None,
    *,
    timeout_ms: int = 30000,
) -> Any:
    res = client.execute_async_script(
        script,
        script_args=args or [],
        script_timeout=timeout_ms,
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
        timeout_ms=120000,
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
            attributes: Object.fromEntries(
              ["selected", "pinned", "zen-essential", "zen-pinned-changed", "label", "visuallyselected", "open", "breakout-extend", "zen-floating-urlbar", "zen-newtab", "type", "has-action", "zen-user-show"]
                .filter(a => el.hasAttribute(a))
                .map(a => [a, el.getAttribute(a)])
            ),
            text: el.textContent ? el.textContent.trim().slice(0, 160) : "",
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
              outline: cs.outline,
              outlineOffset: cs.outlineOffset,
              backdropFilter: cs.backdropFilter,
              opacity: cs.opacity,
              display: cs.display,
              visibility: cs.visibility,
              transform: cs.transform,
              translate: cs.translate,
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


# Synthesized pointer move inside Zen (Window.synthesizeMouseEvent, the call
# Marionette's own EventUtils makes). Nothing reaches the X server.
_JS_MOVE_POINTER = """
const movePointer = (x, y) => window.synthesizeMouseEvent(
  "mousemove", x, y,
  {
    identifier: window.windowUtils.DEFAULT_MOUSE_POINTER_ID,
    button: 0,
    buttons: 0,
    clickCount: 0,
    modifiers: 0,
    inputSource: MouseEvent.MOZ_SOURCE_MOUSE,
  },
  { isDOMEventSynthesized: true, isWidgetEventSynthesized: false, isAsyncEnabled: false }
);
"""

_JS_FAIL = (
    '})().catch(err => done({ ok: false, error: err ? ((err.message || String(err)) + "\\n" + '
    '(err.stack || "")) : String(err) }));'
)


def sidebar_rows(client: Marionette) -> dict[str, Any]:
    """Labels and flags of the Essentials, pinned and normal rows, top to bottom."""
    return client.execute_script(
        """
        const row = t => ({
          label: t.label,
          url: gBrowser.getBrowserForTab(t).currentURI.spec,
          selected: t.selected,
          pinned: t.pinned,
          essential: t.hasAttribute("zen-essential"),
          pinned_changed: t.getAttribute("zen-pinned-changed"),
          y_css: Number(t.getBoundingClientRect().y.toFixed(2)),
        });
        const ws = document.querySelector("zen-workspace[active='true']");
        const byY = list => list.map(row).sort((a, b) => a.y_css - b.y_css);
        return {
          essentials: byY(Array.from(document.querySelectorAll(
            ".zen-essentials-container:not([hidden='true']) .tabbrowser-tab[zen-essential='true']"))),
          pinned: byY(Array.from(ws.querySelectorAll(
            ".zen-workspace-pinned-tabs-section .tabbrowser-tab"))),
          normal: byY(Array.from(ws.querySelectorAll(
            ".zen-workspace-normal-tabs-section .tabbrowser-tab:not([zen-empty-tab='true'])"))),
          active_url: gBrowser.selectedBrowser.currentURI.spec,
        };
        """
    )


def capture_essentials(client: Marionette, base_url: str) -> dict[str, Any]:
    """Default tabs (Notes, Home selected) plus six Essentials from local fixture pages."""
    capture_default(client, base_url)
    urls = [f"{base_url}/home.html?essential={i}" for i in range(1, 7)]
    for url in urls:
        open_and_load_tab(client, url, select=False)
    exec_async_checked(
        client,
        """
        const [urls, done] = arguments;
        (async () => {
          for (const url of urls) {
            const tab = Array.from(gBrowser.tabs).find(
              t => !t.hasAttribute("zen-essential") && gBrowser.getBrowserForTab(t).currentURI.spec === url
            );
            if (!tab) {
              throw new Error("essentials: no tab for " + url);
            }
            if (!gZenPinnedTabManager.addToEssentials(tab)) {
              throw new Error("essentials: addToEssentials returned false for " + url);
            }
          }
          await new Promise(r => setTimeout(r, 450));
          await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
          done({ ok: true, value: null });
        """ + _JS_FAIL,
        [urls],
    )
    client.execute_script("gBrowser.selectedBrowser.focus();")
    settle_ui(client)
    rows = sidebar_rows(client)
    if len(rows["essentials"]) != 6:
        raise RuntimeError(f"essentials: expected 6 Essentials, got {rows['essentials']!r}")
    if len(rows["normal"]) != 2 or rows["pinned"]:
        raise RuntimeError(f"essentials: expected 2 normal tabs and no pinned tabs: {rows!r}")
    if rows["active_url"] != f"{base_url}/home.html" or any(e["selected"] for e in rows["essentials"]):
        raise RuntimeError(f"essentials: expected /home.html selected and no selected Essential: {rows!r}")
    return {"active_url": rows["active_url"]}


def _setup_pinned(client: Marionette, base_url: str) -> None:
    """Three pinned tabs (Work, Home selected, Glance) and two normal tabs (Notes, Split Left)."""
    open_and_load_tab(client, f"{base_url}/home.html", select=True)
    for page in ("notes", "split-left", "work", "glance"):
        open_and_load_tab(client, f"{base_url}/{page}.html", select=False)
    exec_async_checked(
        client,
        """
        const [baseUrl, done] = arguments;
        (async () => {
          const find = path => {
            const tab = Array.from(gBrowser.tabs).find(
              t => gBrowser.getBrowserForTab(t).currentURI.spec === baseUrl + path
            );
            if (!tab) {
              throw new Error("pinned: no tab for " + path);
            }
            return tab;
          };
          const pinned = ["/work.html", "/home.html", "/glance.html"].map(find);
          for (const tab of pinned) {
            gBrowser.pinTab(tab);
          }
          const deadline = Date.now() + 5000;
          while (pinned.some(t => !t._zenPinnedInitialState?.entry?.url)) {
            if (Date.now() > deadline) {
              throw new Error("pinned: _zenPinnedInitialState.entry was not recorded for every pinned tab");
            }
            await new Promise(r => setTimeout(r, 50));
          }
          gBrowser.selectedTab = find("/home.html");
          await new Promise(r => setTimeout(r, 450));
          await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
          done({ ok: true, value: null });
        """ + _JS_FAIL,
        [base_url],
    )
    client.execute_script("gBrowser.selectedBrowser.focus();")
    settle_ui(client)


def _check_pinned_rows(rows: dict[str, Any], base_url: str, state: str) -> None:
    if len(rows["pinned"]) != 3 or len(rows["normal"]) != 2 or rows["essentials"]:
        raise RuntimeError(f"{state}: expected 3 pinned and 2 normal tabs, no Essentials: {rows!r}")
    selected = [r for r in rows["pinned"] if r["selected"]]
    if len(selected) != 1 or selected[0]["url"] != f"{base_url}/home.html":
        raise RuntimeError(f"{state}: expected the pinned /home.html tab selected: {rows!r}")


def capture_pinned(client: Marionette, base_url: str) -> dict[str, Any]:
    _setup_pinned(client, base_url)
    rows = sidebar_rows(client)
    _check_pinned_rows(rows, base_url, "pinned")
    if any(r["pinned_changed"] for r in rows["pinned"]):
        raise RuntimeError(f"pinned: a pinned tab already has zen-pinned-changed: {rows!r}")
    return {"active_url": rows["active_url"]}


def capture_pinned_changed(client: Marionette, base_url: str) -> dict[str, Any]:
    """As `pinned`, then the unselected pinned Work tab navigates to /split-right.html."""
    _setup_pinned(client, base_url)
    exec_async_checked(
        client,
        """
        const [fromUrl, toUrl, done] = arguments;
        (async () => {
          const tab = Array.from(gBrowser.tabs).find(
            t => t.pinned && gBrowser.getBrowserForTab(t).currentURI.spec === fromUrl
          );
          if (!tab) {
            throw new Error("pinned-changed: no pinned tab at " + fromUrl);
          }
          const browser = gBrowser.getBrowserForTab(tab);
          await new Promise((resolve, reject) => {
            const timer = setTimeout(() => reject(new Error("pinned-changed: load timed out")), 15000);
            const listener = {
              QueryInterface: ChromeUtils.generateQI(["nsIWebProgressListener", "nsISupportsWeakReference"]),
              onStateChange(webProgress, request, stateFlags) {
                if (
                  webProgress.isTopLevel &&
                  (stateFlags & Ci.nsIWebProgressListener.STATE_STOP) &&
                  (stateFlags & Ci.nsIWebProgressListener.STATE_IS_NETWORK) &&
                  browser.currentURI.spec === toUrl
                ) {
                  clearTimeout(timer);
                  browser.webProgress.removeProgressListener(listener);
                  resolve();
                }
              },
            };
            browser.webProgress.addProgressListener(listener, Ci.nsIWebProgress.NOTIFY_STATE_NETWORK);
            browser.loadURI(Services.io.newURI(toUrl), {
              triggeringPrincipal: Services.scriptSecurityManager.getSystemPrincipal(),
            });
          });
          const deadline = Date.now() + 5000;
          while (tab.getAttribute("zen-pinned-changed") !== "true") {
            if (Date.now() > deadline) {
              throw new Error("pinned-changed: zen-pinned-changed did not become true");
            }
            await new Promise(r => setTimeout(r, 50));
          }
          await new Promise(r => setTimeout(r, 450));
          await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
          const button = tab.querySelector(".tab-reset-pin-button");
          const rect = button ? button.getBoundingClientRect() : null;
          if (!rect || rect.width <= 0 || rect.height <= 0) {
            throw new Error("pinned-changed: .tab-reset-pin-button has no visible box");
          }
          done({ ok: true, value: null });
        """ + _JS_FAIL,
        [f"{base_url}/work.html", f"{base_url}/split-right.html"],
    )
    client.execute_script("gBrowser.selectedBrowser.focus();")
    settle_ui(client)
    rows = sidebar_rows(client)
    _check_pinned_rows(rows, base_url, "pinned-changed")
    changed = [r for r in rows["pinned"] if r["pinned_changed"] == "true"]
    if len(changed) != 1 or changed[0]["url"] != f"{base_url}/split-right.html" or changed[0]["selected"]:
        raise RuntimeError(f"pinned-changed: expected one unselected changed tab at /split-right.html: {rows!r}")
    return {"active_url": rows["active_url"]}


def hover_inactive_tab(client: Marionette) -> dict[str, Any]:
    """Move a synthesized pointer (inside Zen) onto the inactive tab row."""
    return exec_async_checked(
        client,
        _JS_MOVE_POINTER + """
        const [done] = arguments;
        (async () => {
          const tabs = Array.from(document.querySelectorAll(
            "zen-workspace[active='true'] .zen-workspace-normal-tabs-section .tabbrowser-tab:not([zen-empty-tab='true'])"
          ));
          const target = tabs.find(t => !t.selected);
          if (!target) {
            throw new Error("hover: no inactive tab");
          }
          // The row tooltip is a separate popup that opens after
          // ui.tooltip.delay_ms (500ms). Push it out of the capture window so
          // the screenshot shows only the row's hover style.
          Services.prefs.setIntPref("ui.tooltip.delay_ms", 600000);
          const r = target.getBoundingClientRect();
          const x = r.x + r.width / 2;
          const y = r.y + r.height / 2;
          movePointer(x, y);
          await new Promise(res => setTimeout(res, 350));
          await new Promise(res => requestAnimationFrame(() => requestAnimationFrame(res)));
          if (!target.matches(":hover")) {
            throw new Error("hover: inactive tab does not match :hover after the synthesized mousemove");
          }
          const hovered = Array.from(document.querySelectorAll(".tabbrowser-tab:hover"));
          if (hovered.length !== 1) {
            throw new Error("hover: expected one hovered tab, got " + hovered.length);
          }
          const popups = Array.from(document.querySelectorAll("tooltip, panel, menupopup"))
            .filter(p => p.state === "open" || p.state === "showing")
            .map(p => p.localName + (p.id ? "#" + p.id : ""));
          if (popups.length) {
            throw new Error("hover: popups open during hover: " + popups.join(", "));
          }
          done({ ok: true, value: { hovered_label: target.label, pointer_css: [x, y] } });
        """ + _JS_FAIL,
    )


def check_hover_kept(client: Marionette, label: str) -> None:
    still = client.execute_script(
        """
        const h = Array.from(document.querySelectorAll(".tabbrowser-tab:hover"));
        const popups = Array.from(document.querySelectorAll("tooltip, panel, menupopup"))
          .filter(p => p.state === "open" || p.state === "showing");
        if (popups.length) {
          throw new Error("hover: popups open after the screenshot: " + popups.map(p => p.id).join(", "));
        }
        return h.map(t => t.label);
        """
    )
    if still != [label]:
        raise RuntimeError(f"hover: hovered tabs after the screenshot are {still!r}, expected [{label!r}]")


def clear_hover(client: Marionette) -> None:
    exec_async_checked(
        client,
        _JS_MOVE_POINTER + """
        const [done] = arguments;
        (async () => {
          const r = gBrowser.selectedBrowser.getBoundingClientRect();
          movePointer(r.x + r.width / 2, r.y + r.height / 2);
          await new Promise(res => requestAnimationFrame(() => requestAnimationFrame(res)));
          if (document.querySelectorAll(".tabbrowser-tab:hover").length) {
            throw new Error("hover: a tab is still hovered after moving the pointer to the content");
          }
          done({ ok: true, value: null });
        """ + _JS_FAIL,
    )


def _capture_light_dark(
    client: Marionette,
    out_dir: Path,
    state: str,
    zen_version: str,
    scale: int,
    details: dict[str, Any],
    results: list[tuple[str, Path, Path, tuple[int, int]]],
    *,
    rehover: bool = False,
) -> None:
    """Save `state` (light), switch the OS and content scheme to dark, save `state-dark`."""
    hover = hover_inactive_tab(client) if rehover else None
    light = dict(details, hover=hover) if hover else details
    png, js, size = save_capture(client, out_dir, state, zen_version, scale, light)
    results.append((state, png, js, size))
    if hover:
        check_hover_kept(client, hover["hovered_label"])
    dark = capture_default_dark(client)
    dark["rows"] = sidebar_rows(client)
    if hover:
        dark["hover"] = hover_inactive_tab(client)
    png, js, size = save_capture(client, out_dir, f"{state}-dark", zen_version, scale, dark)
    results.append((f"{state}-dark", png, js, size))
    if hover:
        check_hover_kept(client, hover["hovered_label"])
        clear_hover(client)


@contextmanager
def _zen_session(
    zen_bin: Path,
    base_url: str,
    scale: int,
    *,
    reduced_motion: bool = True,
) -> Iterator[Marionette]:
    display = find_free_display()
    marionette_port = find_free_port()
    profile_dir = Path(tempfile.mkdtemp(prefix="zen-capture-profile-"))

    xvfb: subprocess.Popen[bytes] | None = None
    zen_proc: subprocess.Popen[bytes] | None = None
    client: Marionette | None = None

    try:
        write_profile_prefs(
            profile_dir,
            marionette_port,
            scale,
            reduced_motion=reduced_motion,
        )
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
        yield client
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
        shutil.rmtree(profile_dir, ignore_errors=True)


def run_capture(zen_dir: Path, out_dir: Path, scale: int) -> None:
    zen_bin, zen_version = verify_zen_binary(zen_dir)
    out_dir.mkdir(parents=True, exist_ok=True)

    server, base_url = start_local_server()
    results: list[tuple[str, Path, Path, tuple[int, int]]] = []
    try:
        with _zen_session(zen_bin, base_url, scale, reduced_motion=True) as client:

            # 1. Default window with sidebar (light)
            details = capture_default(client, base_url)
            png, js, size = save_capture(client, out_dir, "default", zen_version, scale, details)
            results.append(("default", png, js, size))

            # 2. Default window with OS and content color scheme set to dark
            details = capture_default_dark(client)
            png, js, size = save_capture(
                client, out_dir, "default-dark", zen_version, scale, details
            )
            results.append(("default-dark", png, js, size))
            exit_default_dark(client)

            # 3. Compact Mode
            details = capture_compact_mode(client)
            png, js, size = save_capture(
                client, out_dir, "compact-mode", zen_version, scale, details
            )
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
            png, js, size = save_capture(
                client, out_dir, "space-switch", zen_version, scale, details
            )
            results.append(("space-switch", png, js, size))

        # 7-10. Sidebar states. Each runs in its own fresh session so the
        # earlier states (extra tabs, the themed Work Space) cannot leak in.
        # One Zen runs at a time: each session exits before the next starts.
        new_states = (
            ("essentials", capture_essentials, False),
            ("pinned", capture_pinned, False),
            ("pinned-changed", capture_pinned_changed, False),
            ("hover", capture_default, True),
        )
        for state, setup, rehover in new_states:
            with _zen_session(zen_bin, base_url, scale, reduced_motion=True) as client:
                details = setup(client, base_url)
                details["rows"] = sidebar_rows(client)
                _capture_light_dark(
                    client, out_dir, state, zen_version, scale, details, results, rehover=rehover
                )

        print(f"Captured {len(results)} states from Zen {zen_version} at {scale}x scale:")
        for state, png_path, json_path, size in results:
            print(f"  {state:19s} -> {png_path} ({size[0]}x{size[1]}), {json_path}")
    finally:
        server.shutdown()
        server.server_close()


def _urlbar_details(client: Marionette) -> dict[str, Any]:
    return client.execute_script(
        """
        const rows = Array.from(document.querySelectorAll("#urlbar-results > .urlbarView-row")).map(r => {
          const cs = window.getComputedStyle(r);
          const rect = r.getBoundingClientRect();
          const title = r.querySelector(".urlbarView-title")?.textContent?.trim() ?? "";
          const url = r.querySelector(".urlbarView-url")?.textContent?.trim() ?? "";
          const action = r.querySelector(".urlbarView-action")?.textContent?.trim() ?? "";
          const pretty = r.querySelector(".urlbarView-prettyName")?.textContent?.trim() ?? "";
          const shortcut = r.querySelector(".urlbarView-shortcutContent")?.textContent?.trim() ?? "";
          const faviconEl = r.querySelector(".urlbarView-favicon");
          const faviconRect = faviconEl ? faviconEl.getBoundingClientRect() : null;
          return {
            type: r.getAttribute("type"),
            dynamicType: r.getAttribute("dynamicType"),
            selected: r.hasAttribute("selected"),
            hasAction: r.hasAttribute("has-action"),
            title,
            url,
            action,
            pretty,
            shortcut,
            bg: cs.backgroundColor,
            color: cs.color,
            rect: { x: Number(rect.x.toFixed(2)), y: Number(rect.y.toFixed(2)), width: Number(rect.width.toFixed(2)), height: Number(rect.height.toFixed(2)) },
            faviconSrc: faviconEl?.getAttribute("src") ?? null,
            faviconRect: faviconRect ? { x: Number(faviconRect.x.toFixed(2)), y: Number(faviconRect.y.toFixed(2)), width: Number(faviconRect.width.toFixed(2)), height: Number(faviconRect.height.toFixed(2)) } : null,
          };
        });
        const input = document.getElementById("urlbar-input");
        const modeTitle = document.getElementById("urlbar-search-mode-indicator-title");
        return {
          open: gURLBar.hasAttribute("open"),
          breakoutExtend: gURLBar.hasAttribute("breakout-extend"),
          floating: gURLBar.hasAttribute("zen-floating-urlbar"),
          newtab: gURLBar.hasAttribute("zen-newtab"),
          noresults: gURLBar.hasAttribute("noresults"),
          value: input ? input.value : "",
          placeholder: input ? input.placeholder : "",
          selectionStart: input ? input.selectionStart : null,
          selectionEnd: input ? input.selectionEnd : null,
          searchMode: gURLBar.searchMode ?? null,
          searchModeLabel: modeTitle ? modeTitle.textContent : "",
          topVar: gURLBar.style.getPropertyValue("--zen-urlbar-top"),
          widthVar: gURLBar.style.getPropertyValue("--zen-urlbar-width"),
          rowCount: rows.length,
          rows,
        };
        """
    )


def _open_urlbar_newtab(client: Marionette) -> dict[str, Any]:
    exec_async_checked(
        client,
        """
        const [done] = arguments;
        (async () => {
          gZenUIManager.handleNewTab(false, false, "tab", true);
          await new Promise(r => setTimeout(r, 400));
          await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
          if (!gURLBar.hasAttribute("open") || !gURLBar.hasAttribute("zen-floating-urlbar") || !gURLBar.hasAttribute("zen-newtab")) {
            throw new Error("urlbar-newtab failed to open floating: attrs=" + JSON.stringify(Array.from(gURLBar.attributes).map(a => a.name + "=" + a.value)));
          }
          done({ ok: true, value: null });
        })().catch(err => done({ ok: false, error: err ? ((err.message || String(err)) + "\\n" + (err.stack || "")) : String(err) }));
        """,
    )
    settle_ui(client, delay_ms=350)
    return _urlbar_details(client)


def _open_urlbar_focus(client: Marionette) -> dict[str, Any]:
    exec_async_checked(
        client,
        """
        const [done] = arguments;
        (async () => {
          document.getElementById("Browser:OpenLocation").doCommand();
          await new Promise(r => setTimeout(r, 400));
          await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
          if (!gURLBar.hasAttribute("open") || !gURLBar.hasAttribute("zen-floating-urlbar")) {
            throw new Error("urlbar-focus failed to open floating: attrs=" + JSON.stringify(Array.from(gURLBar.attributes).map(a => a.name + "=" + a.value)));
          }
          done({ ok: true, value: null });
        })().catch(err => done({ ok: false, error: err ? ((err.message || String(err)) + "\\n" + (err.stack || "")) : String(err) }));
        """,
    )
    settle_ui(client, delay_ms=350)
    return _urlbar_details(client)


def _open_urlbar_commands(client: Marionette, query: str = "Close Tab") -> dict[str, Any]:
    exec_async_checked(
        client,
        """
        const [query, done] = arguments;
        (async () => {
          gZenUIManager.handleNewTab(false, false, "tab", true);
          await new Promise(r => setTimeout(r, 250));
          const { UrlbarShared } = ChromeUtils.importESModule("chrome://browser/content/urlbar/UrlbarShared.mjs");
          gURLBar.searchMode = { source: UrlbarShared.RESULT_SOURCE.ZEN_ACTIONS, isPreview: true };
          gURLBar.value = query;
          gURLBar.startQuery({ allowAutofill: false });
          await new Promise(r => setTimeout(r, 450));
          await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
          gURLBar.removeAttribute("animate-searchmode");
          if (!gURLBar.hasAttribute("open") || !gURLBar.searchMode) {
            throw new Error("urlbar-commands failed to enter commands mode");
          }
          done({ ok: true, value: null });
        })().catch(err => done({ ok: false, error: err ? ((err.message || String(err)) + "\\n" + (err.stack || "")) : String(err) }));
        """,
        [query],
    )
    settle_ui(client, delay_ms=350)
    return _urlbar_details(client)


def _park_pointer_corner(client: Marionette) -> None:
    """Move synthesized pointer to the bottom-right corner of content (away from sidebar, urlbar, toasts)."""
    exec_async_checked(
        client,
        _JS_MOVE_POINTER + """
        const [done] = arguments;
        (async () => {
          const r = gBrowser.selectedBrowser.getBoundingClientRect();
          movePointer(r.right - 16, r.bottom - 16);
          await new Promise(res => requestAnimationFrame(() => requestAnimationFrame(res)));
          done({ ok: true, value: null });
        """ + _JS_FAIL,
    )


def _open_urlbar_spaces(client: Marionette, space_name: str = "Work") -> dict[str, Any]:
    exec_async_checked(
        client,
        """
        const [spaceName, done] = arguments;
        (async () => {
          const origWs = gZenWorkspaces.activeWorkspace;
          const homeTab = gBrowser.tabs.find(t => gBrowser.getBrowserForTab(t).currentURI.spec.endsWith("/home.html"));
          const existing = gZenWorkspaces.getWorkspaces().find(w => w.name === spaceName);
          if (!existing) {
            await gZenWorkspaces.createAndSaveWorkspace(spaceName, "💼", false, 0);
            await new Promise(r => setTimeout(r, 250));
          }
          if (gZenWorkspaces.activeWorkspace !== origWs) {
            const firstSpace = gZenWorkspaces.getWorkspaces().find(w => w.uuid === origWs);
            await gZenWorkspaces.changeWorkspace(firstSpace);
            await new Promise(r => setTimeout(r, 250));
          }
          if (homeTab) {
            gBrowser.selectedTab = homeTab;
            await new Promise(r => setTimeout(r, 150));
          }
          gZenUIManager.handleNewTab(false, false, "tab", true);
          await new Promise(r => setTimeout(r, 250));
          const { UrlbarShared } = ChromeUtils.importESModule("chrome://browser/content/urlbar/UrlbarShared.mjs");
          gURLBar.searchMode = { source: UrlbarShared.RESULT_SOURCE.WORKSPACES, entry: "typed" };
          gURLBar.value = spaceName;
          gURLBar.startQuery({ allowAutofill: false });
          await new Promise(r => setTimeout(r, 450));
          await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
          gURLBar.removeAttribute("animate-searchmode");
          if (!gURLBar.hasAttribute("open") || !gURLBar.searchMode) {
            throw new Error("urlbar-spaces failed to enter spaces mode");
          }
          done({ ok: true, value: null });
        })().catch(err => done({ ok: false, error: err ? ((err.message || String(err)) + "\\n" + (err.stack || "")) : String(err) }));
        """,
        [space_name],
    )
    settle_ui(client, delay_ms=350)
    return _urlbar_details(client)


def _capture_compact_reveal(client: Marionette) -> dict[str, Any]:
    exec_async_checked(
        client,
        """
        const [done] = arguments;
        (async () => {
          Services.prefs.setBoolPref("zen.view.compact.hide-tabbar", true);
          Services.prefs.setBoolPref("zen.view.compact.hide-toolbar", true);
          gZenCompactModeManager.preference = true;
          await new Promise(r => setTimeout(r, 350));
          const toolbox = document.getElementById("navigator-toolbox");
          toolbox.setAttribute("zen-user-show", "true");
          await new Promise(r => setTimeout(r, 450));
          await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
          const tbRect = toolbox.getBoundingClientRect();
          const titlebar = document.getElementById("titlebar");
          const titlebarRect = titlebar.getBoundingClientRect();
          if (document.documentElement.getAttribute("zen-compact-mode") !== "true") {
            throw new Error("compact-reveal: compact mode not enabled");
          }
          if (titlebarRect.width < 100 || window.getComputedStyle(titlebar).visibility !== "visible") {
            throw new Error("compact-reveal: sidebar not visible: rect=" + JSON.stringify(titlebarRect));
          }
          done({
            ok: true,
            value: {
              compact_mode: true,
              zen_user_show: toolbox.hasAttribute("zen-user-show"),
              toolbox_rect: { x: Number(tbRect.x.toFixed(2)), y: Number(tbRect.y.toFixed(2)), width: Number(tbRect.width.toFixed(2)), height: Number(tbRect.height.toFixed(2)) },
              titlebar_rect: { x: Number(titlebarRect.x.toFixed(2)), y: Number(titlebarRect.y.toFixed(2)), width: Number(titlebarRect.width.toFixed(2)), height: Number(titlebarRect.height.toFixed(2)) },
            },
          });
        })().catch(err => done({ ok: false, error: err ? ((err.message || String(err)) + "\\n" + (err.stack || "")) : String(err) }));
        """,
    )
    settle_ui(client, delay_ms=350)
    return client.execute_script(
        """
        const toolbox = document.getElementById("navigator-toolbox");
        const titlebar = document.getElementById("titlebar");
        const bg = titlebar.querySelector(".zen-toolbar-background");
        const tbRect = toolbox.getBoundingClientRect();
        const titleRect = titlebar.getBoundingClientRect();
        const bgRect = bg ? bg.getBoundingClientRect() : null;
        const bgCs = bg ? window.getComputedStyle(bg) : null;
        return {
          compact_mode: gZenCompactModeManager.preference,
          zen_user_show: toolbox.hasAttribute("zen-user-show"),
          toolbox_rect: { x: Number(tbRect.x.toFixed(2)), y: Number(tbRect.y.toFixed(2)), width: Number(tbRect.width.toFixed(2)), height: Number(tbRect.height.toFixed(2)) },
          titlebar_rect: { x: Number(titleRect.x.toFixed(2)), y: Number(titleRect.y.toFixed(2)), width: Number(titleRect.width.toFixed(2)), height: Number(titleRect.height.toFixed(2)) },
          bg_rect: bgRect ? { x: Number(bgRect.x.toFixed(2)), y: Number(bgRect.y.toFixed(2)), width: Number(bgRect.width.toFixed(2)), height: Number(bgRect.height.toFixed(2)) } : null,
          bg_style: bgCs ? {
            backgroundColor: bgCs.backgroundColor,
            backgroundImage: bgCs.backgroundImage,
            borderRadius: bgCs.borderRadius,
            boxShadow: bgCs.boxShadow,
            backdropFilter: bgCs.backdropFilter,
          } : null,
        };
        """
    )


def _show_toast_and_wait(client: Marionette, message_id: str, options: dict[str, Any]) -> dict[str, Any]:
    exec_async_checked(
        client,
        """
        const [messageId, options, done] = arguments;
        (async () => {
          const container = document.getElementById("zen-toast-container");
          if (container) {
            while (container.firstChild) container.firstChild.remove();
          }
          const opts = { timeout: 60000 };
          if (options.l10nArgs) opts.l10nArgs = options.l10nArgs;
          if (options.descriptionId) opts.descriptionId = options.descriptionId;
          if (options.buttonId) {
            opts.button = { id: options.buttonId, command: () => {} };
          }
          await gZenUIManager.showToast(messageId, opts);
          await new Promise(r => setTimeout(r, 600));
          await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
          const toast = document.querySelector("#zen-toast-container > .zen-toast");
          if (!toast) {
            throw new Error("toast not found after showToast(" + messageId + ")");
          }
          done({ ok: true, value: null });
        })().catch(err => done({ ok: false, error: err ? ((err.message || String(err)) + "\\n" + (err.stack || "")) : String(err) }));
        """,
        [message_id, options],
    )
    settle_ui(client, delay_ms=250)
    return client.execute_script(
        """
        const toast = document.querySelector("#zen-toast-container > .zen-toast");
        const container = document.getElementById("zen-toast-container");
        const label = toast?.querySelector("label:not(.description)");
        const span = label?.querySelector("span");
        const button = toast?.querySelector("button");
        const cs = toast ? window.getComputedStyle(toast) : null;
        return {
          container_rect: container ? container.getBoundingClientRect().toJSON() : null,
          toast_rect: toast ? toast.getBoundingClientRect().toJSON() : null,
          label_html: label ? label.innerHTML : "",
          label_text: label ? label.textContent : "",
          shortcut_text: span ? span.textContent : null,
          button_id: button ? button.id : null,
          button_text: button ? button.textContent : null,
          toast_bg: cs ? cs.backgroundImage : null,
          toast_color: cs ? cs.color : null,
          toast_shadow: cs ? cs.boxShadow : null,
          toast_radius: cs ? cs.borderRadius : null,
        };
        """
    )


def _close_urlbar(client: Marionette) -> None:
    exec_async_checked(
        client,
        """
        const [done] = arguments;
        (async () => {
          if (gURLBar._zenHandleUrlbarClose) {
            gURLBar._zenHandleUrlbarClose(false, false);
          } else {
            gURLBar.handleRevert();
            gURLBar.view.close();
          }
          gURLBar.searchMode = null;
          gURLBar.blur();
          gBrowser.selectedBrowser.focus();
          await new Promise(r => setTimeout(r, 250));
          await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
          done({ ok: true, value: null });
        })().catch(err => done({ ok: false, error: err ? ((err.message || String(err)) + "\\n" + (err.stack || "")) : String(err) }));
        """,
    )


def run_overlays_capture(zen_dir: Path, out_dir: Path, scale: int) -> None:
    """Capture Zen 1.26b reference states for the three overlay surfaces (light + dark)."""
    zen_bin, zen_version = verify_zen_binary(zen_dir)
    out_dir.mkdir(parents=True, exist_ok=True)

    server, base_url = start_local_server()
    results: list[tuple[str, Path, Path, tuple[int, int]]] = []
    try:
        # 1. URL bar states (each in a fresh session so search state never leaks)
        urlbar_specs: list[tuple[str, Any]] = [
            ("urlbar-newtab", lambda c: _open_urlbar_newtab(c)),
            ("urlbar-focus", lambda c: _open_urlbar_focus(c)),
            ("urlbar-commands", lambda c: _open_urlbar_commands(c, "Close")),
            ("urlbar-spaces", lambda c: _open_urlbar_spaces(c, "Work")),
        ]
        for state, opener in urlbar_specs:
            with _zen_session(zen_bin, base_url, scale, reduced_motion=True) as client:
                capture_default(client, base_url)
                _park_pointer_corner(client)
                details = opener(client)
                png, js, size = save_capture(client, out_dir, state, zen_version, scale, details, allow_focus=True)
                results.append((state, png, js, size))
                _close_urlbar(client)
                capture_default_dark(client)
                _park_pointer_corner(client)
                details_dark = opener(client)
                png, js, size = save_capture(
                    client, out_dir, f"{state}-dark", zen_version, scale, details_dark, allow_focus=True
                )
                results.append((f"{state}-dark", png, js, size))

        # 2. Compact Mode sidebar reveal (light + dark)
        with _zen_session(zen_bin, base_url, scale, reduced_motion=True) as client:
            capture_default(client, base_url)
            _park_pointer_corner(client)
            details = _capture_compact_reveal(client)
            details["rows"] = sidebar_rows(client)
            png, js, size = save_capture(client, out_dir, "compact-reveal", zen_version, scale, details)
            results.append(("compact-reveal", png, js, size))
            exit_compact_mode(client)
            capture_default_dark(client)
            _park_pointer_corner(client)
            details_dark = _capture_compact_reveal(client)
            details_dark["rows"] = sidebar_rows(client)
            png, js, size = save_capture(client, out_dir, "compact-reveal-dark", zen_version, scale, details_dark)
            results.append(("compact-reveal-dark", png, js, size))

        # 3. Toast states (light + dark)
        toast_specs: list[tuple[str, str, dict[str, Any]]] = [
            ("toast-copy", "zen-copy-urls-confirmation", {"l10nArgs": {"count": 1}}),
            (
                "toast-shortcut",
                "zen-shortcut-blocked-toast",
                {"l10nArgs": {"shortcut": "Ctrl+Shift+D", "action": "Pin Tab"}},
            ),
            (
                "toast-button",
                "zen-background-tab-opened-toast",
                {"buttonId": "zen-open-background-tab-button"},
            ),
        ]
        for state, msg_id, opts in toast_specs:
            with _zen_session(zen_bin, base_url, scale, reduced_motion=True) as client:
                capture_default(client, base_url)
                _park_pointer_corner(client)
                details = _show_toast_and_wait(client, msg_id, opts)
                png, js, size = save_capture(client, out_dir, state, zen_version, scale, details)
                results.append((state, png, js, size))
                capture_default_dark(client)
                _park_pointer_corner(client)
                details_dark = _show_toast_and_wait(client, msg_id, opts)
                png, js, size = save_capture(client, out_dir, f"{state}-dark", zen_version, scale, details_dark)
                results.append((f"{state}-dark", png, js, size))

        print(f"Captured {len(results)} overlay states from Zen {zen_version} at {scale}x scale:")
        for state, png_path, json_path, size in results:
            print(f"  {state:22s} -> {png_path} ({size[0]}x{size[1]}), {json_path}")
    finally:
        server.shutdown()
        server.server_close()


def measure_tab_row(client: Marionette, base_url: str, expected_scale: int) -> dict[str, Any]:
    """Measure tab row height and vertical row pitch at the active devicePixelRatio."""
    open_and_load_tab(client, f"{base_url}/home.html", select=True)
    open_and_load_tab(client, f"{base_url}/notes.html", select=False)
    open_and_load_tab(client, f"{base_url}/split-left.html", select=False)
    open_and_load_tab(client, f"{base_url}/split-right.html", select=False)
    settle_ui(client, delay_ms=400)

    data = exec_async_checked(
        client,
        """
        const [expectedScale, done] = arguments;
        (async () => {
          const dpr = window.devicePixelRatio;
          if (Math.abs(dpr - expectedScale) > 0.01) {
            throw new Error(
              "measure_tab_row: expected devicePixelRatio=" + expectedScale + ", got " + dpr
            );
          }

          const tabs = Array.from(
            document.querySelectorAll(
              "zen-workspace[active='true'] .tabbrowser-tab:not([zen-empty-tab='true']):not([pinned])"
            )
          );
          if (tabs.length < 4) {
            throw new Error("measure_tab_row: expected at least 4 normal tabs, got " + tabs.length);
          }

          const round2 = v => Number(v.toFixed(2));
          const serialized = tabs.map((tab, idx) => {
            const rect = tab.getBoundingClientRect();
            const bg = tab.querySelector(".tab-background");
            const content = tab.querySelector(".tab-content");
            const stack = tab.querySelector(".tab-stack");
            if (!bg || !content || !stack) {
              throw new Error("measure_tab_row: missing tab sub-elements on tab index " + idx);
            }
            const bgRect = bg.getBoundingClientRect();
            const contentRect = content.getBoundingClientRect();
            const stackRect = stack.getBoundingClientRect();
            const cs = window.getComputedStyle(tab);
            const bgCs = window.getComputedStyle(bg);
            const contentCs = window.getComputedStyle(content);
            if (rect.height <= 0 || bgRect.height <= 0) {
              throw new Error(
                "measure_tab_row: non-positive tab height at index " + idx +
                ": tab=" + rect.height + ", bg=" + bgRect.height
              );
            }
            return {
              index: idx,
              selected: tab.hasAttribute("selected"),
              bbox_css: {
                x: round2(rect.x),
                y: round2(rect.y),
                width: round2(rect.width),
                height: round2(rect.height),
                top: round2(rect.top),
                bottom: round2(rect.bottom),
              },
              tab_background_css: {
                y: round2(bgRect.y),
                width: round2(bgRect.width),
                height: round2(bgRect.height),
                top: round2(bgRect.top),
                bottom: round2(bgRect.bottom),
              },
              tab_content_css: {
                height: round2(contentRect.height),
              },
              tab_stack_css: {
                height: round2(stackRect.height),
              },
              computed: {
                tab_margin_top: cs.marginTop,
                tab_margin_bottom: cs.marginBottom,
                tab_padding_top: cs.paddingTop,
                tab_padding_bottom: cs.paddingBottom,
                tab_min_height: cs.minHeight,
                tab_height: cs.height,
                tab_min_height_var: cs.getPropertyValue("--tab-min-height").trim(),
                bg_margin_top: bgCs.marginTop,
                bg_margin_bottom: bgCs.marginBottom,
                bg_min_height: bgCs.minHeight,
                bg_height: bgCs.height,
                bg_border_radius: bgCs.borderRadius,
                content_padding: contentCs.padding,
              },
            };
          });

          const pairPitches = [];
          const bgPairPitches = [];
          for (let i = 0; i + 1 < serialized.length; i++) {
            const p = round2(serialized[i + 1].bbox_css.top - serialized[i].bbox_css.top);
            const bgP = round2(
              serialized[i + 1].tab_background_css.top - serialized[i].tab_background_css.top
            );
            if (p <= 0 || bgP <= 0) {
              throw new Error("measure_tab_row: non-positive row pitch at pair " + i);
            }
            pairPitches.push(p);
            bgPairPitches.push(bgP);
          }

          const pitchSpread = Math.max(...pairPitches) - Math.min(...pairPitches);
          if (pitchSpread > 0.5) {
            throw new Error(
              "measure_tab_row: inconsistent row pitches across tabs: " +
              JSON.stringify(pairPitches)
            );
          }

          const tabHeights = serialized.map(t => t.bbox_css.height);
          const bgHeights = serialized.map(t => t.tab_background_css.height);
          const contentHeights = serialized.map(t => t.tab_content_css.height);
          const mean = arr => round2(arr.reduce((a, b) => a + b, 0) / arr.length);

          const tabHeightCss = mean(tabHeights);
          const bgHeightCss = mean(bgHeights);
          const contentHeightCss = mean(contentHeights);
          const rowPitchCss = mean(pairPitches);
          const newtabBtn =
            document.getElementById("vertical-tabs-newtab-button") ||
            document.getElementById("tabs-newtab-button");
          const newtabRect = newtabBtn ? newtabBtn.getBoundingClientRect() : null;
          const tabbrowserTabs = document.getElementById("tabbrowser-tabs");
          const tabMinHeightVar = tabbrowserTabs
            ? window.getComputedStyle(tabbrowserTabs).getPropertyValue("--tab-min-height").trim()
            : null;

          done({
            ok: true,
            value: {
              device_pixel_ratio: dpr,
              tab_count: serialized.length,
              tab_min_height_var: tabMinHeightVar,
              tab_element_height_css_px: tabHeightCss,
              tab_element_height_phys_px: round2(tabHeightCss * dpr),
              tab_background_height_css_px: bgHeightCss,
              tab_background_height_phys_px: round2(bgHeightCss * dpr),
              tab_content_height_css_px: contentHeightCss,
              tab_content_height_phys_px: round2(contentHeightCss * dpr),
              row_pitch_css_px: rowPitchCss,
              row_pitch_phys_px: round2(rowPitchCss * dpr),
              pair_pitches_css_px: pairPitches,
              bg_pair_pitches_css_px: bgPairPitches,
              newtab_button_id: newtabBtn ? newtabBtn.id : null,
              newtab_button_height_css_px: newtabRect ? round2(newtabRect.height) : null,
              computed_margins_css: {
                tab_margin_top: serialized[0].computed.tab_margin_top,
                tab_margin_bottom: serialized[0].computed.tab_margin_bottom,
                tab_padding_top: serialized[0].computed.tab_padding_top,
                tab_padding_bottom: serialized[0].computed.tab_padding_bottom,
                bg_margin_top: serialized[0].computed.bg_margin_top,
                bg_margin_bottom: serialized[0].computed.bg_margin_bottom,
              },
              tabs: serialized,
            },
          });
        })().catch(err => done({ ok: false, error: err ? ((err.message || String(err)) + "\\n" + (err.stack || "")) : String(err) }));
        """,
        [expected_scale],
    )
    return data


def measure_essentials_grid(client: Marionette, base_url: str) -> dict[str, Any]:
    """Measure Essentials grid columns and tile sizes at 186px and 230px sidebar widths."""
    # Pre-open 9 local pages that we will progressively add to Essentials (6, 7, 9).
    essential_urls = [f"{base_url}/home.html?essential={i}" for i in range(1, 10)]
    for url in essential_urls:
        open_and_load_tab(client, url, select=False)
    settle_ui(client, delay_ms=300)

    return exec_async_checked(
        client,
        """
        const [urls, done] = arguments;
        (async () => {
          const toolbox = document.getElementById("navigator-toolbox");
          if (!toolbox) {
            throw new Error("measure_essentials_grid: #navigator-toolbox not found");
          }
          const initialWidthStyle = toolbox.style.width;
          const initialSidebarVar = toolbox.style.getPropertyValue("--zen-sidebar-width");
          const initialWidthAttr = toolbox.getAttribute("width");

          const waitSettled = async (ms = 420) => {
            await new Promise(r => setTimeout(r, ms));
            const container = document.querySelector(".zen-essentials-container:not([hidden='true'])");
            if (container) {
              const anims = container.getAnimations();
              if (anims.length) {
                await Promise.allSettled(anims.map(a => a.finished));
              }
            }
            await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
          };

          const setSidebarWidth = async widthPx => {
            const val = `${widthPx}px`;
            toolbox.style.width = val;
            toolbox.style.setProperty("--zen-sidebar-width", val);
            toolbox.setAttribute("width", val);
            window.dispatchEvent(new Event("resize"));
            await waitSettled(450);
            const actual = toolbox.getBoundingClientRect().width;
            if (Math.abs(actual - widthPx) > 0.5) {
              throw new Error(
                "measure_essentials_grid: failed to set sidebar width to " +
                widthPx + "px, actual=" + actual
              );
            }
            return Number(actual.toFixed(2));
          };

          const addEssentialsUpTo = async targetCount => {
            const currentTabs = () =>
              Array.from(document.querySelectorAll(".tabbrowser-tab[zen-essential='true']"));
            while (currentTabs().length < targetCount) {
              const idx = currentTabs().length;
              const url = urls[idx];
              const tab = Array.from(gBrowser.tabs).find(
                t => !t.hasAttribute("zen-essential") && gBrowser.getBrowserForTab(t).currentURI.spec === url
              );
              if (!tab) {
                throw new Error("measure_essentials_grid: could not find tab for " + url);
              }
              const added = gZenPinnedTabManager.addToEssentials(tab);
              if (!added) {
                throw new Error("measure_essentials_grid: addToEssentials returned false for " + url);
              }
            }
            await waitSettled(450);
            const count = currentTabs().length;
            if (count !== targetCount) {
              throw new Error(
                "measure_essentials_grid: expected " + targetCount + " essentials, got " + count
              );
            }
          };

          const measureAt = async (widthPx, expectedCount) => {
            const actualSidebarWidth = await setSidebarWidth(widthPx);
            const container = document.querySelector(".zen-essentials-container:not([hidden='true'])");
            if (!container) {
              throw new Error("measure_essentials_grid: visible .zen-essentials-container not found");
            }
            const tiles = Array.from(
              container.querySelectorAll(":scope > .tabbrowser-tab[zen-essential='true']")
            );
            if (tiles.length !== expectedCount) {
              throw new Error(
                "measure_essentials_grid: expected " + expectedCount +
                " essential tiles in container, got " + tiles.length
              );
            }

            const cs = window.getComputedStyle(container);
            const cRect = container.getBoundingClientRect();
            const gtc = cs.gridTemplateColumns.trim();
            const gtcCols = gtc.split(/\\s+/).filter(Boolean);
            const round2 = v => Number(v.toFixed(2));

            const tileData = tiles.map((t, i) => {
              const r = t.getBoundingClientRect();
              const bg = t.querySelector(".tab-background");
              const bgR = bg ? bg.getBoundingClientRect() : null;
              if (r.width <= 0 || r.height <= 0) {
                throw new Error(
                  "measure_essentials_grid: non-positive tile rect at index " + i +
                  ": " + JSON.stringify({ w: r.width, h: r.height })
                );
              }
              return {
                index: i,
                x: round2(r.x),
                y: round2(r.y),
                width: round2(r.width),
                height: round2(r.height),
                bg_width: bgR ? round2(bgR.width) : null,
                bg_height: bgR ? round2(bgR.height) : null,
              };
            });

            const uniqueLefts = [...new Set(tileData.map(t => Math.round(t.x)))].sort((a, b) => a - b);
            const uniqueTops = [...new Set(tileData.map(t => Math.round(t.y)))].sort((a, b) => a - b);
            const firstRowCount = tileData.filter(t => Math.round(t.y) === uniqueTops[0]).length;

            if (firstRowCount !== gtcCols.length) {
              throw new Error(
                "measure_essentials_grid: column count mismatch at w=" + widthPx +
                ", n=" + expectedCount + ": firstRowCount=" + firstRowCount +
                ", gridTemplateColumns=" + gtc
              );
            }

            const uniqueWidths = [...new Set(tileData.map(t => t.width))].sort((a, b) => a - b);
            const uniqueHeights = [...new Set(tileData.map(t => t.height))].sort((a, b) => a - b);
            const uniqueBgWidths = [...new Set(tileData.map(t => t.bg_width).filter(v => v !== null))].sort((a, b) => a - b);
            const uniqueBgHeights = [...new Set(tileData.map(t => t.bg_height).filter(v => v !== null))].sort((a, b) => a - b);

            return {
              sidebar_width_target_px: widthPx,
              sidebar_width_actual_css_px: actualSidebarWidth,
              essentials_count: expectedCount,
              data_hack_type: container.getAttribute("data-hack-type"),
              container_width_css_px: round2(cRect.width),
              container_height_css_px: round2(cRect.height),
              container_padding_css: cs.padding,
              container_gap_css: cs.gap,
              computed_grid_template_columns: gtc,
              columns: firstRowCount,
              rows: uniqueTops.length,
              unique_left_positions_px: uniqueLefts,
              tile_width_css_px: tileData[0].width,
              tile_height_css_px: tileData[0].height,
              unique_tile_widths_css_px: uniqueWidths,
              unique_tile_heights_css_px: uniqueHeights,
              tile_bg_width_css_px: tileData[0].bg_width,
              tile_bg_height_css_px: tileData[0].bg_height,
              unique_tile_bg_widths_css_px: uniqueBgWidths,
              unique_tile_bg_heights_css_px: uniqueBgHeights,
              tiles: tileData,
            };
          };

          const results = {};
          try {
            await addEssentialsUpTo(6);
            results.w186_n6 = await measureAt(186, 6);
            results.w230_n6 = await measureAt(230, 6);

            // 7 Essentials has no data-hack-type, exercising the default 23.7% grid rule.
            await addEssentialsUpTo(7);
            results.w186_n7 = await measureAt(186, 7);
            results.w230_n7 = await measureAt(230, 7);

            await addEssentialsUpTo(9);
            results.w186_n9 = await measureAt(186, 9);
            results.w230_n9 = await measureAt(230, 9);
          } finally {
            // Remove the temporary essential tabs and restore initial sidebar width.
            const essentialTabs = Array.from(
              document.querySelectorAll(".tabbrowser-tab[zen-essential='true']")
            );
            for (const tab of essentialTabs) {
              gZenPinnedTabManager.removeEssentials(tab, true);
              gBrowser.removeTab(tab, { animate: false });
            }
            if (initialWidthStyle) {
              toolbox.style.width = initialWidthStyle;
            }
            if (initialSidebarVar) {
              toolbox.style.setProperty("--zen-sidebar-width", initialSidebarVar);
            }
            if (initialWidthAttr !== null) {
              toolbox.setAttribute("width", initialWidthAttr);
            }
            window.dispatchEvent(new Event("resize"));
            await waitSettled(300);
          }

          done({ ok: true, value: results });
        })().catch(err => done({ ok: false, error: err ? ((err.message || String(err)) + "\\n" + (err.stack || "")) : String(err) }));
        """,
        [essential_urls],
        timeout_ms=60000,
    )


def measure_sidebar_rem_sizes(client: Marionette) -> dict[str, Any]:
    """Measure root font size (1rem), rem-based token px values, and sidebar element typography/paddings."""
    return exec_async_checked(
        client,
        """
        const [done] = arguments;
        (async () => {
          const root = document.documentElement;
          const rootCs = window.getComputedStyle(root);
          const rootFontSizePx = parseFloat(rootCs.fontSize);
          if (!Number.isFinite(rootFontSizePx) || rootFontSizePx <= 0) {
            throw new Error("measure_sidebar_rem_sizes: invalid root fontSize: " + rootCs.fontSize);
          }

          const probe = document.createElement("div");
          probe.style.position = "fixed";
          probe.style.visibility = "hidden";
          probe.style.pointerEvents = "none";
          probe.style.top = "-9999px";
          probe.style.left = "-9999px";
          root.appendChild(probe);

          const resolveLengthPx = (expr) => {
            probe.style.width = "";
            probe.style.width = expr;
            const px = parseFloat(window.getComputedStyle(probe).width);
            if (!Number.isFinite(px)) {
              throw new Error("measure_sidebar_rem_sizes: failed to resolve CSS length: " + expr);
            }
            return Number(px.toFixed(4));
          };

          const remTokens = {};
          try {
            remTokens["1rem"] = { raw: "1rem", px: resolveLengthPx("1rem") };

            const lengthVars = [
              "--space-xxsmall",
              "--space-xsmall",
              "--space-small",
              "--space-medium",
              "--space-large",
              "--space-xlarge",
              "--space-xxlarge",
              "--font-size-small",
              "--font-size-root",
              "--font-size-large",
              "--font-size-xlarge",
              "--zen-tabs-macos-font-size",
              "--zen-big-accent-button-font-size",
              "--zen-loading-progress-bar-height",
              "--zen-loading-progress-bar-width",
              "--zen-spaces-texture-wrapper-size",
            ];
            for (const varName of lengthVars) {
              const raw = rootCs.getPropertyValue(varName).trim();
              if (!raw) {
                continue;
              }
              remTokens[varName] = {
                raw,
                px: resolveLengthPx(`var(${varName})`),
              };
            }

            // Shorthand padding token: --zen-button-padding (e.g. "0.6rem 1.2rem")
            const btnPaddingRaw = rootCs.getPropertyValue("--zen-button-padding").trim();
            if (btnPaddingRaw) {
              probe.style.padding = "";
              probe.style.padding = "var(--zen-button-padding)";
              const pCs = window.getComputedStyle(probe);
              remTokens["--zen-button-padding"] = {
                raw: btnPaddingRaw,
                padding_top_px: Number(parseFloat(pCs.paddingTop).toFixed(4)),
                padding_right_px: Number(parseFloat(pCs.paddingRight).toFixed(4)),
                padding_bottom_px: Number(parseFloat(pCs.paddingBottom).toFixed(4)),
                padding_left_px: Number(parseFloat(pCs.paddingLeft).toFixed(4)),
              };
            }

            // Explicit rem expressions from Zen sidebar/urlbar CSS
            for (const [label, expr] of [
              ["urlbar_single_toolbar_open_40rem", "40rem"],
              ["urlbar_floating_min_62rem", "62rem"],
            ]) {
              remTokens[label] = { raw: expr, px: resolveLengthPx(expr) };
            }
          } finally {
            probe.remove();
          }

          const elementSelectors = [
            ["root", ":root"],
            ["main_window", "#main-window"],
            ["navigator_toolbox", "#navigator-toolbox"],
            ["titlebar", "#titlebar"],
            ["sidebar_top_buttons", "#zen-sidebar-top-buttons"],
            ["nav_bar", "#nav-bar"],
            ["urlbar", "#urlbar"],
            ["urlbar_input", "#urlbar-input"],
            ["active_tab", "zen-workspace[active='true'] .tabbrowser-tab[selected]"],
            ["active_tab_content", "zen-workspace[active='true'] .tabbrowser-tab[selected] .tab-content"],
            ["active_tab_label", "zen-workspace[active='true'] .tabbrowser-tab[selected] .tab-label"],
            ["vertical_newtab_button", "#vertical-tabs-newtab-button"],
            ["vertical_newtab_button_label", "#vertical-tabs-newtab-button .toolbarbutton-text"],
            ["newtab_button", "#tabs-newtab-button"],
            ["newtab_button_label", "#tabs-newtab-button .toolbarbutton-text"],
            ["workspace_indicator", "zen-workspace[active='true'] .zen-current-workspace-indicator"],
            ["workspace_indicator_name", "zen-workspace[active='true'] .zen-current-workspace-indicator-name"],
            ["sidebar_foot_buttons", "#zen-sidebar-foot-buttons"],
            ["workspaces_button", "#zen-workspaces-button"],
            ["essentials_container", ".zen-essentials-container:not([hidden='true'])"],
          ];

          const sidebarElements = {};
          const required = new Set([
            "root",
            "navigator_toolbox",
            "active_tab",
            "active_tab_label",
            "newtab_button",
            "workspace_indicator_name",
          ]);
          for (const [key, sel] of elementSelectors) {
            const el = document.querySelector(sel);
            if (!el) {
              if (required.has(key)) {
                throw new Error("measure_sidebar_rem_sizes: required element missing: " + sel);
              }
              sidebarElements[key] = null;
              continue;
            }
            const cs = window.getComputedStyle(el);
            sidebarElements[key] = {
              selector: sel,
              font_size_px: Number(parseFloat(cs.fontSize).toFixed(4)),
              font_size: cs.fontSize,
              font_family: cs.fontFamily,
              font_weight: cs.fontWeight,
              line_height: cs.lineHeight,
              padding: cs.padding,
              padding_top: cs.paddingTop,
              padding_right: cs.paddingRight,
              padding_bottom: cs.paddingBottom,
              padding_left: cs.paddingLeft,
              margin: cs.margin,
              gap: cs.gap,
            };
          }

          done({
            ok: true,
            value: {
              root_font_size_px: Number(rootFontSizePx.toFixed(4)),
              root_font_family: rootCs.fontFamily,
              root_line_height: rootCs.lineHeight,
              rem_tokens_px: remTokens,
              sidebar_elements: sidebarElements,
            },
          });
        })().catch(err => done({ ok: false, error: err ? ((err.message || String(err)) + "\\n" + (err.stack || "")) : String(err) }));
        """,
    )


def measure_animations(client: Marionette, base_url: str) -> dict[str, Any]:
    """Sample chrome animations every requestAnimationFrame with reduced motion disabled."""
    return exec_async_checked(
        client,
        """
        const [baseUrl, done] = arguments;
        (async () => {
          const reducedPref = Services.prefs.getIntPref("ui.prefersReducedMotion", -1);
          const mqlReduced = window.matchMedia("(prefers-reduced-motion: reduce)").matches;
          if (reducedPref !== 0 || mqlReduced || gReduceMotion) {
            throw new Error(
              "measure_animations: reduced motion is active! pref=" + reducedPref +
              ", mql=" + mqlReduced + ", gReduceMotion=" + gReduceMotion
            );
          }
          if (gZenUIManager.testingEnabled) {
            throw new Error("measure_animations: gZenUIManager.testingEnabled is true");
          }
          if (!gZenStartup.isReady) {
            throw new Error("measure_animations: gZenStartup.isReady is false");
          }
          if (document.hidden) {
            throw new Error("measure_animations: document.hidden is true");
          }

          const round2 = v => Number(v.toFixed(2));
          const round4 = v => Number(v.toFixed(4));

          function serializeAnim(anim) {
            const effect = anim.effect;
            const timing = effect && typeof effect.getTiming === "function" ? effect.getTiming() : {};
            const kfs = effect && typeof effect.getKeyframes === "function" ? effect.getKeyframes() : [];
            const keyframeEasings = [...new Set(kfs.map(k => k.easing).filter(Boolean))];
            const cleanKf = kf => {
              if (!kf) return null;
              const out = {};
              for (const [k, v] of Object.entries(kf)) {
                if (v !== undefined && v !== null && k !== "composite") {
                  out[k] = v;
                }
              }
              return out;
            };
            return {
              kind: anim.constructor ? anim.constructor.name : "Animation",
              transition_property: anim.transitionProperty || null,
              pseudo_element: effect ? (effect.pseudoElement || null) : null,
              duration_ms: typeof timing.duration === "number" ? round2(timing.duration) : timing.duration,
              delay_ms: typeof timing.delay === "number" ? round2(timing.delay) : timing.delay,
              easing: timing.easing || null,
              fill: timing.fill || null,
              keyframes_count: kfs.length,
              keyframe_easings: keyframeEasings,
              first_keyframe: cleanKf(kfs[0]),
              last_keyframe: cleanKf(kfs[kfs.length - 1]),
            };
          }

          function sampleTarget(el, pseudo = null) {
            if (!el || !el.isConnected) {
              return { connected: false };
            }
            const cs = window.getComputedStyle(el, pseudo);
            const out = {
              connected: true,
              transform: cs.transform,
              translate: cs.translate,
              opacity: round4(parseFloat(cs.opacity)),
              width: cs.width,
              marginLeft: cs.marginLeft,
              marginBottom: cs.marginBottom,
              visibility: cs.visibility,
            };
            if (!pseudo) {
              const r = el.getBoundingClientRect();
              out.bbox = {
                x: round2(r.x),
                y: round2(r.y),
                width: round2(r.width),
                height: round2(r.height),
              };
            }
            return out;
          }

          function frameSignature(f) {
            if (!f.connected) return "DISCONNECTED";
            const b = f.bbox ? `${f.bbox.x},${f.bbox.y},${f.bbox.width},${f.bbox.height}` : "";
            return `${f.transform}|${f.translate}|${f.opacity}|${f.width}|${f.marginLeft}|${f.marginBottom}|${f.visibility}|${b}`;
          }

          function analyzeFrames(frames, observedAnims) {
            const connected = frames.filter(f => f.connected);
            const changedProps = [];
            for (const prop of ["transform", "translate", "opacity", "width", "marginLeft", "marginBottom", "visibility"]) {
              const vals = new Set(connected.map(f => f[prop]));
              if (vals.size > 1) {
                changedProps.push(prop);
              }
            }
            const bboxX = new Set(connected.filter(f => f.bbox).map(f => f.bbox.x));
            const bboxW = new Set(connected.filter(f => f.bbox).map(f => f.bbox.width));
            if (bboxX.size > 1) changedProps.push("bbox.x");
            if (bboxW.size > 1) changedProps.push("bbox.width");

            let firstChangeIdx = -1;
            let lastChangeIdx = -1;
            for (let i = 1; i < frames.length; i++) {
              if (frameSignature(frames[i]) !== frameSignature(frames[i - 1])) {
                if (firstChangeIdx === -1) firstChangeIdx = i;
                lastChangeIdx = i;
              }
            }
            const firstChangeT = firstChangeIdx >= 0 ? frames[firstChangeIdx].t_ms : null;
            const lastChangeT = lastChangeIdx >= 0 ? frames[lastChangeIdx].t_ms : null;
            const activeSpanMs =
              firstChangeT !== null && lastChangeT !== null
                ? round2(lastChangeT - firstChangeT)
                : 0;
            const anims = Array.from(observedAnims.values());
            const easingSummary = anims.length
              ? anims.map(a => {
                  const prop = a.transition_property || (a.pseudo_element ? `${a.pseudo_element}` : "waapi");
                  const ke = a.keyframe_easings && a.keyframe_easings.length
                    ? ` kf=[${a.keyframe_easings.join(",")}]`
                    : "";
                  return `${a.kind}(${prop}): ${a.duration_ms}ms timing=${a.easing}${ke}`;
                }).join("; ")
              : "no WAAPI/CSSTransition observed (inline JS rAF or instant)";

            return {
              frame_count: frames.length,
              changed_properties: changedProps,
              first_change_t_ms: firstChangeT,
              last_change_t_ms: lastChangeT,
              observed_active_span_ms: activeSpanMs,
              observed_total_to_settle_ms: lastChangeT,
              waapi_animations: anims,
              easing_observed: easingSummary,
              frames,
            };
          }

          async function recordAnimation({
            name,
            targets,
            trigger,
            minMs = 300,
            maxMs = 1500,
            stopOnPrimaryDisconnect = false,
            extraDone = null,
          }) {
            const perTargetFrames = {};
            const perTargetAnims = {};
            for (const t of targets) {
              perTargetFrames[t.key] = [];
              perTargetAnims[t.key] = new Map();
              const el = t.getEl();
              if (el && el.isConnected) {
                perTargetFrames[t.key].push({ t_ms: 0, ...sampleTarget(el, t.pseudo || null) });
              }
            }

            const t0 = performance.now();
            const triggerResult = trigger();

            return await new Promise((resolve, reject) => {
              let stableCount = 0;
              let prevPrimarySig = null;
              let primaryWasConnected = false;

              function step(now) {
                try {
                  const elapsed = now - t0;
                  const tMs = round2(elapsed);
                  let anyRunningAnim = false;

                  for (const t of targets) {
                    const el = t.getEl();
                    const sample = { t_ms: tMs, ...sampleTarget(el, t.pseudo || null) };
                    perTargetFrames[t.key].push(sample);
                    if (el && el.isConnected) {
                      const rawAnims = el.getAnimations ? el.getAnimations({ subtree: Boolean(t.pseudo) }) : [];
                      for (const anim of rawAnims) {
                        const targetEl = anim.effect ? anim.effect.target : null;
                        if (targetEl && targetEl !== el) continue;
                        const pe = anim.effect ? (anim.effect.pseudoElement || null) : null;
                        if ((t.pseudo || null) !== pe) continue;
                        if (!perTargetAnims[t.key].has(anim)) {
                          perTargetAnims[t.key].set(anim, serializeAnim(anim));
                        }
                        if (anim.playState === "running" || anim.playState === "pending") {
                          anyRunningAnim = true;
                        }
                      }
                    }
                  }

                  const primaryKey = targets[0].key;
                  const primaryFrames = perTargetFrames[primaryKey];
                  const latestPrimary = primaryFrames[primaryFrames.length - 1];
                  if (latestPrimary.connected) {
                    primaryWasConnected = true;
                  }
                  const sig = frameSignature(latestPrimary);
                  if (sig === prevPrimarySig) {
                    stableCount += 1;
                  } else {
                    stableCount = 0;
                    prevPrimarySig = sig;
                  }

                  const primaryDisconnectedDone =
                    stopOnPrimaryDisconnect && primaryWasConnected && !latestPrimary.connected;
                  const extraOk = extraDone ? extraDone(elapsed) : true;

                  if (
                    elapsed >= maxMs ||
                    primaryDisconnectedDone ||
                    (elapsed >= minMs && !anyRunningAnim && stableCount >= 3 && extraOk)
                  ) {
                    const primaryAnalysis = analyzeFrames(
                      perTargetFrames[primaryKey],
                      perTargetAnims[primaryKey]
                    );
                    if (primaryAnalysis.changed_properties.length === 0) {
                      reject(
                        new Error(
                          `measure_animations[${name}]: primary target '${primaryKey}' showed no property change across ${primaryAnalysis.frame_count} frames`
                        )
                      );
                      return;
                    }
                    const secondary = {};
                    for (let i = 1; i < targets.length; i++) {
                      const k = targets[i].key;
                      secondary[k] = analyzeFrames(perTargetFrames[k], perTargetAnims[k]);
                    }
                    resolve({
                      name,
                      primary_target: primaryKey,
                      ...primaryAnalysis,
                      secondary_targets: secondary,
                      trigger_result: triggerResult ?? null,
                    });
                    return;
                  }
                  requestAnimationFrame(step);
                } catch (err) {
                  reject(err);
                }
              }

              requestAnimationFrame(step);
            });
          }

          const waitMs = ms => new Promise(r => setTimeout(r, ms));
          const waitRaf2 = () => new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));

          const results = {
            reduced_motion_pref: reducedPref,
            gReduceMotion: Boolean(gReduceMotion),
            prefs: {
              workspace_switch_duration_ms: Services.prefs.getIntPref("zen.workspaces.switch-animation-duration"),
              glance_animation_duration_ms: Services.prefs.getIntPref("zen.glance.animation-duration"),
              compact_keep_hover_duration_ms: Services.prefs.getIntPref("zen.view.compact.sidebar-keep-hover.duration"),
              compact_animate_sidebar: Services.prefs.getBoolPref("zen.view.compact.animate-sidebar"),
            },
          };

          // ------------------------------------------------------------------
          // 1. Tab open (non-last tab at index 0 so marginBottom also animates)
          // ------------------------------------------------------------------
          let openedTab = null;
          results.tab_open = await recordAnimation({
            name: "tab_open",
            targets: [{ key: "opened_tab", getEl: () => openedTab }],
            trigger: () => {
              openedTab = gBrowser.addTrustedTab(`${baseUrl}/notes.html?anim=open`, {
                skipAnimation: false,
                index: 0,
              });
              return { tab_id: openedTab.id || null };
            },
            minMs: 320,
            maxMs: 1200,
          });
          await waitMs(250);
          await waitRaf2();

          // ------------------------------------------------------------------
          // 2. Tab close (close that non-last tab while another tab is selected)
          // ------------------------------------------------------------------
          const otherTab = Array.from(gBrowser.tabs).find(
            t => t !== openedTab && !t.hasAttribute("zen-empty-tab")
          );
          if (!otherTab) {
            throw new Error("measure_animations: no other tab to select before tab_close");
          }
          gBrowser.selectedTab = otherTab;
          await waitRaf2();
          const tabToClose = openedTab;
          results.tab_close = await recordAnimation({
            name: "tab_close",
            targets: [{ key: "closed_tab", getEl: () => tabToClose }],
            trigger: () => {
              gBrowser.removeTab(tabToClose, { animate: true });
              return { tab_id: tabToClose.id || null };
            },
            minMs: 250,
            maxMs: 1200,
            stopOnPrimaryDisconnect: true,
          });
          await waitMs(250);
          await waitRaf2();

          // ------------------------------------------------------------------
          // 3. Space switch (arriving workspace, leaving workspace, bg crossfade)
          // ------------------------------------------------------------------
          const space1UUID = gZenWorkspaces.activeWorkspace;
          const space1 = gZenWorkspaces.getWorkspaces().find(w => w.uuid === space1UUID);
          const space2 = await gZenWorkspaces.createAndSaveWorkspace("MeasureSpace", "📐", false);
          space2.theme = {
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
          gZenWorkspaces.saveWorkspace(space2);
          // Warm up both workspaces once so initial layout/paint doesn't skew the measured switch.
          await gZenWorkspaces.changeWorkspace(space2);
          await waitMs(450);
          await gZenWorkspaces.changeWorkspace(space1);
          await waitMs(500);
          await waitRaf2();

          const space1El = document.getElementById(space1.uuid);
          const space2El = document.getElementById(space2.uuid);
          const bgEl = document.getElementById("zen-browser-background");
          if (!space1El || !space2El || !bgEl) {
            throw new Error("measure_animations: space elements or #zen-browser-background missing");
          }

          let spaceSwitchPromise = null;
          results.space_switch = await recordAnimation({
            name: "space_switch",
            targets: [
              { key: "arriving_workspace", getEl: () => space2El },
              { key: "leaving_workspace", getEl: () => space1El },
              { key: "browser_background_after", getEl: () => bgEl, pseudo: "::after" },
            ],
            trigger: () => {
              spaceSwitchPromise = gZenWorkspaces.changeWorkspace(space2);
              return { from: space1.uuid, to: space2.uuid };
            },
            minMs: 500,
            maxMs: 1800,
          });
          if (spaceSwitchPromise) await spaceSwitchPromise;
          // Switch back to space1 and settle before Compact Mode / Glance tests.
          await gZenWorkspaces.changeWorkspace(space1);
          await waitMs(500);
          await waitRaf2();

          // ------------------------------------------------------------------
          // 4. Compact Mode: toggle ON, reveal, hide, toggle OFF
          // ------------------------------------------------------------------
          const realTabForCompact = Array.from(gBrowser.tabs).find(
            t => !t.hasAttribute("zen-empty-tab") &&
                 gBrowser.getBrowserForTab(t).currentURI.spec.startsWith(`${baseUrl}/home.html`)
          );
          if (!realTabForCompact) {
            throw new Error("measure_animations: real home tab not found before Compact Mode");
          }
          gBrowser.selectedTab = realTabForCompact;
          gBrowser.selectedBrowser.focus();
          await waitMs(150);
          await waitRaf2();

          Services.prefs.setBoolPref("zen.view.compact.hide-tabbar", true);
          Services.prefs.setBoolPref("zen.view.compact.hide-toolbar", true);
          Services.prefs.setBoolPref("zen.view.compact.animate-sidebar", true);
          const toolbox = document.getElementById("navigator-toolbox");
          for (const attr of [
            "zen-has-hover",
            "zen-has-implicit-hover",
            "zen-user-show",
            "flash-popup",
            "has-popup-menu",
            "zen-compact-mode-active",
          ]) {
            toolbox.removeAttribute(attr);
          }
          gZenCompactModeManager._ignoreNextHover = true;
          await waitRaf2();

          results.compact_mode_toggle_on = await recordAnimation({
            name: "compact_mode_toggle_on",
            targets: [{ key: "navigator_toolbox", getEl: () => toolbox }],
            trigger: () => {
              gZenCompactModeManager.preference = true;
              return { preference: true };
            },
            minMs: 320,
            maxMs: 1500,
            extraDone: () => !document.documentElement.hasAttribute("zen-compact-animating"),
          });
          for (const attr of [
            "zen-has-hover",
            "zen-has-implicit-hover",
            "zen-user-show",
            "flash-popup",
            "has-popup-menu",
            "zen-compact-mode-active",
          ]) {
            toolbox.removeAttribute(attr);
          }
          await waitMs(450);
          await waitRaf2();

          if (document.documentElement.getAttribute("zen-compact-mode") !== "true") {
            throw new Error("measure_animations: Compact Mode did not activate");
          }
          gBrowser.selectedBrowser.focus();
          await waitMs(100);
          await waitRaf2();
          const preRevealCs = window.getComputedStyle(toolbox);
          const preRevealRect = toolbox.getBoundingClientRect();
          if (preRevealRect.right > 20) {
            const tbAttrs = Array.from(toolbox.attributes).map(a => `${a.name}=${a.value}`);
            const rootAttrs = Array.from(document.documentElement.attributes)
              .filter(a => a.name.startsWith("zen-") || a.name.includes("supress") || a.name.includes("compact"))
              .map(a => `${a.name}=${a.value}`);
            throw new Error(
              "measure_animations: sidebar not hidden before compact_mode_reveal: " +
              JSON.stringify({
                rect: { x: preRevealRect.x, right: preRevealRect.right, width: preRevealRect.width },
                translate: preRevealCs.translate,
                transform: preRevealCs.transform,
                transition: preRevealCs.transition,
                tbAttrs,
                rootAttrs,
              })
            );
          }

          // Compact Mode reveal (zen-user-show triggers 0.25s linear(...) spring transition)
          results.compact_mode_reveal = await recordAnimation({
            name: "compact_mode_reveal",
            targets: [{ key: "navigator_toolbox", getEl: () => toolbox }],
            trigger: () => {
              gZenCompactModeManager.toggleSidebar();
              return { zen_user_show: toolbox.hasAttribute("zen-user-show") };
            },
            minMs: 450,
            maxMs: 1500,
          });
          await waitMs(250);
          await waitRaf2();

          // Compact Mode hide (removing zen-user-show triggers 0.15s ease transition)
          results.compact_mode_hide = await recordAnimation({
            name: "compact_mode_hide",
            targets: [{ key: "navigator_toolbox", getEl: () => toolbox }],
            trigger: () => {
              gZenCompactModeManager.toggleSidebar();
              return { zen_user_show: toolbox.hasAttribute("zen-user-show") };
            },
            minMs: 350,
            maxMs: 1500,
          });
          await waitMs(300);
          await waitRaf2();

          // Compact Mode toggle OFF
          results.compact_mode_toggle_off = await recordAnimation({
            name: "compact_mode_toggle_off",
            targets: [{ key: "navigator_toolbox", getEl: () => toolbox }],
            trigger: () => {
              gZenCompactModeManager.preference = false;
              return { preference: false };
            },
            minMs: 320,
            maxMs: 1500,
            extraDone: () => !document.documentElement.hasAttribute("zen-compact-animating"),
          });
          await waitMs(400);
          await waitRaf2();

          // ------------------------------------------------------------------
          // 5. Glance open and close
          // ------------------------------------------------------------------
          const homeTab = Array.from(gBrowser.tabs).find(
            t => gBrowser.getBrowserForTab(t).currentURI.spec.startsWith(`${baseUrl}/home.html`)
          );
          if (!homeTab) {
            throw new Error("measure_animations: home tab not found for Glance measurement");
          }
          gBrowser.selectedTab = homeTab;
          await waitRaf2();
          const parentContainer = homeTab.linkedBrowser.closest(".browserSidebarContainer");
          const parentRect = homeTab.linkedBrowser.getBoundingClientRect();
          const glanceUrl = `${baseUrl}/glance.html`;

          let openGlancePromise = null;
          results.glance_open = await recordAnimation({
            name: "glance_open",
            targets: [
              {
                key: "glance_container",
                getEl: () =>
                  document.querySelector(".browserSidebarContainer.zen-glance-overlay .browserContainer"),
              },
              { key: "parent_container", getEl: () => parentContainer },
            ],
            trigger: () => {
              openGlancePromise = gZenGlanceManager.openGlance({
                url: glanceUrl,
                clientX: Math.round(parentRect.left + parentRect.width / 2),
                clientY: Math.round(parentRect.top + parentRect.height / 2),
                width: 180,
                height: 40,
                triggeringPrincipal: Services.scriptSecurityManager.getSystemPrincipal(),
              });
              return { glance_url: glanceUrl };
            },
            minMs: 650,
            maxMs: 2500,
            extraDone: () => {
              const c = document.querySelector(".browserSidebarContainer.zen-glance-overlay .browserContainer");
              return Boolean(c && c.getAttribute("has-finished-animation") === "true");
            },
          });
          if (openGlancePromise) await openGlancePromise;
          await waitMs(350);
          await waitRaf2();

          const glanceContainerForClose = document.querySelector(
            ".browserSidebarContainer.zen-glance-overlay .browserContainer"
          );
          if (!glanceContainerForClose) {
            throw new Error("measure_animations: glance container missing before glance_close");
          }

          let closeGlancePromise = null;
          results.glance_close = await recordAnimation({
            name: "glance_close",
            targets: [
              { key: "glance_container", getEl: () => glanceContainerForClose },
              { key: "parent_container", getEl: () => parentContainer },
            ],
            trigger: () => {
              closeGlancePromise = gZenGlanceManager.closeGlance({ skipPermitUnload: true });
              return {};
            },
            minMs: 650,
            maxMs: 2500,
            extraDone: () => !document.querySelector(".browserSidebarContainer.zen-glance-overlay"),
          });
          if (closeGlancePromise) await closeGlancePromise;
          await waitMs(300);
          await waitRaf2();

          // ------------------------------------------------------------------
          // 6. Toast reuse and hide (settles bounce-without-type in section 4.1)
          // ------------------------------------------------------------------
          const toastId = "zen-copy-current-url-confirmation";
          await gZenUIManager.showToast(toastId, { timeout: 10000 });
          await waitMs(600);
          await waitRaf2();
          const toastEl = document.querySelector("#zen-toast-container > .zen-toast");
          if (!toastEl) {
            throw new Error("measure_animations: toast element missing after showToast");
          }

          results.toast_reuse = await recordAnimation({
            name: "toast_reuse",
            targets: [{ key: "toast", getEl: () => toastEl }],
            trigger: () => {
              gZenUIManager.showToast(toastId, { timeout: 10000 });
              return { message_id: toastId };
            },
            minMs: 750,
            maxMs: 1800,
          });
          await waitMs(300);
          await waitRaf2();

          results.toast_hide = await recordAnimation({
            name: "toast_hide",
            targets: [{ key: "toast", getEl: () => toastEl }],
            trigger: () => {
              gZenUIManager.hideToast(toastId);
              return { message_id: toastId };
            },
            minMs: 350,
            maxMs: 1500,
            stopOnPrimaryDisconnect: true,
          });

          done({ ok: true, value: results });
        })().catch(err => done({ ok: false, error: err ? ((err.message || String(err)) + "\\n" + (err.stack || "")) : String(err) }));
        """,
        [base_url],
        timeout_ms=120000,
    )


def _cubic_bezier(p1x: float, p1y: float, p2x: float, p2y: float):
    def sample_x(u: float) -> float:
        return 3 * (1 - u) ** 2 * u * p1x + 3 * (1 - u) * u**2 * p2x + u**3

    def sample_y(u: float) -> float:
        return 3 * (1 - u) ** 2 * u * p1y + 3 * (1 - u) * u**2 * p2y + u**3

    def eval_t(t: float) -> float:
        if t <= 0.0:
            return 0.0
        if t >= 1.0:
            return 1.0
        lo, hi = 0.0, 1.0
        for _ in range(30):
            mid = (lo + hi) / 2.0
            if sample_x(mid) < t:
                lo = mid
            else:
                hi = mid
        return sample_y((lo + hi) / 2.0)

    return eval_t


def _motion_crit_spring_unit(t: float) -> float:
    """Motion 13.2.0 critically damped spring (bounce=0) normalized to [0, 1] duration."""
    if t <= 0.0:
        return 0.0
    if t >= 1.0:
        return 1.0
    # Decay envelope exp(-x)*(1+x) = 0.001 => x ≈ 9.233407
    x = 9.233407 * t
    return 1.0 - math.exp(-x) * (1.0 + x)


_EASING_CANDIDATES: dict[str, Any] = {
    "linear": lambda t: t,
    "easeOut cubic-bezier(0, 0, 0.58, 1)": _cubic_bezier(0.0, 0.0, 0.58, 1.0),
    "easeIn cubic-bezier(0.42, 0, 1, 1)": _cubic_bezier(0.42, 0.0, 1.0, 1.0),
    "easeInOut cubic-bezier(0.42, 0, 0.58, 1)": _cubic_bezier(0.42, 0.0, 0.58, 1.0),
    "ease cubic-bezier(0.25, 0.1, 0.25, 1)": _cubic_bezier(0.25, 0.1, 0.25, 1.0),
    "spring(bounce=0)": _motion_crit_spring_unit,
}


def _fit_curve(points: list[tuple[float, float]], nominal_duration_ms: float) -> dict[str, Any]:
    if len(points) < 2:
        raise RuntimeError(f"Insufficient points ({len(points)}) for animation curve fit")
    min_t = min(t for t, _ in points)
    # Causal bound: animation cannot start before trigger (allow 2ms clock jitter).
    off_start = max(-10, int(round((min_t - 60.0) * 5)))
    off_end = int(round((min_t + 2.0) * 5))
    ranked: list[tuple[float, float, str]] = []
    for name, fn in _EASING_CANDIDATES.items():
        best_rmse = float("inf")
        best_offset = 0.0
        for off_fifth in range(off_start, off_end + 1):
            off = off_fifth / 5.0
            sq = 0.0
            for t_ms, y in points:
                u = max(0.0, min(1.0, (t_ms - off) / nominal_duration_ms))
                diff = fn(u) - y
                sq += diff * diff
            rmse = math.sqrt(sq / len(points))
            if rmse < best_rmse:
                best_rmse = rmse
                best_offset = off
        ranked.append((best_rmse, best_offset, name))
    ranked.sort()
    best_rmse, best_offset, best_name = ranked[0]
    runner_up = ranked[1] if len(ranked) > 1 else None
    return {
        "nominal_duration_ms": nominal_duration_ms,
        "sample_count": len(points),
        "best_match": best_name,
        "rmse": round(best_rmse, 5),
        "fitted_start_offset_ms": round(best_offset, 2),
        "runner_up": (
            {"name": runner_up[2], "rmse": round(runner_up[0], 5)} if runner_up else None
        ),
    }


def _parse_matrix(transform: str) -> tuple[float, float, float, float, float, float] | None:
    m = re.match(
        r"matrix\(\s*([^,]+),\s*([^,]+),\s*([^,]+),\s*([^,]+),\s*([^,]+),\s*([^)]+)\)",
        transform or "",
    )
    if not m:
        return None
    return tuple(float(m.group(i)) for i in range(1, 7))  # type: ignore[return-value]


def _annotate_animation_easings(animations: dict[str, Any]) -> None:
    """Attach empirical curve-fit results for Motion JS-rAF animations."""
    # 1. tab_open: opacity 0 -> 1 over 120ms (starts after 1 rAF frame)
    open_frames = animations["tab_open"]["frames"]
    open_start = next((f["t_ms"] for f in open_frames if f.get("connected") and f["opacity"] == 0), 0.0)
    open_pts = [
        (f["t_ms"] - open_start, float(f["opacity"]))
        for f in open_frames
        if f.get("connected") and 0.0 < float(f["opacity"]) < 0.9999
    ]
    if len(open_pts) >= 2:
        fit = _fit_curve(open_pts, 120.0)
        animations["tab_open"]["curve_fit"] = fit
        animations["tab_open"]["easing_observed"] = (
            f"Motion JS rAF tween (120ms): {fit['best_match']} (rmse={fit['rmse']})"
        )

    # 2. tab_close: opacity 1 -> 0 over 100ms
    close_pts = [
        (f["t_ms"], 1.0 - float(f["opacity"]))
        for f in animations["tab_close"]["frames"]
        if f.get("connected") and 0.0 < float(f["opacity"]) < 1.0
    ]
    if len(close_pts) >= 2:
        fit = _fit_curve(close_pts, 100.0)
        animations["tab_close"]["curve_fit"] = fit
        animations["tab_close"]["easing_observed"] = (
            f"Motion JS rAF tween (100ms): {fit['best_match']} (rmse={fit['rmse']})"
        )

    # 3. space_switch: arriving_workspace translateX from initial tx -> 0 over 250ms,
    #    plus browser_background_after opacity 0 -> 1 over 250ms (33-point sampled spring).
    sw_frames = animations["space_switch"]["frames"]
    tx0 = None
    for f in sw_frames:
        mat = _parse_matrix(f.get("transform", ""))
        if mat and abs(mat[4]) > 1.0:
            tx0 = mat[4]
            break
    if tx0 is not None:
        sw_pts = []
        for f in sw_frames:
            mat = _parse_matrix(f.get("transform", ""))
            if mat:
                progress = 1.0 - (mat[4] / tx0)
                if 0.001 < progress < 0.999:
                    sw_pts.append((f["t_ms"], progress))
        if len(sw_pts) >= 2:
            fit = _fit_curve(sw_pts, 250.0)
            animations["space_switch"]["curve_fit"] = fit
            animations["space_switch"]["easing_observed"] = (
                f"Motion JS rAF spring (250ms, bounce=0): {fit['best_match']} (rmse={fit['rmse']})"
            )
    bg_sec = animations["space_switch"].get("secondary_targets", {}).get("browser_background_after")
    if bg_sec:
        bg_pts = [
            (f["t_ms"], float(f["opacity"]))
            for f in bg_sec["frames"]
            if f.get("connected") and f["t_ms"] > 0 and 0.001 < float(f["opacity"]) < 0.999
        ]
        if len(bg_pts) >= 2:
            bg_fit = _fit_curve(bg_pts, 250.0)
            bg_sec["curve_fit"] = bg_fit

    # 4. compact_mode_toggle_on: marginLeft 0 -> -target over 100ms
    cm_on_frames = animations["compact_mode_toggle_on"]["frames"]
    cm_on_min = min(
        (float(f["marginLeft"].replace("px", "")) for f in cm_on_frames if f.get("connected")),
        default=0.0,
    )
    if cm_on_min < -10.0:
        # Target is sidebarWidth - elementSeparation = 186 - 8 = 178px (or observed min).
        target = min(cm_on_min, -178.0)
        cm_on_pts = [
            (f["t_ms"], float(f["marginLeft"].replace("px", "")) / target)
            for f in cm_on_frames
            if f.get("connected")
            and f["t_ms"] <= 115.0
            and 0.001 < float(f["marginLeft"].replace("px", "")) / target < 0.999
        ]
        if len(cm_on_pts) >= 2:
            fit = _fit_curve(cm_on_pts, 100.0)
            animations["compact_mode_toggle_on"]["curve_fit"] = fit
            animations["compact_mode_toggle_on"]["easing_observed"] = (
                f"Motion JS rAF spring (100ms, bounce=0; ease:'easeIn' ignored): "
                f"{fit['best_match']} (rmse={fit['rmse']})"
            )

    # 5. compact_mode_toggle_off: marginLeft -162 -> 0 over 100ms
    cm_off_frames = animations["compact_mode_toggle_off"]["frames"]
    cm_off_neg = [
        (f["t_ms"], float(f["marginLeft"].replace("px", "")))
        for f in cm_off_frames
        if f.get("connected") and float(f["marginLeft"].replace("px", "")) < -0.1
    ]
    if len(cm_off_neg) >= 2:
        # Target start in ZenCompactMode.mjs:468 is -(sidebarWidth - 3*elementSeparation) = -162px.
        start_ml = min(-162.0, min(v for _, v in cm_off_neg))
        cm_off_pts = [(t, 1.0 - (ml / start_ml)) for t, ml in cm_off_neg if 0.001 < 1.0 - (ml / start_ml) < 0.999]
        if len(cm_off_pts) >= 2:
            fit = _fit_curve(cm_off_pts, 100.0)
            animations["compact_mode_toggle_off"]["curve_fit"] = fit
            animations["compact_mode_toggle_off"]["easing_observed"] = (
                f"Motion JS rAF spring (100ms, bounce=0; ease:'easeOut' ignored): "
                f"{fit['best_match']} (rmse={fit['rmse']})"
            )

    # 6. toast_hide: opacity 1 -> 0 over 200ms (bounce: 0, no type)
    th_pts = [
        (f["t_ms"], 1.0 - float(f["opacity"]))
        for f in animations["toast_hide"]["frames"]
        if f.get("connected") and 0.0 < float(f["opacity"]) < 1.0
    ]
    if len(th_pts) >= 2:
        fit = _fit_curve(th_pts, 200.0)
        animations["toast_hide"]["curve_fit"] = fit
        animations["toast_hide"]["easing_observed"] = (
            f"Motion JS rAF tween (200ms, bounce:0 without type -> tween): "
            f"{fit['best_match']} (rmse={fit['rmse']})"
        )

    # 7. toast_reuse: phase 1 scale 1 -> 0.2 over 100ms (bounce: 0, no type), then spring 500ms bounce=0.2
    tr_pts = []
    max_scale_phase2 = 0.0
    for f in animations["toast_reuse"]["frames"]:
        mat = _parse_matrix(f.get("transform", ""))
        if not mat:
            continue
        s = mat[0]
        if f["t_ms"] <= 105.0:
            p = (1.0 - s) / 0.8
            if 0.001 < p < 0.999:
                tr_pts.append((f["t_ms"], p))
        else:
            max_scale_phase2 = max(max_scale_phase2, s)
    if len(tr_pts) >= 2:
        fit = _fit_curve(tr_pts, 100.0)
        fit["phase2_peak_scale"] = round(max_scale_phase2, 5)
        animations["toast_reuse"]["curve_fit"] = fit
        animations["toast_reuse"]["easing_observed"] = (
            f"Phase 1 (100ms, bounce:0 without type -> tween): {fit['best_match']} (rmse={fit['rmse']}); "
            f"Phase 2 (500ms, type:'spring', bounce:0.2): peak scale={fit['phase2_peak_scale']}"
        )


def run_measure(zen_dir: Path, out_dir: Path) -> Path:
    """Measure layout metrics, rem sizes, Essentials grid, and frame-by-frame animations."""
    zen_bin, zen_version = verify_zen_binary(zen_dir)
    out_dir.mkdir(parents=True, exist_ok=True)

    server, base_url = start_local_server()
    try:
        # Pass 1: devicePixelRatio = 1 (for tab row height & pitch at 1x)
        with _zen_session(zen_bin, base_url, scale=1, reduced_motion=False) as client_1x:
            tab_row_dpr1 = measure_tab_row(client_1x, base_url, expected_scale=1)

        # Pass 2: devicePixelRatio = 2 (tab row at 2x, rem sizes, Essentials grid, animations)
        with _zen_session(zen_bin, base_url, scale=2, reduced_motion=False) as client_2x:
            tab_row_dpr2 = measure_tab_row(client_2x, base_url, expected_scale=2)
            sidebar_rem_sizes = measure_sidebar_rem_sizes(client_2x)
            essentials_grid = measure_essentials_grid(client_2x, base_url)
            animations = measure_animations(client_2x, base_url)

        _annotate_animation_easings(animations)

        report: dict[str, Any] = {
            "zen_version": zen_version,
            "platform": sys.platform,
            "window_logical_size": {"width": LOGICAL_WIDTH, "height": LOGICAL_HEIGHT},
            "tab_row": {
                "dpr_1": tab_row_dpr1,
                "dpr_2": tab_row_dpr2,
            },
            "essentials_grid": essentials_grid,
            "sidebar_rem_sizes": sidebar_rem_sizes,
            "animations": animations,
        }

        out_path = out_dir / "measure.json"
        out_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        print(f"Wrote Zen {zen_version} measurements to {out_path}")
        print(
            "  tab_row dpr=1: "
            f"height={tab_row_dpr1['tab_element_height_css_px']}px "
            f"(bg={tab_row_dpr1['tab_background_height_css_px']}px), "
            f"pitch={tab_row_dpr1['row_pitch_css_px']}px"
        )
        print(
            "  tab_row dpr=2: "
            f"height={tab_row_dpr2['tab_element_height_css_px']}px CSS / "
            f"{tab_row_dpr2['tab_element_height_phys_px']}px phys "
            f"(bg={tab_row_dpr2['tab_background_height_css_px']}px CSS), "
            f"pitch={tab_row_dpr2['row_pitch_css_px']}px CSS / "
            f"{tab_row_dpr2['row_pitch_phys_px']}px phys"
        )
        for key in ("w186_n6", "w186_n7", "w186_n9", "w230_n6", "w230_n7", "w230_n9"):
            entry = essentials_grid[key]
            print(
                f"  essentials {key}: cols={entry['columns']}, rows={entry['rows']}, "
                f"tile={entry['tile_width_css_px']}x{entry['tile_height_css_px']}px, "
                f"hack={entry['data_hack_type']}"
            )
        print(
            f"  sidebar 1rem={sidebar_rem_sizes['root_font_size_px']}px "
            f"({sidebar_rem_sizes['root_font_family']})"
        )
        for anim_key in (
            "tab_open",
            "tab_close",
            "space_switch",
            "compact_mode_toggle_on",
            "compact_mode_reveal",
            "compact_mode_hide",
            "compact_mode_toggle_off",
            "glance_open",
            "glance_close",
            "toast_reuse",
            "toast_hide",
        ):
            a = animations[anim_key]
            print(
                f"  anim {anim_key:23s}: frames={a['frame_count']:2d}, "
                f"span={a['observed_active_span_ms']}ms, "
                f"easing={a['easing_observed']}"
            )
        return out_path
    finally:
        server.shutdown()
        server.server_close()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "mode",
        nargs="?",
        choices=("capture", "measure", "overlays"),
        default="capture",
        help="Run mode: 'capture' (default, 14 reference states), 'measure' (metrics + animations -> measure.json), or 'overlays' (16 overlay states)",
    )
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
        help=f"Output directory for PNG and JSON outputs (default: {DEFAULT_OUT_DIR})",
    )
    parser.add_argument(
        "--scale",
        type=int,
        choices=(1, 2),
        default=DEFAULT_SCALE,
        help=f"HiDPI scale factor under Xvfb for capture mode (default: {DEFAULT_SCALE})",
    )
    args = parser.parse_args()
    if args.mode == "measure":
        run_measure(args.zen_dir, args.out_dir)
    elif args.mode == "overlays":
        run_overlays_capture(args.zen_dir, args.out_dir, args.scale)
    else:
        run_capture(args.zen_dir, args.out_dir, args.scale)
    return 0


if __name__ == "__main__":
    sys.exit(main())
