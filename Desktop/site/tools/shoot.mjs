// Looks at the page: CHROME=... node tools/shoot.mjs <dist> <out> <size,size> <place,place> [reduced|nogl] [headed]
// A place is a section number; 1.5 is halfway between section 1 and 2, and 0@4 waits 4 seconds there.
import {mkdirSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {launch, wait} from './browser.mjs';
import {serve} from './serve.mjs';

const [dist, out, sizes, places, ...how] = process.argv.slice(2), server = await serve(dist);
mkdirSync(out, {recursive: true});
// Two browsers share the places of a size, so a run takes half the time.
const all = places.split(','), half = Math.ceil(all.length / 2);
const jobs = sizes.split(',').flatMap(size => [all.slice(0, half), all.slice(half)].filter(list => list.length).map(list => [size, list]));
async function shoot([size, list]) {
  const [width, height] = size.split('x').map(Number), phone = width < 900;
  const browser = await launch('about:blank', {width, height, flags: how.includes('nogl') ? ['--disable-3d-apis'] : []});
  const {page, js} = browser;
  await page.send('Emulation.setDeviceMetricsOverride', {width, height, deviceScaleFactor: phone ? 2 : 1, mobile: phone});
  if (how.includes('reduced')) {
    await page.send('Emulation.setEmulatedMedia', {features: [{name: 'prefers-reduced-motion', value: 'reduce'}]});
  }
  await page.send('Page.navigate', {url: `http://127.0.0.1:${server.port}/`});
  for (let i = 0; i < 60 && !await js('location.protocol === "http:" && document.readyState === "complete" && (document.documentElement.classList.contains("ready") || !document.documentElement.classList.contains("flying"))').catch(() => false); i++) {
    await wait(200);
  }
  for (const [n, name] of list.entries()) {
    const [place, seconds] = name.split('@').map(Number);
    await js(`(() => {
      const all = [...document.querySelectorAll('main > section')], tall = innerHeight, at = i => {
        const box = all[i].getBoundingClientRect(), from = box.top + scrollY;
        return [from, Math.max(from, from + box.height - tall)];
      };
      const i = Math.floor(${place}), f = ${place} - i, [a, b] = at(i), rest = i ? (a + b) / 2 : a;
      scrollTo({top: f ? b + (at(i + 1)[0] - b) * f : rest, behavior: 'instant'});
    })()`);
    await wait(seconds ? seconds * 1000 : n ? 1300 : place > .2 ? 2000 : 7500);
    writeFileSync(join(out, `${size}-${name}.png`), await browser.picture());
  }
  console.log(size, browser.errors.join('\n') || 'no errors', [...new Set(browser.requests.map(url => new URL(url).host))].join(' '));
  await browser.quit();
}
while (jobs.length) {
  await Promise.all(jobs.splice(0, 2).map(shoot));
}
server.close();
