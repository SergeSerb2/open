// Frame times of Space swipes on the demo page: 12 Spaces, 200 tabs in one.
// The control blocks the main thread, so the numbers must get worse.
//
//   CHROME=<Chrome for Testing> xvfb-run -a node Desktop/tests/webui/pager_frames.mjs
import {openDemo, sleep} from './browser.mjs';

const page = await openDemo('state=pager', {scale: Number(process.env.SCALE ?? 2)});
await sleep(500);

async function measure(name, during) {
  await page.evaluate("demo.actions.switchSpace('music'), new Promise(resolve => setTimeout(resolve, 700))");
  const events = [];
  let on = true;
  page.onEvent(({method, params}) => on && method === 'Tracing.dataCollected' && events.push(...params.value));
  const complete = new Promise(resolve => page.onEvent(({method}) => method === 'Tracing.tracingComplete' && resolve()));
  await page.evaluate(`window.ticks = []; window.ticking = true; demo.log.blends.length = 0;
    requestAnimationFrame(function tick(now) { ticks.push([now, pager.scrollLeft]); if (ticking) requestAnimationFrame(tick); }); 0`);
  await page.send('Tracing.start', {transferMode: 'ReportEvents', traceConfig: {
    includedCategories: ['devtools.timeline', 'disabled-by-default-devtools.timeline', 'disabled-by-default-devtools.timeline.frame']}});
  await during();
  // Into the long list, on to the next Space, and back.
  for (const x of [-140, -140, 140, 140]) {
    await page.send('Input.synthesizeScrollGesture', {
      x: 90, y: 450, xDistance: x, yDistance: 0, speed: 600, gestureSourceType: 'mouse', preventFling: true});
    await sleep(350);
  }
  const {ticks, blends} = await page.evaluate('ticking = false, clearInterval(window.job), {ticks, blends: demo.log.blends.length}');
  await page.send('Tracing.end');
  await complete;
  on = false;
  // Frames in which the list moved.
  const gaps = ticks.slice(1).map(([now, x], i) => [now - ticks[i][0], x !== ticks[i][1]])
      .filter(([, moved]) => moved).map(([gap]) => gap).sort((a, b) => a - b);
  const at = share => gaps[Math.min(gaps.length - 1, Math.floor(gaps.length * share))].toFixed(1);
  // What the compositor put on screen, at most one swipe apart.
  const draws = events.filter(entry => entry.name === 'DrawFrame').map(entry => entry.ts / 1000).sort((a, b) => a - b);
  const drawn = draws.slice(1).map((time, i) => time - draws[i]).filter(gap => gap < 150).sort((a, b) => a - b);
  const drawnAt = share => drawn[Math.min(drawn.length - 1, Math.floor(drawn.length * share))].toFixed(1);
  const main = events.find(entry => entry.name === 'FireAnimationFrame').tid;
  const tasks = events.filter(entry => entry.name === 'RunTask' && entry.tid === main && entry.dur).map(entry => entry.dur / 1000);
  console.log(`${name}: ${gaps.length} moving frames, interval median ${at(0.5)} p95 ${at(0.95)} max ${at(1)} ms; ` +
      `compositor ${draws.length} draws, interval p50 ${drawnAt(0.5)} p95 ${drawnAt(0.95)} max ${drawnAt(1)} ms; ` +
      `longest main task ${Math.max(...tasks).toFixed(1)} ms; ${blends} frame colors sent`);
}

const kResearch = 'demo.fixture.spaces[5].tabs[100].id';
await measure('swipes', async () => {});
await measure('swipes with a title change every 50 ms', () => page.evaluate(
    `window.job = setInterval(() => { demo.updateTab(${kResearch}, tab => ({...tab, title: 'Tab ' + performance.now()})); demo.update(); }, 50); 0`));
await measure('control: main thread blocked 60 of every 100 ms', () => page.evaluate(
    'window.job = setInterval(() => { const end = performance.now() + 60; while (performance.now() < end); }, 100); 0'));
await page.close();
