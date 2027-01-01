// node Desktop/film/music/short.mjs <out.wav>: the music of the 15 second cut.
//
// Six bars from the same notes and voices as the film. A fire, one breath of
// guitar, the sail on the last beat of bar two, the question and the answer, the chord.

import {BAR, cuts} from '../timeline.ts';
import {CHORDS, TUNE, begin, finish} from './desk.mjs';
import * as v from './voices.mjs';

const {soft} = v, [,, out = 'short.wav'] = process.argv, beat = BAR / 4, L = bar => bar * BAR;
const desk = begin(cuts.short.bars * BAR), {kicks, dry, hall, walk, drums, warm, air} = desk;

// 0: the fire, and a low note. .75: the way up.
v.wind(dry, 0, .36, .05, () => 2600, t => soft(.02, .2, t) * (1 - soft(.30, .36, t)));
v.roar(dry, L(.125), L(.62), .46, 10);
v.tom(hall, L(.125), .7, 26);
v.pad(warm, L(.125), L(.6), [38, 50, 57, 64], .30, {dark: 260, bright: 900, attack: .3, release: .5});
v.piano(hall, L(.375), 62, .36, -.2, 4);
v.piano(hall, L(.5), 66, .38, .2, 4);
v.roar(dry, L(.75), L(.4), .22, 45);
v.pad(warm, L(.75), L(.48), CHORDS.A.pad, .46, {dark: 700, bright: 4600, attack: .08, release: .2});
for (let i = 0; i < 8; i++) {
  v.pluck(walk, L(.75 + i / 16), CHORDS.A.arp[i] + (i > 4 ? 12 : 0), .18 + .03 * i, Math.sin(i * 1.3) * .5, .4 + .06 * i, 1.4);
}
[[.75, .5], [.875, .44], [1, .5], [1.0625, .46], [1.125, .55], [1.1875, .6]].forEach(([at, gain]) => v.tom(hall, L(at), gain * .8, at > 1 ? 36 : 33, Math.sin(at * 9) * .4));
v.wind(dry, L(.78), L(.48), .36, t => 420 * 2 ** (t / L(.46) * 3.6), t => soft(0, L(.45), t) ** 2 * (1 - soft(L(.455), L(.48), t)));
// 1.25: out. Glass and air, and the short quiet before the sail.
v.bell(hall, L(1.25), 86, .34, 0, 4);
[[1.25, 81], [1.375, 88]].forEach(([at, note]) => v.piano(hall, L(at), note, .42, .15, 4));
v.wind(air, L(1.25), L(.46), .34, t => 1700 * 2 ** (-t * 1.2), t => soft(0, .3, t) * (1 - soft(L(.34), L(.45), t)));

// 1.75: the sail falls open, and the band plays until the night.
v.cloth(dry, L(1.75) - .02, .85, .9);
v.tom(hall, L(1.75), 1, 26);
v.bell(hall, L(1.75), 86, .3, .3, 5);
const START = 1.75, END = 3.4375;
const quiet = at => at > 2.9 && at < 3.0;      // the moment without weight
for (let i = 0; START + i / 16 < END; i++) {
  const at = START + i / 16, step = i % 16, c = i < 16 ? CHORDS.D : CHORDS.G, late = i % 2 ? .012 : 0;
  if (step === 0) {
    v.pad(warm, L(at), L(i ? END - at : 1), c.pad, .44, {dark: 900, bright: i ? 3200 : 2400, attack: .02, release: .4});
    for (const [b, note, held] of TUNE[i ? 2 : 0]) {
      L(at) + b * beat < L(END) && v.piano(warm, L(at) + b * beat, note, held ? .70 : .56, -.12, held ? 3 : 2.6);
    }
  }
  if (quiet(at)) continue;
  const low = {0: [1.2, 0], 6: [.4, 0], 8: [.7, 0], 11: [.22, 12], 14: [.4, 7]}[step];
  low && v.bass(dry, L(at), low[0] * beat, c.root + (c.root < 33 ? 12 : 0) + low[1], .30, 1);
  if (step === 0 || step === 7 || step === 8) {
    v.kick(drums, L(at), step === 7 ? .36 : .62);
    kicks.push(L(at));
  }
  (step === 4 || step === 12) && v.clap(drums, L(at), .5, i);
  v.shaker(drums, L(at) + late, [.17, .07, .12, .08][i % 4], i);
  v.pluck(walk, L(at) + late, c.arp[i % 8] + (i % 4 === 2 ? 12 : 0), .17, Math.sin(i * 2.1) * .55, .45, 1.6);
}
// 2.75: through the page. The sidebar lets go (2.94) and flies past the ear (3.21).
v.wind(dry, L(2.45), L(.32), .32, t => 420 * 2 ** (t * 3), t => soft(0, L(.29), t) ** 2 * (1 - soft(L(.295), L(.32), t)));
v.cloth(dry, L(2.94), .34, .5, 35);
v.tom(hall, L(3), .8, 26);
v.cloth(dry, L(3.20), .66, .8, 36);
// 3.5: a balloon flies past, and it is night. It asks; our burner answers.
const pass = (at, gain) => v.wind(dry, L(at - .24), L(.48), gain, t => 300 + 900 * Math.sin(Math.PI * t / L(.48)) ** 2, t => Math.sin(Math.PI * Math.min(1, t / L(.48))) ** 3);
pass(3.5, .44);
v.tom(hall, L(3.5), .6, 26);
v.pad(warm, L(3.5), L(.75), [45, 52, 62, 64], .28, {dark: 420, bright: 700, attack: .15, release: .4});
v.bass(dry, L(3.5), beat * 1.4, 45, .24, .3);
v.roar(dry, L(3.5), L(.16), .15, 46, 1.7);
for (const [at, note] of [[3.5, 76], [3.75, 81]]) {
  v.piano(hall, L(at), note, .62, .35, 4);
  v.bell(hall, L(at), note + 12, .16, .35, 3);
}
v.roar(dry, L(4.25), L(.45), .22, 9);
[[4.25, 62], [4.25, 69], [4.375, 74], [4.375, 78]].forEach(([at, note]) => v.piano(hall, L(at), note, .46, -.25, 4));
// 4.5: morning, and the mark on the second beat of the last bar but one.
pass(4.5, .40);
v.pad(warm, L(4.5), L(.72), CHORDS.G.pad, .42, {dark: 800, bright: 3400, attack: .15, release: .4});
v.bass(dry, L(4.5), beat * 2.8, 43, .24, .4);
[67, 71, 74, 81, 78, 81].forEach((note, i) => v.piano(hall, L(4.5 + i / 8), note, .50, Math.sin(i) * .2, 4));
v.wind(dry, L(4.75), L(.5), .18, t => 350 * 2 ** (t * 2), t => soft(0, 1.2, t) ** 2 * (1 - soft(1.2, 1.25, t)));
v.tom(hall, L(5.25), .9, 26);
v.kick(drums, L(5.25), .5, 42);
v.pad(warm, L(5.25), L(.4), [38, 50, 57, 62, 66, 76], .44, {dark: 1500, bright: 500, attack: .03, release: .9});
v.bass(dry, L(5.25), beat * 2.2, 38, .30, .3);
[[5.25, 62], [5.25, 69], [5.25, 78], [5.5, 81], [5.625, 86]].forEach(([at, note]) => v.piano(hall, L(at), note, .54, 0, 3));

finish(desk, out);
