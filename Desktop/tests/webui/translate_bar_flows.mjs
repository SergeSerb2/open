// End-to-end WebUI flows for the Open Desktop translate bar in real Chrome 160.
//
// Serves the real Desktop/webui/overlays/translate/ page with a recording fake
// TranslateBarHandler, exercises every state, interaction, accessibility rule,
// layout constraint, reduced motion, RTL, and WCAG 4.5:1 contrast in light and
// dark, and captures 2x comparison sheets into .re/translate-bar/.
//
//   CHROME=<Chrome for Testing> xvfb-run -a node Desktop/tests/webui/translate_bar_flows.mjs
import assert from 'node:assert/strict';
import {mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join, resolve} from 'node:path';
import {fileURLToPath} from 'node:url';
import {openPage, sleep} from './browser.mjs';
import {build} from './build.mjs';

const kWeb = fileURLToPath(new URL('../../webui', import.meta.url));
const kOutDir = resolve(process.cwd(), '.re/translate-bar');
const kRefDir = '/home/serge/.t3/worktrees/open/t3-a2e3a31d-56ec16b3dde32041/.re/climb/translate-bar';

const State = {
  kNone: 0,
  kOffered: 1,
  kNeedsDownload: 2,
  kDownloading: 3,
  kTranslating: 4,
  kTranslated: 5,
  kFailed: 6,
};

const Err = {
  kNone: 0,
  kFeatureDisabled: 1,
  kUnsupportedPair: 2,
  kOfflineOrNetwork: 3,
  kSignatureInvalid: 4,
  kHashMismatch: 5,
  kDiskQuotaExceeded: 6,
  kEngineCrashed: 7,
  kCancelled: 8,
  kUnknown: 9,
};

const kLanguages = [
  {code: 'es', name: 'Spanish'},
  {code: 'fr', name: 'French'},
  {code: 'de', name: 'German'},
  {code: 'en', name: 'English'},
  {code: 'ja', name: 'Japanese'},
];

const kForbidden = /\b(firefox|mozilla|bergamot|zen|arc|model|models|engine)\b/i;

function makeModel(overrides = {}) {
  return {
    state: State.kOffered,
    sourceLang: 'fr',
    targetLang: 'en',
    pageHost: 'lemonde.fr',
    sourceLanguages: kLanguages,
    targetLanguages: kLanguages,
    downloadBytes: 0,
    diskBytes: 0,
    downloadedBytes: 0,
    downloadProgress: 0,
    translatedPieces: 0,
    totalPieces: 0,
    alwaysTranslateLang: false,
    neverTranslateLang: false,
    neverTranslateSite: false,
    isPrivateWindow: false,
    errorCode: Err.kNone,
    errorMessage: '',
    usingPivot: false,
    detectedLang: 'fr',
    canTranslate: true,
    ...overrides,
  };
}

let builtRoot = null;
function ensureBuilt() {
  if (builtRoot) return builtRoot;
  builtRoot = mkdtempSync(join(tmpdir(), 'open-translate-webui-'));
  process.on('exit', () => rmSync(builtRoot, {recursive: true, force: true}));
  build(kWeb, builtRoot);
  // Recording fake pipe so tests assert exact TranslateBarHandler Mojo calls.
  writeFileSync(join(builtRoot, 'pipe.js'), `
const on = {};
window.calls = [];
window.send = (name, ...values) => (on[name] ?? []).forEach(cb => cb(...values));
export const listen = new Proxy({}, {
  get: (_, name) => name === '$'
      ? {bindNewPipeAndPassRemote: () => ({})}
      : {addListener: cb => (on[name] ??= []).push(cb)},
});
export const remote = new Proxy({}, {
  get: (_, name) => (...values) => {
    window.calls.push({name, values});
    return Promise.resolve({});
  },
});
`);
  return builtRoot;
}

async function openBar(query = '', options = {}) {
  const root = ensureBuilt();
  const page = await openPage(
      `overlays/translate/translate.html${query ? '?' + query : ''}`,
      {root: kWeb, built: root, width: 640, height: 360, scale: 1, ...options});
  await page.evaluate(`new Promise((resolve, reject) => {
    const start = performance.now();
    (function check() {
      if (Array.isArray(window.calls) && window.calls.some(c => c.name === 'observe')) {
        return resolve();
      }
      if (performance.now() - start > 5000) return reject(Error('pipe did not attach'));
      setTimeout(check, 10);
    })();
  })`);
  return page;
}

async function push(page, model, {wait = true} = {}) {
  await page.evaluate(`(() => {
    window.send('update', ${JSON.stringify(model)});
    return new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
  })()`);
  if (wait) await settle(page);
}

async function settle(page) {
  await page.evaluate(`Promise.race([
    Promise.all(
      document.getAnimations()
        .filter(a => Number.isFinite(a.effect?.getComputedTiming().iterations))
        .map(a => a.finished.catch(() => {}))
    ),
    new Promise(r => setTimeout(r, 800)),
  ]).then(() => new Promise(r => requestAnimationFrame(r)))`);
}

async function calls(page, name) {
  return page.evaluate(
      `window.calls.filter(c => ${name ? `c.name === ${JSON.stringify(name)}` : 'true'})`);
}

async function clearCalls(page) {
  await page.evaluate('window.calls.length = 0');
}

async function readBar(page) {
  return page.evaluate(`(() => {
    const bar = document.querySelector('[data-open=translate-bar]');
    if (!bar) return null;
    const live = document.querySelector('[data-open=translate-live]');
    const row = bar.querySelector('.row');
    const fill = bar.querySelector('.fill');
    const sw = bar.querySelector('.switch');
    const menu = bar.querySelector('.menu');
    const glyph = bar.querySelector('.glyph');
    const selects = [...bar.querySelectorAll('select')].map(s => ({
      field: s.dataset.field,
      value: s.value,
      empty: s.classList.contains('empty'),
      options: [...s.options].map(o => ({value: o.value, text: o.textContent, selected: o.selected, disabled: o.disabled})),
    }));
    const buttons = [...bar.querySelectorAll('button')].map(b => ({
      action: b.dataset.action ?? '',
      text: b.textContent,
      ariaLabel: b.getAttribute('aria-label'),
      ariaPressed: b.getAttribute('aria-pressed'),
      ariaChecked: b.getAttribute('aria-checked'),
      role: b.getAttribute('role'),
      cls: b.className,
    }));
    const r = bar.getBoundingClientRect();
    return {
      state: bar.dataset.state,
      side: bar.getAttribute('side'),
      closing: bar.hasAttribute('closing'),
      failed: bar.classList.contains('failed'),
      text: bar.textContent,
      liveText: live?.textContent ?? '',
      livePolite: live?.getAttribute('aria-live') ?? '',
      rowClass: row?.className ?? '',
      rowWidth: row ? Math.round(row.getBoundingClientRect().width) : 0,
      rowHeight: row ? Math.round(row.getBoundingClientRect().height) : 0,
      rect: {left: r.left, top: r.top, right: r.right, bottom: r.bottom, width: r.width, height: r.height},
      fillDone: fill ? fill.style.getPropertyValue('--done') : null,
      switchClass: sw?.className ?? null,
      switchLabel: sw?.getAttribute('aria-label') ?? null,
      glyphBreathing: glyph?.classList.contains('breathing') ?? false,
      glyphAnim: glyph ? getComputedStyle(glyph).animationName : null,
      glyphDur: glyph ? getComputedStyle(glyph).animationDuration : null,
      hasMenu: Boolean(menu),
      menuNote: menu?.querySelector('p')?.textContent ?? null,
      selects,
      buttons,
      activeTag: document.activeElement?.tagName ?? '',
      focusInBar: bar.contains(document.activeElement),
    };
  })()`);
}

