// node Desktop/film/music/score.mjs <out.wav> [film|film-plain|tall]
//
// The music of the film, played by voices.mjs. It reads the same timeline as the
// pictures: the burner, the seams, the fall of the sail, the question of the
// agent and the answer all sound on their own frame. D major, 96 beats a minute.
//
//   0-4   dark: gas, deep breath, one low note        4-7   the way up
//   7-9   sunrise: almost nothing                     9     the sail falls open
//   9-23  the flight, one idea in every shot          +2    the comparison, if the cut has it
//   23-27 night, half as fast                         27-30 morning, the mark, the last chord

import {readFileSync} from 'node:fs';
import {BAR, COMPARE, DROP, OUT, asks, burns, cuts, tracks, typed} from '../timeline.ts';
import {CHORDS, TUNE, begin, chord, finish} from './desk.mjs';
import * as v from './voices.mjs';

const {RATE, soft} = v, [,, out = 'music.wav', name = 'film'] = process.argv, cut = cuts[name], beat = BAR / 4, late = cut.compare ? COMPARE.bars : 0;
const desk = begin(cut.bars * BAR), {kicks, dry, hall, walk, drums, warm, air} = desk;
// A bar of the story, in seconds of this cut, and a plain bar.
const T = bar => (bar + (bar >= COMPARE.at ? late : 0)) * BAR, L = bar => bar * BAR;

