// Checks on the real sidebar page that the look stays calm:
//   the light of a Space runs once, when the swipe has settled, and never idles
//   the weave does not move with the rows, and it is off when a person asks for less
//   the frame times of twelve Space swipes
//   CHROME=<Chrome> CHROME_ARGS=--headless=new node brand/lift/tools/calm.mjs
import {openDemo, sleep} from '../../../Desktop/tests/webui/browser.mjs';

const check = (name, good, detail = '') => {
  console.log(`${good ? 'PASS' : 'FAIL'} ${name}${detail && ': ' + detail}`);
  if (!good) process.exitCode = 1;
};
const swipe = (page, x, speed = 600) => page.send('Input.synthesizeScrollGesture',
    {x: 90, y: 450, xDistance: x, yDistance: 0, speed, gestureSourceType: 'mouse', preventFling: true});
// Each frame: the scroll position, and the running lights.
const watch = `window.ticks = []; window.ticking = true; window.lights = new Set();
  requestAnimationFrame(function tick(now) {
    const running = document.getAnimations().filter(a => a.effect.pseudoElement === '::before' && a.effect.target.dataset.open === 'space' &&
        a.effect.getComputedTiming().progress !== null);
    running.forEach(a => lights.add(a));
    ticks.push([now, pager.scrollLeft, running.length]);
    if (ticking) requestAnimationFrame(tick);
  }); 0`;
const stop = `ticking = false, {ticks, lights: lights.size, idle: document.getAnimations().filter(a => a.timeline === document.timeline).length,
  lasts: Math.max(0, ...[...lights].map(a => a.effect.getTiming().duration))}`;
const weave = `getComputedStyle(document.querySelector('[data-open=space-themes]'), '::after').backgroundImage.startsWith('url(')`;

// Resolves when the pager stands and no light runs.
const rest = `new Promise(function wait(done) { setTimeout(() => pager.hasAttribute('moving') || document.getAnimations().some(a => a.timeline === document.timeline) ? wait(done) : done(), 100); })`;

async function open(options) {
  const page = await openDemo('state=pager', {scale: 2, ...options});
  await sleep(500);
  await page.evaluate(`demo.actions.switchSpace('music'), ${rest}`);
  await page.evaluate(watch);
  return page;
}
const moving = ticks => ticks.slice(1).filter(([, x], i) => x !== ticks[i][1]);

const jobs = [];

jobs.push(async () => {
  const page = await open();
  await swipe(page, -140);
  await sleep(900);
  // Work inside the open Space is no reason for a light.
  await page.evaluate(`document.querySelector('[data-open=space][active] [data-open=tab]:not([selected])').click(),
      document.querySelector('[data-open=space][active] [data-open=folder-label]')?.click(), new Promise(resolve => setTimeout(resolve, 700))`);
  const {ticks, lights, idle, lasts} = await page.evaluate(stop);
  check('one swipe, one light, also after a tab and a folder click', lights === 1 && lasts === 300, `${lights} light, ${lasts} ms`);
  check('no light while the pages move', moving(ticks).every(([,, n]) => !n));
  check('nothing runs when idle', idle === 0, `${idle} animations`);
  await page.close();
});
jobs.push(async () => {
  const page = await open();
  // Four flicks, with the pause that a hand makes between them.
  for (const x of [-140, -140, -140, -140]) { await sleep(120); await swipe(page, x, 2400); }
  await sleep(900);
  const {ticks, lights} = await page.evaluate(stop);
  const longest = ticks.slice(1).reduce(([most, since], [now, x], i) => x === ticks[i][1] ? [most, since] : [i && since ? Math.max(most, now - since) : most, now], [0, 0])[0];
  check('fast swipe through four Spaces: only the last one gets the light', lights === 1 || longest > 200, `${lights} light, longest rest ${Math.round(longest)} ms`);
  await page.close();
});
jobs.push(async () => {
  const page = await open();
  await swipe(page, -140);
  await page.evaluate("new Promise(function wait(done, reject, left = 60) { lights.size || !left ? done() : requestAnimationFrame(() => wait(done, reject, left - 1)); })");
  await swipe(page, -140);
  await sleep(900);
  const {ticks, lights} = await page.evaluate(stop);
  const lit = ticks.filter(([,, n]) => n).length;
  check('a swipe during the light ends the light', lights === 2 && moving(ticks).every(([,, n]) => !n), `${lights} lights, ${lit} frames`);
  await page.close();
});
jobs.push(async () => {
  const page = await open({reducedMotion: true});
  await page.evaluate("demo.actions.switchSpace('garden'), new Promise(resolve => setTimeout(resolve, 900))");
  const {lights} = await page.evaluate(stop);
  check('Reduce Motion: no light', lights === 0);
  check('the weave is on', await page.evaluate(weave));
  await page.close();
});
const less = async ([name, value]) => {
  const page = await open({media: {[name]: value}});
  check(`${name}: ${value} turns the weave off`, !await page.evaluate(weave));
  await page.close();
};
const still = async scale => {
  // Only the cloth and its weave stay in the picture.
  const page = await openDemo('state=pager', {scale});
  await sleep(400);
  await page.evaluate(`demo.actions.switchSpace('research'), document.head.insertAdjacentHTML('beforeend',
      '<style>* { visibility: hidden !important } [data-open^=space-theme] { visibility: visible !important }</style>'), ${rest}`);
  const shots = [];
  for (const top of [0, 7, 133.5]) {
    await page.evaluate(`document.querySelector('[data-open=space][active] [data-open=space-scroll]').scrollTop = ${top}, new Promise(resolve => setTimeout(resolve, 200))`);
    shots.push((await page.screenshot()).toString('base64'));
  }
  // The graphics chip gives up to 2 of 255 between two pictures at rest (M1).
  const change = await page.evaluate(`Promise.all(${JSON.stringify(shots)}.map(async shot => {
    const image = new Image; image.src = 'data:image/png;base64,' + shot; await image.decode();
    const canvas = new OffscreenCanvas(image.width, image.height).getContext('2d'); canvas.drawImage(image, 0, 0);
    return canvas.getImageData(0, 0, image.width, image.height).data;
  })).then(([first, ...rest]) => rest.reduce((most, data) => data.reduce((max, value, i) => Math.max(max, Math.abs(value - first[i])), most), 0))`);
  check(`the weave stands still while rows scroll, at ${scale}x`, change <= 2, `${change} of 255`);
  await page.close();
};
jobs.push(() => less(['prefers-contrast', 'more']), () => less(['prefers-reduced-transparency', 'reduce']),
          ...[1, 1.25, 1.5, 2].map(scale => () => still(scale)));
await Promise.all([0, 1, 2, 3].map(async () => { while (jobs.length) await jobs.shift()(); }));

// Alone, because a second page would change the times.
{
  const page = await open();
  for (let round = 0; round < 3; round++) for (const x of [-140, -140, 140, 140]) { await swipe(page, x); await sleep(350); }
  const {ticks} = await page.evaluate(stop);
  const gaps = ticks.slice(1).map(([now, x], i) => [now - ticks[i][0], x !== ticks[i][1]]).filter(([, moved]) => moved).map(([gap]) => gap).sort((a, b) => a - b);
  const at = part => gaps[Math.min(gaps.length - 1, Math.floor(gaps.length * part))].toFixed(1);
  console.log(`swipe: ${gaps.length} frames, median ${at(.5)} ms, 95 % ${at(.95)} ms, longest ${at(1)} ms`);
}
process.exit();