function assertNoForbidden(text, context) {
  const m = text.match(kForbidden);
  assert.equal(m, null, `Forbidden word "${m?.[0]}" found in ${context}: "${text}"`);
}

// ---------------------------------------------------------------------------
// Flows
// ---------------------------------------------------------------------------

async function flowStateTableAndTexts() {
  const page = await openBar();
  try {
    // Before first update, no solid rects reported (OverlaySurface rule).
    const initialRects = await calls(page, 'setSolidRects');
    assert.equal(initialRects.length, 0, 'Must not report solid rects before first update');

    // 1a. Lazy language-list load (security rule): bar opens on a detected
    // foreign language before the server list arrives -> language row with
    // Translate disabled and no new text; switches to unsupported/failed or
    // enables once the list arrives.
    await clearCalls(page);
    await push(page, makeModel({
      sourceLang: 'fr',
      detectedLang: 'fr',
      targetLang: 'en',
      canTranslate: false,
      sourceLanguages: [],
      targetLanguages: [],
    }));
    await settle(page);
    const loading = await page.evaluate(`({
      state: document.querySelector('[data-open=translate-bar]')?.dataset.state,
      src: document.querySelector('[data-field=source]')?.selectedOptions[0]?.textContent,
      dst: document.querySelector('[data-field=target]')?.selectedOptions[0]?.textContent,
      btn: document.querySelector('[data-action=translate]')?.textContent,
      disabled: document.querySelector('[data-action=translate]')?.disabled,
    })`);
    assert.deepEqual(loading, {
      state: 'offered',
      src: 'French',
      dst: 'English',
      btn: 'Translate',
      disabled: true,
    });
    await page.send('Input.dispatchKeyEvent', {type: 'keyDown', key: 'Enter', code: 'Enter'});
    await page.send('Input.dispatchKeyEvent', {type: 'keyUp', key: 'Enter', code: 'Enter'});
    await sleep(30);
    assert.equal((await calls(page, 'translate')).length, 0,
                 'Enter must not trigger translate while language list loads');

    // List arrives without Icelandic -> unsupported.
    await push(page, makeModel({
      sourceLang: 'is',
      detectedLang: 'is',
      canTranslate: false,
    }));
    await settle(page);
    assert.equal((await readBar(page)).state, 'unsupported');
    assert.equal(await page.evaluate(`document.querySelector('.say b')?.textContent`),
                 'Open cannot translate Icelandic yet');

    // List fetch fails offline (empty list, canTranslate: false) -> failed.
    await push(page, makeModel({
      state: State.kFailed,
      sourceLang: 'fr',
      detectedLang: 'fr',
      canTranslate: false,
      sourceLanguages: [],
      targetLanguages: [],
      errorCode: Err.kOfflineOrNetwork,
    }));
    await settle(page);
    assert.equal((await readBar(page)).state, 'failed');
    assert.equal(await page.evaluate(`document.querySelector('.say b')?.textContent`),
                 'French did not arrive');

    // 1. kOffered (list ready)
    await clearCalls(page);
    await push(page, makeModel());
    await settle(page);
    let snap = await readBar(page);
    assert.equal(await page.evaluate(`document.querySelector('[data-action=translate]')?.disabled`), false);
    assert.equal(snap.state, 'offered');
    assert.equal(snap.side, 'right');
    assert.equal(Math.round(snap.rect.top), 10);
    assert.equal(Math.round(640 - snap.rect.right), 10);
    assert.equal(snap.rowHeight, 44);
    assert.deepEqual(
        snap.selects[0].options.map(o => o.text),
        ['English', 'French', 'German', 'Japanese', 'Spanish'],
        'Languages must be sorted by name');
    assert.equal(snap.selects[0].value, 'fr');
    assert.equal(snap.selects[1].value, 'en');
    assert.deepEqual(snap.buttons.map(b => b.action), ['translate', 'more', 'close']);
    assert.equal(snap.buttons[0].text, 'Translate');
    assertNoForbidden(snap.text, 'kOffered');

    // Solid rects reported after first update and match bar bounds.
    const rectCalls = await calls(page, 'setSolidRects');
    assert.ok(rectCalls.length >= 1, 'Must report solid rects after update');
    const lastRects = rectCalls.at(-1).values[0];
    assert.equal(lastRects.length, 1);
    assert.ok(Math.abs(lastRects[0].width - snap.rect.width) <= 2);

    // Click Translate -> translate() called.
    await clearCalls(page);
    await page.evaluate(`document.querySelector('[data-action=translate]').click()`);
    assert.equal((await calls(page, 'translate')).length, 1);

    // 2. Menu (opened inside bar, mutual exclusion & pivot note)
    await push(page, makeModel({
      targetLang: 'de',
      alwaysTranslateLang: true,
      neverTranslateLang: false,
      neverTranslateSite: false,
      usingPivot: true,
    }));
    await page.evaluate(`document.querySelector('[data-action=more]').click()`);
    await sleep(30);
    snap = await readBar(page);
    assert.equal(snap.hasMenu, true);
    const menuButtons = snap.buttons.filter(b => b.role === 'menuitemcheckbox');
    assert.deepEqual(menuButtons.map(b => b.text), [
      'Always translate French',
      'Never translate French',
      'Never on lemonde.fr',
    ]);
    assert.equal(menuButtons[0].ariaChecked, 'true');
    assert.equal(menuButtons[1].ariaChecked, 'false');
    assert.equal(menuButtons[2].ariaChecked, 'false');
    assert.equal(
        snap.menuNote,
        'French to German goes through English. The result can be less exact.');
    assertNoForbidden(snap.text, 'menu');

    await clearCalls(page);
    await page.evaluate(`document.querySelector('[data-action=never-lang]').click()`);
    await page.evaluate(`document.querySelector('[data-action=always-lang]').click()`);
    await page.evaluate(`document.querySelector('[data-action=never-site]').click()`);
    assert.deepEqual((await calls(page, 'setNeverTranslateLanguage'))[0].values, [true]);
    assert.deepEqual((await calls(page, 'setAlwaysTranslateLanguage'))[0].values, [false]);
    assert.deepEqual((await calls(page, 'setNeverTranslateSite'))[0].values, [true]);
    // Close menu again.
    await page.evaluate(`document.querySelector('[data-action=more]').click()`);

    // 3. No source language ("Choose language" -> English; Translate appears after choice)
    await push(page, makeModel({sourceLang: '', detectedLang: ''}));
    snap = await readBar(page);
    assert.equal(snap.state, 'choose');
    assert.equal(snap.selects[0].empty, true);
    assert.equal(snap.selects[0].options[0].text, 'Choose language');
    assert.deepEqual(snap.buttons.map(b => b.action), ['close']);
    assertNoForbidden(snap.text, 'choose');

    await clearCalls(page);
    await page.evaluate(`(() => {
      const sel = document.querySelector('[data-field=source]');
      sel.value = 'fr';
      sel.dispatchEvent(new Event('change', {bubbles: true}));
    })()`);
    assert.deepEqual((await calls(page, 'selectLanguages'))[0].values, ['fr', 'en']);
    await push(page, makeModel({sourceLang: 'fr', detectedLang: ''}));
    snap = await readBar(page);
    assert.equal(snap.state, 'offered');
    assert.equal(snap.buttons[0].text, 'Translate');

    // 4. can_translate false ("Open cannot translate Icelandic yet")
    await push(page, makeModel({sourceLang: 'is', detectedLang: 'is', canTranslate: false}));
    snap = await readBar(page);
    assert.equal(snap.state, 'unsupported');
    assert.equal(snap.text, 'Open cannot translate Icelandic yet');
    assert.equal(snap.rowHeight, 44);
    assert.deepEqual(snap.buttons.map(b => b.action), ['close']);
    assertNoForbidden(snap.text, 'unsupported');

    // 5. kNeedsDownload (one file, then two files)
    const mb = 1024 * 1024;
    await push(page, makeModel({
      state: State.kNeedsDownload,
      downloadBytes: 25 * mb,
      usingPivot: false,
    }));
    snap = await readBar(page);
    assert.equal(snap.state, 'needs-download');
    assert.equal(snap.rowWidth, 340);
    assert.equal(snap.rowHeight, 56);
    assert.ok(snap.text.includes('Get French, 25 MB'));
    assert.ok(snap.text.includes('Once, for offline use.'));
    assert.deepEqual(snap.buttons.map(b => b.action), ['download', 'close']);
    assertNoForbidden(snap.text, 'needs-download-1');

    await clearCalls(page);
    await page.evaluate(`document.querySelector('[data-action=download]').click()`);
    assert.equal((await calls(page, 'confirmDownload')).length, 1);

    await push(page, makeModel({
      state: State.kNeedsDownload,
      targetLang: 'de',
      downloadBytes: 50 * mb,
      usingPivot: true,
    }));
    snap = await readBar(page);
    assert.ok(snap.text.includes('Get French and German, 50 MB'));
    assertNoForbidden(snap.text, 'needs-download-2');

    // 6. kDownloading (fill, MB progress, Cancel, polite announcement every 25%)
    await push(page, makeModel({
      state: State.kDownloading,
      downloadBytes: 25 * mb,
      downloadedBytes: 2 * mb,
      downloadProgress: 0.08,
    }));
    snap = await readBar(page);
    assert.equal(snap.state, 'downloading');
    assert.equal(snap.rowWidth, 340);
    assert.equal(snap.rowHeight, 56);
    assert.equal(snap.fillDone, '0.08');
    assert.equal(snap.liveText, 'Getting French');
    assert.deepEqual(snap.buttons.map(b => b.action), ['cancel']);
    assertNoForbidden(snap.text, 'downloading');

    // Progress at 16% -> no announcement yet (same 0% bucket).
    await push(page, makeModel({
      state: State.kDownloading,
      downloadBytes: 25 * mb,
      downloadedBytes: 4 * mb,
      downloadProgress: 0.16,
    }));
    snap = await readBar(page);
    assert.equal(snap.liveText, 'Getting French');

    // Progress at 28% -> announces 25%.
    await push(page, makeModel({
      state: State.kDownloading,
      downloadBytes: 25 * mb,
      downloadedBytes: 7 * mb,
      downloadProgress: 0.28,
    }));
    snap = await readBar(page);
    assert.equal(snap.liveText, 'Getting French, 25%');

    // Progress at 64% (16 of 25 MB) -> announces 50%.
    await push(page, makeModel({
      state: State.kDownloading,
      downloadBytes: 25 * mb,
      downloadedBytes: 16 * mb,
      downloadProgress: 0.64,
    }));
    snap = await readBar(page);
    assert.equal(snap.fillDone, '0.64');
    assert.ok(snap.text.includes('16 of 25 MB'));
    assert.equal(snap.liveText, 'Getting French, 50%');

    await clearCalls(page);
    await page.evaluate(`document.querySelector('[data-action=cancel]').click()`);
    assert.equal((await calls(page, 'cancelDownload')).length, 1);

    // 7. kTranslating (switch target pressed + breathing icon 1.2s)
    await push(page, makeModel({state: State.kTranslating}));
    snap = await readBar(page);
    assert.equal(snap.state, 'translating');
    assert.equal(snap.switchClass, 'switch translated');
    assert.equal(snap.switchLabel, 'Language of this page');
    assert.equal(snap.glyphBreathing, true);
    assert.equal(snap.glyphAnim, 'open-translate-breathe');
    assert.equal(snap.glyphDur, '1.2s');
    assert.equal(snap.buttons[0].ariaPressed, 'false');
    assert.equal(snap.buttons[1].ariaPressed, 'true');
    assertNoForbidden(snap.text, 'translating');

    // 8. kTranslated (switch target pressed, no breathing icon)
    await push(page, makeModel({state: State.kTranslated}));
    snap = await readBar(page);
    assert.equal(snap.state, 'translated');
    assert.equal(snap.switchClass, 'switch translated');
    assert.equal(snap.glyphBreathing, false);
    assert.equal(snap.buttons[0].text, 'French');
    assert.equal(snap.buttons[0].ariaPressed, 'false');
    assert.equal(snap.buttons[1].text, 'English');
    assert.equal(snap.buttons[1].ariaPressed, 'true');
    assertNoForbidden(snap.text, 'translated');

    // 9. original shown (click French -> showOriginal(), controller sends kOffered)
    await clearCalls(page);
    await page.evaluate(`document.querySelector('[data-action=original]').click()`);
    assert.equal((await calls(page, 'showOriginal')).length, 1);
    await push(page, makeModel({state: State.kOffered}));
    snap = await readBar(page);
    assert.equal(snap.state, 'original');
    assert.equal(snap.switchClass, 'switch');
    assert.equal(snap.buttons[0].ariaPressed, 'true');
    assert.equal(snap.buttons[1].ariaPressed, 'false');
    assertNoForbidden(snap.text, 'original');

    // Click English in original state -> translate() called.
    await clearCalls(page);
    await page.evaluate(`document.querySelector('[data-action=translate]').click()`);
    assert.equal((await calls(page, 'translate')).length, 1);

    // 10. kFailed: network, damaged file, engine stopped
    await push(page, makeModel({
      state: State.kFailed,
      errorCode: Err.kOfflineOrNetwork,
      errorMessage: 'Bergamot engine model error',
    }));
    snap = await readBar(page);
    assert.equal(snap.state, 'failed');
    assert.equal(snap.failed, true);
    assert.equal(snap.rowWidth, 340);
    assert.equal(snap.rowHeight, 56);
    assert.ok(snap.text.includes('French did not arrive'));
    assert.ok(snap.text.includes('Check your connection.'));
    assert.equal(snap.buttons[0].text, 'Try again');
    assertNoForbidden(snap.text, 'failed-network');

    await clearCalls(page);
    await page.evaluate(`document.querySelector('[data-action=retry]').click()`);
    assert.equal((await calls(page, 'retry')).length, 1);

    await push(page, makeModel({
      state: State.kFailed,
      errorCode: Err.kHashMismatch,
    }));
    snap = await readBar(page);
    assert.ok(snap.text.includes('The file was damaged.'));
    assertNoForbidden(snap.text, 'failed-hash');

    await push(page, makeModel({
      state: State.kFailed,
      errorCode: Err.kEngineCrashed,
    }));
    snap = await readBar(page);
    assert.ok(snap.text.includes('The translation stopped.'));
    assertNoForbidden(snap.text, 'failed-engine');

    assert.deepEqual(page.errors, []);
  } finally {
    await page.close();
  }
}

