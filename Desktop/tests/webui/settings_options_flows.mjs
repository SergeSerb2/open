// Settings options (Startup, Downloads, Languages, Display language per OS,
// Spell check rules, Forced language bounds, AllowFileSelectionDialogs policy,
// search, keyboard-only, and off-switch contrast) in a real Chromium with
// settings_options_browser.js standing in for panels.cc.
//
//   CHROME=<Chrome> CHROME_ARGS=--headless=new node Desktop/tests/webui/settings_options_flows.mjs [flow ...]
//   CHROME=<Chrome> CHROME_ARGS=--headless=new node Desktop/tests/webui/settings_options_flows.mjs --stills DIR
import assert from 'node:assert/strict';
import {cpSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join, resolve} from 'node:path';
import {fileURLToPath} from 'node:url';
import {openPage, sleep} from './browser.mjs';
import {build} from './build.mjs';

const here = path => fileURLToPath(new URL(path, import.meta.url));
const kPolicy = "default-src 'self'; child-src 'none'; object-src 'none'; img-src 'self' blob: data:; style-src 'self' 'unsafe-inline'; " +
    "require-trusted-types-for 'script'; trusted-types";
const kKeys = {
  Enter: 13, Escape: 27, Tab: 9, ArrowUp: 38, ArrowDown: 40, ' ': 32,
};

function write(root) {
  build(here('../../webui'), root);
  cpSync(here('settings_options_browser.js'), join(root, 'overlays.mojom-webui.js'));
  const page = join(root, 'settings.html');
  writeFileSync(
      page,
      readFileSync(page, 'utf8').replace(
          '<title>', `<meta http-equiv="Content-Security-Policy" content="${kPolicy}">\n<title>`));
}

async function open(root, query = 'pane=general', {width = 900, height = 820, theme = 'light'} = {}) {
  const page = await openPage('settings.html?' + query, {
    root, width, height, scale: 2, reducedMotion: true,
    media: {'prefers-color-scheme': theme},
  });
  const until = async (test, what, time = 5000) => {
    for (const end = Date.now() + time; Date.now() < end; await sleep(20)) {
      if (await page.evaluate(`!!(${test})`)) return;
    }
    assert.fail(`${what}: calls=${await page.evaluate('calls.join(" | ")')}`);
  };
  await until('document.querySelector("#settings-panes section")', 'settings rendered');
  return {
    ...page, until,
    calls: () => page.evaluate('calls.slice()'),
    async key(key, modifiers = 0) {
      const text = {Enter: '\r', ' ': ' '}[key];
      const event = {
        key,
        code: key === ' ' ? 'Space' : key,
        windowsVirtualKeyCode: kKeys[key],
        modifiers,
        ...(text && {text}),
      };
      await page.send('Input.dispatchKeyEvent', {type: 'keyDown', ...event});
      await page.send('Input.dispatchKeyEvent', {type: 'keyUp', ...event});
    },
    async type(text) {
      await page.send('Input.insertText', {text});
    },
    async click(selector) {
      await page.evaluate(`document.querySelector(${JSON.stringify(selector)}).scrollIntoView({block: 'center', behavior: 'instant'})`);
      const [x, y] = await page.evaluate(`(() => {
        const el = document.querySelector(${JSON.stringify(selector)});
        if (!el) throw Error('missing ' + ${JSON.stringify(selector)});
        const {x, y, width, height} = el.getBoundingClientRect();
        return [x + width / 2, y + height / 2];
      })()`);
      for (const type of ['mousePressed', 'mouseReleased']) {
        await page.send('Input.dispatchMouseEvent', {type, x, y, button: 'left', clickCount: 1});
      }
    },
  };
}

