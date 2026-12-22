// "Open basics", "What's new" and the page behind the Peek, in a real Chromium
// with pages_browser.js in place of the browser: what counts as done, the keys,
// the keyboard, every width, and the still pictures.
//
//   CHROME=<Chrome> CHROME_ARGS=--headless=new node Desktop/tests/webui/pages_flows.mjs [flow ...]
//       The flows "flight" and "saver" need a graphics card.
//   node Desktop/tests/webui/pages_flows.mjs --build DIR
//       only writes the pages: serve DIR and open pages/basics.html or pages/news.html
//   PICTURES=DIR   also writes a picture of each page and size
import assert from 'node:assert/strict';
import {mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join, resolve} from 'node:path';
import {fileURLToPath} from 'node:url';
import {openPage, sleep} from './browser.mjs';
import {build} from './build.mjs';
import {RELEASES} from './pages_releases.js';

const here = path => fileURLToPath(new URL(path, import.meta.url));
// What pages_ui.cc allows, with the rules of every page of the app.
const kPolicy = "default-src 'self'; child-src 'none'; object-src 'none'; img-src 'self' blob: data:; style-src 'self' 'unsafe-inline'; " +
    "require-trusted-types-for 'script'; trusted-types";
const kKeys = {Enter: 13, Tab: 9, ArrowDown: 40, ArrowUp: 38, ' ': 32};
const kSizes = [[900, 700], [1200, 860], [1440, 900], [2560, 1400]];

function write(root) {
  build(here('../../webui'), root);
  for (const name of ['basics', 'news', 'peek']) {
    const page = join(root, `pages/${name}.html`);
    writeFileSync(page, readFileSync(page, 'utf8').replace('<title>', `<meta http-equiv="Content-Security-Policy" content="${kPolicy}">\n<title>`));
  }
}

async function open(root, path, {width = 1200, height = 860, dark = false, moving = false} = {}) {
  const page = await openPage(`pages/${path}`, {root, width, height, reducedMotion: !moving, media: {'prefers-color-scheme': dark ? 'dark' : 'light'}});
  const until = async (test, what, time = 5000) => {
    for (const end = Date.now() + time; Date.now() < end; await sleep(20)) {
      if (await page.evaluate(`!!(${test})`)) return;
    }
    assert.fail(what);
  };
  await until(path.startsWith('basics') ? 'document.querySelector("[data-done]")?.dataset.done && document.querySelector("h2 button").textContent' :
      path.startsWith('news.html?empty') ? 'document.querySelector("h1")' : path.startsWith('news') ? 'document.querySelector(".stop > .sail canvas")' : 'document.querySelector("h1")', 'the page is there');
  return {
    ...page, until,
    async key(key, modifiers = 0) {
      const text = {Enter: '\r', ' ': ' '}[key];
      const event = {key, code: key === ' ' ? 'Space' : key, modifiers, windowsVirtualKeyCode: kKeys[key], ...(text && {text})};
      await page.send('Input.dispatchKeyEvent', {type: 'keyDown', ...event});
      await page.send('Input.dispatchKeyEvent', {type: 'keyUp', ...event});
    },
    async pointer(selector, click = false) {
      const [x, y] = await page.evaluate(`(() => {
        const {x, y, width, height} = document.querySelector(${JSON.stringify(selector)}).getBoundingClientRect();
        return [x + width / 2, y + height / 2];
      })()`);
      await page.send('Input.dispatchMouseEvent', {type: 'mouseMoved', x, y});
      for (const type of click ? ['mousePressed', 'mouseReleased'] : []) {
        await page.send('Input.dispatchMouseEvent', {type, x, y, button: 'left', clickCount: 1});
      }
    },
    // A tab that nobody sees. Headless Chrome shows every tab.
    hide: hidden => page.evaluate(`Object.defineProperty(document, 'hidden', {value: ${hidden}, configurable: true}); document.dispatchEvent(new Event('visibilitychange'))`),
  };
}