async function flowKeysAndFocus() {
  // Pointer open: must NOT take focus.
  const pointerPage = await openBar('focus=0');
  try {
    await push(pointerPage, makeModel());
    const snap = await readBar(pointerPage);
    assert.equal(snap.focusInBar, false, 'Pointer-opened bar must not steal focus');
  } finally {
    await pointerPage.close();
  }

  // Keyboard/menu open: MUST take focus, Enter triggers main button, Tab order = visual order, Escape closes.
  const keyPage = await openBar('focus=1');
  try {
    await push(keyPage, makeModel());
    let snap = await readBar(keyPage);
    assert.equal(snap.focusInBar, true, 'Keyboard/menu-opened bar must take focus');

    // Tab order == visual order.
    const lefts = await keyPage.evaluate(`(() => {
      const bar = document.querySelector('[data-open=translate-bar]');
      return [...bar.querySelectorAll('select, button')].map(el => el.getBoundingClientRect().left);
    })()`);
    for (let i = 1; i < lefts.length; i++) {
      assert.ok(lefts[i] >= lefts[i - 1], `Tab order must match visual order: ${lefts}`);
    }

    // Enter on open bar triggers Translate.
    await clearCalls(keyPage);
    await keyPage.send('Input.dispatchKeyEvent', {type: 'keyDown', key: 'Enter', code: 'Enter', windowsVirtualKeyCode: 13});
    await keyPage.send('Input.dispatchKeyEvent', {type: 'keyUp', key: 'Enter', code: 'Enter', windowsVirtualKeyCode: 13});
    await sleep(30);
    assert.equal((await calls(keyPage, 'translate')).length, 1, 'Enter must activate main button');

    // Escape closes and calls dismiss().
    await clearCalls(keyPage);
    await keyPage.send('Input.dispatchKeyEvent', {type: 'keyDown', key: 'Escape', code: 'Escape', windowsVirtualKeyCode: 27});
    await keyPage.send('Input.dispatchKeyEvent', {type: 'keyUp', key: 'Escape', code: 'Escape', windowsVirtualKeyCode: 27});
    await sleep(30);
    snap = await readBar(keyPage);
    assert.equal(snap.closing, true, 'Escape must start closing fade');
    assert.equal((await calls(keyPage, 'dismiss')).length, 1, 'Escape must call dismiss');
    assert.deepEqual(keyPage.errors, []);
  } finally {
    await keyPage.close();
  }
}

