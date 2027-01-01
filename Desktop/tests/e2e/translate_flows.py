"""Run translate_flows.py --open-binary /path/to/browser [flow ...] on a real build.

Exercises on-device page translation over the automation socket with a local
signed model server and an ephemeral Ed25519 key (no committed keys or models):
  1. rich_html_revert       - inline <a>/<b>/nested <b><a>, code/translate="no" untouched, exact revert
  2. viewport_first_cancel  - 2,000-piece page translates viewport first, lazy scroll, mid-run nav cancel
  3. dynamic_spa            - appended/mutated nodes translate automatically without looping
  4. bar_download_prefs     - pre-download exact size, download, Always/Never prefs across restart, remove
  5. zero_network           - zero outbound traffic during detection, translation, and revert
  6. damaged_file           - corrupted model bytes rejected with hash_mismatch, nothing installed
  7. wrong_signature        - tampered manifest signature rejected with signature_invalid
  8. old_list               - older manifest serial rejected while valid cached list stays active
  9. engine_crash           - single auto-retry recovers; repeated crash yields engine_crashed; next request works
 10. two_tabs               - concurrent translation across two tabs without cross-talk
 11. private_window                 - no persisted rules, private-<uuid> dir cleaned on close + crash leftover cleanup
 12. no_server_address              - empty server config keeps feature hidden, command/menu disabled, zero requests
 13. stop_during_batch              - Show original mid-batch stops cleanly and restores original DOM
 14. tab_close_during_batch         - closing a tab mid-batch does not crash browser; next tab translates
 15. tab_close_during_download      - closing a tab mid-download does not crash browser; next tab downloads
 16. private_close_after_translate  - closing Private window right after translation (within 60s) keeps browser alive
 17. quit_after_translate           - quitting browser right after translation (within 60s) exits cleanly with code 0
 18. retry_after_failure            - retry and language change after failure revert first and leave translating
 19. back_after_translation         - Back from BFCache keeps translated state and Show original restores DOM
 20. no_request_before_bar          - real Chromium NetLog confirms zero CDN/Google requests before bar opens
"""

from __future__ import annotations

import argparse
import base64
import contextlib
import http.server
import json
import os
import shutil
import sys
import tempfile
import threading
import time
import traceback
import urllib.request
from pathlib import Path
from typing import Any

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from platform_flows import HEADLESS, RecordingProxy
from protocol import ProtocolError, wait_until
from scenarios.p0 import bootstrap_start

REPO_ROOT = Path(__file__).resolve().parents[3]
TOOLS_TRANSLATE = REPO_ROOT / "Desktop" / "tools" / "translate"
if str(TOOLS_TRANSLATE) not in sys.path:
    sys.path.insert(0, str(TOOLS_TRANSLATE))

import pack_models  # noqa: E402


DEFAULT_MODELS_CANDIDATES = (
    REPO_ROOT / ".re" / "translate",
    Path("/home/serge/.t3/worktrees/open/t3-0f6d33dc-1aacc657a8b5421f/.re/translate"),
)

FORBIDDEN_CDN_HEADERS = frozenset({"cookie", "referer", "origin", "authorization", "x-client-data"})
BAR_URL = "chrome://open-sidebar/overlays/translate/translate.html"
ENGINE_URL = "chrome-untrusted://open-translate-engine/"
GOOGLE_TRANSLATE_HOSTS = frozenset(
    {
        "translate.googleapis.com",
        "translate.google.com",
        "translate-pa.googleapis.com",
        "translate.googleusercontent.com",
    }
)


def _html_page(lang: str, title: str, body: str) -> bytes:
    return (
        f'<!DOCTYPE html><html lang="{lang}"><head><meta charset="utf-8">'
        f"<title>{title}</title>"
        "<style>body{font-family:sans-serif;margin:24px;line-height:1.5;}</style>"
        f"</head><body>{body}</body></html>"
    ).encode("utf-8")


def _build_rich_french_page() -> bytes:
    body = """
    <main id="article">
      <h1 id="headline">La bibliothèque municipale ouvre ses nouvelles salles de lecture aujourd'hui</h1>
      <p id="lead">
        Les visiteurs peuvent consulter le
        <a id="main-link" href="https://example.invalid/catalogue">catalogue numérique complet</a>
        et découvrir <b id="bold-span">des collections historiques rares</b> ainsi que
        <b id="nested-b"><a id="nested-link" href="https://example.invalid/expositions">nos expositions saisonnières</a></b>
        préparées par toute l'équipe cette semaine.
      </p>
      <p id="body-copy">
        Chaque matin, de nombreux étudiants et chercheurs viennent travailler dans le grand hall lumineux.
        Les salles d'archives restent ouvertes jusqu'à vingt heures afin de faciliter la lecture sur place
        et le prêt de documents anciens pour tous les habitants du quartier.
      </p>
      <pre><code id="code-block">const valeur = "ne pas traduire ce code";</code></pre>
      <p id="no-trans" translate="no">Texte protégé qui doit rester exactement identique.</p>
      <p id="mixed-notranslate">
        Le service officiel s'appelle <span id="brand-span" class="notranslate">Maison Lumière</span>
        dans toute la région depuis mille neuf cent quatre-vingts.
      </p>
      <input id="pwd" type="password" value="motdepasse-secret">
    </main>
    <script>
      // page.eval runs in an isolated world: it shares the DOM, not the globals.
      const counters = document.documentElement.dataset;
      counters.linkClicks = 0;
      document.getElementById('main-link').addEventListener('click', (e) => {
        e.preventDefault();
        counters.linkClicks = Number(counters.linkClicks) + 1;
      });
    </script>
    """
    return _html_page("fr", "Bibliothèque municipale", body)


def _build_rich_german_page() -> bytes:
    body = """
    <main id="article">
      <h1 id="headline">Das neue Verkehrsmuseum eröffnet am Wochenende eine große Ausstellung</h1>
      <p id="lead">
        Besucher können historische Lokomotiven besichtigen und interessante Vorträge über moderne
        Eisenbahntechnik im gesamten europäischen Verkehrsnetz hören.
      </p>
      <p id="body-copy">
        Familien und Schulklassen erhalten am Samstag freien Eintritt in alle Hallen des Museums.
        Außerdem werden stündlich geführte Rundgänge durch die restaurierte Werkstatt angeboten.
      </p>
    </main>
    """
    return _html_page("de", "Verkehrsmuseum", body)


def _build_long_french_page(count: int = 2000) -> bytes:
    parts = [
        '<main id="long-article">'
        "<h1>Rapport annuel sur la transition énergétique dans les transports urbains</h1>"
    ]
    for i in range(count):
        parts.append(
            f'<p class="piece" data-idx="{i}" style="margin:20px 0;">'
            f"Paragraphe numéro {i}: les transports collectifs électriques réduisent fortement "
            "les émissions locales et améliorent la qualité de l'air dans toute la métropole."
            "</p>"
        )
    parts.append("</main>")
    return _html_page("fr", "Rapport annuel", "".join(parts))


def _build_spa_french_page() -> bytes:
    body = """
    <main id="spa-root">
      <p id="stable">
        Ce paragraphe initial reste stable et ne doit jamais être retraduit en boucle après sa première traduction.
      </p>
      <p id="mutable">
        Voici le premier message affiché avant la mise à jour dynamique de la page.
      </p>
      <div id="feed"></div>
    </main>
    <script>
      // page.eval runs in an isolated world: it shares the DOM and its events,
      // not the globals.
      const counters = document.documentElement.dataset;
      const stableEl = document.getElementById('stable');
      const obs = new MutationObserver(() => {
        counters.stableMutations = Number(counters.stableMutations) + 1;
      });
      obs.observe(stableEl, {childList: true, characterData: true, subtree: true});
      document.addEventListener('append-more', () => {
        obs.takeRecords();
        counters.stableMutations = 0;
        document.getElementById('mutable').textContent =
          "Le message dynamique a changé pour annoncer l'arrivée du prochain train à quai.";
        const feed = document.getElementById('feed');
        for (const text of [
          "Premier bloc ajouté dynamiquement: les ateliers scientifiques commencent à quatorze heures.",
          "Deuxième bloc ajouté dynamiquement: l'entrée est libre pour tous les participants inscrits."
        ]) {
          const p = document.createElement('p');
          p.className = 'dynamic';
          p.textContent = text;
          feed.appendChild(p);
        }
      });
    </script>
    """
    return _html_page("fr", "Application dynamique", body)