const flows = {
  // Startup: value 6 (LAST_AND_URLS) reports checked via ShouldRestoreLastSession(),
  // distinct labels + one-sentence descriptions, dependent row disables when off.
  async startup(page) {
    assert.equal(await page.evaluate('document.querySelector("#pref-restore-session").getAttribute("aria-checked")'), 'true',
        'restore=6 must show Open previous windows and tabs as ON');
    const labels = await page.evaluate(`(() => {
      const r1 = document.querySelector('#pref-restore-session').closest('.setting-row');
      const r2 = document.querySelector('#pref-continue-left-off').closest('.setting-row');
      return {
        l1: r1.querySelector('.row-label').textContent.trim(),
        d1: r1.querySelector('.row-desc').textContent.trim(),
        l2: r2.querySelector('.row-label').textContent.trim(),
        d2: r2.querySelector('.row-desc').textContent.trim(),
      };
    })()`);
    assert.equal(labels.l1, 'Open previous windows and tabs');
    assert.notEqual(labels.l1, labels.l2);
    assert(labels.d1.length > 10 && labels.d2.length > 10, JSON.stringify(labels));

    await page.click('#pref-continue-left-off');
    await page.until('state.prefs.continue_where_left_off === true && document.querySelector("#pref-continue-left-off").getAttribute("aria-checked") === "true"',
        'continue_where_left_off on');
    await page.click('#pref-restore-session');
    await page.until('state.restoreOnStartup === 5 && document.querySelector("#pref-continue-left-off").disabled === true',
        'restore_session off disables dependent row');
    await page.click('#pref-restore-session');
    await page.until('state.restoreOnStartup === 1 && !document.querySelector("#pref-continue-left-off").disabled',
        'restore_session restored');
  },

  // Downloads: folder chooser + prompt toggle; "Show downloads when they are done" removed.
  async downloads(page) {
    assert.equal(await page.evaluate('document.querySelector("#row-download-show-done")'), null,
        'Show downloads when they are done must be removed');
    assert.equal(await page.evaluate('document.querySelector("#general-download-path").textContent.trim()'), '/Users/test/Downloads');
    await page.click('#general-download-change');
    await page.until('state.prefs.download_dir === "/Users/test/Projects" && document.querySelector("#general-download-path").textContent.trim() === "/Users/test/Projects"',
        'folder updated via chooser');

    await page.click('#pref-download-prompt');
    await page.until('state.prefs.download_prompt === true && document.querySelector("#pref-download-prompt").getAttribute("aria-checked") === "true"',
        'download_prompt on');

    const calls = await page.calls();
    assert(calls.some(c => c.startsWith('settings.downloads.choose_dir:')), calls.join('\n'));
    assert(calls.includes('settings.set_pref:{"key":"download_prompt","value":true}'), calls.join('\n'));
  },

  // Item 10: AllowFileSelectionDialogs=false locks folder Change button with policy note
  // while leaving Ask where to save editable.
  async file_dialogs_policy(page) {
    assert.equal(await page.evaluate('document.querySelector("#general-download-change").disabled'), true,
        'Change button locked by AllowFileSelectionDialogs=false');
    assert.equal(await page.evaluate('document.querySelector("#download-dir-policy").hidden'), false,
        'policy note shown for Download location');
    assert.equal(await page.evaluate('document.querySelector("#pref-download-prompt").disabled'), false,
        'download prompt remains editable');
    await page.click('#general-download-change');
    await sleep(60);
    const calls = await page.calls();
    assert(!calls.some(c => c.startsWith('settings.downloads.choose_dir')), calls.join('\n'));
  },

  // Item 2 (no Translation), Item 3 (Linux read-only display language), Item 5 (1-dict & 0-dict spellcheck rules),
  // plus add/move/remove & per-language spell check.
  async languages(page) {
    assert.equal(await page.evaluate('document.querySelector("#row-offer-translate")'), null,
        'Translation section must be removed');
    assert.equal(await page.evaluate('document.querySelector("#languages-more-btn")'), null);

    // Linux: display language is read-only text, not an editable select.
    assert.equal(await page.evaluate('document.querySelector("#language-select").hidden'), true);
    assert.equal(await page.evaluate('document.querySelector("#language-display-value").hidden'), false);
    assert.equal(await page.evaluate('document.querySelector("#language-display-value").textContent.trim()'), 'English (United States)');
    assert(await page.evaluate('document.querySelector("#language-display-desc").textContent.includes("system")'));

    // Two supported spellcheck languages (en-US, fr): per-language list is shown.
    await page.until('document.querySelectorAll("#preferred-languages-list .language-row").length === 2', 'two preferred');
    assert.equal(await page.evaluate('document.querySelector("#spellcheck-languages-section").hidden'), false);

    // Add German and Japanese via modal.
    await page.click('#languages-add-btn');
    await page.until('document.querySelector("#language-add-dialog").open', 'add dialog open');
    await page.evaluate('document.querySelector("#language-add-search").focus()');
    await page.type('Germ');
    await page.until('document.querySelectorAll("#language-add-list .language-add-option").length === 1', 'filtered German');
    await page.click('#language-add-list input[value="de"]');
    await page.click('#language-add-confirm');
    await page.until('state.acceptLanguages.join(",") === "en-US,fr,de" && document.querySelector(\'.language-row[data-lang-code="de"] .lang-move-up\')',
        'German added and rendered');

    // Move German up, then back down.
    await page.click('.language-row[data-lang-code="de"] .lang-move-up');
    await page.until('document.querySelectorAll("#preferred-languages-list .language-row")[1]?.dataset?.langCode === "de"', 'German moved up');
    await page.click('.language-row[data-lang-code="de"] .lang-move-down');
    await page.until('document.querySelectorAll("#preferred-languages-list .language-row")[2]?.dataset?.langCode === "de"', 'German moved down');

    // Toggle per-language spell check on German, then remove German and French -> leaves 1 supported (en-US).
    await page.click('.spellcheck-lang-row[data-spellcheck-code="de"] .spellcheck-lang-toggle');
    await page.until('state.spellcheck.has("de")', 'German spellcheck on');
    await page.click('.language-row[data-lang-code="de"] .lang-remove');
    await page.until('!document.querySelector(\'.language-row[data-lang-code="de"]\')', 'German removed');
    await page.click('.language-row[data-lang-code="fr"] .lang-remove');
    await page.until('!document.querySelector(\'.language-row[data-lang-code="fr"]\')', 'French removed');

    // Item 5 Rule B: with 1 unmanaged supported language (en-US), per-language list is hidden
    // and main toggle controls that single dictionary (so On never checks nothing).
    assert.equal(await page.evaluate('document.querySelector("#spellcheck-languages-section").hidden'), true,
        'per-language list hidden when only 1 unmanaged supported language');
    await page.click('#pref-spellcheck-enabled');
    await page.until('state.prefs.spellcheck_enabled === false && !state.spellcheck.has("en-US")',
        'single dictionary follows main switch OFF');
    await page.click('#pref-spellcheck-enabled');
    await page.until('state.prefs.spellcheck_enabled === true && state.spellcheck.has("en-US")',
        'single dictionary follows main switch ON');

    // Item 5 Rule A: add Japanese (unsupported for spellcheck) and remove en-US -> 0 supported languages:
    // main spell check turns off and disables with explanatory text.
    await page.click('#languages-add-btn');
    await page.until('document.querySelector("#language-add-dialog").open', 'add dialog open for ja');
    await page.click('#language-add-list input[value="ja"]');
    await page.click('#language-add-confirm');
    await page.until('document.querySelector(\'.language-row[data-lang-code="ja"]\')', 'Japanese added');
    await page.click('.language-row[data-lang-code="en-US"] .lang-remove');
    await page.until('!document.querySelector(\'.language-row[data-lang-code="en-US"]\')', 'English removed');
    await page.until('state.prefs.spellcheck_enabled === false && document.querySelector("#pref-spellcheck-enabled").disabled === true',
        '0 supported spellcheck languages disables and turns off main toggle');
    assert(await page.evaluate('document.querySelector("#row-spellcheck-enabled .row-desc").textContent.includes("Add a supported language")'));
    assert.equal(await page.evaluate('document.querySelector(".language-row[data-lang-code=\\"ja\\"] .lang-remove").disabled'), true,
        'last supported language cannot be removed');
  },

  // Item 3 (Mac display language) + Mac spell check (master toggle only).
  async languages_mac(page) {
    assert.equal(await page.evaluate('document.querySelector("#language-select").hidden'), true);
    assert.equal(await page.evaluate('document.querySelector("#language-display-value").textContent.trim()'), 'English (United States)');
    const displayDesc = await page.evaluate('document.querySelector("#language-display-desc").textContent');
    assert(displayDesc.includes('System Settings > General > Language & Region > Applications'), displayDesc);

    await page.until('document.querySelector("#pref-spellcheck-enabled")', 'spellcheck toggle rendered');
    assert.equal(await page.evaluate('document.querySelector("#spellcheck-languages-section").hidden'), true);
    const desc = await page.evaluate('document.querySelector("#row-spellcheck-enabled .row-desc").textContent');
    assert(desc.includes('macOS'), desc);

    await page.click('#pref-spellcheck-enabled');
    await page.until('state.prefs.spellcheck_enabled === false', 'mac spellcheck off');
    await page.evaluate('document.querySelector("#settings-filter").focus()');
    await page.type('spelling');
    await sleep(60);
    assert.equal(await page.evaluate('document.querySelector("#spellcheck-languages-section").hidden'), true);
  },

  // Item 3 (Windows display language editable).
  async languages_win(page) {
    assert.equal(await page.evaluate('document.querySelector("#language-select").hidden'), false, 'Windows select visible');
    assert.equal(await page.evaluate('document.querySelector("#language-display-value").hidden'), true, 'Windows static text hidden');
    await page.evaluate(`(() => {
      const sel = document.querySelector('#language-select');
      sel.value = 'fr';
      sel.dispatchEvent(new Event('change', {bubbles: true}));
    })()`);
    await page.until('state.prefs.app_locale === "fr"', 'Windows app_locale updated');
  },

  // Item 4: unsupported language code ("en-US,aa") is filtered out so "en-US" is the last
  // supported language and cannot be removed.
  async last_supported_lang(page) {
    await page.until('document.querySelectorAll("#preferred-languages-list .language-row").length === 1',
        'unsupported code "aa" filtered from preferred list');
    assert.equal(await page.evaluate('document.querySelector(".language-row").dataset.langCode'), 'en-US');
    assert.equal(await page.evaluate('document.querySelector(".language-row .lang-remove").disabled'), true,
        'cannot remove last supported language even when unsupported code exists in pref');
  },

  // Item 8: forced language cannot move; user-movable bounds exclude forced entries.
  async forced_bounds(page) {
    await page.until('document.querySelectorAll("#preferred-languages-list .language-row").length === 3',
        '3 languages (forced en-US + user fr, de)');
    // Forced en-US: up, down, remove all disabled.
    for (const cls of ['.lang-move-up', '.lang-move-down', '.lang-remove']) {
      assert.equal(await page.evaluate(`document.querySelector('.language-row[data-lang-code="en-US"] ${cls}').disabled`), true,
          `forced en-US ${cls} disabled`);
    }
    // First user-movable language (fr): move-up disabled (cannot cross forced en-US), move-down enabled.
    assert.equal(await page.evaluate(`document.querySelector('.language-row[data-lang-code="fr"] .lang-move-up').disabled`), true,
        'fr cannot move up past forced en-US');
    assert.equal(await page.evaluate(`document.querySelector('.language-row[data-lang-code="fr"] .lang-move-down').disabled`), false,
        'fr can move down');
    // Last user-movable language (de): move-up enabled, move-down disabled.
    assert.equal(await page.evaluate(`document.querySelector('.language-row[data-lang-code="de"] .lang-move-up').disabled`), false,
        'de can move up');
    assert.equal(await page.evaluate(`document.querySelector('.language-row[data-lang-code="de"] .lang-move-down').disabled`), true,
        'de cannot move down');

    // Alt+ArrowDown on forced en-US and Alt+ArrowUp on fr send nothing.
    await page.evaluate(`document.querySelector('.language-row[data-lang-code="en-US"]').focus()`);
    await page.key('ArrowDown', 1);
    await page.evaluate(`document.querySelector('.language-row[data-lang-code="fr"]').focus()`);
    await page.key('ArrowUp', 1);
    await sleep(60);
    assert.equal(await page.evaluate('state.acceptLanguages.join(",")'), 'en-US,fr,de');

    // Moving de up swaps only de and fr; en-US stays at index 0.
    await page.click('.language-row[data-lang-code="de"] .lang-move-up');
    await page.until('state.acceptLanguages.join(",") === "en-US,de,fr"', 'de swapped with fr only');
  },

  async keyboard(page) {
    await page.evaluate('document.querySelector("#pref-download-prompt").focus()');
    await page.key(' ');
    await page.until('state.prefs.download_prompt === true && document.querySelector("#pref-download-prompt").getAttribute("aria-checked") === "true"',
        'Space toggled download_prompt');

    await page.evaluate('document.querySelector(\'#settings-categories button[data-pane="language"]\').focus()');
    await page.key('Enter');
    await page.until('document.querySelector("#pane-language") && !document.querySelector("#pane-language").hidden', 'language pane shown');

    await page.evaluate('document.querySelector("#languages-add-btn").focus()');
    await page.key('Enter');
    await page.until('document.querySelector("#language-add-dialog").open', 'add dialog opened via keyboard');
    await page.type('Span');
    await page.until('document.querySelectorAll("#language-add-list .language-add-option").length === 1', 'filtered Spanish');
    await page.key('Tab');
    assert.equal(await page.evaluate('document.activeElement?.value'), 'es');
    await page.key(' ');
    await page.until('!document.querySelector("#language-add-confirm").disabled', 'Spanish checked via Space');
    await page.key('Enter');
    await page.until('state.acceptLanguages.join(",") === "en-US,fr,es" && document.querySelector(\'.language-row[data-lang-code="es"]\')',
        'Spanish submitted via Enter and rendered');

    await page.evaluate('document.querySelector(\'.language-row[data-lang-code="es"]\').focus()');
    await page.key('ArrowUp', 1);
    await page.until('document.querySelectorAll("#preferred-languages-list .language-row")[1]?.dataset?.langCode === "es"', 'Alt+ArrowUp moved Spanish up');
    await page.until('document.activeElement?.dataset?.langCode === "es"', 'focus stayed on moved row');
    await page.key('ArrowDown', 1);
    await page.until('document.querySelectorAll("#preferred-languages-list .language-row")[2]?.dataset?.langCode === "es"', 'Alt+ArrowDown moved Spanish down');
    await page.until('document.activeElement?.dataset?.langCode === "es"', 'focus stayed after move down');

    await page.evaluate('document.querySelector("#pref-spellcheck-enabled").focus()');
    await page.key(' ');
    await page.until('state.prefs.spellcheck_enabled === false', 'Space toggled spellcheck');
  },

  async search(page) {
    const checkQuery = async (text, selector) => {
      await page.evaluate(`(() => {
        const input = document.querySelector('#settings-filter');
        input.value = ${JSON.stringify(text)};
        input.dispatchEvent(new Event('input', {bubbles: true}));
      })()`);
      await page.until(`(() => {
        const el = document.querySelector(${JSON.stringify(selector)});
        if (!el) return false;
        let cur = el;
        while (cur && cur !== document.body) {
          if (cur.hidden) return false;
          cur = cur.parentElement;
        }
        return true;
      })()`, `search "${text}" finds ${selector}`);
    };
    await checkQuery('where to save', '#row-download-prompt');
    await checkQuery('last active tab', '#pref-continue-left-off');
    await checkQuery('preferred languages', '#row-preferred-languages');
    await checkQuery('spelling errors', '#row-spellcheck-enabled');

    // Clear search and verify no forbidden brand words anywhere.
    await page.evaluate(`(() => {
      const input = document.querySelector('#settings-filter');
      input.value = '';
      input.dispatchEvent(new Event('input', {bubbles: true}));
    })()`);
    const forbidden = /\b(zen|arc|chromium|incognito)\b/i;
    for (const pane of ['general', 'language', 'advanced']) {
      await page.click(`#settings-categories button[data-pane="${pane}"]`);
      await page.until(`!document.querySelector("#pane-${pane}").hidden`, `pane ${pane}`);
      const text = await page.evaluate(`document.querySelector("#pane-${pane}").innerText`);
      assert(!forbidden.test(text), `forbidden brand word in ${pane}: ${text.match(forbidden)?.[0]}`);
    }
    const sidebarText = await page.evaluate('document.querySelector("#settings-sidebar").innerText');
    assert(!forbidden.test(sidebarText), `forbidden brand word in sidebar: ${sidebarText.match(forbidden)?.[0]}`);
  },

  async policy(page) {
    for (const sel of ['#pref-restore-session', '#general-download-change', '#pref-download-prompt']) {
      assert.equal(await page.evaluate(`document.querySelector(${JSON.stringify(sel)}).disabled`), true, `${sel} disabled`);
    }
    assert.equal(await page.evaluate('document.querySelector("#general-download-path").textContent.trim()'), '/var/managed/downloads');
    assert.equal(await page.evaluate('document.querySelector("#pref-download-prompt").getAttribute("aria-checked")'), 'true');
    assert(await page.evaluate('document.querySelectorAll("#pane-general .policy-note:not([hidden])").length >= 3'), 'general policy notes');

    await page.click('#general-download-change');
    await page.click('#pref-download-prompt');
    await page.evaluate('document.querySelector("#pref-restore-session").focus()');
    await page.key(' ');
    await sleep(60);

    await page.click('#settings-categories button[data-pane="language"]');
    await page.until('!document.querySelector("#pane-language").hidden', 'language pane');
    for (const sel of ['#language-select', '#languages-add-btn', '#pref-spellcheck-enabled']) {
      assert.equal(await page.evaluate(`document.querySelector(${JSON.stringify(sel)}).disabled`), true, `${sel} disabled`);
    }
    assert(await page.evaluate('document.querySelectorAll("#preferred-languages-list .lang-move-up:not([disabled])").length === 0'));
    assert(await page.evaluate('document.querySelectorAll("#preferred-languages-list .lang-remove:not([disabled])").length === 0'));
    assert(await page.evaluate('document.querySelectorAll("#spellcheck-languages-list .spellcheck-lang-toggle:not([disabled])").length === 0'));

    await page.evaluate('document.querySelector(\'.language-row[data-lang-code="fr"]\').focus()');
    await page.key('ArrowUp', 1);
    await sleep(60);

    const calls = await page.calls();
    assert(!calls.some(c => c.startsWith('settings.set_pref:') || c.startsWith('settings.downloads.') || c.startsWith('settings.languages.')),
        `unexpected mutation calls under policy: ${calls.join(' | ')}`);
  },

  // Item 13: off switch track vs card AND knob vs track must reach 3:1 in light and dark.
  async switch_contrast(page) {
    const check = async (scheme) => {
      await page.send('Emulation.setEmulatedMedia', {features: [{name: 'prefers-color-scheme', value: scheme}]});
      await sleep(220);
      const ratios = await page.evaluate(`(() => {
        const canvas = document.createElement('canvas');
        canvas.width = 1;
        canvas.height = 1;
        const ctx = canvas.getContext('2d');
        const parse = (c) => {
          ctx.clearRect(0, 0, 1, 1);
          ctx.fillStyle = c;
          ctx.fillRect(0, 0, 1, 1);
          const [r, g, b] = ctx.getImageData(0, 0, 1, 1).data;
          return [r, g, b];
        };
        const lum = ([r, g, b]) => [r, g, b].map(v => {
          v /= 255;
          return v <= 0.04045 ? v / 12.92 : ((v + 0.055) / 1.055) ** 2.4;
        }).reduce((a, v, i) => a + v * [0.2126, 0.7152, 0.0722][i], 0);
        const cr = (a, b) => {
          const [hi, lo] = [lum(a), lum(b)].sort((x, y) => y - x);
          return (hi + 0.05) / (lo + 0.05);
        };
        const sw = document.querySelector('#pref-continue-left-off');
        const card = sw.closest('.card');
        const cardBg = parse(getComputedStyle(card).backgroundColor);
        const trackBg = parse(getComputedStyle(sw).backgroundColor);
        const knobBg = parse(getComputedStyle(sw, '::after').backgroundColor);
        return {
          trackVsCard: cr(trackBg, cardBg),
          knobVsTrack: cr(knobBg, trackBg),
        };
      })()`);
      assert(ratios.trackVsCard >= 3.0, `${scheme} track vs card ${ratios.trackVsCard.toFixed(2)} < 3.0`);
      assert(ratios.knobVsTrack >= 3.0, `${scheme} knob vs track ${ratios.knobVsTrack.toFixed(2)} < 3.0`);
      console.log(`  switch_contrast ${scheme}: track/card=${ratios.trackVsCard.toFixed(2)} knob/track=${ratios.knobVsTrack.toFixed(2)}`);
    };
    await check('light');
    await check('dark');
  },

  // Search pane toggles ("Show search suggestions", "Search a site with Tab")
  // and policy lock, plus unbound "Rename Tab" slot in Shortcuts.
  async search_and_rename_slot(page) {
    assert.equal(await page.evaluate('document.querySelector("#pref-search-suggest").getAttribute("aria-checked")'), 'true');
    assert.equal(await page.evaluate('document.querySelector("#pref-site-search").getAttribute("aria-checked")'), 'true');
    const labels = await page.evaluate(`(() => {
      const r1 = document.querySelector('#row-search-suggest .row-label').textContent.trim();
      const r2 = document.querySelector('#row-site-search .row-label').textContent.trim();
      return [r1, r2];
    })()`);
    assert.deepEqual(labels, ['Show search suggestions', 'Search a site with Tab']);

    await page.click('#pref-search-suggest');
    await page.until('state.prefs.search_suggest_enabled === false && document.querySelector("#pref-search-suggest").getAttribute("aria-checked") === "false"',
        'search_suggest_enabled toggled off');
    await page.click('#pref-site-search');
    await page.until('state.prefs.site_search_enabled === false && document.querySelector("#pref-site-search").getAttribute("aria-checked") === "false"',
        'site_search_enabled toggled off');

    await page.click('.cat-btn[data-pane="shortcuts"]');
    await page.until('Boolean(document.querySelector(\'.shortcut-row[data-action="rename-tab"]\'))',
        'rename-tab row rendered');
    const rename = await page.evaluate(`(() => {
      const row = document.querySelector('.shortcut-row[data-action="rename-tab"]');
      return {
        label: row.querySelector('.shortcut-name')?.textContent.trim() ?? row.textContent.trim(),
        keycap: row.querySelector('.shortcut-keycap')?.textContent.trim(),
      };
    })()`);
    assert(rename.label.includes('Rename Tab'), JSON.stringify(rename));
    assert(rename.keycap === 'Not set' || rename.keycap === '', JSON.stringify(rename));
  },

  async search_policy(page) {
    assert.equal(await page.evaluate('document.querySelector("#pref-search-suggest").disabled'), true);
    assert.equal(await page.evaluate('document.querySelector("#row-search-suggest").dataset.managed'), 'true');
    assert.equal(await page.evaluate('document.querySelector("#pref-site-search").disabled'), false);
  },
};

