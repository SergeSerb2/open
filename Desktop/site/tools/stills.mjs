// Takes the still pictures out of the live scene: CHROME=... node tools/stills.mjs <dist> <out>
// They stand in for the scene when it cannot run. "poster" is its first picture.
import {mkdirSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {launch, wait} from './browser.mjs';
import {serve} from './serve.mjs';

const PLACES = {hello: 0, spaces: 1, tabs: 2, pins: 3, split: 4, peek: 5, compact: 6, extensions: 7, updates: 8, download: 7.55};
const [dist, out] = process.argv.slice(2), server = await serve(dist);
mkdirSync(out, {recursive: true});

async function take(shape, width, height, names) {
  const {page, js, picture, quit} = await launch('about:blank');
  await page.send('Emulation.setDeviceMetricsOverride', {width, height, deviceScaleFactor: 1, mobile: false});
  await page.send('Page.addScriptToEvaluateOnNewDocument', {source: `addEventListener('DOMContentLoaded', () => {
    for (const part of document.querySelectorAll('header, nav, main')) part.style.visibility = 'hidden';
  })`});
  await page.send('Page.navigate', {url: `http://127.0.0.1:${server.port}/`});
  while (!await js('!!document.querySelector("#scene.lit")').catch(() => false)) {
    await wait(20);
  }
  if (names[0] === 'hello') {
    writeFileSync(join(out, `poster-${shape}.png`), await picture());
  }
  while (!await js('document.documentElement.classList.contains("ready")')) {
    await wait(100);
  }
  for (const name of names) {
    const place = PLACES[name];
    await js(`(() => {
      const all = [...document.querySelectorAll('main > section')].map(s => s.getBoundingClientRect()), i = Math.floor(${place}), f = ${place} - i;
      const rest = b => b.top + scrollY + (b.height - innerHeight) / 2;
      scrollTo({top: i ? rest(all[i]) + (f ? f * (rest(all[i + 1]) - rest(all[i])) : 0) : 0, behavior: 'instant'});
    })()`);
    await wait(name === 'hello' ? 9500 : 2600);
    writeFileSync(join(out, `${name}-${shape}.png`), await picture());
  }
  await quit();
}

const names = Object.keys(PLACES), first = names.slice(0, 4), rest = names.slice(4);
await Promise.all([take('wide', 1920, 1200, first), take('wide', 1920, 1200, rest)]);
await Promise.all([take('tall', 900, 1500, first), take('tall', 900, 1500, rest)]);
server.close();
