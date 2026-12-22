// The setup of the first start, in a real Chromium with setup_browser.js in
// place of the browser: every way through it and out of it, the keyboard, the
// names for screen readers, and the pictures for computers without WebGL2.
//
//   CHROME=<Chrome> CHROME_ARGS=--headless=new node Desktop/tests/webui/setup_flows.mjs [flow ...]
//   node Desktop/tests/webui/setup_flows.mjs --build DIR
//       only writes the page: serve DIR and open panels.html?step=0
import assert from 'node:assert/strict';
import {cpSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join, resolve} from 'node:path';
import {fileURLToPath} from 'node:url';
import {openPage, sleep} from './browser.mjs';
import {build} from './build.mjs';

const here = path => fileURLToPath(new URL(path, import.meta.url));
const kSteps = ['splash', 'import', 'colors', 'search', 'block-ads', 'essentials', 'default-browser', 'finish'];
// What chrome://open-sidebar allows.
const kPolicy = "default-src 'self'; child-src 'none'; object-src 'none'; img-src 'self' blob: data:; style-src 'self' 'unsafe-inline'; " +
    "require-trusted-types-for 'script'; trusted-types";
const kKeys = {Enter: 13, Escape: 27, Tab: 9, ArrowDown: 40, ' ': 32};

function write(root) {
  build(here('../../webui'), root);
  cpSync(here('setup_browser.js'), join(root, 'overlays.mojom-webui.js'));
  const page = join(root, 'panels.html');
  writeFileSync(page, readFileSync(page, 'utf8').replace('<title>', `<meta http-equiv="Content-Security-Policy" content="${kPolicy}">\n<title>`));
}

async function open(root, query, reducedMotion = true) {
  const page = await openPage('panels.html?' + query, {root, width: 1200, height: 720, reducedMotion});
  const until = async (test, what, time = 5000) => {
    for (const end = Date.now() + time; Date.now() < end; await sleep(20)) {
      if (await page.evaluate(`!!(${test})`)) return;
    }
    assert.fail(`${what}: ${await page.evaluate('calls.join(" | ")')}`);
  };
  await until('document.querySelector(".primary")', 'the first question');
  return {
    ...page, until,
    calls: () => page.evaluate('calls.join("|")'),
    closed: (time) => until('calls.at(-1) === "closed"', 'the setup closes', time),
    async key(key) {
      const text = {Enter: '\r', ' ': ' '}[key];
      const event = {key, code: key === ' ' ? 'Space' : key, windowsVirtualKeyCode: kKeys[key], ...(text && {text})};
      await page.send('Input.dispatchKeyEvent', {type: 'keyDown', ...event});
      await page.send('Input.dispatchKeyEvent', {type: 'keyUp', ...event});
    },
    async click(selector, count = 1) {
      const [x, y] = await page.evaluate(`(() => {
        const {x, y, width, height} = document.querySelector('${selector}').getBoundingClientRect();
        return [x + width / 2, y + height / 2];
      })()`);
      for (let clickCount = 1; clickCount <= count; clickCount++) {
        for (const type of ['mousePressed', 'mouseReleased']) {
          await page.send('Input.dispatchMouseEvent', {type, x, y, button: 'left', clickCount});
        }
      }
    },
  };
}

