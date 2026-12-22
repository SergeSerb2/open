// Opens every page that Open Desktop draws, with sample data in place of the
// browser, takes a picture of each one in light and dark, and measures the
// contrast of every visible text against the pixels behind it.
//
//   CHROME=<Chrome> CHROME_ARGS=--headless=new node brand/lift/tools/surfaces.mjs <out dir>
//       [--web DIR]     another copy of Desktop/webui
//       [--only a,b]    surfaces whose name starts with a or b
//       [--jobs N]      pages at the same time (4)
//       [--build DIR]   only write the served files; --built DIR uses them
import {mkdirSync, mkdtempSync, rmSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join, resolve} from 'node:path';
import {fileURLToPath} from 'node:url';
import {openPage, sleep} from '../../../Desktop/tests/webui/browser.mjs';
import {build} from '../../../Desktop/tests/webui/build.mjs';
import {surfaces} from './surfaces-data.mjs';

const args = process.argv.slice(2);
const option = (name, value) => args.includes(name) ? args[args.indexOf(name) + 1] : value;
const out = resolve(args[0]);
const only = option('--only', '').split(',');

// Every visible text: its color, and the box that it covers.
const texts = `(() => {
  const found = [], range = document.createRange(), seen = new Set();
  const roots = [...document.querySelectorAll('dialog[open], :popover-open')];
  const walk = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT);
  function add(node, color, box, text) {
    let alpha = 1;
    for (let at = node; at; at = at.parentElement) alpha *= +getComputedStyle(at).opacity;
    const x = box.x + box.width / 2, y = box.y + box.height / 2;
    const top = document.elementFromPoint(x, y);
    if (!alpha || !top || !(node.contains(top) || top.contains(node) || getComputedStyle(node).pointerEvents === 'none')) return;
    if (node.closest(':disabled, [aria-disabled=true], [inert]')) return;
    if (roots.length && !roots.some(root => root.contains(node)) && document.querySelector('dialog:modal')) return;
    found.push({text: text.trim().slice(0, 40), color, alpha, box: [box.x, box.y, box.width, box.height],
                size: parseFloat(getComputedStyle(node).fontSize)});
  }
  while (walk.nextNode()) {
    const node = walk.currentNode.parentElement, text = walk.currentNode.data;
    if (!text.trim() || /^\\p{Extended_Pictographic}\\ufe0f?$/u.test(text.trim()) || node.closest('#backdrop, script, style, [data-pager-peek]') ||
        !node.checkVisibility({visibilityProperty: true, opacityProperty: true})) continue;
    range.selectNodeContents(walk.currentNode);
    const box = range.getClientRects()[0];
    if (box?.width && box.x >= 0 && box.y >= 0 && box.right <= innerWidth + 1 && box.bottom <= innerHeight + 1)
      add(node, getComputedStyle(node).color, box, text);
  }
  for (const input of document.querySelectorAll('input:not([type=checkbox], [type=color], [type=radio], [type=range]), textarea')) {
    if (!input.checkVisibility()) continue;
    const style = getComputedStyle(input, input.value ? null : '::placeholder');
    const text = input.value || input.placeholder;
    if (text) add(input, style.color, input.getBoundingClientRect(), text);
  }
  return found;
})()`;

// Compares the texts with a picture of the same page without them.
const measure = `async (png, texts, scale) => {
  const image = new Image; image.src = 'data:image/png;base64,' + png; await image.decode();
  const canvas = new OffscreenCanvas(image.width, image.height), g = canvas.getContext('2d', {willReadFrequently: true});
  g.drawImage(image, 0, 0);
  const paint = new OffscreenCanvas(1, 1).getContext('2d', {willReadFrequently: true});
  const rgba = color => { paint.clearRect(0, 0, 1, 1); paint.fillStyle = color; paint.fillRect(0, 0, 1, 1);
    const [r, g, b, a] = paint.getImageData(0, 0, 1, 1).data; return [r, g, b, a / 255]; };
  const lum = c => { const [r, g, b] = c.map(v => (v /= 255) <= .04045 ? v / 12.92 : ((v + .055) / 1.055) ** 2.4);
    return .2126 * r + .7152 * g + .0722 * b; };
  return texts.filter(({color}) => rgba(color)[3]).map(({text, color, alpha, box, size}) => {
    const [r, gr, b, a] = rgba(color), ink = [r, gr, b], strength = a * alpha;
    const [x, y, w, h] = box.map(v => Math.round(v * scale));
    let worst = 99;
    // Mean color of each block of 8 px: a thread is not a background.
    for (let at = x; at + 8 <= x + w; at += 8) {
      const data = g.getImageData(at, y, 8, Math.max(1, h)).data, sum = [0, 0, 0];
      for (let i = 0; i < data.length; i += 4) for (const c of [0, 1, 2]) sum[c] += data[i + c];
      const back = sum.map(v => v / (data.length / 4));
      const [hi, lo] = [lum(ink.map((v, i) => v * strength + back[i] * (1 - strength))), lum(back)].sort((p, q) => q - p);
      worst = Math.min(worst, (hi + .05) / (lo + .05));
    }
    return {text, size, ratio: +worst.toFixed(2)};
  });
}`;

