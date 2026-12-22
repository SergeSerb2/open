// WebUI verification flows for the five small daily-use items.
//
//   CHROME=<Chrome for Testing> CHROME_ARGS=--headless=new node Desktop/tests/webui/daily_small_flows.mjs [flow ...]
import assert from 'node:assert/strict';
import {cpSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join, resolve} from 'node:path';
import {fileURLToPath} from 'node:url';
import {openPage, sleep} from './browser.mjs';
import {build} from './build.mjs';

const here = path => fileURLToPath(new URL(path, import.meta.url));
const kStillsDir = resolve(process.cwd(), '.re/daily-small');
const kPolicy = "default-src 'self'; child-src 'none'; object-src 'none'; img-src 'self' blob: data:; style-src 'self' 'unsafe-inline'; " +
    "require-trusted-types-for 'script'; trusted-types";

function buildSettingsRoot(root) {
  build(here('../../webui'), root);
  cpSync(here('settings_options_browser.js'), join(root, 'overlays.mojom-webui.js'));
  const page = join(root, 'settings.html');
  writeFileSync(
      page,
      readFileSync(page, 'utf8').replace(
          '<title>', `<meta http-equiv="Content-Security-Policy" content="${kPolicy}">\n<title>`));
}

async function waitFor(page, expr, what, ms = 5000) {
  for (const end = Date.now() + ms; Date.now() < end; await sleep(20)) {
    if (await page.evaluate(`!!(${expr})`)) return;
  }
  assert.fail(`timed out waiting for ${what}`);
}

async function clickCenter(page, selector, modifiers = 0) {
  await page.evaluate(`document.querySelector(${JSON.stringify(selector)}).scrollIntoView({block: 'center', behavior: 'instant'})`);
  const [x, y] = await page.evaluate(`(() => {
    const el = document.querySelector(${JSON.stringify(selector)});
    if (!el) throw Error('missing ' + ${JSON.stringify(selector)});
    const r = el.getBoundingClientRect();
    return [r.x + r.width / 2, r.y + r.height / 2];
  })()`);
  for (const type of ['mousePressed', 'mouseReleased']) {
    await page.send('Input.dispatchMouseEvent', {type, x, y, button: 'left', clickCount: 1, modifiers});
  }
}

async function capture(page, filename) {
  mkdirSync(kStillsDir, {recursive: true});
  const {data} = await page.send('Page.captureScreenshot', {format: 'png'});
  writeFileSync(resolve(kStillsDir, filename), Buffer.from(data, 'base64'));
}