async function flowAutoLeaveAndPause() {
  // 1. Auto-leaves when neither hovered nor focused.
  const p1 = await openBar('focus=0&autoLeaveMs=400');
  try {
    await clearCalls(p1);
    await push(p1, makeModel({state: State.kTranslated}), {wait: false});
    await sleep(150);
    assert.equal((await calls(p1, 'dismiss')).length, 0, 'Must not dismiss before timer');
    await sleep(450);
    assert.equal((await calls(p1, 'dismiss')).length, 1, 'Must auto-dismiss after timer');
    assert.equal((await readBar(p1)).closing, true);
  } finally {
    await p1.close();
  }

  // 2. Pointer hover stops auto-leave; pointer leave restarts it.
  const p2 = await openBar('focus=0&autoLeaveMs=400');
  try {
    await clearCalls(p2);
    await push(p2, makeModel({state: State.kTranslated}), {wait: false});
    const r = (await readBar(p2)).rect;
    await p2.send('Input.dispatchMouseEvent', {
      type: 'mouseMoved', x: Math.round(r.left + r.width / 2), y: Math.round(r.top + r.height / 2),
    });
    await sleep(600);
    assert.equal((await calls(p2, 'dismiss')).length, 0, 'Pointer on bar must stop auto-leave');
    await p2.send('Input.dispatchMouseEvent', {type: 'mouseMoved', x: 5, y: 300});
    await sleep(600);
    assert.equal((await calls(p2, 'dismiss')).length, 1, 'Auto-leave must resume after pointer leaves');
  } finally {
    await p2.close();
  }

  // 3. Focus stops auto-leave; blur restarts it; original shown does NOT auto-leave.
  const p3 = await openBar('focus=1&autoLeaveMs=400');
  try {
    await clearCalls(p3);
    await push(p3, makeModel({state: State.kTranslated}), {wait: false});
    await sleep(600);
    assert.equal((await calls(p3, 'dismiss')).length, 0, 'Focus inside bar must stop auto-leave');

    // Click French -> original shown -> blur focus -> must NOT auto-leave!
    await p3.evaluate(`document.querySelector('[data-action=original]').click()`);
    await push(p3, makeModel({state: State.kOffered}), {wait: false});
    await p3.evaluate(`document.activeElement?.blur()`);
    await clearCalls(p3);
    await sleep(600);
    assert.equal((await calls(p3, 'dismiss')).length, 0, 'Original shown must not auto-leave');

    // Back to kTranslated without focus -> now auto-leaves.
    await push(p3, makeModel({state: State.kTranslated}), {wait: false});
    await sleep(600);
    assert.equal((await calls(p3, 'dismiss')).length, 1, 'kTranslated without focus must auto-leave');
  } finally {
    await p3.close();
  }
}

async function flowPrivateWindow() {
  const page = await openBar();
  try {
    for (const model of [
      makeModel({isPrivateWindow: true, state: State.kOffered}),
      makeModel({isPrivateWindow: true, state: State.kTranslating}),
      makeModel({isPrivateWindow: true, state: State.kTranslated}),
    ]) {
      await push(page, model);
      const snap = await readBar(page);
      assert.equal(snap.buttons.some(b => b.action === 'more'), false,
                   `Private window must have no menu button in ${snap.state}`);
      assert.equal(snap.hasMenu, false);
    }
    assert.deepEqual(page.errors, []);
  } finally {
    await page.close();
  }
}

async function flowLongNamesAndNarrow360() {
  const page = await openBar('', {width: 360, height: 320});
  try {
    const longLangs = [
      {code: 'pt-BR', name: 'Portuguese (Brazil) Very Long Name'},
      {code: 'zh-CN', name: 'Chinese (Simplified, Mainland China)'},
    ];
    const mb = 1024 * 1024;
    const cases = [
      makeModel({sourceLang: 'pt-BR', targetLang: 'zh-CN', detectedLang: 'pt-BR',
                 sourceLanguages: longLangs, targetLanguages: longLangs}),
      makeModel({state: State.kNeedsDownload, sourceLang: 'pt-BR', targetLang: 'zh-CN',
                 detectedLang: 'pt-BR', sourceLanguages: longLangs, targetLanguages: longLangs,
                 downloadBytes: 50 * mb, usingPivot: true}),
      makeModel({state: State.kDownloading, sourceLang: 'pt-BR', targetLang: 'zh-CN',
                 detectedLang: 'pt-BR', sourceLanguages: longLangs, targetLanguages: longLangs,
                 downloadBytes: 50 * mb, downloadedBytes: 25 * mb, downloadProgress: 0.5, usingPivot: true}),
      makeModel({state: State.kTranslated, sourceLang: 'pt-BR', targetLang: 'zh-CN',
                 detectedLang: 'pt-BR', sourceLanguages: longLangs, targetLanguages: longLangs}),
      makeModel({state: State.kFailed, errorCode: Err.kOfflineOrNetwork,
                 sourceLang: 'pt-BR', targetLang: 'zh-CN', detectedLang: 'pt-BR',
                 sourceLanguages: longLangs, targetLanguages: longLangs}),
    ];
    for (const model of cases) {
      await push(page, model);
      await settle(page);
      const fit = await page.evaluate(`(() => {
        const bar = document.querySelector('[data-open=translate-bar]');
        const r = bar.getBoundingClientRect();
        const clipped = [...bar.querySelectorAll('button')].some(b => {
          const br = b.getBoundingClientRect();
          return br.left < r.left - 0.5 || br.right > r.right + 0.5 || br.width < 10;
        });
        return {state: bar.dataset.state, left: r.left, right: r.right, width: r.width, clipped};
      })()`);
      assert.ok(fit.left >= 9.5 && fit.right <= 350.5,
                `Bar must fit inside 360px pane with 10px margin (${fit.state}): ${JSON.stringify(fit)}`);
      assert.equal(fit.clipped, false, `Buttons must not clip in 360px pane (${fit.state})`);
    }
    assert.deepEqual(page.errors, []);
  } finally {
    await page.close();
  }
}

