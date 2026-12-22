"""Run settings_options_flows.py --open-binary /path/to/chrome [flow ...] on a real build.

Verifies Downloads, Languages, Display language per OS, Spell check rules,
Forced language bounds, Startup, AllowFileSelectionDialogs,
search, and disabled-service removal against real Chromium preferences on disk,
before and after a full restart.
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
IS_WIN = sys.platform == "win32"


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
        self.saved_secure_prefs: dict = {}

    def read_prefs_file(self) -> dict:
        prefs = self.browser.profile_dir / "Default" / "Preferences"
        return json.loads(prefs.read_text())

    def read_secure_prefs_file(self) -> dict:
        path = self.browser.profile_dir / "Default" / "Secure Preferences"
        return json.loads(path.read_text()) if path.exists() else {}

    def read_protected_pref(self, saved: dict, dotted: str):
        # Chromium stores tracked preferences in Secure Preferences on macOS and Windows.
        source = self.saved_secure_prefs if (IS_MAC or IS_WIN) else saved
        return pref_path(source, dotted)

    def write_prefs_file(self, data: dict) -> None:
        prefs = self.browser.profile_dir / "Default" / "Preferences"
        prefs.write_text(json.dumps(data))

    def read_local_state(self) -> dict:
        path = self.browser.profile_dir / "Local State"
        return json.loads(path.read_text()) if path.exists() else {}

    def write_local_state(self, data: dict) -> None:
        path = self.browser.profile_dir / "Local State"
        path.write_text(json.dumps(data))

    def restart(self) -> dict:
        self.browser.quit()
        saved = self.read_prefs_file()
        self.saved_secure_prefs = self.read_secure_prefs_file()
        self.browser.relaunch()
        self.window = self.call("window.list")[0]["id"]
        return saved

    def click(self, selector: str) -> None:
        set_click(self.browser, self.window, selector)

    def check_downloads(self) -> None:
        self.call("settings.open", pane="general")
        set_element(self.browser, "#general-download-change")
        assert self.call("settings.rendered", selector="#row-download-show-done") is None
        st0 = self.call("settings.state")
        prompt0 = bool(st0["download_prompt"])

        self.click("#pref-download-prompt")
        wait_until(
            lambda: bool(self.call("settings.state")["download_prompt"]) == (not prompt0),
            timeout=6,
            what="download.prompt_for_download changed",
        )

        saved = self.restart()
        assert bool(pref_path(saved, "download.prompt_for_download", False)) == (not prompt0), saved.get("download")

        self.call("settings.open", pane="general")
        st1 = self.call("settings.state")
        assert bool(st1["download_prompt"]) == (not prompt0), st1
        assert set_element(self.browser, "#pref-download-prompt")["checked"] == (not prompt0)
        self.call("settings.close")

        # Item 10: AllowFileSelectionDialogs=false locks the download folder Change button.
        self.browser.quit()
        local = self.read_local_state()
        local.setdefault("select_file_dialogs", {})["allowed"] = False
        self.write_local_state(local)
        self.browser.relaunch()
        self.window = self.call("window.list")[0]["id"]

        self.call("settings.open", pane="general")
        assert set_element(self.browser, "#general-download-change")["disabled"] is True
        set_element(self.browser, "#download-dir-policy")
        self.call("settings.close")

    def check_display_language(self) -> None:
        # Item 3: editable only on Windows; read-only real language on Mac and Linux.
        self.call("settings.open", pane="language")
        if IS_WIN:
            set_element(self.browser, "#language-select")
            assert self.call("settings.rendered", selector="#language-display-value") is None
        else:
            assert self.call("settings.rendered", selector="#language-select") is None
            val = set_element(self.browser, "#language-display-value")["text"]
            assert val.strip(), val
            desc = set_element(self.browser, "#language-display-desc")["text"]
            if IS_MAC:
                assert "System Settings > General > Language & Region > Applications" in desc, desc
            else:
                assert "system" in desc.lower(), desc
        self.call("settings.close")

    def check_languages(self) -> None:
        # Item 2: Translation removed and stored translate.enabled pref untouched.
        # Item 4: unsupported language code ("en-US,aa") filtered so last supported language cannot be removed.
        # Item 5: Spell check 0-language disable & 1-language single-dictionary sync outside Mac.
        self.browser.quit()
        data = self.read_prefs_file()
        data.setdefault("intl", {})["accept_languages"] = "en-US,aa"
        data["intl"]["selected_languages"] = "en-US,aa"
        data.setdefault("translate", {})["enabled"] = False
        self.write_prefs_file(data)
        self.browser.relaunch()
        self.window = self.call("window.list")[0]["id"]

        self.call("settings.open", pane="language")
        assert self.call("settings.rendered", selector="#row-offer-translate") is None
        assert self.call("settings.rendered", selector="#languages-more-btn") is None
        assert self.call("settings.rendered", selector='.language-row[data-lang-code="aa"]') is None
        assert set_element(self.browser, '.language-row[data-lang-code="en-US"] .lang-remove')["disabled"] is True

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
            lambda: self.call("settings.state")["accept_languages"].split(",").index("fr") < fr_idx,
            timeout=6,
            what="fr moved up in accept_languages",
        )
        moved_up_order = self.call("settings.state")["accept_languages"].split(",")

        # Move French back down and verify order restores.
        self.click('.language-row[data-lang-code="fr"] .lang-move-down')
        wait_until(
            lambda: self.call("settings.state")["accept_languages"].split(",").index("fr") >= fr_idx,
            timeout=6,
            what="fr moved down in accept_languages",
        )

        # Spell check behavior per platform.
        if IS_MAC:
            assert self.call("settings.rendered", selector="#spellcheck-languages-section") is None
            assert "macOS" in set_element(self.browser, "#row-spellcheck-enabled .row-desc")["text"]
        else:
            st_sc = self.call("settings.state")
            if not st_sc["spellcheck_enabled"]:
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

        # Move French up once more before restart so order persistence is checked across restart.
        self.click('.language-row[data-lang-code="fr"] .lang-move-up')
        wait_until(
            lambda: self.call("settings.state")["accept_languages"].split(",") == moved_up_order,
            timeout=6,
            what="fr moved up before restart",
        )

        saved = self.restart()
        assert pref_path(saved, "intl.accept_languages", "").split(",") == moved_up_order, saved.get("intl")
        assert pref_path(saved, "translate.enabled") is False, "stored translate.enabled must be left untouched"

        # After restart, remove French -> leaves 1 supported language (en-US).
        self.call("settings.open", pane="language")
        assert self.call("settings.state")["accept_languages"].split(",") == moved_up_order
        self.click('.language-row[data-lang-code="fr"] .lang-remove')
        wait_until(
            lambda: "fr" not in self.call("settings.state")["accept_languages"].split(","),
            timeout=6,
            what="fr removed from accept_languages",
        )
        if not IS_MAC:
            # Rule B: 1 supported language hides per-language list and syncs dictionary with main switch.
            assert self.call("settings.rendered", selector="#spellcheck-languages-section") is None
            was_on = bool(self.call("settings.state")["spellcheck_enabled"])
            self.click("#pref-spellcheck-enabled")
            wait_until(
                lambda: bool(self.call("settings.state")["spellcheck_enabled"]) == (not was_on)
                and ("en-US" in self.call("settings.state")["spellcheck_dictionaries"]) == (not was_on),
                timeout=6,
                what="single dictionary follows main switch",
            )
            # Rule A: switch to Japanese only (0 spellcheck-supported languages) -> main toggle disables & turns off.
            self.click("#languages-add-btn")
            set_element(self.browser, "#language-add-search")
            self.click('#language-add-list input[value="ja"]')
            self.click("#language-add-confirm")
            wait_until(
                lambda: "ja" in self.call("settings.state")["accept_languages"].split(","),
                timeout=6,
                what="ja added",
            )
            self.click('.language-row[data-lang-code="en-US"] .lang-remove')
            wait_until(
                lambda: "en-US" not in self.call("settings.state")["accept_languages"].split(",")
                and self.call("settings.state")["spellcheck_enabled"] is False,
                timeout=6,
                what="0 supported spellcheck languages turns off spellcheck",
            )
            assert set_element(self.browser, "#pref-spellcheck-enabled")["disabled"] is True
        self.call("settings.close")

    def check_forced_languages(self) -> None:
        # Item 8: forced languages cannot move; non-forced bounds exclude forced items.
        self.browser.quit()
        data = self.read_prefs_file()
        data.setdefault("intl", {})["forced_languages"] = ["en-US"]
        data["intl"]["accept_languages"] = "en-US,fr,de"
        data["intl"]["selected_languages"] = "en-US,fr,de"
        self.write_prefs_file(data)
        self.browser.relaunch()
        self.window = self.call("window.list")[0]["id"]

        self.call("settings.open", pane="language")
        assert set_element(self.browser, '.language-row[data-lang-code="en-US"] .lang-move-up')["disabled"] is True
        assert set_element(self.browser, '.language-row[data-lang-code="en-US"] .lang-move-down')["disabled"] is True
        assert set_element(self.browser, '.language-row[data-lang-code="en-US"] .lang-remove')["disabled"] is True
        assert set_element(self.browser, '.language-row[data-lang-code="fr"] .lang-move-up')["disabled"] is True
        assert set_element(self.browser, '.language-row[data-lang-code="fr"] .lang-move-down')["disabled"] is False
        assert set_element(self.browser, '.language-row[data-lang-code="de"] .lang-move-up')["disabled"] is False
        assert set_element(self.browser, '.language-row[data-lang-code="de"] .lang-move-down')["disabled"] is True
        self.click('.language-row[data-lang-code="de"] .lang-move-up')
        wait_until(
            lambda: self.call("settings.state")["accept_languages"].split(",")[:3] == ["en-US", "de", "fr"],
            timeout=6,
            what="de swapped with fr while forced en-US stayed first",
        )
        self.call("settings.close")

    def check_startup(self) -> None:
        # Set startup choices through the real Settings controls and verify
        # both directions survive a full restart.
        self.call("settings.open", pane="general")
        st0 = self.call("settings.state")
        assert st0["restore_on_startup"] == 1, st0
        assert st0["restore_session"] is True, st0
        assert st0["continue_where_left_off"] is False, st0
        assert set_element(self.browser, "#pref-restore-session")["checked"] is True
        cont0 = set_element(self.browser, "#pref-continue-left-off")
        assert cont0["checked"] is False and cont0["disabled"] is False, cont0

        # Enable continue_where_left_off, then turn off restore_session.
        self.click("#pref-continue-left-off")
        wait_until(lambda: self.call("settings.state")["continue_where_left_off"] is True,
                   timeout=6, what="continue_where_left_off true")
        self.click("#pref-restore-session")
        wait_until(lambda: self.call("settings.state")["restore_on_startup"] == 5,
                   timeout=6, what="restore_on_startup set to new tab (5)")
        assert set_element(self.browser, "#pref-restore-session")["checked"] is False
        assert set_element(self.browser, "#pref-continue-left-off")["disabled"] is True

        saved = self.restart()
        assert self.read_protected_pref(saved, "session.restore_on_startup") == 5, (
            saved.get("session"),
            self.saved_secure_prefs.get("session"),
        )
        assert pref_path(saved, "open.spaces.continue_where_left_off") is True, saved.get("open")

        self.call("settings.open", pane="general")
        st1 = self.call("settings.state")
        assert st1["restore_on_startup"] == 5, st1
        assert st1["restore_session"] is False, st1
        assert st1["continue_where_left_off"] is True, st1
        assert set_element(self.browser, "#pref-restore-session")["checked"] is False
        assert set_element(self.browser, "#pref-continue-left-off")["disabled"] is True

        # Turn restore_session back on and continue_where_left_off off; verify after restart.
        self.click("#pref-restore-session")
        wait_until(lambda: self.call("settings.state")["restore_on_startup"] == 1,
                   timeout=6, what="restore_on_startup restored to last session (1)")
        self.click("#pref-continue-left-off")
        wait_until(lambda: self.call("settings.state")["continue_where_left_off"] is False,
                   timeout=6, what="continue_where_left_off false")

        saved2 = self.restart()
        assert self.read_protected_pref(saved2, "session.restore_on_startup") == 1, (
            saved2.get("session"),
            self.saved_secure_prefs.get("session"),
        )
        assert pref_path(saved2, "open.spaces.continue_where_left_off") is False, saved2.get("open")

        self.call("settings.open", pane="general")
        st2 = self.call("settings.state")
        assert st2["restore_on_startup"] == 1, st2
        assert st2["restore_session"] is True, st2
        assert st2["continue_where_left_off"] is False, st2
        assert set_element(self.browser, "#pref-restore-session")["checked"] is True
        cont2 = set_element(self.browser, "#pref-continue-left-off")
        assert cont2["checked"] is False and cont2["disabled"] is False, cont2
        self.call("settings.close")

    def check_search_and_disabled_services(self) -> None:
        self.call("settings.open", pane="general")
        for query, selector in (
            ("where to save", "#row-download-prompt"),
            ("preferred languages", "#row-preferred-languages"),
            ("spelling errors", "#row-spellcheck-enabled"),
        ):
            self.call("settings.filter", query=query)
            set_element(self.browser, selector)
        self.call("settings.filter", query="")
        self.call("settings.close")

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
            ("chrome://settings/safetyCheck", ["#safeBrowsing"]),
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
            if url == "chrome://settings/privacy":
                sec_desc = self.call(
                    "page.eval",
                    target={"tab": tab},
                    js="""(() => {
                      const walk = (root) => {
                        const row = root.querySelector('#securityLinkRow');
                        if (row) return row.getAttribute('sub-label') || row.subLabel || '';
                        for (const el of root.querySelectorAll('*')) {
                          if (el.shadowRoot) { const r = walk(el.shadowRoot); if (r) return r; }
                        }
                        return '';
                      };
                      return walk(document);
                    })()""",
                )
                assert "safe browsing" not in sec_desc.lower(), sec_desc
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
