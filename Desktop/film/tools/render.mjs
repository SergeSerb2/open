// Draws frames of the film with a real clock-free step for each frame.
//   node tools/render.mjs <pictures> <out> [--cut film] [--size 960x540] [--frames 0-1919] [--every 1] [--list 1,2,3]
//                         [--blur 0] [--rough] [--png] [--fine] [--threads 5]
// CHROME is the path of a Chromium. A frame that is already there is not drawn again.
import {cpSync, existsSync, mkdirSync, mkdtempSync, readFileSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join, resolve} from 'node:path';
import {fileURLToPath} from 'node:url';
import {parseArgs} from 'node:util';
import {launch, wait} from '../../site/tools/browser.mjs';
import {serve} from '../../site/tools/serve.mjs';
import {build, shared} from './kit.mjs';

const {values: o, positionals: [pictures, target]} = parseArgs({allowPositionals: true, options: {
  cut: {type: 'string', default: 'film'}, size: {type: 'string', default: '960x540'}, frames: {type: 'string', default: '0-99999'}, every: {type: 'string', default: '1'}, list: {type: 'string'},
  blur: {type: 'string', default: '0'}, rough: {type: 'boolean'}, png: {type: 'boolean'}, fine: {type: 'boolean'}, sky: {type: 'string'}, threads: {type: 'string', default: '5'}, load: {type: 'string', default: '10'}}});
const HERE = join(dirname(fileURLToPath(import.meta.url)), '../src'), out = resolve(target), page = mkdtempSync(join(tmpdir(), 'open-film-'));
mkdirSync(out, {recursive: true});
await build({entryPoints: ['film.ts', 'film.css'].map(f => join(HERE, f)), bundle: true, format: 'iife', outdir: page, logLevel: 'warning', loader: {'.woff2': 'file'}, plugins: [shared]});
cpSync(join(HERE, 'index.html'), join(page, 'index.html'));
cpSync(resolve(pictures), join(page, 'pictures'), {recursive: true, filter: f => !f.endsWith('/page')});

// Without a GPU the drawing runs on the processor. This keeps it to a few threads.
const linux = process.platform === 'linux';
if (linux) {
  writeFileSync(join(page, 'SwiftShader.ini'), `[Processor]\nThreadCount=${o.threads}\nAffinityMask=0\n`);
}
process.chdir(page);
const server = await serve(page), [width, height] = o.size.split('x').map(Number);
const browser = await launch(`http://127.0.0.1:${server.port}/`, {flags: linux ? ['--no-sandbox', '--use-angle=swiftshader', '--enable-unsafe-swiftshader', '--ignore-gpu-blocklist', '--disable-dev-shm-usage'] : []});
await wait(300);
const names = ['morning', 'folder', 'calm', 'work', 'split', 'article', 'helper', 'french', 'english', 'crew', 'inn', 'strip', 'bar-0', 'bar-1', 'bar-2', 'bar-3', 'morning-side', 'folder-side'];
const quality = {width, height, fine: !!o.fine, blur: Number(o.blur), sheet: o.fine ? [240, 144] : [192, 112], far: o.fine ? [160, 96] : [96, 64], sky: Number(o.sky) || (o.fine ? 1.5 : 2)};
const busy = () => linux ? Number(readFileSync('/proc/loadavg', 'utf8').split(' ')[0]) : 0;
const fail = message => {
  console.error(message, browser.errors.join('\n').slice(0, 3000));
  process.exit(1);
};
await browser.js(`begin(${JSON.stringify(quality)}, ${JSON.stringify(names)}, '${o.cut}').then(() => 1)`).catch(e => fail(e.message));
const count = await browser.js(`frames('${o.cut}')`), [first, last] = o.frames.split('-').map((v, i) => i ? Math.min(Number(v), count - 1) : Number(v)), type = o.png ? 'image/png' : 'image/jpeg';
const frames = o.list ? o.list.split(',').map(Number) : Array.from({length: Math.floor((last - first) / Number(o.every)) + 1}, (_, i) => first + i * Number(o.every));
const start = Date.now();
let done = 0, waited = 0;
for (const frame of frames) {
  const file = join(out, `${String(frame).padStart(5, '0')}.${o.png ? 'png' : 'jpg'}`);
  if (existsSync(file)) {
    continue;
  }
  while (busy() > Number(o.load)) {
    waited += 3;
    await wait(3000);
  }
  writeFileSync(file, Buffer.from(await browser.js(`shot(${frame}, '${type}', .96, ${!!o.rough})`).catch(e => fail(`frame ${frame}: ${e.message}`)), 'base64'));
  if (++done % 60 === 0) {
    console.log(`${frame}: ${((Date.now() - start) / done / 1000).toFixed(2)} s a frame, load ${busy()}`);
  }
}
if (browser.errors.length) {
  fail('errors');
}
console.log(`${done} frames, ${((Date.now() - start) / 1000).toFixed(0)} s, ${waited} s waited`);
await browser.quit();
server.close();