def _build_plain_english_page() -> bytes:
    body = (
        "<main><h1>Plain English Destination</h1>"
        "<p>This page is already written in English and needs no translation.</p></main>"
    )
    return _html_page("en", "English Page", body)


class TranslateFixtureServer:
    """Serves French, German, long, SPA, and English pages on fixture.test / alt.test."""

    def __init__(self) -> None:
        pages: dict[str, bytes] = {
            "/fr/rich": _build_rich_french_page(),
            "/de/rich": _build_rich_german_page(),
            "/fr/long": _build_long_french_page(2000),
            "/fr/crash": _build_long_french_page(320),
            "/fr/spa": _build_spa_french_page(),
            "/en/plain": _build_plain_english_page(),
        }

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_GET(self) -> None:  # noqa: N802
                path = self.path.split("?", 1)[0]
                body = pages.get(path)
                if body is None:
                    self.send_response(404)
                    self.end_headers()
                    return
                self.send_response(200)
                self.send_header("Content-Type", "text/html; charset=utf-8")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, *args: Any) -> None:
                pass

        self._server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self._server.daemon_threads = True
        threading.Thread(target=self._server.serve_forever, daemon=True).start()
        self.port = self._server.server_address[1]

    def url(self, path: str, host: str = "fixture.test") -> str:
        return f"http://{host}:{self.port}{path}"

    def close(self) -> None:
        self._server.shutdown()
        self._server.server_close()


