// node Desktop/film/music/short.mjs <out.wav>: the music of the 15 second cut.
//
// Six bars from the same notes and voices as the film. A fire, one breath of
// guitar, the sail on the third beat of bar two, the question and the answer, the chord.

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
v.roar(dry, L(.75), L(.6), .22, 45);
v.pad(warm, L(.75), L(.72), CHORDS.A.pad, .46, {dark: 700, bright: 4600, attack: .1, release: .2});
for (let i = 0; i < 12; i++) {
  v.pluck(walk, L(.75 + i / 16), CHORDS.A.arp[i % 8] + (i > 7 ? 12 : 0), .16 + .020 * i, Math.sin(i * 1.3) * .5, .4 + .04 * i, 1.4);
}
[[.75, .5], [1, .42], [1.125, .42], [1.25, .5], [1.3125, .46], [1.375, .6]].forEach(([at, gain]) => v.tom(hall, L(at), gain * .8, at > 1.2 ? 36 : 33, Math.sin(at * 9) * .4));
v.wind(dry, L(.9), L(.62), .34, t => 420 * 2 ** (t / L(.6) * 3.6), t => soft(0, L(.58), t) ** 2 * (1 - soft(L(.59), L(.62), t)));
// 1.5: out. Glass and air, and the short quiet before the sail.
v.bell(hall, L(1.5), 86, .34, 0, 4);
[[1.5, 81], [1.625, 88]].forEach(([at, note]) => v.piano(hall, L(at), note, .42, .15, 4));
v.wind(air, L(1.5), L(.46), .34, t => 1700 * 2 ** (-t * 1.2), t => soft(0, .3, t) * (1 - soft(L(.34), L(.45), t)));
// 2: the sail falls open.
v.cloth(dry, L(2) - .02, .85, .9);
v.tom(hall, L(2), 1, 26);
v.bell(hall, L(2), 86, .3, .3, 5);
const c = CHORDS.D;
v.pad(warm, L(2), L(1), c.pad, .44, {dark: 900, bright: 2400, attack: .02, release: .4});
for (const [b, half, octave] of [[0, 1.2, 0], [1.5, .4, 0], [2, .7, 0], [2.75, .22, 12], [3.5, .4, 7]]) {
  v.bass(dry, L(2) + b * beat, half * beat, c.root + octave, .30, 1);
}
for (const b of [0, 1.75, 2]) {
  v.kick(drums, L(2) + b * beat, b === 1.75 ? .36 : .62);
  kicks.push(L(2) + b * beat);
}
for (const b of [1, 3]) {
  v.clap(drums, L(2) + b * beat, .5, b);
}
for (let i = 0; i < 16; i++) {
  v.shaker(drums, L(2 + i / 16) + (i % 2 ? .012 : 0), [.17, .07, .12, .08][i % 4], i);
  v.pluck(walk, L(2 + i / 16) + (i % 2 ? .012 : 0), c.arp[i % 8] + (i % 4 === 2 ? 12 : 0), .17, Math.sin(i * 2.1) * .55, .45, 1.6);
}
for (const [b, note, held] of TUNE[0]) {
  v.piano(warm, L(2) + b * beat, note, held ? .70 : .56, -.12, held ? 4 : 2.6);
}
// 3: a balloon flies past, and it is night. It asks; our burner answers.
const pass = (at, gain) => v.wind(dry, L(at - .24), L(.48), gain, t => 300 + 900 * Math.sin(Math.PI * t / L(.48)) ** 2, t => Math.sin(Math.PI * Math.min(1, t / L(.48))) ** 3);
pass(3, .44);
v.tom(hall, L(3), .6, 26);
v.pad(warm, L(3), L(1), [45, 52, 62, 64], .28, {dark: 420, bright: 700, attack: .2, release: .5});
v.bass(dry, L(3), beat * 1.4, 45, .24, .3);
for (const [at, note] of [[3, 76], [3.25, 81]]) {
  v.roar(dry, L(at), L(.16), .13, Math.round(at * 13), 1.7);
  v.piano(hall, L(at), note, .62, .35, 4);
  v.bell(hall, L(at), note + 12, .16, .35, 3);
}
v.roar(dry, L(4), L(.4), .15, 9);
[[4, 62], [4, 69], [4.125, 74], [4.125, 78]].forEach(([at, note]) => v.piano(hall, L(at), note, .44, -.25, 4));
// 4.25: morning, and the mark on the first beat of bar five.
pass(4.25, .40);
v.pad(warm, L(4.25), L(.72), CHORDS.G.pad, .42, {dark: 800, bright: 3400, attack: .15, release: .4});
v.bass(dry, L(4.25), beat * 2.8, 43, .24, .4);
[67, 71, 74, 81, 78, 81].forEach((note, i) => v.piano(hall, L(4.25 + i / 8), note, .50, Math.sin(i) * .2, 4));
v.wind(dry, L(4.5), L(.5), .18, t => 350 * 2 ** (t * 2), t => soft(0, 1.2, t) ** 2 * (1 - soft(1.2, 1.25, t)));
v.tom(hall, L(5), .9, 26);
v.kick(drums, L(5), .5, 42);
v.pad(warm, L(5), L(.5), [38, 50, 57, 62, 66, 76], .44, {dark: 1500, bright: 500, attack: .03, release: 1.2});
v.bass(dry, L(5), beat * 2.6, 38, .30, .3);
[[5, 62], [5, 69], [5, 78], [5.25, 76], [5.375, 81], [5.5, 86]].forEach(([at, note]) => v.piano(hall, L(at), note, .54, 0, 3));

finish(desk, out);
