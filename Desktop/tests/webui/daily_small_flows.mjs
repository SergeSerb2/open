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
