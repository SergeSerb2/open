// Rides through the page in a real window with real wheel events, and measures every frame:
// CHROME=... node tools/ride.mjs <dist> [width] [height] [scale]
// Run it on a Mac with a free screen: a headless or a busy computer proves nothing about speed.
import {execSync} from 'node:child_process';
import {pathToFileURL} from 'node:url';
import {launch, wait} from './browser.mjs';
import {serve} from './serve.mjs';

// Runs in the page before its own scripts: times each frame, its script and its work on the GPU.
const PROBE = `(() => {
  const log = window.ride = {at: [], script: [], gpu: [], lit: 0}, own = window.requestAnimationFrame.bind(window), open = [];
  let gl, timer;
  const get = HTMLCanvasElement.prototype.getContext;
  HTMLCanvasElement.prototype.getContext = function(...a) {
    const made = get.apply(this, a);
    if (this.id === 'scene' && made) {
      gl = made;
      timer = gl.getExtension('EXT_disjoint_timer_query_webgl2');
    }
    return made;
  };
  window.requestAnimationFrame = call => own(now => {
    const query = log.on && gl && timer && gl.createQuery(), from = performance.now();
    query && gl.beginQuery(timer.TIME_ELAPSED_EXT, query);
    call(now);
    if (query) {
      gl.endQuery(timer.TIME_ELAPSED_EXT);
      open.push(query);
      while (open.length && gl.getQueryParameter(open[0], gl.QUERY_RESULT_AVAILABLE)) {
        log.gpu.push(gl.getQueryParameter(open[0], gl.QUERY_RESULT) / 1e6);
        gl.deleteQuery(open.shift());
      }
    }
    log.on && log.script.push(performance.now() - from);
  });
  own(function beat(now) {
    log.on && log.at.push(now);
    log.lit ||= document.querySelector('#scene.lit') ? performance.now() : 0;
    own(beat);
  });
})()`;

const row = list => {
  const sorted = [...list].sort((a, b) => a - b), at = q => +(sorted[Math.min(sorted.length - 1, Math.floor(q * sorted.length))] ?? 0).toFixed(2);
  return {frames: list.length, p50: at(.5), p95: at(.95), p99: at(.99), max: at(1)};
};
const load = () => execSync('uptime').toString().replace(/.*averages?: /, '').trim();
const ease = f => f * f * f * (f * (f * 6 - 15) + 10);

// The seconds the ride rests at each stop, and the seconds to the next one.
export const REST = [4.7, 3.4, 1.2, 1.2, 1.3, 1.4, 1.2, 1, 1.2, 2.8], WAY = [1.7, 3.6, 1.9, 1.9, 1.7, 1.7, 1.9, 1.9, 2.4];

export async function ride(dist, {width = 1440, height = 900, scale = 1, begin = async () => {}, end = async () => {}} = {}) {
  const server = await serve(dist), before = load();
  const browser = await launch(`http://127.0.0.1:${server.port}/robots.txt`, {x: 30, y: 38, width: Math.round(width * scale), height: Math.round(height * scale) + 32, headless: false, flags: ['--mute-audio']}), {page, js} = browser;
  await page.send('Page.addScriptToEvaluateOnNewDocument', {source: PROBE});
  // A page larger than the screen is made smaller to fit into the window.
  if (scale < 1) {
    await page.send('Emulation.setDeviceMetricsOverride', {width, height, deviceScaleFactor: 0, mobile: false, scale});
  }
  await page.send('Page.navigate', {url: `http://127.0.0.1:${server.port}/`});
  while (!await js('document.documentElement.classList.contains("ready")').catch(() => false)) {
    await wait(50);
  }
  const start = await js(`({lit: Math.round(ride.lit), text: Math.round(performance.getEntriesByName('first-contentful-paint')[0]?.startTime), size: [innerWidth, innerHeight, scene.width, scene.height]})`);
  await begin(browser);
  const stops = await js(`[...document.querySelectorAll('main > section')].map(s => { const b = s.getBoundingClientRect(), from = b.top + scrollY; return [from, Math.max(from, from + b.height - innerHeight)]; })`);
  // Where the page is at each second: it drifts a little at a stop and glides to the next.
  const marks = [[0, 0]];
  stops.forEach(([from, to], i) => {
    const near = i ? from + (to - from) * .3 : 0, far = i === stops.length - 1 ? near : from + (to - from) * (i ? .7 : .45), at = marks.at(-1)[0];
    marks.at(-1)[1] = near;
    marks.push([at + REST[i], far], ...(i < WAY.length ? [[at + REST[i] + WAY[i], 0]] : []));
  });
  const seconds = marks.at(-1)[0], place = t => {
    const i = Math.min(marks.length - 2, marks.findLastIndex(([at]) => at <= t)), [a, y0] = marks[i], [b, y1] = marks[i + 1], f = Math.min(1, (t - a) / (b - a));
    return y0 + (y1 - y0) * (i % 2 ? ease(f) : f);
  };
  await js('ride.on = true');
  const from = performance.now();
  let done = 0, dyed = 0;
  const cloths = await js(`document.querySelectorAll('.cloths label').length`);
  for (let t = 0; t < seconds; t = (performance.now() - from) / 1000) {
    const step = Math.round(place(t) - done);
    if (step) {
      done += step;
      page.send('Input.dispatchMouseEvent', {type: 'mouseWheel', x: width * .5, y: height * .3, deltaX: 0, deltaY: step});
    }
    // At the Spaces the visitor tries another color set, and goes back.
    const turn = [marks[2][0] + .3, marks[2][0] + 2][dyed];
    if (cloths && t > turn) {
      js(`document.querySelectorAll('.cloths input')[${[1, 0][dyed++]}].click()`);
    }
    await wait(6);
  }
  const log = await js('ride.on = false, {at: ride.at, script: ride.script, gpu: ride.gpu, y: scrollY, landed: document.documentElement.classList.contains("landed"), size: [scene.width, scene.height]}');
  await end(browser);
  const gaps = log.at.slice(1).map((t, i) => t - log.at[i]);
  const result = {load: [before, load()], ...start, end: log.size, landed: log.landed, seconds: +seconds.toFixed(1), frame: row(gaps), over16: gaps.filter(g => g > 16.7).length, over33: gaps.filter(g => g > 33.4).length,
    late: gaps.map((g, i) => [g, (log.at[i] - log.at[0]) / 1000]).filter(([g]) => g > 30).map(([g, t]) => `${g.toFixed(0)}ms@${t.toFixed(1)}s`).slice(0, 30), script: row(log.script), gpu: row(log.gpu), errors: browser.errors};
  await browser.quit();
  server.close();
  return result;
}

if (import.meta.url === pathToFileURL(process.argv[1]).href) {
  const [dist, width, height, scale] = process.argv.slice(2);
  for (const [name, value] of Object.entries(await ride(dist, {width: +(width ?? 1440), height: +(height ?? 900), scale: +(scale ?? 1)}))) {
    console.log(name.padEnd(8), JSON.stringify(value));
  }
}