const flows = {
  async auto_pip_setting() {
    const root = mkdtempSync(join(tmpdir(), 'open-daily-small-'));
    let page;
    try {
      buildSettingsRoot(root);
      page = await openPage('settings.html?pane=advanced&mac=1', {
        root, width: 900, height: 820, scale: 2, reducedMotion: true,
        media: {'prefers-color-scheme': 'light'},
      });
      await waitFor(page, 'document.querySelector("#pref-auto-pip")', 'auto-pip switch');
      const info = await page.evaluate(`(() => {
        const row = document.querySelector('#row-auto-pip');
        const prev = row.previousElementSibling;
        return {
          label: row.querySelector('.row-label').textContent.trim(),
          checked: row.querySelector('#pref-auto-pip').getAttribute('aria-checked'),
          prevId: prev ? prev.id : null,
        };
      })()`);
      assert.equal(info.label, 'Open videos in Picture in Picture when you leave the tab');
      assert.equal(info.checked, 'true');
      assert.equal(info.prevId, 'row-protected-media');
      await capture(page, 'item1-auto-pip-setting.png');
      await clickCenter(page, '#pref-auto-pip');
      await waitFor(
          page,
          'state.prefs.auto_pip === false && document.querySelector("#pref-auto-pip").getAttribute("aria-checked") === "false"',
          'auto-pip toggled off');
    } finally {
      await page?.close();
      rmSync(root, {recursive: true, force: true});
    }
  },

  async downloads_deleted() {
    const root = mkdtempSync(join(tmpdir(), 'open-daily-small-'));
    let page;
    try {
      build(here('../../webui'), root);
      page = await openPage('library.html', {
        root, width: 760, height: 640, scale: 2, reducedMotion: true,
        media: {'prefers-color-scheme': 'light'},
      });
      await waitFor(page, 'typeof window.send === "function"', 'library loaded');
      const payload = {
        mac: true,
        otr: false,
        section: 'downloads',
        history: {sort: 'date', when: 0, closed_tabs: false, entries: []},
        downloads: {
          items: [
            {
              guid: 'dl-present', id: 1, filename: 'report.pdf', url: 'https://example.com/report.pdf',
              host: 'example.com', state: 'complete', paused: false,
              received_bytes: 12000, total_bytes: 12000, percent: 100, speed: 0,
              start_time_ms: Date.now(), end_time_ms: Date.now(),
              file_exists: true, open_when_complete: false, can_resume: false, file_group: 'documents',
            },
            {
              guid: 'dl-missing', id: 2, filename: 'old-installer.dmg', url: 'https://example.com/old.dmg',
              host: 'example.com', state: 'complete', paused: false,
              received_bytes: 54000, total_bytes: 54000, percent: 100, speed: 0,
              start_time_ms: Date.now() - 1000, end_time_ms: Date.now() - 1000,
              file_exists: false, open_when_complete: false, can_resume: false, file_group: 'other',
            },
          ],
        },
        media: {enabled: false, folders_pref: '', loading: false, roots: [], items: []},
        boosts: {enabled: true, items: []},
        space_routing: {default_external: 'most-recent-space', rules: [], spaces: [], containers: []},
      };
      await page.evaluate(`window.send('update', ${JSON.stringify({
        kind: 'library',
        section: 'downloads',
        query: '',
        customizing: false,
        navigation: [
          {id: 'history', label: 'History', detail: '', selected: true},
          {id: 'downloads', label: 'Downloads', detail: '', selected: true},
        ],
        items: [],
        payload: JSON.stringify(payload),
      })})`);
      await waitFor(page, 'document.querySelectorAll(".download-row").length === 2', 'download rows');
      const rows = await page.evaluate(`(() => [...document.querySelectorAll('.download-row')].map(r => ({
        guid: r.dataset.guid,
        deleted: r.dataset.deleted || null,
        badge: r.querySelector('.dl-badge').textContent.trim(),
        badgeState: r.querySelector('.dl-badge').dataset.state,
        hasShow: Boolean(r.querySelector('.dl-show')),
      })))()`);
      assert.deepEqual(rows, [
        {guid: 'dl-present', deleted: null, badge: 'complete', badgeState: 'complete', hasShow: true},
        {guid: 'dl-missing', deleted: 'true', badge: 'Deleted', badgeState: 'deleted', hasShow: false},
      ]);
      await capture(page, 'item2-downloads-deleted.png');
    } finally {
      await page?.close();
      rmSync(root, {recursive: true, force: true});
    }
  },

  async library_multiselect() {
    const root = mkdtempSync(join(tmpdir(), 'open-daily-small-'));
    let page;
    try {
      build(here('../../webui'), root);
      // Record every PanelHandler.command() call in window.__cmds.
      writeFileSync(join(root, 'pipe.js'), `
const on = {};
window.__cmds = [];
window.send = (name, ...values) => on[name].forEach(cb => cb(...values));
window.replies = {};
export const listen = new Proxy({}, {get: (_, name) => name === '$' ? {bindNewPipeAndPassRemote: () => ({})}
    : {addListener: cb => (on[name] ??= []).push(cb)}});
export const remote = new Proxy({}, {get: (_, name) => async (...values) => {
  if (name === 'command') {
    window.__cmds.push([values[0], JSON.parse(values[1] || '{}')]);
    const reply = typeof window.replies[values[0]] === 'function'
      ? window.replies[values[0]](JSON.parse(values[1] || '{}'))
      : (window.replies[values[0]] ?? {ok: true});
    return {result: JSON.stringify(reply)};
  }
  return window.replies[name] ?? {accepted: true, dataUrl: null, id: ''};
}});
`);
      page = await openPage('library.html', {
        root, width: 760, height: 640, scale: 2, reducedMotion: true,
        media: {'prefers-color-scheme': 'light'},
      });
      await waitFor(page, 'typeof window.send === "function"', 'library loaded');
      const now = Date.now();
      const makeModel = (section, overrides = {}) => ({
        kind: 'library',
        section,
        query: '',
        customizing: false,
        navigation: [
          {id: 'history', label: 'History', detail: '', selected: true},
          {id: 'archive', label: 'Archive', detail: '', selected: true},
          {id: 'downloads', label: 'Downloads', detail: '', selected: true},
        ],
        items: [],
        payload: JSON.stringify({
          mac: true,
          otr: false,
          section,
          history: {
            sort: 'date', when: 0, closed_tabs: false,
            entries: [1, 2, 3, 4].map(i => ({
              id: `h${i}`, url: `https://example.com/${i}`, title: `Page ${i}`,
              host: 'example.com', site_domain: 'example.com',
              timestamp_ms: now - i * 1000, visit_count: 1, is_closed: false,
            })),
          },
          archive: {revision: 1, hours: 12, spaces: [{id: 's1', name: 'Main'}]},
          downloads: {
            items: [1, 2, 3, 4].map(i => ({
              guid: `dl-${i}`, id: i, filename: `file-${i}.txt`, url: `https://example.com/file-${i}.txt`,
              host: 'example.com', state: 'complete', paused: false,
              received_bytes: 100, total_bytes: 100, percent: 100, speed: 0,
              start_time_ms: now - i * 1000, end_time_ms: now - i * 1000,
              file_exists: true, open_when_complete: false, can_resume: false, file_group: 'documents',
            })),
          },
          media: {enabled: false, folders_pref: '', loading: false, roots: [], items: []},
          boosts: {enabled: true, items: []},
          space_routing: {default_external: 'most-recent-space', rules: [], spaces: [], containers: []},
          ...overrides,
        }),
      });

      const key = async (k, vk) => {
        await page.send('Input.dispatchKeyEvent', {type: 'keyDown', key: k, code: k, windowsVirtualKeyCode: vk});
        await page.send('Input.dispatchKeyEvent', {type: 'keyUp', key: k, code: k, windowsVirtualKeyCode: vk});
      };

      // --- 1. History: Cmd+click, Shift+click, bar text, Escape, Delete, single click ---
      await page.evaluate(`window.send('update', ${JSON.stringify(makeModel('history'))})`);
      await waitFor(page, 'document.querySelectorAll(".history-row").length === 4', 'history rows');
      // Single click opens as today.
      await clickCenter(page, '.history-row:nth-of-type(2) .row-main', 0);
      await waitFor(page, 'window.__cmds.some(c => c[0] === "history.open")', 'single click history.open');
      // Cmd+click row 1, then Shift+click row 3 -> 3 selected.
      await clickCenter(page, '.history-row:nth-of-type(2) .row-main', 4); // Meta
      await clickCenter(page, '.history-row:nth-of-type(4) .row-main', 8); // Shift
      await waitFor(page, 'document.querySelector("#history-footer .selection-summary")', 'history bar');
      const histText = await page.evaluate('document.querySelector("#history-footer .selection-summary").textContent.trim()');
      assert.equal(histText, '3 selectedDelete');
      await capture(page, 'item3-history-multiselect.png');
      // Escape clears selection.
      await key('Escape', 27);
      await waitFor(page, '!document.querySelector("#history-footer .selection-summary")', 'history escape clear');
      // Re-select 3 and press Delete.
      await clickCenter(page, '.history-row:nth-of-type(2) .row-main', 4);
      await clickCenter(page, '.history-row:nth-of-type(4) .row-main', 8);
      await waitFor(page, 'document.querySelector("#history-footer .selection-summary")', 'history bar 2');
      await key('Delete', 46);
      await waitFor(page, 'window.__cmds.some(c => c[0] === "history.forget_many" && c[1].items.length === 3)', 'history.forget_many');
      // A new visit at the top does not move the start of a range.
      await clickCenter(page, '.history-row:nth-of-type(3) .row-main', 4);
      const grown = makeModel('history');
      const data = JSON.parse(grown.payload);
      const visits = data.history.entries;
      visits.unshift({...visits[0], id: 'fresh', title: 'Fresh visit', url: 'https://fresh.example/', timestamp_ms: visits[0].timestamp_ms + 1000});
      grown.payload = JSON.stringify(data);
      await page.evaluate(`window.send('update', ${JSON.stringify(grown)})`);
      await waitFor(page, 'document.querySelectorAll(".history-row").length === 5', 'new visit');
      await clickCenter(page, '.history-row:nth-of-type(5) .row-main', 8);
      assert.equal(await page.evaluate('document.querySelector("#history-footer .selection-count").textContent'), '2 selected');
      await key('Escape', 27);

      // --- 2. Downloads: Cmd+click, Shift+click, bar text, Escape, Delete, single click ---
      await page.evaluate(`window.send('update', ${JSON.stringify(makeModel('downloads'))})`);
      await waitFor(page, 'document.querySelectorAll(".download-row").length === 4', 'download rows');
      await clickCenter(page, '.download-row:nth-of-type(1) .row-main', 0);
      await waitFor(page, 'window.__cmds.some(c => c[0] === "downloads.open")', 'single click downloads.open');
      await clickCenter(page, '.download-row:nth-of-type(1) .row-main', 4); // Meta
      await clickCenter(page, '.download-row:nth-of-type(3) .row-main', 8); // Shift
      await waitFor(page, 'document.querySelector("#downloads-footer .selection-summary")', 'downloads bar');
      const dlText = await page.evaluate('document.querySelector("#downloads-footer .selection-summary").textContent.trim()');
      assert.equal(dlText, '3 selectedRemove from list');
      await key('Escape', 27);
      await waitFor(page, '!document.querySelector("#downloads-footer .selection-summary")', 'downloads escape clear');
      await clickCenter(page, '.download-row:nth-of-type(1) .row-main', 4);
      await clickCenter(page, '.download-row:nth-of-type(3) .row-main', 8);
      await waitFor(page, 'document.querySelector("#downloads-footer .selection-summary")', 'downloads bar 2');
      await key('Delete', 46);
      await waitFor(page, 'window.__cmds.some(c => c[0] === "downloads.remove_many" && c[1].guids.length === 3)', 'downloads.remove_many');

      // --- 3. Archive: Cmd+click, Shift+click, bar text, Escape, Delete, single click ---
      await page.evaluate(`window.replies['archive.query'] = ${JSON.stringify({
        total: 4, all: 4,
        days: [{start_ms: now, count: 4}],
        spaces: [{id: 's1', name: 'Main', deleted: false, count: 4}],
        rows: [1, 2, 3, 4].map(i => ({
          id: `a${i}`, time_ms: now - i * 1000, reason: 0, space: 's1', space_name: 'Main',
          deleted: false, url: `https://example.com/a${i}`, address: `example.com/a${i}`,
          host: 'example.com', title: `Archived ${i}`, icon: '',
        })),
      })}; window.replies['archive.restore'] = {restored: 1, damaged: 0, homeless: []};`);
      await page.evaluate(`window.send('update', ${JSON.stringify(makeModel('archive'))})`);
      await waitFor(page, 'document.querySelectorAll(".archive-row").length === 4', 'archive rows');
      await clickCenter(page, '.archive-row[data-index="0"] .row-main', 0);
      await waitFor(page, 'window.__cmds.some(c => c[0] === "archive.restore")', 'single click archive.restore');
      await clickCenter(page, '.archive-row[data-index="0"] .row-main', 4); // Meta
      await clickCenter(page, '.archive-row[data-index="2"] .row-main', 8); // Shift
      await waitFor(page, 'document.querySelector("#archive-bar .selection-summary")', 'archive bar');
      const archText = await page.evaluate('document.querySelector("#archive-bar .selection-summary").textContent.trim()');
      assert.equal(archText, '3 selectedDelete');
      await key('Escape', 27);
      await waitFor(page, '!document.querySelector("#archive-bar .selection-summary")', 'archive escape clear');
      await clickCenter(page, '.archive-row[data-index="0"] .row-main', 4);
      await clickCenter(page, '.archive-row[data-index="2"] .row-main', 8);
      await waitFor(page, 'document.querySelector("#archive-bar .selection-summary")', 'archive bar 2');
      await key('Delete', 46);
      await waitFor(page, 'document.querySelector("dialog[open]")', 'question before the delete');
      assert.equal(await page.evaluate('window.__cmds.some(c => c[0] === "archive.delete")'), false);
      assert.equal(await page.evaluate('document.querySelectorAll("dialog[open]").length'), 1);
      await clickCenter(page, 'dialog[open] .danger-btn');
      await waitFor(page, 'window.__cmds.some(c => c[0] === "archive.delete" && c[1].ids.length === 3)', 'archive.delete');
    } finally {
      await page?.close();
      rmSync(root, {recursive: true, force: true});
    }
  },

  async split_rename_room() {
    const {openDemo} = await import('./browser.mjs');
    const page = await openDemo('state=drag', {width: 186, height: 700, scale: 2, reducedMotion: true});
    try {
      const widths = await page.evaluate(`(() => {
        const pane = [...document.querySelectorAll('[data-open=split] > [role=tab]')][0];
        const label = pane.querySelector('[data-open=tab-label-container]');
        const before = label.clientWidth;
        pane.toggleAttribute('editing-label', true);
        return {before, editing: label.clientWidth, row: pane.parentElement.clientWidth,
                other: getComputedStyle(pane.nextElementSibling).visibility};
      })()`);
      assert.equal(widths.before, 0, JSON.stringify(widths));
      assert.ok(widths.editing > widths.row * 0.6, JSON.stringify(widths));
      assert.equal(widths.other, 'hidden');
      await capture(page, 'split-rename.png');
    } finally {
      await page.close();
    }
  },
  async collapsed_folder_hover() {
    const {openDemo} = await import('./browser.mjs');
    const page = await openDemo('state=folders', {width: 240, height: 700, scale: 2, reducedMotion: true});
    try {
      const box = await page.evaluate(`(() => {
        const label = document.querySelector('[data-open="folder"][data-id="folder-reading"] > [data-open="folder-label"]');
        const r = label.getBoundingClientRect();
        return {x: r.x + r.width / 2, y: r.y + r.height / 2};
      })()`);
      // Hover the collapsed folder; should not open before 400ms, should open after 400ms.
      await page.send('Input.dispatchMouseEvent', {type: 'mouseMoved', x: box.x, y: box.y});
      await sleep(200);
      assert.equal(await page.evaluate('document.querySelector("[data-open=folder-preview]").hidden'), true,
          'preview must not appear before 400ms');
      await sleep(300);
      await waitFor(page, '!document.querySelector("[data-open=folder-preview]").hidden', 'folder preview shown');
      const items = await page.evaluate(`(() => [...document.querySelectorAll('[data-open="folder-preview-item"]')].map(el => ({
        id: el.dataset.id,
        title: el.querySelector('[data-open="folder-preview-title"]').textContent.trim(),
      })))()`);
      assert.equal(items.length, 2, JSON.stringify(items));
      await capture(page, 'item4-collapsed-folder-hover.png');

      // Moving to the preview keeps it open; leaving closes it after 200ms.
      const itemBox = await page.evaluate(`(() => {
        const r = document.querySelector('[data-open="folder-preview-item"]').getBoundingClientRect();
        return {x: r.x + r.width / 2, y: r.y + r.height / 2};
      })()`);
      await page.send('Input.dispatchMouseEvent', {type: 'mouseMoved', x: itemBox.x, y: itemBox.y});
      await sleep(250);
      assert.equal(await page.evaluate('document.querySelector("[data-open=folder-preview]").hidden'), false,
          'preview stays open while pointer is over it');
      await page.send('Input.dispatchMouseEvent', {type: 'mouseMoved', x: 10, y: 10});
      await sleep(100);
      assert.equal(await page.evaluate('document.querySelector("[data-open=folder-preview]").hidden'), false,
          'preview stays open briefly before 200ms hide delay');
      await sleep(180);
      assert.equal(await page.evaluate('document.querySelector("[data-open=folder-preview]").hidden'), true,
          'preview hides after 200ms leave delay');

      // Hover again and click an item -> activates that tab and closes preview.
      await page.send('Input.dispatchMouseEvent', {type: 'mouseMoved', x: box.x, y: box.y});
      await waitFor(page, '!document.querySelector("[data-open=folder-preview]").hidden', 'folder preview re-shown');
      const targetId = items[1].id;
      await clickCenter(page, `[data-open="folder-preview-item"][data-id="${targetId}"]`);
      await waitFor(page, 'document.querySelector("[data-open=folder-preview]").hidden', 'preview closed on click');
      const activated = await page.evaluate(`(() => {
        const sp = demo.fixture.spaces.find(s => s.space.id === demo.fixture.activeSpaceId);
        const f = sp.pinned.find(item => item.kind === 'folder' && item.id === 'folder-reading');
        return Boolean(f.items.find(t => t.id === ${JSON.stringify(targetId)})?.active);
      })()`);
      assert.equal(activated, true, 'clicking preview item activated the tab');

      // Not while dragging.
      await page.evaluate('document.documentElement.setAttribute("dragging-tab", "")');
      await page.send('Input.dispatchMouseEvent', {type: 'mouseMoved', x: 10, y: 10});
      await page.send('Input.dispatchMouseEvent', {type: 'mouseMoved', x: box.x, y: box.y});
      await sleep(500);
      assert.equal(await page.evaluate('document.querySelector("[data-open=folder-preview]").hidden'), true,
          'preview must not appear while dragging');
      await page.evaluate('document.documentElement.removeAttribute("dragging-tab")');

      // Keyboard: Right arrow opens the collapsed folder.
      await page.evaluate('document.querySelector(\'[data-open="folder"][data-id="folder-reading"] > [data-open="folder-label"]\').focus()');
      await page.send('Input.dispatchKeyEvent', {type: 'keyDown', key: 'ArrowRight', code: 'ArrowRight', windowsVirtualKeyCode: 39});
      await page.send('Input.dispatchKeyEvent', {type: 'keyUp', key: 'ArrowRight', code: 'ArrowRight', windowsVirtualKeyCode: 39});
      await waitFor(page, '!document.querySelector(\'[data-open="folder"][data-id="folder-reading"]\').hasAttribute("collapsed")',
          'Right arrow expanded collapsed folder');
    } finally {
      await page.close();
    }
  },
};

const selected = process.argv.slice(2);
const names = selected.length ? selected : Object.keys(flows);
let failed = false;
for (const name of names) {
  if (!flows[name]) {
    console.error(`unknown flow: ${name}`);
    process.exit(2);
  }
  try {
    await flows[name]();
    console.log(name, 'PASS');
  } catch (err) {
    failed = true;
    console.error(name, 'FAIL', err);
  }
}
process.exit(failed ? 1 : 0);
