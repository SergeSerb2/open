// node Desktop/film/music/score.mjs <out.wav>
//
// The music of the film, played by voices.mjs. It reads the same timeline as the
// pictures: the burner, the seams, the fall of the sail, the question of the
// agent and the answer all sound on their own frame. D major, 96 beats a minute.
//
//   0-4   dark: gas, deep breath, one low note        4-7   the way up
//   7-9   sunrise: almost nothing                     9     the sail falls open
//   9-23  the flight, one idea in every shot          23-27 night, half as fast
//   27-32 morning, the last chord, the mark

import {writeFileSync} from 'node:fs';
import {BAR, BARS, DROP, OUT, asks, burns, tracks, typed} from '../timeline.ts';
import * as v from './voices.mjs';

const {RATE, soft, random} = v, out = process.argv[2] ?? 'music.wav', long = BARS * BAR, beat = BAR / 4;
const T = bar => bar * BAR;
const dry = v.track(long), hall = v.track(long), walk = v.track(long), drums = v.track(long), warm = v.track(long), air = v.track(long);
const kicks = [];

// ---------------------------------------------------------------- the notes

const CHORDS = {
  D: {root: 38, pad: [50, 57, 62, 66, 76], arp: [62, 66, 69, 74, 76, 74, 69, 66]},
  B: {root: 35, pad: [47, 57, 62, 66, 73], arp: [59, 62, 66, 69, 74, 69, 66, 62]},
  G: {root: 31, pad: [43, 55, 59, 66, 69], arp: [55, 62, 66, 71, 74, 71, 66, 62]},
  A: {root: 33, pad: [45, 57, 62, 64, 71], arp: [57, 64, 69, 71, 76, 71, 69, 64]},
};
const ROAD = ['D', 'B', 'G', 'A'], chord = bar => CHORDS[ROAD[(Math.floor(bar) - DROP + 400) % 4]];

// The tune: four notes that go up and stay there, then an easy way back.
const TUNE = [
  [[0, 62], [.5, 66], [1, 69], [1.5, 76, 1]],
  [[0, 74], [.5, 73], [1, 69], [1.5, 66, 1], [3, 69], [3.5, 71]],
  [[0, 67], [.5, 71], [1, 74], [1.5, 81, 1]],
  [[0, 78], [.5, 76], [1, 73], [1.5, 76, 1], [3, 73], [3.5, 69]],
];
function tune(bar, gain, both) {
  for (const [b, note, held] of TUNE[(bar - DROP + 400) % 4]) {
    const at = T(bar) + b * beat, g = gain * (held ? 1.12 : .9);
    v.piano(warm, at, note, g, -.12, held ? 5 : 2.6);
    both && v.pluck(walk, at, note + 12, g * .34, .3, .55);
  }
}

// ---------------------------------------------------------------- 0-7: inside

// The pilot light, and one low note that was always there.
v.wind(dry, 0, T(1.05), .05, t => 2600 + 300 * Math.sin(t * 31), t => soft(.15, .8, t) * (1 - .9 * soft(2.4, 2.6, t)));
v.pad(warm, T(.1), T(4), [26, 38], .20, {dark: 120, bright: 340, attack: 2, release: 2});
v.pad(warm, T(2), T(1), [50, 57, 64], .15, {dark: 260, bright: 700, attack: 1.2, release: 1.6});
v.pad(warm, T(3), T(1), [43, 55, 62, 66], .20, {dark: 320, bright: 900, attack: 1, release: 1.6});
v.piano(hall, T(2.5), 62, .30, -.2, 6);
v.piano(hall, T(3.5), 66, .34, .2, 6);
v.piano(hall, T(3.75), 69, .36, .1, 6);

// Every fire of the burner. In the flight they lie under the music.
for (const [bar, bars, power] of burns) {
  v.roar(dry, T(bar), T(bars), power * (bar < 1 ? .16 : bar < 4 ? .40 : bar < OUT ? .20 : bar === DROP ? .26 : bar > 23 ? .15 : .10), Math.round(bar * 7 + 3));
  bar >= 1 && bar < 4 && v.tom(hall, T(bar), .55 * power, 26);
}

// Each stripe is sewn on with one note.
tracks.sewn.filter(([, value], i, all) => i && i < 11 && value > all[i - 1][1]).forEach(([bar], i) => {
  v.bell(hall, T(bar - .04), [74, 78, 81, 83, 86][i], .30, -.5 + i * .25);
  v.pluck(walk, T(bar - .04), [62, 66, 69, 71, 74][i], .42, -.5 + i * .25, .6);
});