function tune(bar, gain, both) {
  for (const [b, note, held] of TUNE[(bar - DROP + 400) % 4]) {
    const at = L(bar) + b * beat, g = gain * (held ? 1.12 : .9);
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
  v.roar(dry, T(bar), T(bars), power * (bar < 1 ? .16 : bar < 4 ? .40 : bar < OUT ? .20 : bar === DROP ? .26 : bar >= 23 ? .15 : .10), Math.round(bar * 7 + 3));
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
for (let bar = DROP; bar < COMPARE.at + late; bar++) {
  const c = chord(bar), under = bar === 17 || bar === 18, full = bar >= 11, light = bar >= COMPARE.at, top = bar === 22 || bar === 19;
  // Under the page that hangs down (Peek) everything sounds as if behind a door.
  v.pad(warm, L(bar), T(1), c.pad, .40, {dark: under ? 420 : 900, bright: under ? 480 : top ? 2600 : 1500, attack: bar === DROP ? .02 : .12, release: .35});
  if (bar === 22) {
    v.pad(warm, L(bar), T(1), c.pad.map(n => n + 12), .20, {dark: 1800, bright: 3600, attack: .2, release: .8});
  }
  for (const [b, half, octave] of [[0, 1.2, 0], [1.5, .4, 0], [2, .7, 0], [2.75, .22, 12], [3.5, .4, 7]]) {
    if (!rest(bar + b / 4) || under) {
      v.bass(dry, L(bar) + b * beat, half * beat, c.root + (c.root < 33 ? 12 : 0) + (under ? 0 : octave), under ? (b ? 0 : .20) : .30, under ? .1 : 1);
    }
  }
  for (const b of [0, 1.75, 2, ...(bar % 2 ? [3.75] : [])]) {
    if (!rest(bar + b / 4)) {
      v.kick(drums, L(bar) + b * beat, b === 0 || b === 2 ? .62 : .36);
      kicks.push(L(bar) + b * beat);
    }
  }
  for (const b of [1, 3]) {
    !light && !rest(bar + b / 4) && v.clap(drums, L(bar) + b * beat, bar < 11 ? .42 : .54, bar * 4 + b);
  }
  for (let i = 0; i < 16; i++) {
    const at = bar + i / 16, late = i % 2 ? .012 : 0;
    full && !rest(at) && v.shaker(drums, L(at) + late, [.17, .07, .12, .08][i % 4], bar * 16 + i);
    if (i % 2 === 0 || top) {
      const on = !rest(at) || under;
      on && v.pluck(walk, L(at) + late, c.arp[(top ? i : i / 2) % 8] + (i % 4 === 2 ? 12 : 0), (under ? .10 : .19) * (i % 4 ? .8 : 1), Math.sin(i * 2.1 + bar) * .55, under ? .1 : .45, 1.6);
    }
  }
  // The tune comes on every second pair of shots, so that it does not get old.
  if ([9, 10, 11, 12, 15, 16, 19, 20, 21, 22, 23, 24].includes(bar)) {
    tune(bar, light ? .50 : bar >= 19 ? .66 : .60, bar !== 12 && bar !== 20);
  }
}
// The comparison: a cloth turns over, and each balloon has a note. Ours is the
// highest, and each of the others hangs lower.
if (late) {
  const {browsers, facts} = JSON.parse(readFileSync(new URL('../data/compare.json', import.meta.url), 'utf8')), shown = facts.filter(f => f.show);
  shown.forEach((_, k) => {
    const start = COMPARE.at + k * late / shown.length;
    k && v.cloth(dry, L(start - .06), .26, .5, 40 + k);
    browsers.forEach((_, i) => v.bell(hall, L(start + .125 + i / 16), [90, 86, 83, 78, 74][i], i ? .15 : .30, -.6 + i * .4, i ? 1.6 : 4));
  });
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
// The bar falls, hits the cloth, and is thrown back once.
v.wind(dry, T(13.2), T(.31), .22, t => 1500 * 2 ** (-t * 1.4), t => soft(0, T(.28), t) ** 2 * (1 - soft(T(.285), T(.31), t)));
v.cloth(dry, T(13.49), .52, .6, 31);
v.tom(hall, T(13.5), .9, 28);
v.tom(hall, T(13.82), .3, 40);
// The second page comes in on its ropes and hits the first one.
v.wind(dry, T(15.45), T(.55), .26, t => 420 + 1500 * soft(0, 1.35, t), t => soft(0, 1.3, t) ** 2 * (1 - soft(1.33, 1.375, t)));
v.cloth(dry, T(16), .40, .6, 33);
v.tom(hall, T(16), .5, 38);
// Peek: down, look, up.
v.cloth(dry, T(17.12), .20, .5, 34);
v.bell(hall, T(17.5), 78, .22, .3, 4);
v.bell(hall, T(17.75), 81, .22, .3, 4);
v.wind(dry, T(18.25), T(.5), .30, t => 420 * 2 ** (t * 2.4), t => soft(0, T(.46), t) ** 2 * (1 - soft(T(.46), T(.5), t)));
v.bell(hall, T(18.72), 90, .20, 0, 5);
// The ballast falls; a moment without weight; up.
{
  let p = 0;
  v.put(hall, T(19.02), 1.5, .16, -.3, t => { p += 1500 * 2 ** (-t * 1.5) / RATE; return Math.sin(p * v.TAU) * soft(0, .05, t) * (1 - soft(.7, 1.5, t)); });
}
v.cloth(dry, T(19.04), .30, .5, 35);
v.cloth(dry, T(19.31), .60, .8, 36);         // the old sidebar flies past the ear
v.wind(dry, T(19.18), T(.3), .30, t => 1600 * 2 ** (-t * 2), t => soft(0, T(.14), t) * (1 - soft(T(.15), T(.3), t)));
v.tom(hall, T(19.125), .8, 26);
// The sun goes behind the page, and the words change in its light.
v.wind(dry, T(20.4), T(1.25), .12, t => 900 + 600 * t, t => soft(0, .8, t) * (1 - soft(2, 3.1, t)));
for (let i = 0; i < 9; i++) {
  v.bell(hall, T(20.5 + i / 8), [74, 76, 78, 81, 83, 86, 88, 90, 93][i], .13, -.8 + i * .2, 2);
}

// ---------------------------------------------------------------- 23-27: night

v.tom(hall, T(23), .7, 26);
v.wind(air, T(23) - .5, T(4.4), .13, t => 380 + 140 * Math.sin(t * .6), t => soft(0, 2, t) * (1 - soft(8.6, 10.6, t)));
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

// ---------------------------------------------------------------- 27-30: morning, the mark

for (const [bar, c, note, gain, bright] of [[27, 'G', 43, .34, 1500], [27.5, 'A', 33, .37, 2000], [28, 'B', 35, .38, 2300], [28.5, 'G', 43, .42, 3400]]) {
  v.pad(warm, T(bar), T(.5) - (bar === 28.5 ? .06 : 0), CHORDS[c].pad, gain, {dark: 700, bright, attack: bar === 27 ? .4 : .15, release: .5});
  v.bass(dry, T(bar), beat * 1.8, note, .24, .4);
}
v.pad(warm, T(29), T(.5), [38, 50, 57, 62, 66, 76], .44, {dark: 1500, bright: 500, attack: .03, release: 1.4});
v.bass(dry, T(29), beat * 2.6, 38, .30, .3);
[67, 71, 74, 81, 78, 76, 73, 76, 66, 69, 74, 78, 67, 71, 74, 81].forEach((note, i) => v.piano(hall, T(27 + i / 8), note, .46 + .006 * i, Math.sin(i) * .2, 5));
for (let i = 0; i < 16; i++) {
  v.pluck(walk, T(28 + i / 16), (i < 8 ? CHORDS.B : CHORDS.G).arp[i % 8] + 12, .07 + .004 * i, Math.sin(i * 2.1) * .6, .3, 1.6);
}
v.wind(dry, T(28.2), T(.8), .20, t => 350 * 2 ** (t * 1.5), t => soft(0, 1.9, t) ** 2 * (1 - soft(1.92, 2, t)));
v.tom(hall, T(29), .9, 26);
v.kick(drums, T(29), .5, 42);
[[29, 62], [29, 69], [29, 78], [29.25, 76], [29.375, 81], [29.5, 86]].forEach(([at, note]) => v.piano(hall, T(at), note, .54, 0, 3));
v.bell(hall, T(29.5), 98, .14, 0, 3);

finish(desk, out);
