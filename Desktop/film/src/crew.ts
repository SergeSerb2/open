// Who is in the sky, and where, at each moment.

import type {Vec} from '../../webui/lift/math.js';
import {add, clamp, cross, noise, scale, smooth, sub, unit} from '../../webui/lift/math.js';
import {FLAME, dyes} from '../../webui/lift/tokens.js';
import {NAMES, hang, standing} from './compare.js';
import type {Moment} from './moment.js';
import {CREW} from './moment.js';

export interface Balloon {at: Vec, turn: number, lean: number, colors: [string, string, string], from: number, mid?: number, by?: Vec, long?: number|[number, number], tall?: [number, number]}

// The mark of Open, the helper, and the one that brings the second page.
export const MARK: Balloon = {at: [-33, 40, 6.4], turn: .3, lean: .2, colors: [FLAME, '#fff3dc', FLAME], from: 0};
export const HELPER: Balloon = {at: [18, 6, 4.2], turn: .9, lean: .06, colors: ['#1488c9', '#fff3dc', '#1488c9'], from: 0};
const BRINGER: Balloon = {at: [9, 4, 12], turn: 1.6, lean: -.14, colors: CREW[4]!, from: 0};
export const CARRIER = 2;

// "from" is the part of the swarm that has to be up before this one follows. A
// balloon flies "by" so many metres in each bar and is at its place at bar "mid".
const near: Balloon[] = [
  {at: [47, 52, -36], turn: .7, lean: .17, colors: CREW[0]!, from: .05, mid: 10, by: [16, -3, 5]},
  {at: [-122, 112, -8], turn: 1.4, lean: .15, colors: CREW[1]!, from: .2, mid: 10, by: [13.5, -2, 1]},
  {at: [96, 124, 22], turn: 0, lean: .14, colors: CREW[2]!, from: .35, mid: 11, by: [9, 0, 2]},
  {at: [190, 250, -52], turn: 2, lean: .13, colors: CREW[3]!, from: .1, mid: 14, by: [-15, 0, 3]},
  {at: [110, 230, 26], turn: 2.2, lean: .18, colors: CREW[4]!, from: .5, mid: 13, by: [12, 0, 2]},
  {at: [-215, 250, 62], turn: 1.2, lean: .19, colors: CREW[5]!, from: .6, mid: 13, by: [14, 0, -2]},
  {at: [40, 300, -34], turn: .1, lean: .2, colors: CREW[6]!, from: .3, mid: 14, by: [10, 0, 1]},
];
// These pass near the eye, each one time.
export const passing: Balloon[] = [
  {at: [-15, 13, -11], turn: .9, lean: .2, colors: CREW[9]!, from: 0, mid: 13.15, by: [15, 2, 26], long: [1, 1.6], tall: [1, 3.8]},
  {at: [27, 34, 17], turn: 2.8, lean: .12, colors: CREW[8]!, from: 0, mid: 13.6, by: [-12, 4, 9], long: [2.4, 3.65], tall: [.6, 3.85]},
  {at: [-17, 24, -13], turn: 2.1, lean: .16, colors: CREW[10]!, from: 0, mid: 16.2, by: [-14, 3, 14], long: [.2, 1.2], tall: [0, 0]},
  {at: [34, 48, -3], turn: .4, lean: .15, colors: CREW[5]!, from: 0, mid: 19.2, by: [9, 4, -14], long: [.46, 3.6], tall: [0, 0]},
  {at: [20, -31, 3], turn: 1.1, lean: .18, colors: CREW[7]!, from: 0, mid: 22.35, by: [62, 6, 12], long: 1, tall: [0, 0]},
  {at: [-37, -14, 13], turn: 2.4, lean: .14, colors: CREW[3]!, from: 0, mid: 22.5, by: [-22, 12, 7], long: 1},
  {at: [60, 40, -26], turn: 1.9, lean: .16, colors: CREW[4]!, from: 0, mid: 24.2, by: [16, 5, 23], long: [1.2, 2.6]},
];
// The others of the comparison: plain cloth without a dye.
export const RIVALS = CARRIER + 1;
const rivals: Balloon[] = Array.from({length: 5}, (_, i) => ({at: [0, 0, 0], turn: .5 + i * .7, lean: .05, colors: ['#cdbfa6', '#efe4cf', '#dccfb6'], from: 0}));
// The big crew comes up at the end of the day.
const random = noise(11);
// Seen from a place, no balloon of the crew stands in this part of the picture.
const clear = (at: Vec, eye: Vec, side: [number, number], up: [number, number], deep: number) => {
  const d = at[1] - eye[1], x = (at[0] - eye[0]) / d, z = (at[2] + 6 - eye[2]) / d;
  return d > deep || x < side[0] || x > side[1] || z < up[0] || z > up[1];
};
const free = (at: Vec) => clear(at, [10, -19, -4.5], [-.2, .8], [-.4, .3], 330) && clear(at, [10, -19, -4.5], [-1, .2], [-1, -.10], 9e9)
    && clear(at, [-14.4, -3, 7.2], [-.86, 0], [-1, 1], 390) && clear(at, [-12, -55, 9], [-1, -.12], [-1, -.12], 9e9);