// The way up: the strings of the guitar fill the balloon, the drum gets closer.
v.pad(warm, T(4), T(1), CHORDS.D.pad, .30, {dark: 420, bright: 900, attack: .5});
v.pad(warm, T(5), T(1), CHORDS.G.pad, .36, {dark: 600, bright: 1500, attack: .5});
v.pad(warm, T(6), T(.94), CHORDS.A.pad, .46, {dark: 800, bright: 4600, attack: .4, release: .3});
for (let i = 0; i < 16 * 3; i++) {
  const at = 4 + i / 16, c = at < 5 ? CHORDS.D : at < 6 ? CHORDS.G : CHORDS.A, grow = i / 48;
  (i % 2 === 0 || grow > .33) && v.pluck(walk, T(at), c.arp[(i >> (grow > .33 ? 0 : 1)) % 8] + (grow > .66 && i % 8 > 3 ? 12 : 0), .10 + .26 * grow, Math.sin(i * 1.3) * .5, .3 + .5 * grow, 1.4);
}
for (const [at, gain] of [[5, .3], [5.5, .34], [6, .4], [6.25, .42], [6.5, .48], [6.625, .42], [6.75, .55], [6.8125, .45], [6.875, .62]]) {
  v.tom(hall, T(at), gain * .8, 33 + (at > 6.4 ? 3 : 0), Math.sin(at * 9) * .4);
}
v.wind(dry, T(5.4), T(1.62), .34, t => 300 * 2 ** (t / T(1.6) * 4.2), t => soft(0, T(1.55), t) ** 2 * (1 - soft(T(1.57), T(1.62), t)));

// ---------------------------------------------------------------- 7-9: sunrise

// Out through the crown: the sound falls away, only air and glass stay.
v.tom(hall, T(OUT), .6, 26);
v.bell(hall, T(OUT), 86, .34, 0, 5);
v.wind(air, T(7), T(2), .26, t => 520 + 240 * Math.sin(t * .9), t => soft(0, .25, t) * (1 - .55 * soft(1, 3, t)) * (1 - soft(4.75, 4.98, t)));
v.pad(warm, T(7), T(1.7), [62, 69, 74, 78, 88], .22, {dark: 1500, bright: 2400, attack: .25, release: .4});
[[7.25, 74], [7.375, 78], [7.5, 81], [7.625, 88]].forEach(([at, note]) => { v.piano(hall, T(at), note, .40, .15, 5); });
[[8.125, 71], [8.25, 74], [8.375, 78]].forEach(([at, note]) => { v.piano(hall, T(at), note, .34, -.15, 4); });
// The dive, and the short quiet before the sail.
v.wind(dry, T(8), T(.95), .36, t => 1800 * 2 ** (-t * 1.1), t => soft(0, T(.62), t) * (1 - soft(T(.70), T(.93), t)));
v.cloth(dry, T(8.68), .16, T(.3), 5);

// ---------------------------------------------------------------- 9-23: the flight

v.cloth(dry, T(DROP) - .02, .85, .9);
v.tom(hall, T(DROP), 1, 26);
v.bell(hall, T(DROP), 86, .3, .3, 5);