const item = number => `ol > li:nth-child(${number + 1})`;
const dones = `Array.from(document.querySelectorAll('ol > li'), item => item.dataset.done).join()`;
const fits = `(() => {
  const wide = document.documentElement.scrollWidth - document.documentElement.clientWidth, cut = Array.from(document.querySelectorAll('h1, h2, h3, p, li b, button:not(.knot)'))
      .filter(part => part.clientWidth > 1 && part.scrollWidth > part.clientWidth + 1 && getComputedStyle(part).display !== 'inline')
      .map(part => part.textContent.slice(0, 40));
  return {wide, cut, tall: document.documentElement.scrollHeight - innerHeight};
})()`;

const flows = {
  // Only the browser says that something is done. A click only asks it.
  async done(page) {
    await page.pointer(item(1) + ' .sail', true);
    await page.until('calls.join() === "1"', 'one click, one request');
    await page.pointer(item(4) + ' .sail');
    await page.until(`document.querySelector('${item(4)}').classList.contains('play')`, 'the small film plays');
    await sleep(3600);
    assert.equal(await page.evaluate(dones), 'false,false,false,false,false');
    await page.evaluate('change({done: 4})');
    assert.equal(await page.evaluate(dones), 'false,false,false,false,true');
    assert.equal(await page.evaluate(`document.querySelector('${item(4)}').classList.contains('fresh')`), true);
    assert.equal(await page.evaluate(`document.querySelector('${item(4)} button').ariaDescription`), 'Done');
    // The balloon waits for a person who is on another tab.
    await page.hide(true);
    await page.evaluate('change({done: 0})');
    assert.equal(await page.evaluate(`document.querySelector('${item(0)}').classList.contains('fresh')`), false);
    await page.hide(false);
    assert.equal(await page.evaluate(`document.querySelector('${item(0)}').classList.contains('fresh')`), true);
    assert.equal(await page.evaluate('calls.join()'), '1');
  },
  // After a restart: done, and no second party.
  async restart(page) {
    assert.equal(await page.evaluate(dones), 'true,false,false,true,false');
    assert.equal(await page.evaluate('document.querySelectorAll(".fresh").length'), 0);
  },
  async keyboard(page) {
    for (let i = 0; i < 5; i++) {
      await page.key('Tab');
      assert.equal(await page.evaluate(`document.activeElement === document.querySelector('${item(i)} button')`), true, 'the next move');
      assert.equal(await page.evaluate('getComputedStyle(document.activeElement).outlineStyle !== "none" || getComputedStyle(document.activeElement, "::after").outlineStyle !== "none" || !!document.activeElement.closest("li").matches(":focus-within")'), true);
      await page.key('Enter');
    }
    assert.equal(await page.evaluate('calls.join()'), '0,1,2,3,4');
  },
  async mac(page) {
    assert.equal(await page.evaluate(`Array.from(document.querySelectorAll('.keys'), keys => Array.from(keys.children, cap => cap.textContent).join(' ')).join('|')`),
                 '⌘ T|⌃ 2|⇧ Click|⌥ ⌘ V|⌘ S');
  },
  async changed(page) {
    assert.equal(await page.evaluate(`Array.from(document.querySelectorAll('.keys'), keys => Array.from(keys.children, cap => cap.textContent).join(' ')).join('|')`),
                 'F6|Ctrl Shift →|Alt Click|Ctrl Shift D|Ctrl B');
  },
  // No shortcut: no key, and no word about one.
  async keyless(page) {
    assert.equal(await page.evaluate('document.querySelectorAll(".keys > *").length'), 0);
    assert.equal(await page.evaluate('/key/.test(document.querySelector("ol").textContent)'), false);
    assert.deepEqual((await page.evaluate(fits)).cut, []);
  },
  async alone(page) {
    assert.equal(await page.evaluate(`document.querySelector('${item(1)} h2').textContent`), 'Make a second Space');
    await page.evaluate('change({spaces: 2, space: "flame"})');
    assert.equal(await page.evaluate(`document.querySelector('${item(1)} h2').textContent`), 'Change your Space');
  },
  // The page wears the color of its Space, also after a change.
  async cloth(page) {
    const color = 'getComputedStyle(document.documentElement).getPropertyValue("--page") + getComputedStyle(document.body).backgroundColor + document.documentElement.style.cssText';
    const before = await page.evaluate(color);
    await page.evaluate('change({space: "flame"})');
    assert.notEqual(await page.evaluate(color), before);
    await page.evaluate('change({theme: null})');
  },
  // The computer saves energy: no walk along the rope by itself.
  async low(page) {
    await page.pointer('h1');
    await sleep(200);
    assert.equal(await page.evaluate('document.querySelectorAll(".play").length'), 0);
  },
  async peek(page) {
    assert.equal(await page.evaluate('document.querySelector("h1").textContent'), 'Just a quick look.');
    assert.equal(await page.evaluate('getComputedStyle(document.documentElement).backgroundImage.includes("day.jpg")'), true);
  },
  // Every word of the release is in the plain list, and nothing comes from outside.
  async stills(page) {
    assert.equal(await page.evaluate('document.title'), 'What’s new in Open 0.0.0');
    assert.equal(await page.evaluate('document.querySelector("main").classList.contains("still") && !document.querySelector(".scene canvas")'), true);
    assert.equal(await page.evaluate('document.querySelectorAll(".stop > .sail canvas").length'), 6);
    const list = await page.evaluate('document.querySelector(".list").textContent');
    for (const {changes} of RELEASES) {
      for (const {title, text = ''} of changes) assert.ok(list.includes(title) && list.includes(text), title);
    }
    assert.deepEqual(await page.evaluate('performance.getEntriesByType("resource").map(({name}) => name).filter(name => !name.startsWith(location.origin) && !name.startsWith("data:"))'), []);
  },
  async stops(page) {
    const at = 'Math.round(scrollY / innerHeight * 10) / 10';
    await page.key(' ');
    await page.until(at + ' > .5', 'Space goes on');
    const first = await page.evaluate(at);
    await page.key('ArrowDown');
    await page.until(`${at} > ${first}`, 'the arrow goes on');
    await page.key('ArrowUp');
    await page.until(`${at} === ${first}`, 'the arrow goes back');
    await page.key(' ', 8);
    await page.until(at + ' === 0', 'Shift and Space go back');
    // Every stop has a knot with a name.
    assert.equal(await page.evaluate('Array.from(document.querySelectorAll("nav button"), knot => knot.textContent.trim()).filter(Boolean).length'), 7);
    await page.evaluate('document.querySelector("nav button:last-of-type").focus()');
    await page.key('Enter');
    await page.until('document.querySelector(".list").getBoundingClientRect().top < innerHeight / 2', 'the last knot opens the list');
  },
  // The live flight. It stops for a tab that nobody sees.
  // The address without a release in the app: words and one way on.
  async empty(page) {
    assert.deepEqual(await page.evaluate(`[document.querySelectorAll('.stop, nav, .list').length, document.querySelector('a').href]`), [1, 'https://github.com/SergeSerb2/open/releases']);
    const {wide, cut} = await page.evaluate(fits);
    assert.deepEqual([wide, cut], [0, []]);
  },
  async flight(page) {
    await page.until('document.querySelector(".scene canvas") && !document.querySelector("main").classList.contains("still")', 'the flight');
    await page.evaluate(`(() => { window.drawn = 0; const {prototype} = WebGL2RenderingContext;
      for (const name of ['drawElements', 'drawArrays', 'drawElementsInstanced', 'drawArraysInstanced']) {
        const draw = prototype[name]; prototype[name] = function(...values) { ++window.drawn; return draw.apply(this, values); };
      } })()`);
    await page.key(' ');
    await sleep(1500);
    assert.ok(await page.evaluate('drawn') > 0, 'the scene draws');
    await page.hide(true);
    await sleep(200);
    await page.evaluate('drawn = 0');
    await sleep(700);
    assert.equal(await page.evaluate('drawn'), 0);
    await page.hide(false);
    await sleep(700);
    assert.ok(await page.evaluate('drawn') > 0, 'the scene draws again');
  },
  // The person stays at the same stop when the computer starts to save energy.
  async saver(page) {
    await page.until('document.querySelector(".scene canvas") && !document.querySelector("main").classList.contains("still")', 'the flight');
    for (let i = 1; i < 4; i++) {
      await page.key(' ');
      await sleep(1600);
    }
    const stop = 'document.querySelector("nav [aria-current]")?.textContent';
    const before = await page.evaluate(stop);
    assert.ok(before);
    await page.evaluate('change({lowPower: true})');
    await page.until('document.querySelector("main").classList.contains("still") && !document.querySelector(".scene canvas")', 'still pictures');
    assert.equal(await page.evaluate(stop), before);
    await page.evaluate('change({lowPower: false})');
    await page.until('document.querySelector(".scene canvas") && !document.querySelector("main").classList.contains("still")', 'the flight again');
    assert.equal(await page.evaluate(stop), before);
  },
};
const kOpen = {
  done: ['basics.html', {moving: true}], restart: ['basics.html?done=0,3', {moving: true}], keyboard: ['basics.html'], mac: ['basics.html?mac'],
  changed: ['basics.html?keys=other'], keyless: ['basics.html?keys=none'], alone: ['basics.html?spaces=1'], cloth: ['basics.html'],
  low: ['basics.html?low', {moving: true}], peek: ['peek.html'], stills: ['news.html'], stops: ['news.html'], empty: ['news.html?empty'],
  flight: ['news.html', {moving: true}], saver: ['news.html', {moving: true}],
};
// Each page in each size, light and dark. "Open basics" is one look.
for (const [width, height] of kSizes) {
  for (const dark of [false, true]) {
    for (const [name, path] of [['basics', 'basics.html?mac'], ['news', 'news.html'], ['peek', 'peek.html']]) {
      const flow = `${name}-${width}${dark ? '-dark' : ''}`;
      kOpen[flow] = [path, {width, height, dark}];
      flows[flow] = async page => {
        const {wide, cut, tall} = await page.evaluate(fits);
        assert.deepEqual({wide, cut}, {wide: 0, cut: []});
        if (name !== 'news') assert.equal(tall, 0);
        // Headless Chrome shows the old window size for a moment.
        if (process.env.PICTURES) await sleep(300), writeFileSync(join(process.env.PICTURES, flow + '.png'), await page.screenshot());
      };
    }
  }
}

const args = process.argv.slice(2);
if (args[0] === '--build') {
  mkdirSync(args[1], {recursive: true});
  write(resolve(args[1]));
} else {
  const root = mkdtempSync(join(tmpdir(), 'open-pages-'));
  if (process.env.PICTURES) mkdirSync(process.env.PICTURES, {recursive: true});
  try {
    write(root);
    const queue = Object.entries(flows).filter(([name]) => !args.length || args.includes(name));
    await Promise.all([1, 2, 3, 4].map(async () => {
      for (let job; (job = queue.shift());) {
        const [name, flow] = job, [path, options] = kOpen[name];
        let page;
        try {
          page = await open(root, path, options);
          await flow(page);
          assert.deepEqual(page.errors, []);
          console.log('PASS', name);
        } catch (error) {
          console.log('FAIL', name, error.message);
          process.exitCode = 1;
        } finally {
          await page?.close();
        }
      }
    }));
  } finally {
    rmSync(root, {recursive: true, force: true});
  }
}
