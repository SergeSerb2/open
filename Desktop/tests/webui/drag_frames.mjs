// Work and frame times of a tab drag through a Space with 200 tabs. The control
// adds the work that the design avoids, so the numbers must get worse. "CPU" is
// the time of the page's main thread, so a busy host does not count.
//
//   CHROME=<Chrome for Testing> xvfb-run -a node Desktop/tests/webui/drag_frames.mjs
import {sleep} from './browser.mjs';
import {openDrag} from './drag_driver.mjs';

const kMoves = 150;
const page = await openDrag('', {width: 900, height: 1000, scale: Number(process.env.SCALE ?? 2)});
await page.evaluate("demo.actions.switchSpace('long')");
await sleep(800);

async function counters() {
  const {metrics} = await page.send('Performance.getMetrics');
  return Object.fromEntries(metrics.map(({name, value}) => [name, value]));
}
await page.send('Performance.enable');

async function measure(name, setup, path) {
  await page.evaluate(`$('space-pager').querySelector('[data-open=space][active] [data-open=space-scroll]').scrollTop = 0; ${setup}; 0`);
  const events = [];
  let on = true;
  page.onEvent(({method, params}) => on && method === 'Tracing.dataCollected' && events.push(...params.value));
  const complete = new Promise(resolve => page.onEvent(({method}) => method === 'Tracing.tracingComplete' && resolve()));
  await page.press(...await page.point('Long tab 4'));
  await page.move(80, 520, {steps: 4});
  await sleep(300);
  // How far the row is from the pointer when the event is done.
  await page.evaluate(`window.off = []; window.follow = event => {
      const [x, y] = $('drag-card').style.translate.split(' ').map(parseFloat);
      off.push(Math.hypot(x - event.clientX, (y || 0) - event.clientY)); };
    window.addEventListener('pointermove', follow); 0`);
  const before = await counters();
  await page.send('Tracing.start', {transferMode: 'ReportEvents', traceConfig: {
    includedCategories: ['devtools.timeline', 'disabled-by-default-devtools.timeline', 'disabled-by-default-devtools.timeline.frame']}});
  for (let i = 0; i < kMoves; i++) {
    await page.mouse('mouseMoved', ...path(i));
  }
  await sleep(250);
  await page.send('Tracing.end');
  await complete;
  on = false;
  const after = await counters();
  await page.key('Escape');
  await page.release();
  await sleep(400);
  const off = await page.evaluate('window.removeEventListener("pointermove", follow); window.stop?.(); window.stop = null; off');
  const main = events.find(entry => entry.name === 'FireAnimationFrame' || entry.name === 'UpdateLayerTree' || entry.name === 'PrePaint').tid;
  const frames = events.filter(entry => entry.name === 'BeginMainThreadFrame' && entry.tid === main).map(entry => entry.ts).sort((a, b) => a - b);
  const work = frames.map(() => 0);
  for (const task of events.filter(entry => entry.name === 'RunTask' && entry.tid === main && entry.tdur)) {
    const index = frames.findIndex(start => start > task.ts);
    if (index > 0) work[index - 1] += task.tdur / 1000;
  }
  work.sort((a, b) => a - b);
  const draws = events.filter(entry => entry.name === 'DrawFrame').map(entry => entry.ts / 1000).sort((a, b) => a - b);
  const gaps = draws.slice(1).map((time, i) => time - draws[i]).sort((a, b) => a - b);
  const at = (list, share) => list[Math.min(list.length - 1, Math.floor(list.length * share))].toFixed(1);
  console.log(`${name}: ${off.length} moves, ${work.length} frames; CPU per frame p50 ${at(work, 0.5)} p95 ${at(work, 0.95)} max ${at(work, 1)} ms, ` +
      `${(100 * work.filter(ms => ms < 1000 / 120).length / work.length).toFixed(0)}% in 8.3 ms; ` +
      `${((after.LayoutCount - before.LayoutCount) / off.length).toFixed(2)} layouts per move; ` +
      `${draws.length} draws, interval p50 ${at(gaps, 0.5)} p95 ${at(gaps, 0.95)} max ${at(gaps, 1)} ms; ` +
      `row off the pointer at most ${Math.max(...off).toFixed(1)} px`);
}

// Up and down through the list, a new target every few moves.
const sweep = i => [80, 520 + 260 * Math.sin(i / 12)];
await measure('list', '', sweep);
await measure('into the Essentials and back', '', i => [80, 330 + 230 * Math.sin(i / 12)]);
await measure('at the lower edge, scrolling', '', i => [80 + i % 5, 950 + i % 9]);
await measure('control: a layout of the list in every move', `
    (() => { const scroll = row('Long tab 4').closest('[data-open=space-scroll]'); let n = 0;
      const work = () => { scroll.style.paddingInline = (++n % 2) + 'px'; row('Long tab 9').getBoundingClientRect(); };
      window.addEventListener('pointermove', work);
      window.stop = () => { window.removeEventListener('pointermove', work); scroll.style.paddingInline = ''; }; })()`, sweep);
await page.close();