const quiet = [[14.4375, 15], [17.05, 18.75], [18.9, 19.125], [21.9, 22]], rest = bar => quiet.some(([a, b]) => bar >= a - .001 && bar < b - .001);
for (let bar = DROP; bar < 23; bar++) {
  const c = chord(bar), under = bar === 17 || bar === 18, full = bar >= 11, top = bar >= 22 || bar === 19;
  // Under the page that hangs down (Peek) everything sounds as if behind a door.
  v.pad(warm, T(bar), T(1), c.pad, .40, {dark: under ? 420 : 900, bright: under ? 480 : top ? 2600 : 1500, attack: bar === DROP ? .02 : .12, release: .35});
  if (bar === 22) {
    v.pad(warm, T(bar), T(1), c.pad.map(n => n + 12), .20, {dark: 1800, bright: 3600, attack: .2, release: .8});
  }
  for (const [b, half, octave] of [[0, 1.2, 0], [1.5, .4, 0], [2, .7, 0], [2.75, .22, 12], [3.5, .4, 7]]) {
    if (!rest(bar + b / 4) || under) {
      v.bass(dry, T(bar) + b * beat, half * beat, c.root + (c.root < 33 ? 12 : 0) + (under ? 0 : octave), under ? (b ? 0 : .20) : .30, under ? .1 : 1);
    }
  }
  for (const b of [0, 1.75, 2, ...(bar % 2 ? [3.75] : [])]) {
    if (!rest(bar + b / 4)) {
      v.kick(drums, T(bar) + b * beat, b === 0 || b === 2 ? .62 : .36);
      kicks.push(T(bar) + b * beat);
    }
  }
  for (const b of [1, 3]) {
    !rest(bar + b / 4) && v.clap(drums, T(bar) + b * beat, bar < 11 ? .42 : .54, bar * 4 + b);
  }
  for (let i = 0; i < 16; i++) {
    const at = bar + i / 16, late = i % 2 ? .012 : 0;
    full && !rest(at) && v.shaker(drums, T(at) + late, [.17, .07, .12, .08][i % 4], bar * 16 + i);
    if (i % 2 === 0 || top) {
      const on = !rest(at) || under;
      on && v.pluck(walk, T(at) + late, c.arp[(top ? i : i / 2) % 8] + (i % 4 === 2 ? 12 : 0), (under ? .10 : .19) * (i % 4 ? .8 : 1), Math.sin(i * 2.1 + bar) * .55, under ? .1 : .45, 1.6);
    }
  }
  // The tune comes on every second pair of shots, so that it does not get old.
  if ([9, 10, 11, 12, 15, 16, 19, 20, 21, 22].includes(bar)) {
    tune(bar, bar >= 19 ? .66 : .60, bar !== 12 && bar !== 20);
  }
}
// Pins: two ropes pull tight. The one bar: a key for each letter, then Return.
v.pluck(dry, T(11.5), 50, .5, -.4, .9);
v.pluck(dry, T(11.625), 57, .5, -.3, .9);
v.bell(hall, T(13.2), 81, .20, 0, 2);
for (const [i, [bar]] of typed.entries()) {
  i && v.pluck(dry, T(bar), 86 + [0, 0, 2, 4][i], .30, -.1 + i * .1, .9, .5);
}
v.bell(hall, T(14.4375), 88, .30, 0, 4);
v.tom(hall, T(14.4375), .7, 33);
v.wind(dry, T(14.5), T(.5), .20, t => 500 * 2 ** (t * 2), t => soft(0, T(.45), t) * (1 - soft(T(.46), T(.5), t)));
// The second page comes in on its ropes and hits the first one.
v.wind(dry, T(15.45), T(.55), .26, t => 420 + 1500 * soft(0, 1.35, t), t => soft(0, 1.3, t) ** 2 * (1 - soft(1.33, 1.375, t)));
v.cloth(dry, T(16), .40, .6, 33);
v.tom(hall, T(16), .5, 38);
// Peek: down, look, up.
v.cloth(dry, T(17.12), .20, .5, 34);
v.bell(hall, T(17.5), 78, .22, .3, 4);
v.bell(hall, T(17.75), 81, .22, .3, 4);
v.wind(dry, T(18.45), T(.3), .20, t => 500 * 2 ** (t * 3), t => soft(0, T(.28), t) * (1 - soft(T(.28), T(.3), t)));
// The ballast falls; a moment without weight; up.
{
  let p = 0;
  v.put(hall, T(19.02), 1.5, .16, -.3, t => { p += 1500 * 2 ** (-t * 1.5) / RATE; return Math.sin(p * v.TAU) * soft(0, .05, t) * (1 - soft(.7, 1.5, t)); });
}
v.cloth(dry, T(19.12), .34, .7, 35);
v.tom(hall, T(19.125), .8, 26);
// The other language runs through the page.
v.wind(dry, T(20.45), T(.8), .15, t => 900 + 900 * t, t => soft(0, .5, t) * (1 - soft(1.2, 2, t)));
for (let i = 0; i < 9; i++) {
  v.bell(hall, T(20.5 + i / 12), [74, 76, 78, 81, 83, 86, 88, 90, 93][i], .13, -.8 + i * .2, 2);
}

// ---------------------------------------------------------------- 23-27: night

