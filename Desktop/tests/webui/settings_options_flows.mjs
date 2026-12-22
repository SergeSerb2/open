// Settings options (Startup, Downloads, Languages, policy locks, search and
// keyboard-only flows) in a real Chromium with settings_options_browser.js
// standing in for panels.cc.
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
    state: () => page.evaluate('({prefs: state.prefs, preferred: state.preferred, spellcheck: [...state.spellcheck]})'),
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
  async startup(page) {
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

    // Toggle the second row on, then turn the first off and confirm the second disables.
    await page.click('#pref-continue-left-off');
    await page.until('state.prefs.continue_where_left_off === true', 'continue_where_left_off on');
    await page.click('#pref-restore-session');
    await page.until('state.prefs.restore_session === false', 'restore_session off');
    await page.until('document.querySelector("#pref-continue-left-off").disabled === true', 'dependent row disabled');
    await page.click('#pref-restore-session');
    await page.until('state.prefs.restore_session === true && !document.querySelector("#pref-continue-left-off").disabled',
        'restore_session restored');
  },

  async downloads(page) {
    assert.equal(await page.evaluate('document.querySelector("#general-download-path").textContent.trim()'), '/Users/test/Downloads');
    await page.click('#general-download-change');
    await page.until('state.prefs.download_dir === "/Users/test/Projects"', 'folder updated via chooser');
    await page.until('document.querySelector("#general-download-path").textContent.trim() === "/Users/test/Projects"', 'folder label updated');

    await page.click('#pref-download-prompt');
    await page.until('state.prefs.download_prompt === true', 'download_prompt on');
    await page.until('document.querySelector("#pref-download-prompt").getAttribute("aria-checked") === "true"', 'prompt switch on');

    await page.click('#pref-download-show-done');
    await page.until('state.prefs.download_show_done === false', 'download_show_done off');
    await page.until('document.querySelector("#pref-download-show-done").getAttribute("aria-checked") === "false"', 'show_done switch off');

    const calls = await page.calls();
    assert(calls.some(c => c.startsWith('settings.downloads.choose_dir:')), calls.join('\n'));
    assert(calls.includes('settings.set_pref:{"key":"download_prompt","value":true}'), calls.join('\n'));
    assert(calls.includes('settings.set_pref:{"key":"download_show_done","value":false}'), calls.join('\n'));
  },

  async languages(page) {
    // Non-Mac: preferred languages + add + reorder + spellcheck per-language + translate + remove.
    await page.until('document.querySelectorAll("#preferred-languages-list .language-row").length === 2', 'two preferred languages');
    assert.equal(await page.evaluate('document.querySelector("#languages-more-btn")'), null, 'no Chromium languages button');

    // Add German via the modal.
    await page.click('#languages-add-btn');
    await page.until('document.querySelector("#language-add-dialog").open', 'add dialog open');
    await page.evaluate('document.querySelector("#language-add-search").focus()');
    await page.type('Germ');
    await page.until('document.querySelectorAll("#language-add-list .language-add-option").length === 1', 'filtered to German');
    await page.click('#language-add-list input[value="de"]');
    await page.until('!document.querySelector("#language-add-confirm").disabled', 'Add enabled');
    await page.click('#language-add-confirm');
    await page.until('state.preferred.join(",") === "en-US,fr,de" && !document.querySelector("#language-add-dialog").open && document.querySelector(\'.language-row[data-lang-code="de"] .lang-move-up\')', 'German added and rendered');

    // Move German up, then back down.
    await page.click('.language-row[data-lang-code="de"] .lang-move-up');
    await page.until('state.preferred.join(",") === "en-US,de,fr" && document.querySelectorAll("#preferred-languages-list .language-row")[1]?.dataset?.langCode === "de"', 'German moved up');
    await page.click('.language-row[data-lang-code="de"] .lang-move-down');
    await page.until('state.preferred.join(",") === "en-US,fr,de" && document.querySelectorAll("#preferred-languages-list .language-row")[2]?.dataset?.langCode === "de"', 'German moved down');

    // Toggle per-language spell check on German, then master spell check off & on.
    await page.until('document.querySelector(\'.spellcheck-lang-row[data-spellcheck-code="de"] .spellcheck-lang-toggle\')', 'German spellcheck row');
    await page.click('.spellcheck-lang-row[data-spellcheck-code="de"] .spellcheck-lang-toggle');
    await page.until('state.spellcheck.has("de")', 'German spellcheck enabled');
    await page.click('#pref-spellcheck-enabled');
    await page.until('state.prefs.spellcheck_enabled === false', 'master spellcheck off');
    await page.until('document.querySelector("#spellcheck-languages-section").hidden === true', 'per-language list hidden when off');
    await page.click('#pref-spellcheck-enabled');
    await page.until('state.prefs.spellcheck_enabled === true && !document.querySelector("#spellcheck-languages-section").hidden',
        'master spellcheck back on');

    // Toggle translation.
    await page.click('#pref-offer-translate');
    await page.until('state.prefs.offer_translate === false', 'offer_translate off');
    await page.click('#pref-offer-translate');
    await page.until('state.prefs.offer_translate === true', 'offer_translate on');

    // Remove German and French; English stays as the last language and cannot be removed.
    await page.click('.language-row[data-lang-code="de"] .lang-remove');
    await page.until('state.preferred.join(",") === "en-US,fr" && !document.querySelector(\'.language-row[data-lang-code="de"]\')', 'German removed');
    await page.click('.language-row[data-lang-code="fr"] .lang-remove');
    await page.until('state.preferred.join(",") === "en-US" && !document.querySelector(\'.language-row[data-lang-code="fr"]\')', 'French removed');
    assert.equal(await page.evaluate('document.querySelector(".language-row[data-lang-code=\\"en-US\\"] .lang-remove").disabled'), true);
  },

  async languages_mac(page) {
    // macOS: system handles spelling languages, so only master spell check toggle is shown.
    await page.until('document.querySelector("#pref-spellcheck-enabled")', 'spellcheck toggle rendered');
    assert.equal(await page.evaluate('document.querySelector("#spellcheck-languages-section").hidden'), true);
    const desc = await page.evaluate('document.querySelector("#row-spellcheck-enabled .row-desc").textContent');
    assert(desc.includes('macOS'), desc);

    // Master spell check toggle and translate still work.
    await page.click('#pref-spellcheck-enabled');
    await page.until('state.prefs.spellcheck_enabled === false', 'mac spellcheck off');
    await page.click('#pref-offer-translate');
    await page.until('state.prefs.offer_translate === false', 'mac translate off');

    // Searching "spelling" must NOT unhide the per-language section on Mac.
    await page.evaluate('document.querySelector("#settings-filter").focus()');
    await page.type('spelling');
    await sleep(60);
    assert.equal(await page.evaluate('document.querySelector("#spellcheck-languages-section").hidden'), true);
  },

  async keyboard(page) {
    // Downloads keyboard-only: focus #pref-download-prompt, toggle with Space,
    // Tab to #pref-download-show-done, toggle with Enter.
    await page.evaluate('document.querySelector("#pref-download-prompt").focus()');
    await page.key(' ');
    await page.until('state.prefs.download_prompt === true && document.querySelector("#pref-download-prompt").getAttribute("aria-checked") === "true"', 'Space toggled download_prompt');
    await page.key('Tab');
    assert.equal(await page.evaluate('document.activeElement?.id'), 'pref-download-show-done');
    await page.key('Enter');
    await page.until('state.prefs.download_show_done === false && document.querySelector("#pref-download-show-done").getAttribute("aria-checked") === "false"', 'Enter toggled download_show_done');

    // Switch to Language pane via sidebar tab + keyboard.
    await page.evaluate('document.querySelector(\'#settings-categories button[data-pane="language"]\').focus()');
    await page.key('Enter');
    await page.until('document.querySelector("#pane-language") && !document.querySelector("#pane-language").hidden', 'language pane shown');

    // Open Add languages modal with Enter, search by typing, select Spanish with Space, submit with Enter.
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
    await page.until('state.preferred.join(",") === "en-US,fr,es" && document.querySelector(\'.language-row[data-lang-code="es"]\')', 'Spanish submitted via Enter and rendered');

    // Reorder preferred languages by keyboard with Alt+ArrowUp / Alt+ArrowDown and confirm focus stays on the row.
    await page.evaluate('document.querySelector(\'.language-row[data-lang-code="es"]\').focus()');
    await page.key('ArrowUp', 1);  // CDP Alt modifier = 1
    await page.until('state.preferred.join(",") === "en-US,es,fr" && document.querySelectorAll("#preferred-languages-list .language-row")[1]?.dataset?.langCode === "es"', 'Alt+ArrowUp moved Spanish up');
    await page.until('document.activeElement?.dataset?.langCode === "es"', 'focus stayed on moved row');
    await page.key('ArrowDown', 1);
    await page.until('state.preferred.join(",") === "en-US,fr,es" && document.querySelectorAll("#preferred-languages-list .language-row")[2]?.dataset?.langCode === "es"', 'Alt+ArrowDown moved Spanish down');
    await page.until('document.activeElement?.dataset?.langCode === "es"', 'focus stayed after move down');

    // Toggle translate by keyboard.
    await page.evaluate('document.querySelector("#pref-offer-translate").focus()');
    await page.key(' ');
    await page.until('state.prefs.offer_translate === false', 'Space toggled translate');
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
    await checkQuery('when they are done', '#row-download-show-done');
    await checkQuery('where to save', '#row-download-prompt');
    await checkQuery('last active tab', '#pref-continue-left-off');
    await checkQuery('preferred languages', '#row-preferred-languages');
    await checkQuery('spelling errors', '#row-spellcheck-enabled');
    await checkQuery('offer to translate', '#row-offer-translate');

    // Clear search and check all panes for forbidden brand words.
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
    // General pane: startup restore_session and all 3 Downloads controls are locked.
    for (const sel of ['#pref-restore-session', '#general-download-change', '#pref-download-prompt', '#pref-download-show-done']) {
      assert.equal(await page.evaluate(`document.querySelector(${JSON.stringify(sel)}).disabled`), true, `${sel} disabled`);
    }
    assert.equal(await page.evaluate('document.querySelector("#general-download-path").textContent.trim()'), '/var/managed/downloads');
    assert.equal(await page.evaluate('document.querySelector("#pref-download-prompt").getAttribute("aria-checked")'), 'true');
    assert(await page.evaluate('document.querySelectorAll("#pane-general .policy-note:not([hidden])").length >= 4'), 'general policy notes');

    // Clicking or pressing Space on locked controls sends NO pref changes.
    await page.click('#general-download-change');
    await page.click('#pref-download-prompt');
    await page.click('#pref-download-show-done');
    await page.evaluate('document.querySelector("#pref-restore-session").focus()');
    await page.key(' ');
    await sleep(60);

    // Language pane: Display language, Preferred languages, Spell check, and Translate are locked.
    await page.click('#settings-categories button[data-pane="language"]');
    await page.until('!document.querySelector("#pane-language").hidden', 'language pane');
    for (const sel of ['#language-select', '#languages-add-btn', '#pref-spellcheck-enabled', '#pref-offer-translate']) {
      assert.equal(await page.evaluate(`document.querySelector(${JSON.stringify(sel)}).disabled`), true, `${sel} disabled`);
    }
    assert(await page.evaluate('document.querySelectorAll("#preferred-languages-list .lang-move-up:not([disabled])").length === 0'),
        'reorder disabled by policy');
    assert(await page.evaluate('document.querySelectorAll("#preferred-languages-list .lang-remove:not([disabled])").length === 0'),
        'remove disabled by policy');
    assert(await page.evaluate('document.querySelectorAll("#spellcheck-languages-list .spellcheck-lang-toggle:not([disabled])").length === 0'),
        'per-language spellcheck disabled by policy');
    assert(await page.evaluate('document.querySelectorAll("#pane-language .policy-note:not([hidden])").length >= 4'), 'language policy notes');

    // Alt+ArrowUp on locked language row must not send move command.
    await page.evaluate('document.querySelector(\'.language-row[data-lang-code="fr"]\').focus()');
    await page.key('ArrowUp', 1);
    await sleep(60);

    const calls = await page.calls();
    assert(!calls.some(c => c.startsWith('settings.set_pref:') || c.startsWith('settings.downloads.') || c.startsWith('settings.languages.')),
        `unexpected mutation calls under policy: ${calls.join(' | ')}`);
  },
};

