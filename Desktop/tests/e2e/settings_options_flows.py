"""Run settings_options_flows.py --open-binary /path/to/chrome [flow ...] on a real build.

Verifies Downloads, Languages, Startup, search, and disabled-service removal
against real Chromium preferences on disk, before and after a full restart.
"""

import argparse
import json
import sys
import traceback
from pathlib import Path

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import wait_until
from scenarios.p0 import bootstrap_start
from scenarios.p1 import set_click, set_element

IS_MAC = sys.platform == "darwin"


def pref_path(data: dict, dotted: str, default=None):
    cur = data
    for part in dotted.split("."):
        if not isinstance(cur, dict) or part not in cur:
            return default
        cur = cur[part]
    return cur


class Flows:
    def __init__(self, browser: OpenBackend, fixtures: FixtureServer):
        self.browser = browser
        self.call = browser.call
        self.fixtures = fixtures
        self.window, self.space, self.root = bootstrap_start(browser, fixtures)

    def read_prefs_file(self) -> dict:
        prefs = self.browser.profile_dir / "Default" / "Preferences"
        return json.loads(prefs.read_text())

    def restart(self) -> dict:
        self.browser.quit()
        saved = self.read_prefs_file()
        self.browser.relaunch()
        self.window = self.call("window.list")[0]["id"]
        return saved

    def click(self, selector: str) -> None:
        set_click(self.browser, self.window, selector)

    def check_downloads(self) -> None:
        self.call("settings.open", pane="general")
        set_element(self.browser, "#general-download-change")
        st0 = self.call("settings.state")
        prompt0 = bool(st0["download_prompt"])
        show_done0 = bool(st0["download_show_done"])

        # Toggle "Ask where to save each file" and check real pref immediately.
        self.click("#pref-download-prompt")
        wait_until(
            lambda: bool(self.call("settings.state")["download_prompt"]) == (not prompt0),
            timeout=6,
            what="download.prompt_for_download changed",
        )

        # Toggle "Show downloads when they are done" and check real pref immediately.
        self.click("#pref-download-show-done")
        wait_until(
            lambda: bool(self.call("settings.state")["download_show_done"]) == (not show_done0),
            timeout=6,
            what="download_bubble.partial_view_enabled changed",
        )

        # Restart and confirm both real Chromium prefs persisted on disk and in Settings.
        saved = self.restart()
        assert bool(pref_path(saved, "download.prompt_for_download", False)) == (not prompt0), saved.get("download")
        assert bool(pref_path(saved, "download_bubble.partial_view_enabled", True)) == (not show_done0), saved.get("download_bubble")

        self.call("settings.open", pane="general")
        st1 = self.call("settings.state")
        assert bool(st1["download_prompt"]) == (not prompt0), st1
        assert bool(st1["download_show_done"]) == (not show_done0), st1
        assert set_element(self.browser, "#pref-download-prompt")["checked"] == (not prompt0)
        assert set_element(self.browser, "#pref-download-show-done")["checked"] == (not show_done0)
        self.call("settings.close")

    def check_languages(self) -> None:
        self.call("settings.open", pane="language")
        assert self.call("settings.rendered", selector="#languages-more-btn") is None
        set_element(self.browser, "#languages-add-btn")

        st0 = self.call("settings.state")
        spell0 = bool(st0["spellcheck_enabled"])
        trans0 = bool(st0["offer_translate"])

        # Add French via the real Add languages modal.
        self.click("#languages-add-btn")
        set_element(self.browser, "#language-add-search")
        self.click('#language-add-list input[value="fr"]')
        self.click("#language-add-confirm")
        wait_until(
            lambda: "fr" in self.call("settings.state")["accept_languages"].split(","),
            timeout=6,
            what="fr added to intl.accept_languages",
        )
        added_order = self.call("settings.state")["accept_languages"].split(",")
        fr_idx = added_order.index("fr")
        assert fr_idx > 0, added_order

        # Move French up and verify real accept_languages order changes immediately.
        self.click('.language-row[data-lang-code="fr"] .lang-move-up')
        wait_until(
            lambda: self.call("settings.state")["accept_languages"].split(",").index("fr") == fr_idx - 1,
            timeout=6,
            what="fr moved up in accept_languages",
        )
        moved_up_order = self.call("settings.state")["accept_languages"].split(",")

        # Move French back down and verify order restores.
        self.click('.language-row[data-lang-code="fr"] .lang-move-down')
        wait_until(
            lambda: self.call("settings.state")["accept_languages"].split(",").index("fr") == fr_idx,
            timeout=6,
            what="fr moved down in accept_languages",
        )

        # Spell check: on macOS only master toggle is shown; on Linux/Windows per-language toggles work.
        if IS_MAC:
            assert self.call("settings.rendered", selector="#spellcheck-languages-section") is None
            assert "macOS" in set_element(self.browser, "#row-spellcheck-enabled .row-desc")["text"]
        else:
            if not spell0:
                self.click("#pref-spellcheck-enabled")
                wait_until(lambda: bool(self.call("settings.state")["spellcheck_enabled"]), timeout=6, what="spellcheck enabled")
            fr_sc_sel = '.spellcheck-lang-row[data-spellcheck-code="fr"] .spellcheck-lang-toggle'
            fr_sc_before = "fr" in self.call("settings.state")["spellcheck_dictionaries"]
            self.click(fr_sc_sel)
            wait_until(
                lambda: ("fr" in self.call("settings.state")["spellcheck_dictionaries"]) == (not fr_sc_before),
                timeout=6,
                what="fr toggled in spellcheck.dictionaries",
            )

        # Toggle master spell check and translation prefs.
        target_spell = not bool(self.call("settings.state")["spellcheck_enabled"])
        self.click("#pref-spellcheck-enabled")
        wait_until(
            lambda: bool(self.call("settings.state")["spellcheck_enabled"]) == target_spell,
            timeout=6,
            what="browser.enable_spellchecking toggled",
        )
        self.click("#pref-offer-translate")
        wait_until(
            lambda: bool(self.call("settings.state")["offer_translate"]) == (not trans0),
            timeout=6,
            what="translate.enabled toggled",
        )

        # Move French up once more before restart so order persistence is also checked across restart.
        self.click('.language-row[data-lang-code="fr"] .lang-move-up')
        wait_until(
            lambda: self.call("settings.state")["accept_languages"].split(",") == moved_up_order,
            timeout=6,
            what="fr moved up before restart",
        )

        saved = self.restart()
        assert pref_path(saved, "intl.accept_languages", "").split(",") == moved_up_order, saved.get("intl")
        assert bool(pref_path(saved, "browser.enable_spellchecking", True)) == target_spell, saved.get("browser")
        assert bool(pref_path(saved, "translate.enabled", True)) == (not trans0), saved.get("translate")

        # After restart, verify Settings reflects all saved prefs, then remove French and verify pref updates.
        self.call("settings.open", pane="language")
        st1 = self.call("settings.state")
        assert st1["accept_languages"].split(",") == moved_up_order, st1
        assert bool(st1["spellcheck_enabled"]) == target_spell, st1
        assert bool(st1["offer_translate"]) == (not trans0), st1
        self.click('.language-row[data-lang-code="fr"] .lang-remove')
        wait_until(
            lambda: "fr" not in self.call("settings.state")["accept_languages"].split(","),
            timeout=6,
            what="fr removed from accept_languages",
        )
        self.call("settings.close")

    def check_startup(self) -> None:
        # Seed existing stored startup prefs before launching to prove existing choices are preserved.
        self.browser.quit()
        prefs_file = self.browser.profile_dir / "Default" / "Preferences"
        data = json.loads(prefs_file.read_text())
        data.setdefault("session", {})["restore_on_startup"] = 1
        data.setdefault("open", {}).setdefault("spaces", {})["continue_where_left_off"] = True
        prefs_file.write_text(json.dumps(data))
        self.browser.relaunch()
        self.window = self.call("window.list")[0]["id"]

        self.call("settings.open", pane="general")
        st0 = self.call("settings.state")
        assert st0["restore_on_startup"] == 1, st0
        assert st0["continue_where_left_off"] is True, st0
        assert set_element(self.browser, "#pref-restore-session")["checked"] is True
        assert set_element(self.browser, "#pref-continue-left-off")["checked"] is True

        # Toggle both startup controls and verify real prefs before and after restart.
        self.click("#pref-continue-left-off")
        wait_until(lambda: self.call("settings.state")["continue_where_left_off"] is False,
                   timeout=6, what="continue_where_left_off false")
        self.click("#pref-restore-session")
        wait_until(lambda: self.call("settings.state")["restore_on_startup"] == 5,
                   timeout=6, what="restore_on_startup set to new tab (5)")

        saved = self.restart()
        assert pref_path(saved, "session.restore_on_startup") == 5, saved.get("session")
        assert pref_path(saved, "open.spaces.continue_where_left_off") is False, saved.get("open")

        self.call("settings.open", pane="general")
        st1 = self.call("settings.state")
        assert st1["restore_on_startup"] == 5, st1
        assert st1["continue_where_left_off"] is False, st1
        self.call("settings.close")

    def check_search_and_disabled_services(self) -> None:
        # Open Settings search finds the new Downloads and Languages rows.
        self.call("settings.open", pane="general")
        for query, selector in (
            ("when they are done", "#row-download-show-done"),
            ("where to save", "#row-download-prompt"),
            ("preferred languages", "#row-preferred-languages"),
            ("offer to translate", "#row-offer-translate"),
        ):
            self.call("settings.filter", query=query)
            set_element(self.browser, selector)
        self.call("settings.filter", query="")
        self.call("settings.close")

        # Deep helper to query across nested shadow roots inside chrome://settings.
        deep_exists = """(selector) => {
          const walk = (root) => {
            if (root.querySelector(selector)) return true;
            for (const el of root.querySelectorAll('*')) {
              if (el.shadowRoot && walk(el.shadowRoot)) return true;
            }
            return false;
          };
          return walk(document);
        }"""

        checks = [
            ("chrome://settings/security", ["#safeBrowsingSection", "#passwordsLeakToggle", "#advancedProtectionProgramLink"]),
            ("chrome://settings/privacy", ["#privacyGuideLinkRow"]),
            ("chrome://settings/syncSetup", ["#urlCollectionToggle"]),
            ("chrome://settings/accessibility", ["settings-live-caption"]),
        ]
        for url, absent_selectors in checks:
            tab = self.call("tab.open", window=self.window, url=url, foreground=True)["tab"]
            self.browser.wait_for_load(tab, expected_url=url)
            wait_until(
                lambda: self.call("page.eval", target={"tab": tab},
                                  js=f"({deep_exists})('settings-main')"),
                timeout=8,
                what=f"settings-main rendered on {url}",
            )
            for sel in absent_selectors:
                present = self.call("page.eval", target={"tab": tab},
                                    js=f"({deep_exists})({json.dumps(sel)})")
                assert not present, f"Disabled service control {sel} still present on {url}"
            self.call("tab.close", tab=tab)


def main() -> int:
    flows = {key.removeprefix("check_"): fn for key, fn in vars(Flows).items() if key.startswith("check_")}
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--out-dir", type=Path, default=Path(".re/settings-options-e2e"))
    parser.add_argument("flows", nargs="*", help=", ".join(flows))
    args = parser.parse_args()
    failed = False
    for name in args.flows or flows:
        fixtures = FixtureServer()
        browser = OpenBackend(
            args.open_binary,
            extra_args=["--headless", "--screen-info={3200x2000}"],
            fixture_origin=fixtures.origin,
            log_dir=args.out_dir / name,
        )
        try:
            browser.launch()
            flows[name](Flows(browser, fixtures))
            print(name, "PASS", flush=True)
        except Exception:
            failed = True
            print(name, "FAIL", flush=True)
            traceback.print_exc()
        finally:
            browser.close()
            fixtures.close()
    return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())