// The window behind a surface that floats.
const backdrop = `(() => {
  const node = document.createElement('div');
  node.id = 'backdrop';
  node.style.cssText = 'position:fixed;inset:0;z-index:-1;background:var(--open-window-bg)';
  node.innerHTML = '<div style="position:absolute;inset:8px 8px 8px 194px;border-radius:10px;background:light-dark(#fff,#17191c)"></div>';
  document.body.append(node);
})()`;

async function shoot(root, surface, theme) {
  const {name, path, size = [900, 640], sent = [], replies, ready, act, floats} = surface;
  const page = await openPage(path.replace('$theme', theme), {
    root, width: size[0], height: size[1], scale: 2,
    media: {'prefers-color-scheme': theme, 'prefers-reduced-motion': 'reduce', ...surface.media}});
  try {
    if (sent.length) await page.evaluate(`new Promise(done => (function wait() { window.send ? setTimeout(done, 50) : setTimeout(wait, 10); })())`);
    if (replies) await page.evaluate(`Object.assign(window.replies, ${JSON.stringify(replies)}), 0`);
    for (const [event, ...values] of sent) {
      await page.evaluate(`send(${JSON.stringify(event)}, ...${JSON.stringify(values)}), 0`);
    }
    if (floats) await page.evaluate(backdrop);
    await sleep(ready ?? 300);
    if (act) {
      await page.evaluate(`(async () => { ${act} })()`);
      await sleep(250);
    }
    const png = await page.screenshot();
    writeFileSync(join(out, `${name}-${theme}.png`), png);
    const list = await page.evaluate(texts);
    await page.evaluate(`document.head.insertAdjacentHTML('beforeend', '<style>*, *::placeholder { color: transparent !important; -webkit-text-fill-color: transparent !important; caret-color: transparent !important; text-shadow: none !important; transition: none !important } [caret] { visibility: hidden }</style>'), 0`);
    await sleep(80);
    const bare = (await page.screenshot()).toString('base64');
    const ratios = await page.evaluate(`(${measure})(${JSON.stringify(bare)}, ${JSON.stringify(list)}, 2)`);
    return {name, theme, texts: ratios.length, errors: page.errors, low: ratios.filter(r => r.ratio < 4.5),
            min: Math.min(...ratios.map(r => r.ratio))};
  } finally {
    await page.close();
  }
}

let root = option('--built') ?? option('--build');
const temporary = !root;
root = root ? resolve(root) : mkdtempSync(join(tmpdir(), 'open-surfaces-'));
if (!option('--built')) {
  mkdirSync(root, {recursive: true});
  build(resolve(option('--web', fileURLToPath(new URL('../../../Desktop/webui', import.meta.url)))), root);
}
if (!option('--build')) {
  mkdirSync(out, {recursive: true});
  const queue = surfaces.filter(({name}) => only.some(start => name.startsWith(start)))
      .flatMap(surface => ['light', 'dark'].map(theme => [surface, theme]));
  const results = [];
  await Promise.all(Array.from({length: +option('--jobs', 4)}, async () => {
    for (let job; (job = queue.shift());) {
      const late = sleep(15000).then(() => { throw Error('no answer in 15 s'); });
      const result = await Promise.race([shoot(root, ...job), late]).catch(error => ({name: job[0].name, theme: job[1], errors: [error.message], low: [], min: 0}));
      results.push(result);
      const low = result.low.map(({text, ratio}) => `${ratio} "${text}"`).join(', ');
      console.log(`${result.errors.length || low ? 'FAIL' : 'PASS'} ${result.name} ${result.theme}: ${result.texts} texts, lowest ${result.min}${low && ': ' + low.slice(0, 260)}${result.errors.length ? ' ERROR ' + result.errors[0].slice(0, 200) : ''}`);
      if (result.errors.length || low) process.exitCode = 1;
    }
  }));
  writeFileSync(join(out, 'contrast.json'), JSON.stringify(results.sort((a, b) => a.name.localeCompare(b.name)), null, 1));
}
if (temporary) rmSync(root, {recursive: true, force: true});
process.exit();