const far: Balloon[] = [];
for (let i = 0; far.length < 33; i = (i + 1) % 33) {
  const deep = 60 + 420 * ((i + random() * .8) / 33) ** 1.3, side = (random() * 2 - 1) * (.95 * deep + 14);
  const at: Vec = [side + (Math.abs(side) < 22 ? 40 * Math.sign(side || 1) : 0), deep, -16 + random() * (24 + deep * .20)], b: Balloon = {at, turn: random() * 6, lean: .1 + random() * .12,
    colors: CREW[Math.floor(random() * CREW.length)]!, from: 1.02 + random() * .5, mid: 25, by: [2.2, 0, .5]};
  if (free(at)) {
    far.push(b);
  }
}
// The nearer ones of them go their own way, so that no two shots have the same sky.
far.forEach((b, i) => {
  if (b.at[1] < 260) {
    b.by = [(i % 2 ? 1 : -1) * (11 - .03 * b.at[1]), 0, .8];
    b.colors = CREW[[9, 1, 3, 5, 2, 7, 10][i % 7]!]!;
  }
});
// These two fill the lens for a moment where a short cut changes the hour.
const wipers: Balloon[] = [{at: [0, 0, 0], turn: .4, lean: .16, colors: CREW[7]!, from: 0}, {at: [0, 0, 0], turn: 1.2, lean: -.14, colors: CREW[2]!, from: 0}];
export const crew: Balloon[] = [MARK, HELPER, BRINGER, ...rivals, ...near, ...passing, ...far, ...wipers];
export const HUES = crew.map(b => dyes(b.colors).slice(0, 3).flat());

export interface Pose {at: Vec, turn: number, lean: number, own: number}

// They come up out of the clouds, fast at first, and then float.
export function poses(m: Moment): Pose[] {
  return crew.map((b, i) => {
    const passes = passing.includes(b), gone = b.mid === undefined ? 0 : m.bar + m.late - b.mid - (m.compare && b.mid > 23 ? 2 : 0), by = b.by ?? [0, 0, 0];
    let up = smooth(b.from, b.from + .45, m.swarm), [x, y, z] = b.at.map((v, k) => v + by[k]! * gone) as Vec;
    if (b === MARK) {
      up = smooth(27.05, 28.6, m.bar);
      x -= (1 - up) * 3;
    } else if (b === HELPER) {
      up = m.helper;
      if (m.tallCut) {
        [x, y, z] = [16, -7, 1];   // nearer, and below: a tall picture has little room at its sides
      }
      z += 1.6 * smooth(26.2, 27.2, m.bar) + 14 * smooth(26.9, 27.8, m.bar);
      x += 26 * smooth(26.9, 27.9, m.bar);
    } else if (b === BRINGER) {
      // It holds the page on two ropes until the page is at home, and flies on.
      up = m.bar > 14.6 && m.bar < 18 ? 1 : 0;
      const t = m.dock, on = Math.max(0, m.bar - 16);
      x += 17 * (1 - t) ** 1.5 + 26 * on;
      y += -9 * (1 - t) + 10 * on;
      z += -3 * (1 - t) + 9 * on;
    } else if (i >= RIVALS && i < RIVALS + rivals.length) {
      const k = i - RIVALS + 1;
      up = m.compare && k < NAMES.length ? smooth(-.62 + .06 * k, -.08 + .06 * k, m.plus) * (1 - smooth(23.02, 23.5, m.bar)) : 0;
      if (up > 0) {
        [x, y, z] = standing(k, m.tallCut);
        z -= hang(k, Math.max(0, m.plus)) * (m.tallCut ? .5 : 1);
      }
    } else if (wipers.includes(b)) {
      up = 0;
      if (m.wipe && wipers[m.wipe[0]] === b) {
        const ahead = unit(sub(m.eye.look, m.eye.at)), aside = unit(cross(ahead, m.eye.up));
        [x, y, z] = add(add(m.eye.at, scale(ahead, 8.6)), scale(aside, m.wipe[1] * (m.wipe[0] ? -37 : 37)));
        z -= 7;
        up = 1;
      }
    } else if (passes) {
      const [before, after] = [(m.tallCut ? b.tall : undefined) ?? b.long ?? 2.2].flat() as [number, number?];
      up = m.passers && gone > -before && gone < (after ?? before) ? 1 : 0;
    }
    // In the wide picture these two would stand behind the words of two shots. They
    // go to another place while the page or the edge of the picture hides them.
    if (!m.tallCut && b === near[4]) {
      z += 37 * smooth(11.54, 11.62, m.bar) * (1 - smooth(14.7, 16.6, m.bar));
    } else if (!m.tallCut && b === near[3]) {
      x += 60 * smooth(12.6, 12.9, m.bar) * (1 - smooth(15.3, 15.8, m.bar));
    }
    const float = Math.sin(m.time * .4 + i * 1.7);
    return {at: [x, y, z - (1 - up) * (1 - up) * Math.max(90, z + 66) - (up <= 0 ? 400 : 0) + .5 * float - m.rise], turn: b.turn + .06 * Math.sin(m.time * .3 + i), lean: b.lean + .025 * Math.sin(m.time * .5 + i),
      own: b === HELPER ? m.ask : clamp(.12 + 1.1 * Math.max(0, Math.sin(m.time * .9 + i * 2.4)) ** 6)};
  });
}
