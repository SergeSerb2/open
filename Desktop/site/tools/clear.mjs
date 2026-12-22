// Looks behind the fixed parts of the page over the whole scroll: CHROME=... node tools/clear.mjs <dist> <out> <size,size> [reduced]
// The parts themselves are hidden, and the window pictures are plain magenta, so
// that tools/clear-read.mjs finds the sail under the rope and the words, and the darkest and
// lightest place behind the logo and the icons.
import {mkdirSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {launch, wait} from './browser.mjs';
import {serve} from './serve.mjs';

const STEP = .15, [dist, out, sizes, how] = process.argv.slice(2), server = await serve(dist);
mkdirSync(out, {recursive: true});
const all = [];

async function look(size) {
  const [width, height] = size.split('x').map(Number), browser = await launch('about:blank', {width, height}), {page, js} = browser;
  await page.send('Emulation.setDeviceMetricsOverride', {width, height, deviceScaleFactor: 1, mobile: width < 900});
  if (how === 'reduced') {
    await page.send('Emulation.setEmulatedMedia', {features: [{name: 'prefers-reduced-motion', value: 'reduce'}]});
  }
  const sail = await js(`(async () => {
    const canvas = new OffscreenCanvas(2048, 1280), pen = canvas.getContext('2d');
    pen.fillStyle = '#ff00ff';
    pen.fillRect(0, 0, 2048, 1280);
    const bytes = new Uint8Array(await (await canvas.convertToBlob()).arrayBuffer());
    return btoa(Array.from(bytes, b => String.fromCharCode(b)).join(''));
  })()`);
  page.on('Fetch.requestPaused', ({requestId}) => page.send('Fetch.fulfillRequest', {
    requestId, responseCode: 200, responseHeaders: [{name: 'content-type', value: 'image/png'}], body: sail}));
  await page.send('Fetch.enable', {patterns: ['tabs', 'split', 'peek', 'compact', 'land'].map(name => ({urlPattern: `*/assets/${name}-??????????.webp`}))});
  await page.send('Page.navigate', {url: `http://127.0.0.1:${server.port}/`});
  while (!await js('location.protocol === "http:" && document.readyState === "complete" && (document.documentElement.classList.contains("ready") || !document.documentElement.classList.contains("flying"))').catch(() => false)) {
    await wait(100);
  }
  await js(`{
    const style = new CSSStyleSheet();
    style.replaceSync('.mark > *, .tools svg, .rope { visibility: hidden !important }');
    document.adoptedStyleSheets = [style];
    document.documentElement.style.scrollBehavior = 'auto';
  }`);
  const end = await js('document.documentElement.scrollHeight - innerHeight'), sections = 10, steps = Math.round((sections - 1) / STEP);
  for (let i = 0; i <= steps; i++) {
    await js(`scrollTo(0, ${end * i / steps})`);
    await wait(i ? 330 : 5000);
    const parts = await js(`(() => {
      const box = e => { const b = e.getBoundingClientRect(); return b.width ? [b.x, b.y, b.width, b.height] : null; };
      const seen = e => { let k = 1; for (; e; e = e.parentElement) k *= getComputedStyle(e).opacity; return k > .05; };
      const rope = box(document.querySelector('.rope')), text = [];
      if (rope) {
        const [x, y, w, h] = rope, walk = document.createTreeWalker(document.querySelector('main'), NodeFilter.SHOW_TEXT);
        for (let node; node = walk.nextNode();) {
          const range = document.createRange();
          range.selectNodeContents(node);
          if (node.data.trim() && [...range.getClientRects()].some(b => b.right > x - 4 && b.left < x + w && b.bottom > y - 14 && b.top < y + h + 14) && seen(node.parentElement)) text.push(node.data.trim().slice(0, 40));
        }
      }
      // The lines of the words that are quite clear.
      const words = [...document.querySelectorAll('.words')].filter(e => +getComputedStyle(e).opacity > .9).flatMap(e => [...e.querySelectorAll('h1, h2, p')]).flatMap(e => {
        const range = document.createRange();
        range.selectNodeContents(e);
        return [...range.getClientRects()].map(b => [b.x, b.y, b.width, b.height]);
      });
      return {words, logo: box(document.querySelector('.mark span')), sound: box(document.querySelector('#sound svg')), motion: box(document.querySelector('#motion svg')), rope, text};
    })()`);
    const file = `${size}-${String(i).padStart(3, '0')}.png`;
    writeFileSync(join(out, file), await browser.picture());
    all.push({size, how: how ?? 'live', file, at: +(i / steps).toFixed(3), flying: await js('document.documentElement.className'), ...parts});
  }
  console.log(size, browser.errors.join('\n') || 'no errors');
  await browser.quit();
}

await Promise.all(sizes.split(',').map(look));
writeFileSync(join(out, 'all.json'), JSON.stringify(all));
server.close();