class MockModelCdn:
    """Local Ed25519-signed model server built from pinned proof models + throwaway key."""

    def __init__(self, models_dir: Path, initial_serial: int = 1) -> None:
        self._lock = threading.Lock()
        self._temp_dir = Path(tempfile.mkdtemp(prefix="open-translate-cdn-"))
        self.priv_raw, self.pub_raw = pack_models.generate_ed25519_keypair()
        self.public_key_b64 = base64.b64encode(self.pub_raw).decode("ascii")
        sha_path = models_dir / "SHA256SUMS.txt"
        self.pack_summary = pack_models.pack_local_dir(
            models_dir,
            self._temp_dir,
            self.priv_raw,
            serial=initial_serial,
            sha256sums_path=sha_path if sha_path.is_file() else None,
        )
        self.manifest = json.loads((self._temp_dir / "manifest.json").read_text(encoding="utf-8"))
        self.requests: list[dict[str, Any]] = []
        self.corrupt_signature = False
        self.corrupt_file_prefix: str | None = None
        self.slow_model_chunk_delay_s = 0.0
        self.force_404_paths: set[str] = set()
        self._override_manifest: bytes | None = None
        self._override_sig: bytes | None = None

        cdn = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_GET(self) -> None:  # noqa: N802
                rel = self.path.split("?", 1)[0].lstrip("/")
                headers = {k.lower(): v for k, v in self.headers.items()}
                with cdn._lock:
                    cdn.requests.append({"method": "GET", "path": "/" + rel, "headers": headers})
                    if rel in cdn.force_404_paths:
                        cdn.force_404_paths.discard(rel)
                        self.send_response(404)
                        self.end_headers()
                        return
                    corrupt_sig = cdn.corrupt_signature
                    corrupt_prefix = cdn.corrupt_file_prefix
                    ov_manifest = cdn._override_manifest
                    ov_sig = cdn._override_sig

                if rel == "manifest.json" and ov_manifest is not None:
                    data = ov_manifest
                elif rel == "manifest.json.sig" and ov_sig is not None:
                    data = ov_sig
                else:
                    file_path = (cdn._temp_dir / rel).resolve()
                    try:
                        file_path.relative_to(cdn._temp_dir.resolve())
                    except ValueError:
                        self.send_response(403)
                        self.end_headers()
                        return
                    if not file_path.is_file():
                        self.send_response(404)
                        self.end_headers()
                        return
                    data = file_path.read_bytes()

                if rel == "manifest.json.sig" and corrupt_sig:
                    sig_bytes = bytearray(base64.b64decode(data.strip()))
                    sig_bytes[0] ^= 0xFF
                    data = (base64.b64encode(bytes(sig_bytes)).decode("ascii") + "\n").encode("ascii")
                elif corrupt_prefix and rel.startswith(corrupt_prefix) and len(data) > 64:
                    mutated = bytearray(data)
                    mutated[len(mutated) // 2] ^= 0x5A
                    data = bytes(mutated)

                self.send_response(200)
                self.send_header("Content-Type", "application/octet-stream")
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                with cdn._lock:
                    chunk_delay = cdn.slow_model_chunk_delay_s
                try:
                    if chunk_delay > 0.0 and rel.startswith("models/"):
                        chunk_size = 262144
                        for pos in range(0, len(data), chunk_size):
                            self.wfile.write(data[pos : pos + chunk_size])
                            self.wfile.flush()
                            time.sleep(chunk_delay)
                    else:
                        self.wfile.write(data)
                except (BrokenPipeError, ConnectionResetError):
                    pass

            def log_message(self, *args: Any) -> None:
                pass

        self._server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self._server.daemon_threads = True
        threading.Thread(target=self._server.serve_forever, daemon=True).start()
        self.port = self._server.server_address[1]
        self.base_url = f"http://127.0.0.1:{self.port}/"

    @property
    def switches(self) -> list[str]:
        return [
            f"--open-translate-model-url={self.base_url}",
            f"--open-translate-public-key={self.public_key_b64}",
        ]

    def pair_sizes(self, pair: str) -> tuple[int, int]:
        for model in self.manifest["models"]:
            if model["pair"] == pair:
                comp = sum(int(f["compressed_bytes"]) for f in model["files"].values())
                uncomp = sum(int(f["uncompressed_bytes"]) for f in model["files"].values())
                return comp, uncomp
        raise KeyError(f"Pair {pair!r} not in packed manifest")

    def set_manifest_serial(self, serial: int) -> None:
        updated = dict(self.manifest)
        updated["serial"] = serial
        raw = (json.dumps(updated, indent=2, sort_keys=False) + "\n").encode("utf-8")
        sig = pack_models.sign_ed25519(self.priv_raw, raw)
        sig_b64 = (base64.b64encode(sig).decode("ascii") + "\n").encode("ascii")
        with self._lock:
            self._override_manifest = raw
            self._override_sig = sig_b64

    def clear_requests(self) -> None:
        with self._lock:
            self.requests.clear()

    def snapshot_requests(self) -> list[dict[str, Any]]:
        with self._lock:
            return list(self.requests)

    def model_requests(self) -> list[dict[str, Any]]:
        return [r for r in self.snapshot_requests() if r["path"].startswith("/models/")]

    def assert_clean_headers(self) -> None:
        for req in self.snapshot_requests():
            bad = FORBIDDEN_CDN_HEADERS.intersection(req["headers"].keys())
            assert not bad, f"Forbidden headers sent to model CDN on {req['path']}: {bad}"

    def close(self) -> None:
        self._server.shutdown()
        self._server.server_close()
        shutil.rmtree(self._temp_dir, ignore_errors=True)


def resolve_models_dir(explicit: Path | None) -> Path:
    if explicit is not None:
        if not explicit.is_dir():
            raise FileNotFoundError(f"Models directory not found: {explicit}")
        return explicit
    for candidate in DEFAULT_MODELS_CANDIDATES:
        if candidate.is_dir() and any(candidate.glob("models-*-*")):
            return candidate
    raise FileNotFoundError(
        "No local models directory found; pass --models-dir /path/to/models-root"
    )


def _devtools_targets(browser: OpenBackend, url_prefix: str) -> list[dict[str, Any]]:
    port = (browser.profile_dir / "DevToolsActivePort").read_text().split()[0]
    with urllib.request.urlopen(f"http://127.0.0.1:{port}/json/list", timeout=10) as reply:
        return [t for t in json.load(reply) if t["url"].startswith(url_prefix)]


class TranslateFlows:
    def __init__(self, binary: Path, models_dir: Path, out_dir: Path) -> None:
        self.binary = binary
        self.models_dir = models_dir
        self.out_dir = out_dir

    @contextlib.contextmanager
    def session(
        self,
        name: str,
        *,
        with_cdn: bool = True,
        initial_serial: int = 1,
        pre_launch_setup: Any = None,
        extra_switches: list[str] | None = None,
        devtools: bool = False,
    ):
        fixtures = FixtureServer()
        pages = TranslateFixtureServer()
        proxy = RecordingProxy()
        cdn = MockModelCdn(self.models_dir, initial_serial=initial_serial) if with_cdn else None
        extra_args = [*HEADLESS, *proxy.args]
        if devtools:
            extra_args.append("--remote-debugging-port=0")
        if cdn is not None:
            extra_args.extend(cdn.switches)
        if extra_switches:
            extra_args.extend(extra_switches)
        browser = OpenBackend(
            self.binary,
            extra_args=extra_args,
            fixture_origin=fixtures.origin,
            log_dir=self.out_dir / name,
        )
        last_proc: list[Any] = [None]
        orig_quit = browser.quit

        def checked_quit() -> None:
            proc = browser._proc
            last_proc[0] = proc
            # On headless Mac the remote debugging server keeps the process
            # alive after app.quit. Ask that server to close the browser.
            orig_quit(via_devtools=devtools and sys.platform == "darwin")
            assert proc is not None and proc.returncode == 0, (
                f"Browser exited with non-zero code {proc.returncode if proc else None}"
            )

        browser.quit = checked_quit  # type: ignore[method-assign]
        try:
            if pre_launch_setup is not None:
                pre_launch_setup(browser.profile_dir)
            browser.launch()
            window, _, _ = bootstrap_start(browser, fixtures)
            yield browser, pages, window, cdn, proxy
            # Every run must end with the browser alive or already exited with code 0.
            if browser._proc is not None:
                assert browser._proc.poll() is None, (
                    f"Browser crashed during flow (returncode={browser._proc.returncode})"
                )
                hello = browser.call("hello")
                assert "protocol" in hello, hello
                browser.quit()
            else:
                assert last_proc[0] is not None and last_proc[0].returncode == 0, (
                    f"Browser did not exit cleanly (returncode={getattr(last_proc[0], 'returncode', None)})"
                )
        finally:
            browser.close()
            if cdn is not None:
                cdn.close()
            proxy.close()
            pages.close()
            fixtures.close()

    def _open_page(self, browser: OpenBackend, window: int, url: str) -> str:
        tab = browser.call("tab.open", window=window, url=url)["tab"]
        browser.wait_for_load(tab, expected_url=url)
        return tab

    @staticmethod
    def _accessible_nodes(browser: OpenBackend, window: int):
        def walk(node: dict[str, Any]):
            yield node
            for child in node.get("children", []):
                yield from walk(child)

        return list(walk(browser.call("ui.accessible", window=window)))

    @classmethod
    def _has_translate_icon(cls, browser: OpenBackend, window: int) -> bool:
        return any(
            node.get("role") == "button" and node.get("name") == "Translate"
            for node in cls._accessible_nodes(browser, window)
        )

    @staticmethod
    def _has_translate_bar(browser: OpenBackend) -> bool:
        """Whether the overlay page of the bar exists and shows the bar.

        ui.accessible cannot tell. On macOS it leaves out every web view, the
        tab's own page too.
        """
        urls = [t["url"] for t in _devtools_targets(browser, BAR_URL)]
        assert len(urls) <= 1, f"More than one translate bar: {urls}"
        if not urls:
            return False
        with browser.devtools(urls[0]) as page:
            return page(
                "Runtime.evaluate",
                expression="""(() => {
                  const bar = document.querySelector('[data-open=translate-bar]');
                  const box = bar?.getBoundingClientRect();
                  return !!bar && bar.checkVisibility({visibilityProperty: true}) &&
                         box.width > 0 && box.height > 0 && box.left >= 0 &&
                         box.right <= innerWidth && box.bottom <= innerHeight;
                })()""",
            )["result"]["value"]

    @staticmethod
    def _translate_bar_gone(browser: OpenBackend) -> bool:
        return not _devtools_targets(browser, BAR_URL)

    def _wait_state(
        self,
        browser: OpenBackend,
        tab: str,
        predicate: Any,
        *,
        what: str,
        timeout: float = 45.0,
    ) -> dict[str, Any]:
        def _check() -> dict[str, Any] | None:
            st = browser.call("translate.state", tab=tab)
            return st if predicate(st) else None

        return wait_until(_check, timeout=timeout, interval=0.15, what=what)

    def _translate_tab_with_download(self, browser: OpenBackend, tab: str) -> dict[str, Any]:
        browser.call("translate.action", tab=tab, action="show_bar")
        st = self._wait_state(
            browser,
            tab,
            lambda s: s["can_translate"] or s["state"] in ("needs_download", "translated", "failed"),
            what="bar ready with pair plan",
        )
        assert st["state"] != "failed", st
        if st["state"] == "offered":
            browser.call("translate.action", tab=tab, action="translate")
            st = self._wait_state(
                browser,
                tab,
                lambda s: s["state"] in ("needs_download", "translating", "translated", "failed"),
                what="translation start or download prompt",
            )
        if st["state"] == "needs_download":
            browser.call("translate.action", tab=tab, action="confirm_download")
        return self._wait_state(
            browser,
            tab,
            lambda s: s["state"] == "translated",
            what="tab translated",
            timeout=60.0,
        )

    def _crash_engine_mid_batch(self, browser: OpenBackend, window: int, tab: str, *, times: int) -> None:
        """Crash the engine `times` times while the same batch is unfinished.

        translate.crash_engine also answers for an idle engine and for one whose
        process still starts. Neither interrupts a batch, so wait for a loaded
        engine page that has not crashed yet.
        """
        crashed: set[str] = set()

        def live_engine() -> str | None:
            fresh = [t["id"] for t in _devtools_targets(browser, ENGINE_URL) if t["id"] not in crashed]
            if not fresh:
                return None
            with browser.devtools(ENGINE_URL) as page:
                state = page("Runtime.evaluate", expression="document.readyState")["result"]["value"]
            return fresh[0] if state == "complete" else None

        # More than the page title, which alone is done at once.
        done = self._wait_state(
            browser,
            tab,
            lambda s: s["total_pieces"] > 1 and s["translated_pieces"] < s["total_pieces"],
            what="page text in the engine",
        )["translated_pieces"]
        for attempt in range(times):
            engine = wait_until(live_engine, timeout=15.0, interval=0.02, what=f"live engine #{attempt + 1}")
            st = browser.call("translate.state", tab=tab)
            assert st["translated_pieces"] == done, f"Batch ended before crash #{attempt + 1}: {st}"
            assert browser.call("translate.crash_engine", window=window)["crashed"]
            crashed.add(engine)

    def _eval(self, browser: OpenBackend, tab: str, js: str) -> Any:
        return browser.call("page.eval", target={"tab": tab}, js=js)

    def _assert_no_external_translate_hosts(self, proxy: RecordingProxy) -> None:
        bad = {h for h in proxy.hosts if h in GOOGLE_TRANSLATE_HOSTS or h not in ("127.0.0.1", "localhost")}
        assert not bad, f"Unexpected outbound hosts: {sorted(bad)}"

    def _translated_headline(self, browser: OpenBackend, tab: str) -> str:
        return wait_until(
            lambda: self._eval(
                browser,
                tab,
                """(() => {
                  const text = document.getElementById('headline').textContent.toLowerCase();
                  return /bibliothèque|verkehrsmuseum/.test(text) ? null : text;
                })()""",
            ),
            timeout=20.0,
            what="headline translated",
        )

    # 1. PLAN.md §5.1: Rich HTML & revert
    def check_rich_html_revert(self) -> None:
        with self.session("rich_html_revert") as (browser, pages, window, cdn, proxy):
            tab = self._open_page(browser, window, pages.url("/fr/rich"))
            self._wait_state(browser, tab, lambda s: s["detected_lang"] == "fr", what="CLD3 detects fr")

            before_html = self._eval(browser, tab, "document.getElementById('article').outerHTML")
            before_lead = self._eval(browser, tab, "document.getElementById('lead').innerText")

            self._translate_tab_with_download(browser, tab)
            cdn.assert_clean_headers()

            after = self._eval(
                browser,
                tab,
                """(() => {
                  const mainLink = document.getElementById('main-link');
                  const nestedLink = document.getElementById('nested-link');
                  mainLink.click();
                  return {
                    lead: document.getElementById('lead').innerText,
                    mainHref: mainLink.getAttribute('href'),
                    nestedHref: nestedLink.getAttribute('href'),
                    hasBold: !!document.getElementById('bold-span'),
                    nestedIntact: !!document.querySelector('#nested-b #nested-link'),
                    clicks: Number(document.documentElement.dataset.linkClicks),
                    code: document.getElementById('code-block').textContent,
                    noTrans: document.getElementById('no-trans').textContent,
                    brand: document.getElementById('brand-span').textContent,
                    pwd: document.getElementById('pwd').value,
                  };
                })()""",
            )
            assert after["lead"] != before_lead, "Lead paragraph text did not change after translation"
            assert after["mainHref"] == "https://example.invalid/catalogue", after
            assert after["nestedHref"] == "https://example.invalid/expositions", after
            assert after["hasBold"] and after["nestedIntact"], after
            assert after["clicks"] == 1, f"Existing <a> event listener lost: {after}"
            assert after["code"] == 'const valeur = "ne pas traduire ce code";', after
            assert after["noTrans"] == "Texte protégé qui doit rester exactement identique.", after
            assert after["brand"] == "Maison Lumière", after
            assert after["pwd"] == "motdepasse-secret", after

            # Show original restores DOM byte-for-byte.
            browser.call("translate.action", tab=tab, action="show_original")
            self._wait_state(browser, tab, lambda s: s["state"] == "offered", what="reverted to offered")
            reverted_html = self._eval(browser, tab, "document.getElementById('article').outerHTML")
            assert reverted_html == before_html, "DOM was not restored byte-for-byte on Show original"
            self._assert_no_external_translate_hosts(proxy)

    # 2. PLAN.md §5.2: Viewport-first & cancel
    def check_viewport_first_cancel(self) -> None:
        with self.session("viewport_first_cancel") as (browser, pages, window, cdn, _proxy):
            # Pre-download fren model on a small page first.
            warm = self._open_page(browser, window, pages.url("/fr/rich"))
            self._wait_state(browser, warm, lambda s: s["detected_lang"] == "fr", what="warm fr detection")
            self._translate_tab_with_download(browser, warm)

            # Open 2,000-piece page and verify viewport translates quickly before bottom blocks.
            long_tab = self._open_page(browser, window, pages.url("/fr/long"))
            self._wait_state(browser, long_tab, lambda s: s["detected_lang"] == "fr", what="long page fr detection")
            browser.call("translate.action", tab=long_tab, action="show_bar")
            self._wait_state(browser, long_tab, lambda s: s["can_translate"], what="long page plan ready")

            t0 = time.monotonic()
            browser.call("translate.action", tab=long_tab, action="translate")
            viewport_ready = wait_until(
                lambda: self._eval(
                    browser,
                    long_tab,
                    """(() => {
                      const top = [...document.querySelectorAll('.piece')].slice(0, 6);
                      const bottom = [...document.querySelectorAll('.piece')].slice(-6);
                      const topChanged = top.every(el => !el.textContent.includes('Paragraphe numéro'));
                      const bottomStillFr = bottom.every(el => el.textContent.includes('Paragraphe numéro'));
                      return topChanged ? {topChanged, bottomStillFr} : null;
                    })()""",
                ),
                timeout=10.0,
                interval=0.1,
                what="initial viewport pieces translated",
            )
            ttfr_s = time.monotonic() - t0
            assert ttfr_s < 4.0, f"Viewport translation took too long: {ttfr_s:.2f}s"
            assert viewport_ready["bottomStillFr"], (
                f"Expected viewport-first lazy translation, got {viewport_ready}"
            )

            # Scroll to bottom and verify lazy blocks translate.
            self._eval(browser, long_tab, "window.scrollTo(0, document.body.scrollHeight); true")
            wait_until(
                lambda: self._eval(
                    browser,
                    long_tab,
                    """[...document.querySelectorAll('.piece')].slice(-4)
                         .every(el => !el.textContent.includes('Paragraphe numéro'))""",
                ),
                timeout=20.0,
                interval=0.2,
                what="bottom lazy blocks translated after scroll",
            )

            # Mid-translation navigation cancels cleanly and next tab translates cleanly.
            cancel_tab = self._open_page(browser, window, pages.url("/fr/long"))
            self._wait_state(browser, cancel_tab, lambda s: s["detected_lang"] == "fr", what="cancel tab detection")
            browser.call("translate.action", tab=cancel_tab, action="show_bar")
            self._wait_state(browser, cancel_tab, lambda s: s["can_translate"], what="cancel tab plan")
            browser.call("translate.action", tab=cancel_tab, action="translate")
            self._wait_state(
                browser,
                cancel_tab,
                lambda s: s["state"] == "translating",
                what="cancel tab translating",
            )
            t_nav = time.monotonic()
            browser.call("tab.navigate", tab=cancel_tab, url=pages.url("/en/plain"))
            browser.wait_for_load(cancel_tab, expected_url=pages.url("/en/plain"))
            self._wait_state(browser, cancel_tab, lambda s: s["state"] == "none", what="state reset after nav")
            assert (time.monotonic() - t_nav) < 5.0

            next_tab = self._open_page(browser, window, pages.url("/fr/rich"))
            self._wait_state(browser, next_tab, lambda s: s["detected_lang"] == "fr", what="next tab detection")
            self._translate_tab_with_download(browser, next_tab)

    # 3. PLAN.md §5.3: Dynamic SPA mutations
    def check_dynamic_spa(self) -> None:
        with self.session("dynamic_spa") as (browser, pages, window, _cdn, _proxy):
            tab = self._open_page(browser, window, pages.url("/fr/spa"))
            self._wait_state(browser, tab, lambda s: s["detected_lang"] == "fr", what="SPA fr detection")
            self._translate_tab_with_download(browser, tab)

            stable_after_first = self._eval(browser, tab, "document.getElementById('stable').textContent")
            self._eval(browser, tab, "document.dispatchEvent(new Event('append-more'))")

            wait_until(
                lambda: self._eval(
                    browser,
                    tab,
                    """(() => {
                      const dyn = [...document.querySelectorAll('#feed .dynamic')];
                      if (dyn.length !== 2) return false;
                      const mutable = document.getElementById('mutable').textContent;
                      return !mutable.includes('prochain train') &&
                             dyn.every(el => !el.textContent.includes('dynamiquement'));
                    })()""",
                ),
                timeout=20.0,
                interval=0.2,
                what="dynamic SPA nodes translated",
            )
            time.sleep(1.5)
            stable_check = self._eval(
                browser,
                tab,
                "({text: document.getElementById('stable').textContent, muts: Number(document.documentElement.dataset.stableMutations)})",
            )
            assert stable_check["text"] == stable_after_first, stable_check
            assert stable_check["muts"] == 0, f"Existing stable node mutated/looped: {stable_check}"

    # 4. PLAN.md §5.4: Bar, pre-download exact size, Always/Never prefs across restart, remove
    def check_bar_download_prefs(self) -> None:
        with self.session("bar_download_prefs", devtools=True) as (browser, pages, window, cdn, _proxy):
            exp_comp, exp_uncomp = cdn.pair_sizes("fren")
            tab = self._open_page(browser, window, pages.url("/fr/rich"))
            self._wait_state(browser, tab, lambda s: s["detected_lang"] == "fr", what="CLD3 fr detection")
            wait_until(
                lambda: self._has_translate_icon(browser, window),
                timeout=10.0,
                what="address field translate icon visible on French page",
            )
            assert self._translate_bar_gone(browser), "Bar must not exist before ShowBar"

            browser.call("translate.action", tab=tab, action="show_bar")
            st = self._wait_state(
                browser, tab, lambda s: s["bar_open"] and s["can_translate"], what="pair plan loaded"
            )
            wait_until(
                lambda: self._has_translate_bar(browser),
                timeout=10.0,
                what="translate bar overlay mounted after ShowBar",
            )
            assert int(st["download_bytes"]) == exp_comp, (st, exp_comp)
            assert int(st["disk_bytes"]) == exp_uncomp, (st, exp_uncomp)
            assert cdn.model_requests() == [], f"Model fetched before consent: {cdn.model_requests()}"

            # Dismiss removes the overlay while keeping the address field icon.
            browser.call("translate.action", tab=tab, action="dismiss")
            wait_until(
                lambda: self._translate_bar_gone(browser),
                timeout=10.0,
                what="translate bar overlay removed after dismiss",
            )
            assert self._has_translate_icon(browser, window), "Translate icon must remain after dismiss"

            browser.call("translate.action", tab=tab, action="show_bar")
            wait_until(
                lambda: self._has_translate_bar(browser),
                timeout=10.0,
                what="translate bar re-opens on second ShowBar",
            )
            browser.call("translate.action", tab=tab, action="translate")
            st = self._wait_state(browser, tab, lambda s: s["state"] == "needs_download", what="needs_download prompt")
            assert int(st["download_bytes"]) == exp_comp and int(st["disk_bytes"]) == exp_uncomp, st
            assert cdn.model_requests() == [], "Model fetched before confirm_download"

            browser.call("translate.action", tab=tab, action="confirm_download")
            self._wait_state(browser, tab, lambda s: s["state"] == "translated", what="translated after download")
            assert self._has_translate_icon(browser, window), "Translate icon stays visible while translated"
            cdn.assert_clean_headers()

            listed = browser.call("translate.models", window=window, action="list")["models"]
            assert any(m["pair"] == "fren" for m in listed), listed

            # Always translate French persists across browser restart.
            browser.call("translate.action", tab=tab, action="set_always_lang", enabled=True)
            browser.quit()
            browser.relaunch()
            window = wait_until(
                lambda: (ws := browser.call("window.list")) and ws[0]["id"],
                timeout=15.0,
                what="window after restart",
            )
            tab2 = self._open_page(browser, window, pages.url("/fr/rich"))
            self._wait_state(
                browser,
                tab2,
                lambda s: s["state"] == "translated" and s["always_translate_lang"],
                what="auto-translated via Always rule after restart",
            )

            # Never translate this site persists across restart (blocks fixture.test, allows alt.test).
            browser.call("translate.action", tab=tab2, action="set_always_lang", enabled=False)
            browser.call("translate.action", tab=tab2, action="set_never_site", enabled=True)
            assert browser.call("translate.action", tab=tab2, action="show_original")["state"] == "offered"
            browser.call("translate.action", tab=tab2, action="dismiss")
            wait_until(
                lambda: not self._has_translate_icon(browser, window),
                timeout=10.0,
                what="icon hidden after never-site and dismiss",
            )
            browser.quit()
            browser.relaunch()
            window = wait_until(
                lambda: (ws := browser.call("window.list")) and ws[0]["id"],
                timeout=15.0,
                what="window after second restart",
            )
            blocked_tab = self._open_page(browser, window, pages.url("/fr/rich", host="fixture.test"))
            time.sleep(2.0)
            st_blocked = browser.call("translate.state", tab=blocked_tab)
            assert st_blocked["state"] == "none", st_blocked
            assert not self._has_translate_icon(browser, window), "Icon must stay hidden on never-site"
            assert self._translate_bar_gone(browser), "Bar must stay hidden on never-site"

            allowed_tab = self._open_page(browser, window, pages.url("/fr/rich", host="alt.test"))
            self._wait_state(browser, allowed_tab, lambda s: s["state"] == "offered", what="offered on alt.test")

            # Never translate language persists across restart.
            browser.call("translate.action", tab=allowed_tab, action="set_never_site", enabled=False)
            browser.call("translate.action", tab=allowed_tab, action="set_never_lang", enabled=True)
            browser.quit()
            browser.relaunch()
            window = wait_until(
                lambda: (ws := browser.call("window.list")) and ws[0]["id"],
                timeout=15.0,
                what="window after third restart",
            )
            never_lang_tab = self._open_page(browser, window, pages.url("/fr/rich", host="alt.test"))
            time.sleep(2.0)
            st_never_lang = browser.call("translate.state", tab=never_lang_tab)
            assert st_never_lang["state"] == "none", st_never_lang
            assert not self._has_translate_icon(browser, window), "Icon must stay hidden on never-lang"
            assert self._translate_bar_gone(browser), "Bar must stay hidden on never-lang"

            # Model removal deletes pair from store and disk.
            removed = browser.call("translate.models", window=window, action="remove", pair="fren")
            assert removed["removed"] is True, removed
            listed_after = browser.call("translate.models", window=window, action="list")["models"]
            assert not any(m["pair"] == "fren" for m in listed_after), listed_after
            assert not (browser.profile_dir / "Default" / "Translations" / "models" / "fren").exists()

    # 5. PLAN.md §5.5: Zero-network proof
    def check_zero_network(self) -> None:
        with self.session("zero_network") as (browser, pages, window, cdn, proxy):
            warm = self._open_page(browser, window, pages.url("/fr/rich"))
            self._wait_state(browser, warm, lambda s: s["detected_lang"] == "fr", what="warm detection")
            self._translate_tab_with_download(browser, warm)
            cdn.assert_clean_headers()

            # Reset logs and verify zero network during detection, translation, and revert.
            cdn.clear_requests()
            proxy.hosts.clear()

            tab = self._open_page(browser, window, pages.url("/fr/rich", host="alt.test"))
            self._wait_state(browser, tab, lambda s: s["detected_lang"] == "fr", what="offline detection")
            browser.call("translate.action", tab=tab, action="show_bar")
            self._wait_state(browser, tab, lambda s: s["can_translate"], what="offline plan")
            browser.call("translate.action", tab=tab, action="translate")
            self._wait_state(browser, tab, lambda s: s["state"] == "translated", what="offline translate")
            browser.call("translate.action", tab=tab, action="show_original")
            self._wait_state(browser, tab, lambda s: s["state"] == "offered", what="offline revert")

            assert cdn.snapshot_requests() == [], f"Unexpected CDN traffic after install: {cdn.snapshot_requests()}"
            self._assert_no_external_translate_hosts(proxy)

    # 6. Damaged model file rejected with hash_mismatch
    def check_damaged_file(self) -> None:
        with self.session("damaged_file") as (browser, pages, window, cdn, _proxy):
            cdn.corrupt_file_prefix = "models/fren/"
            tab = self._open_page(browser, window, pages.url("/fr/rich"))
            self._wait_state(browser, tab, lambda s: s["detected_lang"] == "fr", what="fr detection")
            browser.call("translate.action", tab=tab, action="show_bar")
            self._wait_state(browser, tab, lambda s: s["can_translate"], what="manifest loaded")
            browser.call("translate.action", tab=tab, action="translate")
            self._wait_state(browser, tab, lambda s: s["state"] == "needs_download", what="download prompt")
            browser.call("translate.action", tab=tab, action="confirm_download")

            failed = self._wait_state(browser, tab, lambda s: s["state"] == "failed", what="hash_mismatch failure")
            assert failed["error_code"] == "hash_mismatch", failed
            models = browser.call("translate.models", window=window, action="list")["models"]
            assert models == [], f"Corrupt model must not be installed: {models}"
            assert not (browser.profile_dir / "Default" / "Translations" / "models" / "fren").exists()

    # 7. Wrong manifest signature rejected with signature_invalid
    def check_wrong_signature(self) -> None:
        with self.session("wrong_signature") as (browser, pages, window, cdn, _proxy):
            cdn.corrupt_signature = True
            tab = self._open_page(browser, window, pages.url("/fr/rich"))
            self._wait_state(browser, tab, lambda s: s["detected_lang"] == "fr", what="fr detection")
            browser.call("translate.action", tab=tab, action="show_bar")
            st = self._wait_state(
                browser,
                tab,
                lambda s: s["state"] == "failed" or bool(s["last_manifest_error"]),
                what="signature_invalid rejection",
            )
            assert st["error_code"] == "signature_invalid" or "signature" in st["last_manifest_error"].lower(), st
            assert int(st["manifest_serial"]) == 0, st
            assert cdn.model_requests() == [], f"Downloaded models despite invalid signature: {cdn.model_requests()}"

    # 8. Older manifest serial rejected while cached valid list stays active
    def check_old_list(self) -> None:
        with self.session("old_list", initial_serial=2) as (browser, pages, window, cdn, _proxy):
            tab = self._open_page(browser, window, pages.url("/fr/rich"))
            self._wait_state(browser, tab, lambda s: s["detected_lang"] == "fr", what="fr detection")
            browser.call("translate.action", tab=tab, action="show_bar")
            st = self._wait_state(
                browser,
                tab,
                lambda s: int(s["manifest_serial"]) == 2 and s["can_translate"],
                what="serial 2 cached",
            )
            assert int(st["manifest_serial"]) == 2, st
            translations_dir = browser.profile_dir / "Default" / "Translations"
            meta_path = translations_dir / "manifest_meta.json"
            wait_until(meta_path.is_file, timeout=10.0, what="serial 2 saved to disk")

            # Restart with manifest_meta.json aged > 7 days and serve a signed older manifest (serial=1).
            browser.quit()
            ten_days_ago_s = time.time() - 10 * 86400
            meta_path.write_text(
                json.dumps({"fetched_at_ms": int(ten_days_ago_s * 1000)}),
                encoding="utf-8",
            )
            manifest_path = translations_dir / "manifest.json"
            if manifest_path.is_file():
                os.utime(manifest_path, (ten_days_ago_s, ten_days_ago_s))
            cdn.set_manifest_serial(1)
            cdn.clear_requests()

            browser.relaunch()
            window = wait_until(
                lambda: (ws := browser.call("window.list")) and ws[0]["id"],
                timeout=15.0,
                what="window after relaunch in old_list",
            )

            # User-initiated bar open triggers background refresh; serial=1 must be rejected,
            # while serial=2 remains valid and usable.
            tab2 = self._open_page(browser, window, pages.url("/fr/rich", host="alt.test"))
            self._wait_state(browser, tab2, lambda s: s["detected_lang"] == "fr", what="tab2 detection")
            browser.call("translate.action", tab=tab2, action="show_bar")
            wait_until(
                lambda: any(r["path"] == "/manifest.json" for r in cdn.snapshot_requests()),
                timeout=15.0,
                what="stale manifest refresh fetch",
            )
            st2 = self._wait_state(
                browser,
                tab2,
                lambda s: "older" in s["last_manifest_error"].lower(),
                what="old serial rejected",
            )
            assert int(st2["manifest_serial"]) == 2, st2
            assert st2["can_translate"] is True, st2

    # 9. Engine crash: single auto-retry succeeds; double crash fails with engine_crashed; next request recovers
    def check_engine_crash(self) -> None:
        with self.session("engine_crash", devtools=True) as (browser, pages, window, _cdn, _proxy):
            warm = self._open_page(browser, window, pages.url("/fr/rich"))
            self._wait_state(browser, warm, lambda s: s["detected_lang"] == "fr", what="warm detection")
            self._translate_tab_with_download(browser, warm)

            # Single crash mid-translation -> automatic retry finishes cleanly.
            tab1 = self._open_page(browser, window, pages.url("/fr/crash"))
            self._wait_state(browser, tab1, lambda s: s["detected_lang"] == "fr", what="crash tab1 detection")
            browser.call("translate.action", tab=tab1, action="show_bar")
            self._wait_state(browser, tab1, lambda s: s["can_translate"], what="crash tab1 plan")
            browser.call("translate.action", tab=tab1, action="translate")
            self._crash_engine_mid_batch(browser, window, tab1, times=1)
            self._wait_state(
                browser,
                tab1,
                lambda s: s["state"] == "translated" and s["translated_pieces"] > 1,
                what="single auto-retry recovered to translated",
                timeout=60.0,
            )

            # Double crash -> ends in engine_crashed, then fresh retry recovers.
            tab2 = self._open_page(browser, window, pages.url("/fr/crash"))
            self._wait_state(browser, tab2, lambda s: s["detected_lang"] == "fr", what="crash tab2 detection")
            browser.call("translate.action", tab=tab2, action="show_bar")
            self._wait_state(browser, tab2, lambda s: s["can_translate"], what="crash tab2 plan")
            browser.call("translate.action", tab=tab2, action="translate")

            self._crash_engine_mid_batch(browser, window, tab2, times=2)
            failed = self._wait_state(
                browser,
                tab2,
                lambda s: s["state"] == "failed",
                what="double crash ends in failed",
                timeout=30.0,
            )
            assert failed["error_code"] == "engine_crashed", failed

            browser.call("translate.action", tab=tab2, action="retry")
            self._wait_state(
                browser,
                tab2,
                lambda s: s["state"] == "translated",
                what="fresh request succeeds after engine_crashed",
                timeout=60.0,
            )

    # 10. Two tabs translated concurrently without cross-talk
    def check_two_tabs(self) -> None:
        with self.session("two_tabs") as (browser, pages, window, _cdn, _proxy):
            # Pre-download both fren and deen so both concurrent tabs run the engine together.
            fr_warm = self._open_page(browser, window, pages.url("/fr/rich"))
            self._wait_state(browser, fr_warm, lambda s: s["detected_lang"] == "fr", what="fr warm")
            self._translate_tab_with_download(browser, fr_warm)

            de_warm = self._open_page(browser, window, pages.url("/de/rich"))
            self._wait_state(browser, de_warm, lambda s: s["detected_lang"] == "de", what="de warm")
            self._translate_tab_with_download(browser, de_warm)

            tab_fr = self._open_page(browser, window, pages.url("/fr/rich", host="alt.test"))
            tab_de = self._open_page(browser, window, pages.url("/de/rich", host="alt.test"))
            self._wait_state(browser, tab_fr, lambda s: s["detected_lang"] == "fr", what="tab_fr fr")
            self._wait_state(browser, tab_de, lambda s: s["detected_lang"] == "de", what="tab_de de")
            # Page text is translated once it is near the visible area, so a hidden
            # tab waits. Side by side, both pages need the engine at the same time.
            browser.call("split.create", tabs=[tab_fr, tab_de], layout="vsep")
            browser.call("translate.action", tab=tab_fr, action="show_bar")
            browser.call("translate.action", tab=tab_de, action="show_bar")
            self._wait_state(browser, tab_fr, lambda s: s["can_translate"], what="tab_fr plan")
            self._wait_state(browser, tab_de, lambda s: s["can_translate"], what="tab_de plan")

            browser.call("translate.action", tab=tab_fr, action="translate")
            browser.call("translate.action", tab=tab_de, action="translate")

            self._wait_state(browser, tab_fr, lambda s: s["state"] == "translated", what="tab_fr translated")
            self._wait_state(browser, tab_de, lambda s: s["state"] == "translated", what="tab_de translated")

            fr_text, de_text = (self._translated_headline(browser, tab) for tab in (tab_fr, tab_de))
            assert "library" in fr_text and "museum" not in fr_text, fr_text
            assert "museum" in de_text and "library" not in de_text, de_text

    # 11. Private window: no persisted rules, private-<uuid> cleanup on close + crash leftover cleanup
    def check_private_window(self) -> None:
        leftover_name = "private-leftover-crash-marker"

        def seed_leftover(profile_dir: Path) -> None:
            leftover = profile_dir / "Default" / "Translations" / leftover_name
            leftover.mkdir(parents=True, exist_ok=True)
            (leftover / "stale.bin").write_bytes(b"leftover")

        with self.session("private_window", pre_launch_setup=seed_leftover) as (
            browser,
            pages,
            window,
            _cdn,
            _proxy,
        ):
            translations_dir = browser.profile_dir / "Default" / "Translations"
            # Opening translation on a regular tab constructs the regular store, which deletes leftover private-* dirs.
            reg_tab = self._open_page(browser, window, pages.url("/fr/rich"))
            self._wait_state(browser, reg_tab, lambda s: s["detected_lang"] == "fr", what="reg fr detection")
            browser.call("translate.action", tab=reg_tab, action="show_bar")
            wait_until(
                lambda: not (translations_dir / leftover_name).exists(),
                timeout=15.0,
                what="crashed leftover private-* folder deleted on regular store startup",
            )

            # Open Private window.
            before_windows = {row["id"] for row in browser.call("window.list")}
            browser.call("command.run", window=window, action="key_privatebrowsing")
            private_win = wait_until(
                lambda: {row["id"] for row in browser.call("window.list")} - before_windows,
                timeout=10.0,
                what="Private window opened",
            ).pop()

            priv_tab = self._open_page(browser, private_win, pages.url("/fr/rich"))
            self._wait_state(browser, priv_tab, lambda s: s["detected_lang"] == "fr", what="Private fr detection")
            self._translate_tab_with_download(browser, priv_tab)

            # Always/Never setters must be strict no-ops in Private windows.
            browser.call("translate.action", tab=priv_tab, action="set_always_lang", enabled=True)
            browser.call("translate.action", tab=priv_tab, action="set_never_lang", enabled=True)
            browser.call("translate.action", tab=priv_tab, action="set_never_site", enabled=True)
            st_priv = browser.call("translate.state", tab=priv_tab)
            assert st_priv["is_private_window"] is True, st_priv
            assert not st_priv["always_translate_lang"], st_priv
            assert not st_priv["never_translate_lang"], st_priv
            assert not st_priv["never_translate_site"], st_priv

            # Private download must live under Translations/private-*, never regular Translations/models/fren.
            assert not (translations_dir / "models" / "fren").exists()
            priv_dirs = list(translations_dir.glob("private-*"))
            assert priv_dirs, f"Expected private-<uuid> dir under {translations_dir}"

            # Closing Private window deletes its private-* folder and leaves no rules in regular window.
            browser.call("window.close", window=private_win)
            wait_until(
                lambda: not list(translations_dir.glob("private-*")),
                timeout=15.0,
                what="Private window private-* folder removed after close",
            )
            st_reg = browser.call("translate.state", tab=reg_tab)
            assert not st_reg["always_translate_lang"], st_reg
            assert not st_reg["never_translate_lang"], st_reg
            assert not st_reg["never_translate_site"], st_reg

    # 12. No server address => feature hidden, no icon/bar, no menu entry, zero requests
    def check_no_server_address(self) -> None:
        with self.session("no_server_address", with_cdn=False, devtools=True) as (browser, pages, window, _cdn, proxy):
            proxy.hosts.clear()
            tab = self._open_page(browser, window, pages.url("/fr/rich"))
            time.sleep(2.0)

            st = browser.call("translate.state", tab=tab)
            assert st["available"] is False, st
            assert st["command_enabled"] is False, st
            assert st["bar_open"] is False, st
            assert st["state"] == "none", st
            assert not self._has_translate_icon(browser, window), "Icon must not exist without server address"
            assert self._translate_bar_gone(browser), "Bar must not exist without server address"

            # Attempting to open the bar stays a no-op.
            st_after = browser.call("translate.action", tab=tab, action="show_bar")
            assert st_after["bar_open"] is False and st_after["state"] == "none", st_after
            assert not self._has_translate_icon(browser, window), "Icon must stay absent after show_bar"
            assert self._translate_bar_gone(browser), "Bar must stay absent after show_bar"

            # On macOS, the menu bar Translate entry must not be enabled/invocable.
            if sys.platform == "darwin":
                try:
                    browser.call("ui.menu_bar", window=window, item="translate")
                except ProtocolError as err:
                    assert err.code in ("not_visible", "rejected"), err
                else:
                    raise AssertionError("Expected menu bar translate item to be hidden/disabled")

            self._assert_no_external_translate_hosts(proxy)

    # 13. Stop (Show original) during an active batch
    def check_stop_during_batch(self) -> None:
        with self.session("stop_during_batch") as (browser, pages, window, _cdn, _proxy):
            warm = self._open_page(browser, window, pages.url("/fr/rich"))
            self._wait_state(browser, warm, lambda s: s["detected_lang"] == "fr", what="warm fr")
            self._translate_tab_with_download(browser, warm)

            tab = self._open_page(browser, window, pages.url("/fr/crash"))
            self._wait_state(browser, tab, lambda s: s["detected_lang"] == "fr", what="crash page fr")
            before_first = self._eval(browser, tab, "document.querySelector('.piece').textContent")
            browser.call("translate.action", tab=tab, action="show_bar")
            self._wait_state(browser, tab, lambda s: s["can_translate"], what="plan ready")
            browser.call("translate.action", tab=tab, action="translate")
            self._wait_state(browser, tab, lambda s: s["state"] == "translating", what="translating active")

            browser.call("translate.action", tab=tab, action="show_original")
            self._wait_state(browser, tab, lambda s: s["state"] == "offered", what="stopped to offered")
            after_first = self._eval(browser, tab, "document.querySelector('.piece').textContent")
            assert after_first == before_first, (before_first, after_first)

    # 14. Tab closed during an active batch (exercises cancel reentrancy + WebContentsDestroyed)
    def check_tab_close_during_batch(self) -> None:
        with self.session("tab_close_during_batch") as (browser, pages, window, _cdn, _proxy):
            warm = self._open_page(browser, window, pages.url("/fr/rich"))
            self._wait_state(browser, warm, lambda s: s["detected_lang"] == "fr", what="warm fr")
            self._translate_tab_with_download(browser, warm)

            tab = self._open_page(browser, window, pages.url("/fr/crash"))
            self._wait_state(browser, tab, lambda s: s["detected_lang"] == "fr", what="crash page fr")
            browser.call("translate.action", tab=tab, action="show_bar")
            self._wait_state(browser, tab, lambda s: s["can_translate"], what="plan ready")
            browser.call("translate.action", tab=tab, action="translate")
            self._wait_state(browser, tab, lambda s: s["state"] == "translating", what="translating active")

            browser.call("tab.close", tab=tab)
            # Browser must stay alive and translate a new tab cleanly.
            next_tab = self._open_page(browser, window, pages.url("/fr/rich", host="alt.test"))
            self._wait_state(browser, next_tab, lambda s: s["detected_lang"] == "fr", what="next tab fr")
            self._translate_tab_with_download(browser, next_tab)

    # 15. Tab closed during an active model download
    def check_tab_close_during_download(self) -> None:
        with self.session("tab_close_during_download") as (browser, pages, window, cdn, _proxy):
            cdn.slow_model_chunk_delay_s = 0.08
            tab = self._open_page(browser, window, pages.url("/fr/rich"))
            self._wait_state(browser, tab, lambda s: s["detected_lang"] == "fr", what="fr detection")
            browser.call("translate.action", tab=tab, action="show_bar")
            self._wait_state(browser, tab, lambda s: s["can_translate"], what="plan loaded")
            browser.call("translate.action", tab=tab, action="translate")
            self._wait_state(browser, tab, lambda s: s["state"] == "needs_download", what="needs download")
            browser.call("translate.action", tab=tab, action="confirm_download")
            self._wait_state(browser, tab, lambda s: s["state"] == "downloading", what="download active")

            browser.call("tab.close", tab=tab)
            cdn.slow_model_chunk_delay_s = 0.0
            # Browser must stay alive and complete a subsequent download + translation.
            next_tab = self._open_page(browser, window, pages.url("/fr/rich", host="alt.test"))
            self._wait_state(browser, next_tab, lambda s: s["detected_lang"] == "fr", what="next tab fr")
            self._translate_tab_with_download(browser, next_tab)

    # 16. Private window closed right after translation (within 60s idle window)
    def check_private_close_after_translate(self) -> None:
        with self.session("private_close_after_translate") as (browser, pages, window, _cdn, _proxy):
            before = {row["id"] for row in browser.call("window.list")}
            browser.call("command.run", window=window, action="key_privatebrowsing")
            private_win = wait_until(
                lambda: {row["id"] for row in browser.call("window.list")} - before,
                timeout=10.0,
                what="Private window opened",
            ).pop()

            priv_tab = self._open_page(browser, private_win, pages.url("/fr/rich"))
            self._wait_state(browser, priv_tab, lambda s: s["detected_lang"] == "fr", what="Private fr")
            self._translate_tab_with_download(browser, priv_tab)

            # Close immediately while engine WebContents is still live (well before 60s idle teardown).
            browser.call("window.close", window=private_win)
            translations_dir = browser.profile_dir / "Default" / "Translations"
            wait_until(
                lambda: not list(translations_dir.glob("private-*")),
                timeout=15.0,
                what="private-* folder removed on immediate Private close",
            )
            # Browser must remain alive and healthy.
            reg_tab = self._open_page(browser, window, pages.url("/fr/rich", host="alt.test"))
            self._wait_state(browser, reg_tab, lambda s: s["detected_lang"] == "fr", what="reg tab alive")

    # 17. Browser quit right after translation (within 60s idle window -> clean exit code 0)
    def check_quit_after_translate(self) -> None:
        with self.session("quit_after_translate") as (browser, pages, window, _cdn, _proxy):
            tab = self._open_page(browser, window, pages.url("/fr/rich"))
            self._wait_state(browser, tab, lambda s: s["detected_lang"] == "fr", what="fr detection")
            self._translate_tab_with_download(browser, tab)
            # Quit immediately while engine WebContents is still alive; checked_quit asserts returncode == 0.
            browser.quit()

    # 18. Retry and language change after a failure revert first and leave "translating"
    def check_retry_after_failure(self) -> None:
        with self.session("retry_after_failure", devtools=True) as (browser, pages, window, _cdn, _proxy):
            warm = self._open_page(browser, window, pages.url("/fr/rich"))
            self._wait_state(browser, warm, lambda s: s["detected_lang"] == "fr", what="warm fr")
            self._translate_tab_with_download(browser, warm)

            tab = self._open_page(browser, window, pages.url("/fr/crash"))
            self._wait_state(browser, tab, lambda s: s["detected_lang"] == "fr", what="crash page fr")
            before_html = self._eval(browser, tab, "document.getElementById('long-article').outerHTML")
            browser.call("translate.action", tab=tab, action="show_bar")
            self._wait_state(browser, tab, lambda s: s["can_translate"], what="plan ready")
            browser.call("translate.action", tab=tab, action="translate")

            self._crash_engine_mid_batch(browser, window, tab, times=2)
            failed = self._wait_state(browser, tab, lambda s: s["state"] == "failed", what="failed state")
            assert failed["error_code"] == "engine_crashed", failed

            # Retry must revert any partial DOM and complete cleanly.
            st_retry = browser.call("translate.action", tab=tab, action="retry")
            assert st_retry["state"] != "failed", st_retry
            self._wait_state(browser, tab, lambda s: s["state"] == "translated", what="recovered after retry", timeout=60.0)

            # Revert and verify exact original HTML survived retry's pre-revert.
            browser.call("translate.action", tab=tab, action="show_original")
            self._wait_state(browser, tab, lambda s: s["state"] == "offered", what="reverted after retry")
            assert self._eval(browser, tab, "document.getElementById('long-article').outerHTML") == before_html

    # 19. Back from BFCache keeps translated state and Show original restores exact DOM
    def check_back_after_translation(self) -> None:
        with self.session("back_after_translation") as (browser, pages, window, _cdn, _proxy):
            fr_url = pages.url("/fr/rich")
            en_url = pages.url("/en/plain")
            tab = self._open_page(browser, window, fr_url)
            self._wait_state(browser, tab, lambda s: s["detected_lang"] == "fr", what="fr detection")
            before_html = self._eval(browser, tab, "document.getElementById('article').outerHTML")

            self._translate_tab_with_download(browser, tab)
            translated_lead = self._eval(browser, tab, "document.getElementById('lead').innerText")

            # Navigate forward to another page (BFCache preserves /fr/rich), then navigate Back.
            browser.call("tab.navigate", tab=tab, url=en_url)
            browser.wait_for_load(tab, expected_url=en_url)
            self._eval(browser, tab, "history.back(); true")
            browser.wait_for_load(tab, expected_url=fr_url)

            # Restored BFCache page is still translated and the bar reflects translated state.
            st_back = self._wait_state(
                browser,
                tab,
                lambda s: s["state"] == "translated",
                what="translated state restored from BFCache",
            )
            assert st_back["state"] == "translated", st_back
            assert self._eval(browser, tab, "document.getElementById('lead').innerText") == translated_lead

            # Show original restores exact original DOM byte-for-byte.
            browser.call("translate.action", tab=tab, action="show_original")
            self._wait_state(browser, tab, lambda s: s["state"] == "offered", what="reverted after BFCache Back")
            assert self._eval(browser, tab, "document.getElementById('article').outerHTML") == before_html

    # 20. No server request before the bar opens (verified via Chromium NetLog in normal + Private windows)
    def check_no_request_before_bar(self) -> None:
        netlog_dir = Path(tempfile.mkdtemp(prefix="open-translate-netlog-"))
        netlog_path = netlog_dir / "netlog.json"
        try:
            with self.session(
                "no_request_before_bar",
                extra_switches=[f"--log-net-log={netlog_path}"],
            ) as (browser, pages, window, cdn, proxy):
                cdn_port = cdn.port
                # Normal window: load French page, wait for CLD3 offer, do NOT open bar.
                reg_tab = self._open_page(browser, window, pages.url("/fr/rich"))
                st_reg = self._wait_state(
                    browser,
                    reg_tab,
                    lambda s: s["detected_lang"] == "fr" and s["state"] == "offered",
                    what="normal window offered without opening bar",
                )
                assert st_reg["bar_open"] is False, st_reg

                # Private window: load French page, wait for CLD3 offer, do NOT open bar.
                before = {row["id"] for row in browser.call("window.list")}
                browser.call("command.run", window=window, action="key_privatebrowsing")
                private_win = wait_until(
                    lambda: {row["id"] for row in browser.call("window.list")} - before,
                    timeout=10.0,
                    what="Private window opened",
                ).pop()
                priv_tab = self._open_page(browser, private_win, pages.url("/fr/rich", host="alt.test"))
                st_priv = self._wait_state(
                    browser,
                    priv_tab,
                    lambda s: s["detected_lang"] == "fr" and s["state"] == "offered",
                    what="Private window offered without opening bar",
                )
                assert st_priv["is_private_window"] is True and st_priv["bar_open"] is False, st_priv

                time.sleep(1.5)
                assert cdn.snapshot_requests() == [], (
                    f"Server contacted before bar opened: {cdn.snapshot_requests()}"
                )
                self._assert_no_external_translate_hosts(proxy)
                browser.quit()

            assert netlog_path.is_file(), f"Missing Chromium NetLog at {netlog_path}"
            # The header repeats the command line, and with it the model address.
            # Only the events are network activity.
            events = json.loads(netlog_path.read_text(encoding="utf-8"))["events"]
            page_address = pages.url("/fr/rich")
            assert any(page_address in json.dumps(event) for event in events), "NetLog missed the page itself"
            for address in (f"127.0.0.1:{cdn_port}", *GOOGLE_TRANSLATE_HOSTS):
                hits = [event for event in events if address in json.dumps(event)]
                assert not hits, f"Request to {address} before the bar opened: {hits[:3]}"
        finally:
            shutil.rmtree(netlog_dir, ignore_errors=True)

    # 14. Tab switch hides only the view; download/translation continue and bar returns on tab return
    def check_tab_switch_preserves_bar(self) -> None:
        with self.session("tab_switch_preserves_bar", devtools=True) as (browser, pages, window, cdn, _proxy):
            other_tab = self._open_page(browser, window, pages.url("/en/plain"))
            fr_tab = self._open_page(browser, window, pages.url("/fr/rich"))
            self._wait_state(browser, fr_tab, lambda s: s["detected_lang"] == "fr", what="fr detection")

            browser.call("translate.action", tab=fr_tab, action="show_bar")
            self._wait_state(
                browser, fr_tab, lambda s: s["bar_open"] and s["can_translate"], what="bar open with plan"
            )
            wait_until(
                lambda: self._has_translate_bar(browser),
                timeout=10.0,
                what="translate bar overlay mounted on French tab",
            )

            # Trigger download/translation and immediately switch away to the other tab.
            browser.call("translate.action", tab=fr_tab, action="translate")
            st = self._wait_state(
                browser,
                fr_tab,
                lambda s: s["state"] in ("needs_download", "downloading", "translating", "translated"),
                what="download prompt or translation start",
            )
            if st["state"] == "needs_download":
                browser.call("translate.action", tab=fr_tab, action="confirm_download")

            browser.call("tab.activate", window=window, tab=other_tab)
            wait_until(
                lambda: self._translate_bar_gone(browser),
                timeout=10.0,
                what="translate bar view removed while French tab is hidden",
            )

            # Background download and translation must finish without being cancelled.
            done = self._wait_state(
                browser,
                fr_tab,
                lambda s: s["state"] == "translated",
                what="background download and translation finish while hidden",
                timeout=60.0,
            )
            assert done["bar_open"] is True, f"Tab switch cleared bar_open: {done}"
            cdn.assert_clean_headers()

            # Switching back restores the translate bar overlay with its live state.
            browser.call("tab.activate", window=window, tab=fr_tab)
            wait_until(
                lambda: self._has_translate_bar(browser),
                timeout=10.0,
                what="translate bar restored when returning to French tab",
            )
            assert "library" in self._translated_headline(browser, fr_tab)


def main() -> int:
    flows = {
        k.removeprefix("check_"): fn
        for k, fn in vars(TranslateFlows).items()
        if k.startswith("check_")
    }
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--models-dir", type=Path, default=None)
    parser.add_argument("--out-dir", type=Path, default=Path(".re/translate-flows"))
    parser.add_argument("flows", nargs="*", help=", ".join(flows))
    args = parser.parse_args()

    selected = args.flows or list(flows)
    needs_models = any(name != "no_server_address" for name in selected)
    models_dir = resolve_models_dir(args.models_dir) if needs_models else REPO_ROOT
    args.out_dir.mkdir(parents=True, exist_ok=True)

    runner = TranslateFlows(args.open_binary, models_dir, args.out_dir)
    failed = False
    for name in selected:
        if name not in flows:
            print(f"Unknown flow: {name} (available: {', '.join(flows)})", file=sys.stderr)
            return 2
        try:
            flows[name](runner)
            print(name, "PASS", flush=True)
        except Exception:
            failed = True
            print(name, "FAIL", flush=True)
            traceback.print_exc()
    return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())
