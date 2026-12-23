// The tracks of a piece, its notes, and the mix.

import {writeFileSync} from 'node:fs';
import {BAR, DROP} from '../timeline.ts';
import * as v from './voices.mjs';

const {RATE, soft, random} = v, beat = BAR / 4;
export const begin = long => ({long, kicks: [], ...Object.fromEntries(['dry', 'hall', 'walk', 'drums', 'warm', 'air'].map(name => [name, v.track(long)]))});

// ---------------------------------------------------------------- the notes

export const CHORDS = {
  D: {root: 38, pad: [50, 57, 62, 66, 76], arp: [62, 66, 69, 74, 76, 74, 69, 66]},
  B: {root: 35, pad: [47, 57, 62, 66, 73], arp: [59, 62, 66, 69, 74, 69, 66, 62]},
  G: {root: 31, pad: [43, 55, 59, 66, 69], arp: [55, 62, 66, 71, 74, 71, 66, 62]},
  A: {root: 33, pad: [45, 57, 62, 64, 71], arp: [57, 64, 69, 71, 76, 71, 69, 64]},
};
export const ROAD = ['D', 'B', 'G', 'A'];
export const chord = bar => CHORDS[ROAD[(Math.floor(bar) - DROP + 400) % 4]];

// The tune: four notes that go up and stay there, then an easy way back.
export const TUNE = [
  [[0, 62], [.5, 66], [1, 69], [1.5, 76, 1]],
  [[0, 74], [.5, 73], [1, 69], [1.5, 66, 1], [3, 69], [3.5, 71]],
  [[0, 67], [.5, 71], [1, 74], [1.5, 81, 1]],
  [[0, 78], [.5, 76], [1, 73], [1.5, 76, 1], [3, 73], [3.5, 69]],
];

// ---------------------------------------------------------------- the mix

export function finish({long, kicks, dry, hall, walk, drums, warm, air}, out) {
  // The strings give way to each kick.
  for (let i = 0, k = 0, last = -9; i < warm[0].length; i++) {
    const t = i / RATE;
    while (k < kicks.length && kicks[k] <= t) {
      last = kicks[k++];
    }
    const g = 1 - .42 * Math.exp(-(t - last) * 9);
    warm[0][i] *= g;
    warm[1][i] *= g;
  }
  const steps = v.echo(walk, beat * .75);
  const mix = (to, from, gain) => to.forEach((side, s) => { for (let i = 0; i < side.length; i++) side[i] += from[s][i] * gain; });
  const send = v.track(long), sum = v.track(long);
  [[hall, .60], [walk, .22], [steps, .30], [warm, .20], [air, .25], [dry, .10], [drums, .07]].forEach(([t, g]) => mix(send, t, g));
  const wet = v.room(send);
  [[hall, .80], [walk, 1], [steps, .42], [warm, 1], [air, 1], [dry, 1], [drums, 1], [wet, .62]].forEach(([t, g]) => mix(sum, t, g));

  // No rumble, a little air, a soft ceiling, and the end of the film.
  const level = Number(process.env.LEVEL ?? .92), low = [v.filter(), v.filter()], shelf = [v.filter(), v.filter()];
  let peak = 0;
  sum.forEach((side, s) => {
    for (let i = 0; i < side.length; i++) {
      const x = low[s](side[i], 28).high, y = (x + .22 * shelf[s](x, 6000).high) * level;
      side[i] = Math.tanh(y * .95) * .93 * (1 - soft(long - .9, long, i / RATE));
      peak = Math.max(peak, Math.abs(side[i]));
    }
  });

  const n = sum[0].length, file = Buffer.alloc(44 + n * 4), dither = random(1);
  file.write('RIFF', 0);
  file.writeUInt32LE(36 + n * 4, 4);
  file.write('WAVEfmt ', 8);
  [[16, 16, 4], [20, 1, 2], [22, 2, 2], [24, RATE, 4], [28, RATE * 4, 4], [32, 4, 2], [34, 16, 2]].forEach(([at, value, size]) => file.writeUIntLE(value, at, size));
  file.write('data', 36);
  file.writeUInt32LE(n * 4, 40);
  for (let i = 0; i < n; i++) {
    file.writeInt16LE(Math.round(sum[0][i] * 32700 + dither() * .5), 44 + i * 4);
    file.writeInt16LE(Math.round(sum[1][i] * 32700 + dither() * .5), 46 + i * 4);
  }
  writeFileSync(out, file);
  console.log(`${long} s, peak ${peak.toFixed(2)}`);
}