v.tom(hall, T(23), .7, 26);
v.wind(air, T(22.8), T(4.6), .13, t => 380 + 140 * Math.sin(t * .6), t => soft(0, 2, t) * (1 - soft(9.5, 11.4, t)));
[['B', 23], ['G', 24], ['A', 25], ['D', 26]].forEach(([name, bar]) => {
  const c = CHORDS[name], wait = bar === 25;
  v.pad(warm, T(bar), T(1), wait ? [45, 52, 62, 64] : c.pad, bar === 26 ? .30 : .27, {dark: 420, bright: bar === 26 ? 1500 : 640, attack: .4, release: .9});
  v.bass(dry, T(bar), beat * (wait ? 1 : 2.6), c.root + (c.root < 33 ? 12 : 0), bar === 26 ? .17 : .24, .3);
  !wait && v.kick(drums, T(bar), .34, 42);
  !wait && v.kick(drums, T(bar + .625), .20, 42);
  bar !== 25 && v.clap(drums, T(bar + .5), .20, bar);
  for (let i = 0; i < 8 && !(wait); i++) {
    v.pluck(walk, T(bar + i / 8), c.arp[(i * 3) % 8] + 12, .13, Math.sin(i * 2) * .7, .2, 2);
  }
});
v.piano(hall, T(23.5), 74, .34, .2, 5);
v.piano(hall, T(24), 71, .36, .1, 5);
v.piano(hall, T(24.5), 69, .34, .2, 5);
// The burner of the helper is a small one. It asks: two notes that go up. Our
// burner answers with the two notes that bring them home.
for (const [bar, bars, power] of asks) {
  v.roar(dry, T(bar), T(bars), power * .26, Math.round(bar * 13), 1.7);
}
for (const [at, note] of [[25, 76], [25.25, 81]]) {
  v.piano(hall, T(at), note, .62, .35, 4);
  v.bell(hall, T(at), note + 12, .16, .35, 3);
}
for (const [at, note] of [[26, 62], [26, 69], [26.25, 74], [26.25, 78]]) {
  v.piano(hall, T(at), note, .42, -.25, 5);
}
[[26.5, 81], [26.625, 86], [26.75, 88]].forEach(([at, note]) => v.bell(hall, T(at), note, .22, .3, 4));

// ---------------------------------------------------------------- 27-32: morning, the mark

v.pad(warm, T(27), T(1), CHORDS.G.pad, .36, {dark: 500, bright: 1700, attack: .5, release: .6});
v.pad(warm, T(28), T(1), CHORDS.A.pad, .40, {dark: 900, bright: 2600, attack: .3, release: .6});
v.pad(warm, T(29), T(1), CHORDS.B.pad, .38, {dark: 900, bright: 1800, attack: .2, release: .6});
v.pad(warm, T(30), T(.97), CHORDS.G.pad, .40, {dark: 900, bright: 3000, attack: .2, release: .5});
v.pad(warm, T(31), T(.5), [38, 50, 57, 62, 66, 76], .44, {dark: 1500, bright: 500, attack: .03, release: 1.2});
[[27, 31 + 12], [28, 33], [29, 35], [30, 31 + 12]].forEach(([bar, note]) => v.bass(dry, T(bar), beat * 3.4, note, .24, .4));
v.bass(dry, T(31), beat * 2.6, 38, .30, .3);
[[27, 67], [27.125, 71], [27.25, 74], [27.375, 81], [28, 78], [28.125, 76], [28.25, 73], [28.375, 76],
  [29, 66], [29.125, 69], [29.25, 74], [29.375, 78], [30, 67], [30.125, 71], [30.25, 74], [30.375, 81], [30.75, 78]].forEach(([at, note], i) => v.piano(hall, T(at), note, .50, Math.sin(i) * .2, 5));
for (let i = 0; i < 16; i++) {
  v.pluck(walk, T(29 + i / 8), (i < 8 ? CHORDS.B : CHORDS.G).arp[i % 8] + 12, .11, Math.sin(i * 2.1) * .6, .3, 1.8);
}
v.wind(dry, T(30.2), T(.8), .20, t => 350 * 2 ** (t * 1.5), t => soft(0, 1.9, t) ** 2 * (1 - soft(1.92, 2, t)));
v.tom(hall, T(31), .9, 26);
v.kick(drums, T(31), .5, 42);
[[31, 62], [31, 69], [31, 78], [31.25, 76], [31.375, 81], [31.5, 86]].forEach(([at, note]) => v.piano(hall, T(at), note, .54, 0, 3));
v.bell(hall, T(31.5), 98, .14, 0, 3);

// ---------------------------------------------------------------- the desk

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