const kQueries = {
  startup: 'pane=general&restore=6',
  file_dialogs_policy: 'pane=general&file_dialogs=0',
  languages: 'pane=language',
  languages_mac: 'pane=language&mac=1',
  languages_win: 'pane=language&win=1',
  last_supported_lang: 'pane=language&langs=en-US,aa',
  forced_bounds: 'pane=language&langs=en-US,fr,de&forced=en-US',
  policy: 'pane=general&win=1&policy=1',
  search_and_rename_slot: 'pane=search&mac=1',
  search_policy: 'pane=search&policy=1',
};

async function renderStills(root, outDir) {
  mkdirSync(outDir, {recursive: true});
  const jobs = [
    {name: 'general-light-full', query: 'pane=general', width: 900, height: 860, theme: 'light', scrollTo: '#row-restore-session'},
    {name: 'general-dark-full', query: 'pane=general', width: 900, height: 860, theme: 'dark', scrollTo: '#row-restore-session'},
    {name: 'general-light-640', query: 'pane=general', width: 640, height: 860, theme: 'light', scrollTo: '#row-restore-session'},
    {name: 'general-dark-640', query: 'pane=general', width: 640, height: 860, theme: 'dark', scrollTo: '#row-restore-session'},
    {name: 'language-light-full', query: 'pane=language', width: 900, height: 820, theme: 'light'},
    {name: 'language-dark-full', query: 'pane=language', width: 900, height: 820, theme: 'dark'},
    {name: 'language-light-640', query: 'pane=language', width: 640, height: 820, theme: 'light'},
    {name: 'language-dark-640', query: 'pane=language', width: 640, height: 820, theme: 'dark'},
    {name: 'language-mac-light-full', query: 'pane=language&mac=1', width: 900, height: 680, theme: 'light'},
    {name: 'language-mac-dark-full', query: 'pane=language&mac=1', width: 900, height: 680, theme: 'dark'},
    {name: 'policy-general-light-full', query: 'pane=general&policy=1', width: 900, height: 860, theme: 'light', scrollTo: '#row-restore-session'},
    {name: 'policy-language-dark-full', query: 'pane=language&win=1&policy=1', width: 900, height: 820, theme: 'dark'},
    {name: 'search-light-full', query: 'pane=search&mac=1', width: 900, height: 720, theme: 'light'},
    {name: 'search-dark-full', query: 'pane=search&mac=1', width: 900, height: 720, theme: 'dark'},
    {name: 'shortcuts-rename-light-full', query: 'pane=shortcuts&mac=1', width: 900, height: 720, theme: 'light'},
  ];
  const queue = [...jobs];
  await Promise.all([1, 2, 3].map(async () => {
    for (let job; (job = queue.shift());) {
      const page = await open(root, job.query, job);
      try {
        if (job.scrollTo) {
          await page.evaluate(`(() => {
            const pane = document.querySelector('#settings-panes');
            const target = document.querySelector(${JSON.stringify(job.scrollTo)});
            if (pane && target) {
              const card = target.closest('.card');
              const top = card ? card.offsetTop - 16 : 0;
              pane.scrollTop = Math.max(0, top);
            }
          })()`);
        }
        await sleep(80);
        const png = await page.screenshot();
        writeFileSync(join(outDir, job.name + '.png'), png);
        assert.deepEqual(page.errors, []);
        console.log('STILL', join(outDir, job.name + '.png'));
      } finally {
        await page.close();
      }
    }
  }));
}

const args = process.argv.slice(2);
const root = mkdtempSync(join(tmpdir(), 'open-settings-options-'));
try {
  write(root);
  if (args[0] === '--stills') {
    const outDir = resolve(args[1] ?? '.re/settings-options');
    await renderStills(root, outDir);
  } else {
    const queue = Object.entries(flows).filter(([name]) => !args.length || args.includes(name));
    await Promise.all([1, 2, 3].map(async () => {
      for (let job; (job = queue.shift());) {
        const [name, flow] = job;
        const page = await open(root, kQueries[name] ?? 'pane=general');
        try {
          await flow(page);
          assert.deepEqual(page.errors, []);
          console.log('PASS', name);
        } catch (error) {
          console.log('FAIL', name, error.message);
          process.exitCode = 1;
        } finally {
          await page.close();
        }
      }
    }));
  }
} finally {
  rmSync(root, {recursive: true, force: true});
}