const kReviewed = '[data-source="Second browser"]';
const flows = {
  // Enter alone answers every question, and nothing is chosen for the person.
  async quick(page) {
    for (const step of kSteps) {
      await page.until(`document.querySelector('section').className.startsWith('${step}')`, step);
      await page.key('Enter');
    }
    await page.closed();
    assert.equal(await page.calls(), [...kSteps.slice(0, 7).map(step => 'advance ' + step), 'land', 'advance finish', 'closed'].join('|'));
  },
  async choices(page) {
    await page.key('Enter');
    await page.until('document.querySelector(".import")', 'import');
    await page.key('Enter');
    await page.until('document.querySelector(".colors")', 'colors');
    await page.click('input[value="#2b7d44"]');
    await page.click('.primary');
    await page.until('document.querySelector(".search")', 'search');
    await page.evaluate('document.querySelector(".choice").focus()');
    await page.key('ArrowDown');
    await page.key(' ');
    await page.until('document.querySelector(".choice[aria-pressed=true]").textContent === "DuckDuckGo"', 'the second engine');
    await page.click('.primary');
    await page.until('document.querySelector(".block-ads")', 'block-ads');
    await page.click('[data-id=allow]');
    await page.until('document.querySelector("[data-id=allow]").ariaPressed === "true"', 'ads allowed');
    await page.click('.back');
    await page.until('document.querySelector(".search")', 'back at search');
    await page.click('.primary');
    await page.until('document.querySelector(".block-ads")', 'block-ads');
    await page.click('.primary');
    await page.until('document.querySelector(".essentials")', 'essentials');
    await page.click('.choice[data-id="1"]');
    await page.click('.choice[data-id="4"]');
    await page.click('.primary');
    await page.until('document.querySelector(".default-browser")', 'default-browser');
    await page.click('.main');
    await page.until('document.querySelector(".finish")', 'finish');
    const calls = await page.calls();
    for (const call of ['activate 2b7d44', 'activate 1', 'activate allow', 'advance essentials 1,4', 'activate default|advance default-browser']) {
      assert(calls.includes(call), `${call} in ${calls}`);
    }
  },
  async import(page) {
    await page.key('Enter');
    await page.until('document.querySelector(".import")', 'import');
    await page.click(kReviewed);
    await page.until(`document.querySelector('${kReviewed}').ariaPressed === 'true'`, 'the source');
    await page.click('.primary');
    await page.until('document.querySelector("[data-id=history]")', 'the review');
    await page.click('[data-id=history]');
    await page.until('document.querySelector("[data-id=history]").ariaChecked === "false"', 'no history');
    await page.click('.primary');
    await page.until('document.querySelector("progress")', 'the progress');
    await page.key('Escape');
    await page.until('document.querySelector(".steps").textContent.includes("import has to end")', 'Skip waits for the import');
    await page.closed();
    assert.equal((await page.calls()).match(/advance import/g).length, 3);
  },
  // Without another browser there is no list, and the button says what it does.
  async alone(page) {
    await page.until('document.querySelector(".import .primary")?.textContent === "Start fresh"', 'the button');
    assert(await page.evaluate('!document.querySelector(".card")'), 'no list');
    assert(await page.evaluate('document.querySelector("#hint").textContent.startsWith("We found no other browser")'), 'the hint');
    await page.until('Array.from(document.fonts).some(font => font.family.includes("Dela Gothic One") && font.status === "loaded")', 'the font');
    await page.key('Enter');
    await page.until('document.querySelector(".colors")', 'colors');
    assert.equal(await page.calls(), 'advance import');
  },
  async nowhere(page) {
    assert.equal(await page.evaluate('[document.querySelector("#hint").textContent, document.querySelector(".primary").textContent].join("|")'),
                 'No other browser was found on this computer.|Done');
    assert(await page.evaluate('!document.querySelector(".card")'), 'no list');
  },
  async looking(page) {
    assert(await page.evaluate('document.querySelector(".import .primary").disabled && !document.querySelector(".card")'), 'nothing to answer yet');
  },
  // Skip from a review or a chosen source imports nothing.
  async refused(page) {
    await page.key('Enter');
    await page.until('document.querySelector(".import")', 'import');
    await page.click(kReviewed);
    await page.until(`document.querySelector('${kReviewed}').ariaPressed === 'true'`, 'the source');
    await page.click('.primary');
    await page.until('document.querySelector("[data-id=history]")', 'the review');
    await page.click('.skip');
    await page.closed();
    assert((await page.calls()).includes('|back|activate fresh|advance import|advance colors|'), await page.calls());
  },
  async double(page) {
    await page.click('.primary', 2);
    await sleep(250);
    assert.equal(await page.calls(), 'advance splash');
  },
  async names(page) {
    await page.key('Enter');
    await page.until('document.querySelector(".import")', 'import');
    const {nodes} = await page.send('Accessibility.getFullAXTree');
    const names = nodes.filter(node => !node.ignored).map(({role, name, description, properties}) =>
        [role?.value, name?.value, description?.value, properties?.some(({name, value}) => name === 'focused' && value.value) && 'focus'].filter(Boolean).join(': '));
    for (const name of [
      'region: Make yourself at home: Start fresh or bring over data from another browser.', 'heading: Make yourself at home: focus',
      'image: Step 1 of 7: Your tabs']) {
      assert(names.includes(name), `${name} in\n${names.join('\n')}`);
    }
    assert(names.some(name => name.startsWith('button: Skip setup')));
  },
  async settings(page) {
    assert(await page.evaluate('!document.querySelector(".skip, .sound")'), 'the import from Settings has no Skip');
    await page.key('Escape');
    assert.equal(await page.calls(), 'dismiss');
  },
  // This Chromium has no graphics chip. The still picture comes by itself.
  async still(page) {
    await page.until('document.querySelector(".still .scene img")?.complete', 'the still picture', 9000);
    assert(await page.evaluate('!document.querySelector("canvas")'));
    await page.key('Escape');
    await page.closed();
  },
  ...Object.fromEntries(kSteps.map((step, index) => ['skip-' + step, async page => {
    await page.key('Escape');
    await page.closed(1500);
    const asked = (await page.calls()).replace('activate fresh|', '');
    assert.equal(asked, [...kSteps.slice(index, 7).map(step => 'advance ' + step), 'land', 'advance finish', 'closed'].join('|'));
  }])),
};
const kQueries = {settings: 'step=1&only', nowhere: 'step=1&only&alone', alone: 'step=1&alone', looking: 'step=1&looking'};
const kQuery = name => kQueries[name] ?? (name.startsWith('skip-') ? 'step=' + kSteps.indexOf(name.slice(5)) : 'step=0');

const args = process.argv.slice(2);
if (args[0] === '--build') {
  mkdirSync(args[1], {recursive: true});
  write(resolve(args[1]));
} else {
  const root = mkdtempSync(join(tmpdir(), 'open-setup-'));
  try {
    write(root);
    const queue = Object.entries(flows).filter(([name]) => !args.length || args.includes(name));
    await Promise.all([1, 2, 3].map(async () => {
      for (let job; (job = queue.shift());) {
        const [name, flow] = job, page = await open(root, kQuery(name), name !== 'still');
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
  } finally {
    rmSync(root, {recursive: true, force: true});
  }
}
