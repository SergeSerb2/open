// Measures the way of the eye: node tools/motion.mjs [film] [first-last] [--each]
// For each shot: the fastest frame, the hardest change of speed, and every place
// where the speed changes much more in one frame than in the frames around it.
import {mkdtempSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';
import {build, shared} from './kit.mjs';

const HERE = dirname(fileURLToPath(import.meta.url)), out = join(mkdtempSync(join(tmpdir(), 'open-motion-')), 'way.mjs');
await build({stdin: {contents: `export {moment} from './src/moment.js'; export {crew, poses} from './src/crew.js'; export * from './timeline.js';`, resolveDir: join(HERE, '..')}, bundle: true, format: 'esm', platform: 'node', outfile: out, logLevel: 'warning', plugins: [shared]});
const {moment, poses, crew, FPS, cuts} = await import(pathToFileURL(out));
const [name = 'film', range] = process.argv.slice(2).filter(a => !a.startsWith('--')), cut = cuts[name], N = cut.bars * 60, [first, last] = (range ?? `0-${N - 1}`).split('-').map(Number);
const sub = (a, b) => a.map((v, i) => v - b[i]), long = a => Math.hypot(...a), unit = a => a.map(v => v / long(a));
const eyes = Array.from({length: N}, (_, f) => {
  const m = moment(f / FPS, cut), gone = m.rise * (1 - m.loose);
  return {bar: f / 60, at: [m.eye.at[0], m.eye.at[1], m.eye.at[2] + gone], way: unit(sub(m.eye.look, m.eye.at)), up: unit(m.eye.up), tall: m.eye.tall, white: m.white};
});
// Metres in a second, and how far the picture moves: parts of its height in a frame.
const steps = eyes.map((e, f) => {
  const p = eyes[f - 1];
  return !p ? {v: [0, 0, 0], turn: [0, 0, 0]} : {v: sub(e.at, p.at).map(x => x * FPS), turn: sub(e.way, p.way).map(x => x / (2 * e.tall))};
});
const a = steps.map((s, f) => f < 2 ? 0 : long(sub(s.v, steps[f - 1].v)) * FPS), t = steps.map((s, f) => f < 2 ? 0 : long(sub(s.turn, steps[f - 1].turn)) * 100);
// A join lies in the light or behind the balloon that fills the lens.
const joined = f => (cut.wipes ?? []).some(at => Math.abs(f - at * 60) < 3);
const hidden = f => joined(f) || eyes[f].white > .93 && eyes[f - 1]?.white > .5;
console.log('shot            bars            m/s    m/s2    turn %/frame   change of turn');
for (const s of cut.shots) {
  const frames = Array.from({length: Math.round((s.to - s.from) * 60)}, (_, i) => Math.round(s.from * 60) + i).filter(f => f >= first && f <= last && f > 1 && !hidden(f));
  if (!frames.length) continue;
  const top = f => Math.max(...frames.map(f));
  console.log(s.name.padEnd(15), `${s.from}-${s.to}`.padEnd(12), top(f => long(steps[f].v)).toFixed(1).padStart(6), top(f => a[f]).toFixed(0).padStart(7), (top(f => long(steps[f].turn)) * 100).toFixed(2).padStart(10), top(f => t[f]).toFixed(2).padStart(14));
}
const jumps = [];
for (let f = Math.max(3, first); f < Math.min(N - 2, last); f++) {
  if (hidden(f) || hidden(f - 1) || hidden(f + 1)) continue;
  const near = Math.max(a[f - 2], a[f - 1], a[f + 1], a[f + 2]), nearTurn = Math.max(t[f - 2], t[f - 1], t[f + 1], t[f + 2]);
  if (a[f] > 40 && a[f] > 2.2 * near || t[f] > .35 && t[f] > 2.2 * nearTurn) jumps.push(`frame ${f} (bar ${eyes[f].bar.toFixed(2)}): ${a[f].toFixed(0)} m/s2, turn ${t[f].toFixed(2)}`);
}
console.log(jumps.length ? `jumps:\n${jumps.join('\n')}` : 'no jump');
if (process.argv.includes('--each')) {
  for (let f = first; f <= last; f++) console.log(f, eyes[f].bar.toFixed(2), 'speed', long(steps[f].v).toFixed(1), 'm/s, change', a[f].toFixed(0), 'm/s2, turn', (long(steps[f].turn) * 100).toFixed(2), '% of the picture, change', t[f].toFixed(2));
}

// A balloon that comes or goes must do it where nobody sees it.
const wide = cut.shape === 'wide' ? 16 / 9 : 9 / 16, all = Array.from({length: N}, (_, f) => poses(moment(f / FPS, cut)));
const seen = (f, at) => {
  const e = moment(f / FPS, cut), w = unit(sub(e.eye.look, e.eye.at)), d = sub(at, e.eye.at), dot = (p, q) => p.reduce((s, v, i) => s + v * q[i], 0), cross = (p, q) => [p[1] * q[2] - p[2] * q[1], p[2] * q[0] - p[0] * q[2], p[0] * q[1] - p[1] * q[0]];
  const r = unit(cross(w, e.eye.up)), u = cross(r, w), z = dot(d, w), room = 10 * Math.hypot(1, e.eye.tall * wide);
  return e.outside && z > 0 && e.white < .97 && at[2] + 8 + e.rise > -42 && Math.abs(dot(d, r)) < z * e.eye.tall * wide + room && Math.abs(dot(d, u)) < z * e.eye.tall + room;
};
let pops = 0;
for (let f = first + 1; f <= last; f++) {
  if (hidden(f)) continue;
  crew.forEach((b, i) => {
    const [p, q] = [all[f - 1][i].at, all[f][i].at], was = p[2] > -100, is = q[2] > -100;
    const jump = Math.hypot(...sub(p, q)), away = Math.hypot(...sub(q, eyes[f].at));
    if (jump > 8 && jump > .10 * away * eyes[f].tall && ((was && seen(f - 1, p)) || (is && seen(f, q)))) {
      pops++;
      console.log(`balloon ${i} (${b.colors[0]}) ${is ? 'appears' : 'goes'} in the picture at ${f}, bar ${(f / 60).toFixed(2)}`);
    }
  });
}
console.log(pops ? `${pops} balloons appear or go in the picture` : 'no balloon appears or goes in the picture');