async function flowReducedMotion() {
  const page = await openBar('', {reducedMotion: true});
  try {
    await push(page, makeModel());
    const enterStyle = await page.evaluate(`(() => {
      const bar = document.querySelector('[data-open=translate-bar]');
      const cs = getComputedStyle(bar);
      return {anim: cs.animationName, dur: cs.animationDuration};
    })()`);
    assert.equal(enterStyle.anim, 'open-translate-fade-in');
    assert.equal(enterStyle.dur, '0.1s');

    await push(page, makeModel({state: State.kTranslating}));
    const snap = await readBar(page);
    assert.equal(snap.glyphAnim, 'none', 'Breathing icon must stop under reduced motion');

    await page.evaluate(`window.send('close')`);
    const leaveStyle = await page.evaluate(`(() => {
      const bar = document.querySelector('[data-open=translate-bar]');
      const cs = getComputedStyle(bar);
      return {anim: cs.animationName, dur: cs.animationDuration};
    })()`);
    assert.equal(leaveStyle.anim, 'open-translate-leave');
    assert.equal(leaveStyle.dur, '0.1s');
    assert.deepEqual(page.errors, []);
  } finally {
    await page.close();
  }
}

async function flowRtlAndLeftSide() {
  const page = await openBar('side=left');
  try {
    await page.evaluate(`document.documentElement.dir = 'rtl'`);
    await push(page, makeModel());
    const rtl = await page.evaluate(`(() => {
      const bar = document.querySelector('[data-open=translate-bar]');
      const r = bar.getBoundingClientRect();
      const arrow = bar.querySelector('.arrow');
      const select0 = bar.querySelector('[data-field=source]');
      const closeBtn = bar.querySelector('[data-action=close]');
      return {
        side: bar.getAttribute('side'),
        left: Math.round(r.left),
        arrowTransform: getComputedStyle(arrow).transform,
        sourceRightOfClose: select0.getBoundingClientRect().left > closeBtn.getBoundingClientRect().left,
      };
    })()`);
    assert.equal(rtl.side, 'left');
    assert.equal(rtl.left, 10, 'When sidebar is on right, bar sits 10px from left');
    assert.equal(rtl.sourceRightOfClose, true, 'RTL reverses visual row order');
    assert.notEqual(rtl.arrowTransform, 'none', 'RTL mirrors arrow');

    const mb = 1024 * 1024;
    await push(page, makeModel({
      state: State.kDownloading, downloadBytes: 25 * mb, downloadedBytes: 16 * mb, downloadProgress: 0.64,
    }));
    const fillOrigin = await page.evaluate(
        `getComputedStyle(document.querySelector('.fill'), '::before').transformOrigin`);
    const fillWidth = await page.evaluate(`document.querySelector('.fill').getBoundingClientRect().width`);
    const originX = parseFloat(fillOrigin.split(' ')[0]);
    assert.ok(Math.abs(originX - fillWidth) < 2, `RTL fill must originate from right (${originX} vs ${fillWidth})`);

    await push(page, makeModel({state: State.kTranslated}));
    const switchBefore = await page.evaluate(
        `getComputedStyle(document.querySelector('.switch'), '::before').transform`);
    assert.ok(switchBefore.includes('-'), `RTL translated switch thumb must shift left: ${switchBefore}`);
    assert.deepEqual(page.errors, []);
  } finally {
    await page.close();
  }
}

async function flowContrastLightAndDark() {
  const mb = 1024 * 1024;
  const states = [
    ['offered', makeModel()],
    ['choose', makeModel({sourceLang: '', detectedLang: ''})],
    ['unsupported', makeModel({sourceLang: 'is', detectedLang: 'is', canTranslate: false})],
    ['needs-download', makeModel({state: State.kNeedsDownload, downloadBytes: 25 * mb})],
    ['downloading', makeModel({state: State.kDownloading, downloadBytes: 25 * mb, downloadedBytes: 16 * mb, downloadProgress: 0.64})],
    ['translated', makeModel({state: State.kTranslated})],
    ['failed', makeModel({state: State.kFailed, errorCode: Err.kOfflineOrNetwork})],
    ['partial-failed', makeModel({state: State.kFailed, errorCode: Err.kEngineCrashed, translatedPieces: 12, totalPieces: 40})],
    ['menu', makeModel({targetLang: 'de', alwaysTranslateLang: true, usingPivot: true})],
  ];

  for (const scheme of ['light', 'dark']) {
    const page = await openBar('', {media: {'prefers-color-scheme': scheme}});
    try {
      for (const [name, model] of states) {
        await push(page, model);
        if (name === 'menu') {
          await page.evaluate(`document.querySelector('[data-action=more]')?.click()`);
        }
        await settle(page);
        const checks = await page.evaluate(`(() => {
          const canvas = document.createElement('canvas');
          canvas.width = canvas.height = 1;
          const ctx = canvas.getContext('2d', {willReadFrequently: true});
          function composite(layers) {
            ctx.clearRect(0, 0, 1, 1);
            for (const color of layers) {
              ctx.fillStyle = color;
              ctx.fillRect(0, 0, 1, 1);
            }
            const [r, g, b] = ctx.getImageData(0, 0, 1, 1).data;
            return [r, g, b];
          }
          function bgLayersOf(el) {
            const chain = [];
            for (let cur = el; cur; cur = cur.parentElement) chain.push(cur);
            chain.reverse();
            const layers = [${scheme === 'light' ? "'#fff'" : "'#17181b'"}];
            for (const node of chain) {
              const bg = getComputedStyle(node).backgroundColor;
              if (bg && bg !== 'rgba(0, 0, 0, 0)' && bg !== 'transparent') layers.push(bg);
              if (node.classList.contains('switch') && el.getAttribute('aria-pressed') === 'true') {
                const thumb = getComputedStyle(node, '::before').backgroundColor;
                if (thumb && thumb !== 'rgba(0, 0, 0, 0)') layers.push(thumb);
              }
            }
            if (document.querySelector('.fill') && !el.classList.contains('do')) {
              const fillBg = getComputedStyle(document.querySelector('.fill'), '::before').backgroundColor;
              if (fillBg && fillBg !== 'rgba(0, 0, 0, 0)') layers.push(fillBg);
            }
            return layers;
          }
          function lum(c) {
            const lin = v => {
              const s = v / 255;
              return s <= 0.03928 ? s / 12.92 : Math.pow((s + 0.055) / 1.055, 2.4);
            };
            return 0.2126 * lin(c[0]) + 0.7152 * lin(c[1]) + 0.0722 * lin(c[2]);
          }
          function ratio(a, b) {
            const l1 = lum(a), l2 = lum(b);
            return (Math.max(l1, l2) + 0.05) / (Math.min(l1, l2) + 0.05);
          }
          const bar = document.querySelector('[data-open=translate-bar]');
          const targets = [...bar.querySelectorAll('select, button, b, small, p')].filter(el => {
            return el.textContent.trim().length > 0 && el.checkVisibility({visibilityProperty: true});
          });
          return targets.map(el => {
            const layers = bgLayersOf(el);
            const bg = composite(layers);
            const fg = composite([...layers, getComputedStyle(el).color]);
            return {
              text: el.textContent.trim(),
              tag: el.tagName,
              ratio: Number(ratio(fg, bg).toFixed(2)),
            };
          });
        })()`);
        assert.ok(checks.length > 0, `Expected text elements in ${scheme}/${name}`);
        for (const item of checks) {
          assert.ok(item.ratio >= 4.5,
                    `Contrast ${item.ratio} < 4.5 in ${scheme}/${name} for "${item.text}" (${item.tag})`);
        }

        // Measure single-line text boxes against the middle of their row (<= 0.5 px).
        const alignChecks = await page.evaluate(`(() => {
          const bar = document.querySelector('[data-open=translate-bar]');
          const row = bar.querySelector('.row');
          const rowRect = row.getBoundingClientRect();
          const rowMid = (rowRect.top + rowRect.bottom) / 2;
          const out = [];
          function measureText(container, el, label) {
            const cr = container.getBoundingClientRect();
            const mid = (cr.top + cr.bottom) / 2;
            const tw = document.createTreeWalker(el, NodeFilter.SHOW_TEXT);
            let tn = tw.nextNode();
            while (tn && !tn.textContent.trim()) tn = tw.nextNode();
            if (!tn) return;
            const rng = document.createRange();
            rng.selectNodeContents(tn);
            const tr = rng.getBoundingClientRect();
            if (tr.height <= 0) return;
            const textMid = (tr.top + tr.bottom) / 2;
            out.push({label, diff: Number((textMid - mid).toFixed(2)), textMid, mid});
          }
          if (!row.classList.contains('two')) {
            for (const el of row.querySelectorAll('.do, .arrow, .switch button, .say b')) {
              if (el.checkVisibility({visibilityProperty: true})) {
                measureText(row, el, el.className || el.tagName);
              }
            }
            for (const sel of row.querySelectorAll('select.lang')) {
              if (!sel.checkVisibility({visibilityProperty: true})) continue;
              const sr = sel.getBoundingClientRect();
              const selMid = (sr.top + sr.bottom) / 2;
              const lh = getComputedStyle(sel).lineHeight;
              out.push({
                label: 'select.lang',
                diff: Number((selMid - rowMid).toFixed(2)),
                lineHeight: lh,
              });
            }
          }
          for (const btn of bar.querySelectorAll('.menu button')) {
            if (btn.checkVisibility({visibilityProperty: true})) {
              measureText(btn, btn, 'menu button');
            }
          }
          return out;
        })()`);
        for (const a of alignChecks) {
          assert.ok(
              Math.abs(a.diff) <= 0.5,
              `Vertical text offset ${a.diff}px (> 0.5px) in ${scheme}/${name} for ${a.label}`);
          if (a.label === 'select.lang') {
            assert.equal(a.lineHeight, 'normal',
                         `select.lang line-height must be normal in ${scheme}/${name}`);
          }
        }
      }
      assert.deepEqual(page.errors, []);
    } finally {
      await page.close();
    }
  }
}

