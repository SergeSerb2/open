// CHROME=... CHROME_ARGS=--headless=new node Desktop/tests/webui/adblock_flows.mjs
import assert from 'node:assert/strict';
import {appendFileSync, copyFileSync, mkdtempSync, rmSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
import {fileURLToPath} from 'node:url';
import {openPage, sleep} from './browser.mjs';
import {build} from './build.mjs';

const root = mkdtempSync(join(tmpdir(), 'open-adblock-'));
const here = path => fileURLToPath(new URL(path, import.meta.url));

async function exercise(path, run) {
  const page = await openPage(path, {root, width: 900, height: 740, reducedMotion: true});
  try {
    const click = async selector => {
      const [x, y] = await page.evaluate(`(() => {
        const el = document.querySelector('${selector}');
        el.scrollIntoView({block: 'center', behavior: 'instant'});
        const box = el.getBoundingClientRect();
        return [box.x + box.width / 2, box.y + box.height / 2];
      })()`);
      for (const type of ['mousePressed', 'mouseReleased']) {
        await page.send('Input.dispatchMouseEvent', {type, x, y, button: 'left', clickCount: 1});
      }
    };
    await run(page.evaluate, click);
    assert.deepEqual(page.errors, []);
    console.log('PASS', path);
  } finally {
    await page.close();
  }
}

try {
  build(here('../../webui'), root);
  appendFileSync(join(root, 'pipe.js'), `
    window.actions = [];
    window.recordAction = (...args) => actions.push(args);
  `);
  appendFileSync(join(root, 'overlays.mojom-webui.js'), `
    SiteHandler.getRemote = () => ({observe() {}, setSolidRects() {}, action: window.recordAction});
  `);
  await exercise('overlays/site/site.html', async (evaluate, click) => {
    const update = (available, enabled, count, reload = false) => evaluate(`send('update', {
      domain: 'fixture.test', x: 40, y: 40, mac: true,
      state: JSON.stringify({share_enabled: true, addons: [], permissions: [],
        adblock_available: ${available}, adblock: ${enabled}, blocked_count: ${count},
        adblock_reload: ${reload}})
    })`);
    const detail = () => evaluate('document.querySelector("#adblock-count").innerText');
    await update(true, true, 6);
    const toggle = 'document.querySelector("#adblock")';
    assert.equal(await evaluate(toggle + '.ariaLabel'), 'Block ads and trackers');
    assert.equal(await evaluate(toggle + '.ariaChecked'), 'true');
    assert.equal(await detail(), '6 blocked on this page');
    assert.ok(await evaluate(`document.querySelector('#site-control').scrollWidth <= 220`));
    await click('#adblock');
    await update(true, false, 0);
    assert.equal(await evaluate(toggle + '.ariaChecked'), 'false');
    assert.equal(await detail(), 'Off for this site');
    await click('#adblock');
    // The page started with the other state and still shows it.
    for (const [available, enabled, text] of [
      [true, false, 'Reload to turn off'], [false, false, 'Reload to turn off'], [true, true, 'Reload to turn on'],
    ]) {
      await update(available, enabled, 6, true);
      assert.equal(await detail(), text);
    }
    await update(false, false, 0);
    assert.equal(await detail(), 'Off in Settings');
    assert.ok(await evaluate(toggle + '.disabled'));
    await click('#adblock');
    assert.deepEqual(await evaluate('actions'), [['adblock', 'fixture.test'], ['adblock', 'fixture.test']]);
  });
  copyFileSync(here('settings_options_browser.js'), join(root, 'overlays.mojom-webui.js'));
  await exercise('settings.html?pane=general', async (evaluate, click) => {
    const toggle = 'document.querySelector("#pref-adblock")';
    for (let i = 0; i < 100 && !await evaluate('!!' + toggle); ++i) await sleep(25);
    assert.equal(await evaluate(toggle + '.ariaLabel'), 'Block ads and trackers');
    assert.equal(await evaluate(toggle + '.ariaChecked'), 'true');
    for (const value of [false, true]) {
      await click('#pref-adblock');
      for (let i = 0; i < 100 && await evaluate(toggle + ".ariaChecked") !== String(value); ++i) await sleep(25);
      assert.equal(await evaluate(toggle + '.ariaChecked'), String(value));
      assert.ok(await evaluate(`calls.includes('settings.set_pref:{"key":"adblock","value":${value}}')`));
    }
  });
} finally {
  rmSync(root, {recursive: true, force: true});
}
