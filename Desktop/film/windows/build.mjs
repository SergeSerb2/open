// Makes the window pictures: CHROME=... node windows/build.mjs <out>
import {cpSync, mkdirSync, writeFileSync} from 'node:fs';
import {dirname, join, resolve} from 'node:path';
import {fileURLToPath} from 'node:url';
import {build, shared} from '../tools/kit.mjs';
import {launch, wait} from '../../site/tools/browser.mjs';
import {serve} from '../../site/tools/serve.mjs';

const HERE = dirname(fileURLToPath(import.meta.url)), out = resolve(process.argv[2]), page = join(out, 'page');
const SHOTS = {morning: 0, folder: 0, calm: 0, work: 0, split: 0, article: 0, helper: 0, french: 0, english: 0, crew: [517, 784], inn: [813, 740], 'bar-0': 1, 'bar-1': 1, 'bar-2': 1, 'bar-3': 1};
// The browser makes the module of its own interface, so the film brings the two lists.
const interfaces = {name: 'interfaces', setup({onResolve, onLoad}) {
  onResolve({filter: /overlays\.mojom-webui\.js$/}, ({path}) => ({path, namespace: 'mojom'}));
  onLoad({filter: /.*/, namespace: 'mojom'}, () => ({contents: `
    const names = 'kHistory kBookmark kSearch kPage kSwitchTab kSwitchSplit kAction kSpace kExtension kFolder kSearchWord'.split(' ');
    export const ResultKind = Object.fromEntries(names.flatMap((n, i) => [[n, i], [i, n]]));
    export const SearchMode = {kNone: 0, kCommands: 1, kSite: 2, kTabs: 3, kHistory: 4, kBookmarks: 5};`}));
}};
mkdirSync(page, {recursive: true});
await build({entryPoints: ['window.ts', 'window.css'].map(f => join(HERE, f)), bundle: true, format: 'esm', outdir: page, logLevel: 'warning', loader: {'.woff2': 'file', '.png': 'file'}, plugins: [shared, interfaces]});
cpSync(join(HERE, '../../site/windows/index.html'), join(page, 'index.html'));

const server = await serve(page), browser = await launch('about:blank', {flags: process.platform === 'linux' ? ['--no-sandbox'] : []});
await browser.page.send('Emulation.setDeviceMetricsOverride', {width: 1280, height: 800, deviceScaleFactor: 2, mobile: false});
await browser.page.send('Emulation.setDefaultBackgroundColorOverride', {color: {r: 0, g: 0, b: 0, a: 0}});
for (const [shot, box] of Object.entries(SHOTS)) {
  await browser.page.send('Page.navigate', {url: `http://127.0.0.1:${server.port}/?shot=${shot}`});
  await wait(350);
  await browser.js('document.fonts.ready.then(() => 1)');
  let clip;
  if (Array.isArray(box)) {
    clip = {x: 0, y: 0, width: box[0], height: box[1], scale: 1};
  } else if (box) {
    clip = {...await browser.js(`(() => { const r = document.querySelector('[data-open="urlbar"]').getBoundingClientRect(); return {x: r.x, y: r.y, width: r.width, height: r.height}; })()`), scale: 1};
  }
  writeFileSync(join(out, `${shot}.png`), await browser.picture(clip ? {clip} : {}));
  if (shot === 'morning' || shot === 'folder') {
    // The eye comes very near to these rows.
    writeFileSync(join(out, `${shot}-side.png`), await browser.picture({clip: {x: 0, y: 0, width: 230, height: 800, scale: 3}}));
  }
  if (shot === 'article') {
    writeFileSync(join(out, 'strip.png'), await browser.picture({clip: {x: 0, y: 0, width: 230, height: 800, scale: 1}}));
  }
}
console.log(browser.errors.join('\n') || 'windows: ok');
await browser.quit();
server.close();