async function captureComparisonSheets() {
  mkdirSync(kOutDir, {recursive: true});
  const root = ensureBuilt();
  const mb = 1024 * 1024;

  // Build an HTML sheet that mounts the REAL render.js + translate.css + tokens.css
  // for all 9 design states in the exact 2-column layout of make.mjs.
  for (const scheme of ['light', 'dark']) {
    writeFileSync(join(root, `overlays/translate/sheet-${scheme}.html`), `<!doctype html>
<html lang="en" scheme="${scheme}">
<meta charset="utf-8">
<link rel="stylesheet" href="/tokens.css">
<link rel="stylesheet" href="/overlays/translate/translate.css">
<style>
  :root { color-scheme: ${scheme}; }
  body {
    margin: 0;
    padding: 28px;
    width: 940px;
    background: ${scheme === 'light' ? '#fff' : '#17181b'};
    display: grid;
    grid-template-columns: 1fr 1fr;
    gap: 26px 24px;
    align-items: start;
  }
  figure { margin: 0; }
  figcaption {
    font: 11px system-ui;
    color: ${scheme === 'light' ? '#777' : '#999'};
    margin-bottom: 10px;
  }
  .slot { position: relative; }
  .slot[data-open='translate-overlay'] {
    position: static;
    inset: auto;
    pointer-events: auto;
  }
  .slot .bar {
    position: relative;
    top: auto;
    right: auto;
    left: auto;
    animation: none;
  }
</style>
<body>
<script type="module">
import {mountTranslateBar} from '/overlays/translate/render.js';
const noop = {
  selectLanguages() {}, translate() {}, confirmDownload() {}, cancelDownload() {},
  showOriginal() {}, retry() {}, setAlwaysTranslateLanguage() {},
  setNeverTranslateLanguage() {}, setNeverTranslateSite() {}, dismiss() {},
};
const langs = ${JSON.stringify(kLanguages)};
const base = ${JSON.stringify(makeModel())};
const M = o => ({...base, sourceLanguages: langs, targetLanguages: langs, ...o});
const items = [
  ['Opened from the icon', M({})],
  ['First time with this language', M({state: ${State.kNeedsDownload}, downloadBytes: ${25 * mb}})],
  ['Download', M({state: ${State.kDownloading}, downloadBytes: ${25 * mb}, downloadedBytes: ${16 * mb}, downloadProgress: 0.64})],
  ['Translated. Leaves after 4 seconds', M({state: ${State.kTranslated}})],
  ['The original again', M({state: ${State.kTranslated}}), 'original'],
  ['Language not known', M({sourceLang: '', detectedLang: ''})],
  ['No language file for it', M({sourceLang: 'is', detectedLang: 'is', canTranslate: false})],
  ['Download failed', M({state: ${State.kFailed}, errorCode: ${Err.kOfflineOrNetwork}})],
  ['Menu', M({targetLang: 'de', alwaysTranslateLang: true, usingPivot: true}), 'menu'],
];
for (const [label, model, extra] of items) {
  const fig = document.createElement('figure');
  const cap = document.createElement('figcaption');
  cap.textContent = label;
  const slot = document.createElement('div');
  slot.className = 'slot';
  fig.append(cap, slot);
  document.body.append(fig);
  const ctrl = mountTranslateBar(slot, noop, {autoLeaveMs: 60000});
  ctrl.render(model);
  if (extra === 'original') {
    slot.querySelector('[data-action=original]').click();
    ctrl.render(M({state: ${State.kOffered}}));
  }
  if (extra === 'menu') {
    slot.querySelector('[data-action=more]').click();
  }
}
</script>
</body>
</html>`);

    const page = await openPage(`overlays/translate/sheet-${scheme}.html`, {
      root: kWeb,
      built: root,
      width: 996,
      height: 700,
      scale: 2,
      media: {'prefers-color-scheme': scheme},
    });
    try {
      await sleep(300);
      const height = await page.evaluate(`Math.ceil(document.body.scrollHeight)`);
      await page.send('Emulation.setDeviceMetricsOverride', {
        width: 996, height, deviceScaleFactor: 2, mobile: false,
      });
      await sleep(100);
      const png = await page.screenshot();
      const outPath = join(kOutDir, `states-${scheme}-2x.png`);
      writeFileSync(outPath, png);

      // Side-by-side comparison next to the design drawing.
      const refPath = join(kRefDir, `states-${scheme}.png`);
      const refB64 = readFileSync(refPath).toString('base64');
      const liveB64 = png.toString('base64');
      writeFileSync(join(root, `overlays/translate/compare-${scheme}.html`), `<!doctype html>
<meta charset="utf-8">
<style>
  body { margin: 0; padding: 16px; background: ${scheme === 'light' ? '#ececec' : '#0c0d10'}; font: 600 13px system-ui; color: ${scheme === 'light' ? '#222' : '#eee'}; }
  .grid { display: grid; grid-template-columns: 1fr 1fr; gap: 16px; align-items: start; }
  figure { margin: 0; }
  figcaption { margin-bottom: 8px; }
  img { display: block; width: 100%; height: auto; border: 1px solid ${scheme === 'light' ? '#ccc' : '#333'}; }
</style>
<div class="grid">
  <figure><figcaption>Design reference (${scheme})</figcaption><img src="data:image/png;base64,${refB64}"></figure>
  <figure><figcaption>Live render (${scheme}, 2x)</figcaption><img src="data:image/png;base64,${liveB64}"></figure>
</div>`);
      const cmp = await openPage(`overlays/translate/compare-${scheme}.html`, {
        root: kWeb, built: root, width: 1600, height: 700, scale: 1,
      });
      try {
        await sleep(150);
        const cmpH = await cmp.evaluate(`Math.ceil(document.body.scrollHeight)`);
        await cmp.send('Emulation.setDeviceMetricsOverride', {
          width: 1600, height: cmpH, deviceScaleFactor: 1, mobile: false,
        });
        await sleep(80);
        writeFileSync(join(kOutDir, `compare-${scheme}-2x.png`), await cmp.screenshot());
      } finally {
        await cmp.close();
      }
      assert.deepEqual(page.errors, []);
    } finally {
      await page.close();
    }

    // Also capture kTranslating state at 2x (on opaque sheet background).
    writeFileSync(join(root, `overlays/translate/translating-${scheme}.html`), `<!doctype html>
<html lang="en" scheme="${scheme}">
<meta charset="utf-8">
<link rel="stylesheet" href="/tokens.css">
<link rel="stylesheet" href="/overlays/translate/translate.css">
<style>
  :root { color-scheme: ${scheme}; }
  body { margin: 0; padding: 20px; background: ${scheme === 'light' ? '#fff' : '#17181b'}; }
  .slot[data-open='translate-overlay'] { position: static; inset: auto; pointer-events: auto; }
  .slot .bar { position: relative; top: auto; right: auto; left: auto; animation: none; }
</style>
<body>
<div class="slot"></div>
<script type="module">
import {mountTranslateBar} from '/overlays/translate/render.js';
const noop = {
  selectLanguages() {}, translate() {}, confirmDownload() {}, cancelDownload() {},
  showOriginal() {}, retry() {}, setAlwaysTranslateLanguage() {},
  setNeverTranslateLanguage() {}, setNeverTranslateSite() {}, dismiss() {},
};
const ctrl = mountTranslateBar(document.querySelector('.slot'), noop, {autoLeaveMs: 60000});
ctrl.render(${JSON.stringify(makeModel({state: State.kTranslating}))});
</script>
</body>
</html>`);
    const tr = await openPage(`overlays/translate/translating-${scheme}.html`, {
      root: kWeb, built: root, width: 360, height: 100, scale: 2,
      media: {'prefers-color-scheme': scheme},
    });
    try {
      await sleep(150);
      writeFileSync(join(kOutDir, `translating-${scheme}-2x.png`), await tr.screenshot());
    } finally {
      await tr.close();
    }

    // Capture item 10: mid-translation failure with "Show original" + "Try again".
    writeFileSync(join(root, `overlays/translate/partial-failure-${scheme}.html`), `<!doctype html>
<html lang="en" scheme="${scheme}">
<meta charset="utf-8">
<link rel="stylesheet" href="/tokens.css">
<link rel="stylesheet" href="/overlays/translate/translate.css">
<style>
  :root { color-scheme: ${scheme}; }
  body { margin: 0; padding: 20px; background: ${scheme === 'light' ? '#fff' : '#17181b'}; }
  .slot[data-open='translate-overlay'] { position: static; inset: auto; pointer-events: auto; }
  .slot .bar { position: relative; top: auto; right: auto; left: auto; animation: none; }
</style>
<body>
<div class="slot"></div>
<script type="module">
import {mountTranslateBar} from '/overlays/translate/render.js';
const noop = {
  selectLanguages() {}, translate() {}, confirmDownload() {}, cancelDownload() {},
  showOriginal() {}, retry() {}, setAlwaysTranslateLanguage() {},
  setNeverTranslateLanguage() {}, setNeverTranslateSite() {}, dismiss() {},
};
const ctrl = mountTranslateBar(document.querySelector('.slot'), noop, {autoLeaveMs: 60000});
ctrl.render(${JSON.stringify(makeModel({
      state: State.kFailed,
      errorCode: Err.kEngineCrashed,
      translatedPieces: 12,
      totalPieces: 40,
    }))});
</script>
</body>
</html>`);
    const pf = await openPage(`overlays/translate/partial-failure-${scheme}.html`, {
      root: kWeb, built: root, width: 440, height: 100, scale: 2,
      media: {'prefers-color-scheme': scheme},
    });
    try {
      await sleep(150);
      writeFileSync(join(kOutDir, `partial-failure-${scheme}-2x.png`), await pf.screenshot());
    } finally {
      await pf.close();
    }
  }
}