const kQueries = {
  languages: 'pane=language',
  languages_mac: 'pane=language&mac=1',
  policy: 'pane=general&policy=1',
};

async function renderStills(root, outDir) {
  mkdirSync(outDir, {recursive: true});
  const jobs = [
    {name: 'general-light-full', query: 'pane=general', width: 900, height: 860, theme: 'light', scrollTo: '#row-restore-session'},
    {name: 'general-dark-full', query: 'pane=general', width: 900, height: 860, theme: 'dark', scrollTo: '#row-restore-session'},
    {name: 'general-light-640', query: 'pane=general', width: 640, height: 860, theme: 'light', scrollTo: '#row-restore-session'},
    {name: 'general-dark-640', query: 'pane=general', width: 640, height: 860, theme: 'dark', scrollTo: '#row-restore-session'},
    {name: 'language-light-full', query: 'pane=language', width: 900, height: 860, theme: 'light'},
    {name: 'language-dark-full', query: 'pane=language', width: 900, height: 860, theme: 'dark'},
    {name: 'language-light-640', query: 'pane=language', width: 640, height: 860, theme: 'light'},
    {name: 'language-dark-640', query: 'pane=language', width: 640, height: 860, theme: 'dark'},
    {name: 'language-mac-light-full', query: 'pane=language&mac=1', width: 900, height: 700, theme: 'light'},
    {name: 'language-mac-dark-full', query: 'pane=language&mac=1', width: 900, height: 700, theme: 'dark'},
    {name: 'policy-general-light-full', query: 'pane=general&policy=1', width: 900, height: 860, theme: 'light', scrollTo: '#row-restore-session'},
    {name: 'policy-language-dark-full', query: 'pane=language&policy=1', width: 900, height: 860, theme: 'dark'},
  ];
  // At most 3 test browsers at once.
  const queue = [...jobs];
  await Promise.all([1, 2, 3].map(async () => {
    for (let job; (job = queue.shift());) {
      const page = await open(root, job.query, job);
      try {
        if (job.scrollTo) {
          // Scroll General so Startup + Downloads are visible together.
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
