// Checks the Lift look on the real sidebar page, in light and dark:
//   1 text contrast of every visible text in every Space, from computed styles
//   2 frame times of four Space swipes with and without the look
//   CHROME=<Chrome> CHROME_ARGS=--headless=new node brand/lift/tools/check-day.mjs [contrast|frames]
import {openDemo, sleep} from '../../../Desktop/tests/webui/browser.mjs';
const only = process.argv[2];

const contrast = `(() => {
  const c = document.createElement('canvas').getContext('2d', {willReadFrequently: true});
  const rgba = v => { c.clearRect(0,0,1,1); c.fillStyle = v; c.fillRect(0,0,1,1); const d = c.getImageData(0,0,1,1).data; return [d[0], d[1], d[2], d[3] / 255]; };
  const over = (a, b) => [0,1,2].map(i => a[i] * a[3] + b[i] * (1 - a[3]));
  const lum = v => { const l = v.map(x => (x /= 255) <= .03928 ? x / 12.92 : ((x + .055) / 1.055) ** 2.4); return .2126*l[0] + .7152*l[1] + .0722*l[2]; };
  const cr = (a, b) => { const [x, y] = [lum(a), lum(b)].sort((p, q) => q - p); return (x + .05) / (y + .05); };
  const out = {};
  const themes = document.querySelectorAll('[data-open=space-theme]');
  document.querySelectorAll('[data-open=space-page]').forEach((page, i) => {
    const cloth = rgba(getComputedStyle(themes[i]).backgroundColor);
    for (const name of ['space-name', 'tab-label', 'folder-name', 'clear-tabs-label', 'new-tab']) for (const e of page.querySelectorAll('[data-open="' + name + '"]')) {
      let bg = cloth.slice(0, 3), alpha = 1;
      for (let p = e; p !== page; p = p.parentElement) alpha *= +getComputedStyle(p).opacity;
      const row = e.closest('[data-open=tab]')?.querySelector('[data-open=tab-background]');
      if (row) bg = over(rgba(getComputedStyle(row).backgroundColor), bg);
      if (!alpha) continue;
      const ink = rgba(getComputedStyle(e).color); ink[3] *= alpha;
      const r = cr(over(ink, bg), bg);
      out[name] = Math.min(out[name] ?? 99, +r.toFixed(2));
    }
  });
  return out;
})()`;

async function contrasts(theme, brand) {
  const page = await openDemo('state=lift&theme=' + theme + '&brand=' + brand);
  await sleep(500);
  await page.evaluate("document.querySelector('[data-open=sidebar]').setAttribute('implicit-hover', '')");
  await sleep(300);
  const got = await page.evaluate(contrast);
  page.close?.();
  return ['contrast', theme, brand, JSON.stringify(got)].join(' ');
}

async function frames(brand) {
  const page = await openDemo('state=pager&brand=' + brand, {scale: 2});
  await sleep(500);
  await page.evaluate("demo.actions.switchSpace('music'), new Promise(resolve => setTimeout(resolve, 700))");
  await page.evaluate(`window.ticks = []; window.ticking = true;
    requestAnimationFrame(function tick(now) { ticks.push([now, pager.scrollLeft]); if (ticking) requestAnimationFrame(tick); }); 0`);
  for (let round = 0; round < 3; round++) for (const x of [-140, -140, 140, 140]) {
    await page.send('Input.synthesizeScrollGesture', {x: 90, y: 450, xDistance: x, yDistance: 0, speed: 600, gestureSourceType: 'mouse', preventFling: true});
    await sleep(350);
  }
  const ticks = await page.evaluate('ticking = false, ticks');
  const gaps = ticks.slice(1).map(([now, x], i) => [now - ticks[i][0], x !== ticks[i][1]]).filter(([, moved]) => moved).map(([gap]) => gap).sort((a, b) => a - b);
  const at = share => gaps[Math.min(gaps.length - 1, Math.floor(gaps.length * share))].toFixed(1);
  page.close?.();
  return `frames ${brand}: ${gaps.length} frames, median ${at(.5)} ms, 95 % ${at(.95)} ms, longest ${at(1)} ms`;
}

if (only !== 'frames') {
  const jobs = ['light', 'dark'].flatMap(t => ['none', 'lift'].map(b => contrasts(t, b)));
  for (const line of await Promise.all(jobs)) console.log(line);
}
if (only !== 'contrast') for (const brand of ['none', 'lift', 'none', 'lift']) console.log(await frames(brand));
process.exit(0);