async function flowPartialFailureShowOriginal() {
  const page = await openBar('', {width: 440, height: 220});
  try {
    // Mid-translation failure with applied text -> "Show original" before "Try again".
    await push(page, makeModel({
      state: State.kFailed,
      errorCode: Err.kEngineCrashed,
      translatedPieces: 12,
      totalPieces: 40,
    }));
    await settle(page);
    let snap = await readBar(page);
    assert.equal(snap.state, 'failed');
    assert.equal(snap.failed, true);
    assert.deepEqual(snap.buttons.map(b => b.action), ['original', 'retry', 'close']);
    assert.equal(snap.buttons[0].text, 'Show original');
    assert.equal(snap.buttons[0].cls, 'do quiet');
    assert.equal(snap.buttons[1].text, 'Try again');
    assert.equal(snap.buttons[1].cls, 'do quiet');
    assert.ok(snap.rect.width <= 400.5, `Bar exceeded 400px: ${snap.rect.width}`);
    assertNoForbidden(snap.text, 'partial-failure');

    // Enter triggers Try again (not Show original).
    await clearCalls(page);
    await page.evaluate(`document.querySelector('[data-open=translate-bar]').focus()`);
    await page.send('Input.dispatchKeyEvent', {type: 'keyDown', key: 'Enter', code: 'Enter'});
    await page.send('Input.dispatchKeyEvent', {type: 'keyUp', key: 'Enter', code: 'Enter'});
    await sleep(30);
    assert.equal((await calls(page, 'retry')).length, 1);
    assert.equal((await calls(page, 'showOriginal')).length, 0);

    // Click Show original -> calls showOriginal().
    await clearCalls(page);
    await page.evaluate(`document.querySelector('[data-action=original]').click()`);
    assert.equal((await calls(page, 'showOriginal')).length, 1);

    // Failure with zero applied pieces -> only Try again + Close.
    await push(page, makeModel({
      state: State.kFailed,
      errorCode: Err.kEngineCrashed,
      translatedPieces: 0,
      totalPieces: 40,
    }));
    await settle(page);
    snap = await readBar(page);
    assert.deepEqual(snap.buttons.map(b => b.action), ['retry', 'close']);

    // Fits inside a 360px narrow pane with Show original visible and clickable.
    await page.send('Emulation.setDeviceMetricsOverride', {
      width: 360, height: 220, deviceScaleFactor: 1, mobile: false,
    });
    await push(page, makeModel({
      state: State.kFailed,
      errorCode: Err.kEngineCrashed,
      translatedPieces: 5,
      totalPieces: 40,
    }));
    await settle(page);
    const narrow = await page.evaluate(`(() => {
      const bar = document.querySelector('[data-open=translate-bar]');
      const br = bar.getBoundingClientRect();
      const orig = bar.querySelector('[data-action=original]').getBoundingClientRect();
      const retry = bar.querySelector('[data-action=retry]').getBoundingClientRect();
      const close = bar.querySelector('[data-action=close]').getBoundingClientRect();
      return {
        barW: br.width,
        origIn: orig.left >= br.left && orig.right <= br.right + 1,
        retryIn: retry.left >= br.left && retry.right <= br.right + 1,
        closeIn: close.left >= br.left && close.right <= br.right + 1,
        ordered: orig.right <= retry.left + 1 && retry.right <= close.left + 1,
      };
    })()`);
    assert.ok(narrow.barW <= 340.5, `360px narrow bar too wide: ${narrow.barW}`);
    assert.ok(narrow.origIn && narrow.retryIn && narrow.closeIn && narrow.ordered,
              `Narrow partial-failure layout broken: ${JSON.stringify(narrow)}`);
    assert.deepEqual(page.errors, []);
  } finally {
    await page.close();
  }
}

async function flowReopenWithAppliedText() {
  const page = await openBar();
  try {
    // Replay the models the controller retains on partial failure and on
    // Back when the pair has disappeared from the language list.
    for (const model of [
      makeModel({state: State.kFailed, errorCode: Err.kEngineCrashed,
                 translatedPieces: 2, totalPieces: 5}),
      makeModel({state: State.kTranslated, canTranslate: false,
                 sourceLanguages: [], targetLanguages: [],
                 translatedPieces: 5, totalPieces: 5}),
    ]) {
      await clearCalls(page);
      await push(page, model);
      await page.evaluate(`document.querySelector('[data-action=close]').click()`);
      assert.equal((await calls(page, 'dismiss')).length, 1);
      await page.evaluate("window.send('close')");
      await settle(page);
      await push(page, model);
      await page.evaluate(`document.querySelector('[data-action=original]').click()`);
      assert.equal((await calls(page, 'showOriginal')).length, 1);
    }
    assert.deepEqual(page.errors, []);
  } finally {
    await page.close();
  }
}

async function flowInPlaceProgressPreservesFocusAndClick() {
  const page = await openBar('', {width: 640, height: 280});
  try {
    // 1. Translating progress ticks keep buttons, focus, and in-flight click.
    await push(page, makeModel({
      state: State.kTranslating,
      translatedPieces: 1,
      totalPieces: 40,
    }));
    await settle(page);
    const origCenter = await page.evaluate(`(() => {
      const btn = document.querySelector('[data-action=original]');
      window.__origBtn = btn;
      btn.focus();
      const r = btn.getBoundingClientRect();
      return {x: Math.round((r.left + r.right) / 2), y: Math.round((r.top + r.bottom) / 2)};
    })()`);

    // Mouse down, progress updates arrive mid-click, then mouse up.
    await clearCalls(page);
    await page.send('Input.dispatchMouseEvent', {
      type: 'mousePressed', x: origCenter.x, y: origCenter.y, button: 'left', clickCount: 1,
    });
    for (const pieces of [5, 14, 27]) {
      await push(page, makeModel({
        state: State.kTranslating,
        translatedPieces: pieces,
        totalPieces: 40,
      }), {wait: false});
    }
    await sleep(30);
    const keptTranslating = await page.evaluate(`({
      sameNode: document.querySelector('[data-action=original]') === window.__origBtn,
      stillFocused: document.activeElement === window.__origBtn,
    })`);
    assert.equal(keptTranslating.sameNode, true, 'Translating progress rebuilt DOM node');
    assert.equal(keptTranslating.stillFocused, true, 'Translating progress dropped focus');
    await page.send('Input.dispatchMouseEvent', {
      type: 'mouseReleased', x: origCenter.x, y: origCenter.y, button: 'left', clickCount: 1,
    });
    await sleep(30);
    assert.equal((await calls(page, 'showOriginal')).length, 1,
                 'Click across translating progress ticks was lost');

    // 2. Downloading progress ticks keep Cancel button, focus, and in-flight click.
    const mb = 1024 * 1024;
    await push(page, makeModel({
      state: State.kDownloading,
      downloadBytes: 25 * mb,
      downloadedBytes: 3 * mb,
      downloadProgress: 0.12,
    }));
    await settle(page);
    const cancelCenter = await page.evaluate(`(() => {
      const btn = document.querySelector('[data-action=cancel]');
      window.__cancelBtn = btn;
      btn.focus();
      const r = btn.getBoundingClientRect();
      return {x: Math.round((r.left + r.right) / 2), y: Math.round((r.top + r.bottom) / 2)};
    })()`);
    await clearCalls(page);
    await page.send('Input.dispatchMouseEvent', {
      type: 'mousePressed', x: cancelCenter.x, y: cancelCenter.y, button: 'left', clickCount: 1,
    });
    for (const p of [0.32, 0.56, 0.78]) {
      await push(page, makeModel({
        state: State.kDownloading,
        downloadBytes: 25 * mb,
        downloadedBytes: Math.round(25 * mb * p),
        downloadProgress: p,
      }), {wait: false});
    }
    await sleep(30);
    const keptDownload = await page.evaluate(`({
      sameNode: document.querySelector('[data-action=cancel]') === window.__cancelBtn,
      stillFocused: document.activeElement === window.__cancelBtn,
      detail: document.querySelector('.say small')?.textContent,
    })`);
    assert.equal(keptDownload.sameNode, true, 'Download progress rebuilt Cancel button');
    assert.equal(keptDownload.stillFocused, true, 'Download progress dropped focus');
    assert.equal(keptDownload.detail, '20 of 25 MB');
    await page.send('Input.dispatchMouseEvent', {
      type: 'mouseReleased', x: cancelCenter.x, y: cancelCenter.y, button: 'left', clickCount: 1,
    });
    await sleep(30);
    assert.equal((await calls(page, 'cancelDownload')).length, 1,
                 'Click across download progress ticks was lost');

    // 3. Menu checkbox updates keep focus on the checkbox and toggle using live model.
    await push(page, makeModel({alwaysTranslateLang: false}));
    await settle(page);
    await page.evaluate(`document.querySelector('[data-action=more]').click()`);
    await settle(page);
    await page.evaluate(`(() => {
      const cb = document.querySelector('[data-action=always-lang]');
      window.__alwaysBtn = cb;
      cb.focus();
    })()`);
    await push(page, makeModel({alwaysTranslateLang: true}), {wait: false});
    await sleep(30);
    const keptMenu = await page.evaluate(`({
      sameNode: document.querySelector('[data-action=always-lang]') === window.__alwaysBtn,
      stillFocused: document.activeElement === window.__alwaysBtn,
      checked: document.querySelector('[data-action=always-lang]')?.getAttribute('aria-checked'),
    })`);
    assert.equal(keptMenu.sameNode, true, 'Menu update rebuilt checkbox node');
    assert.equal(keptMenu.stillFocused, true, 'Menu update dropped focus');
    assert.equal(keptMenu.checked, 'true');
    await clearCalls(page);
    await page.evaluate(`document.querySelector('[data-action=always-lang]').click()`);
    const toggleCalls = await calls(page, 'setAlwaysTranslateLanguage');
    assert.equal(toggleCalls.length, 1);
    assert.equal(toggleCalls[0].values[0], false,
                 'Kept checkbox must toggle using latest model value');
    assert.deepEqual(page.errors, []);
  } finally {
    await page.close();
  }
}

const flows = [
  ['state_table_and_texts', flowStateTableAndTexts],
  ['keys_and_focus', flowKeysAndFocus],
  ['auto_leave_and_pause', flowAutoLeaveAndPause],
  ['private_window', flowPrivateWindow],
  ['long_names_and_narrow_360', flowLongNamesAndNarrow360],
  ['reduced_motion', flowReducedMotion],
  ['rtl_and_left_side', flowRtlAndLeftSide],
  ['contrast_light_and_dark', flowContrastLightAndDark],
  ['partial_failure_show_original', flowPartialFailureShowOriginal],
  ['reopen_with_applied_text', flowReopenWithAppliedText],
  ['in_place_progress_preserves_focus_and_click', flowInPlaceProgressPreservesFocusAndClick],
  ['capture_comparison_sheets', captureComparisonSheets],
];

for (const [name, fn] of flows) {
  await fn();
  console.log(`PASS ${name}`);
}
console.log(`ALL ${flows.length} translate_bar_flows PASSED`);
