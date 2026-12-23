// Who is in the sky, and where, at each moment.

import type {Vec} from '../../webui/lift/math.js';
import {clamp, noise, smooth} from '../../webui/lift/math.js';
import {FLAME, dyes} from '../../webui/lift/tokens.js';
import type {Moment} from './moment.js';
import {CREW} from './moment.js';

export interface Balloon {at: Vec, turn: number, lean: number, colors: [string, string, string], from: number}

// The mark of Open, and the helper.
export const MARK: Balloon = {at: [-33, 40, 6.4], turn: .3, lean: .2, colors: [FLAME, '#fff3dc', FLAME], from: 0};
export const HELPER: Balloon = {at: [18, 6, 4.2], turn: .9, lean: .06, colors: ['#1488c9', '#fff3dc', '#1488c9'], from: 0};

// "from" is the part of the swarm that has to be up before this one follows.
const near: Balloon[] = [
  {at: [47, 52, -36], turn: .7, lean: .17, colors: CREW[0]!, from: .05},
  {at: [-122, 112, -8], turn: 1.4, lean: .15, colors: CREW[1]!, from: .2},
  {at: [96, 124, 22], turn: 0, lean: .14, colors: CREW[2]!, from: .35},
  {at: [-30, 230, -58], turn: 2, lean: .13, colors: CREW[3]!, from: .1},
  {at: [110, 230, 26], turn: 2.2, lean: .18, colors: CREW[4]!, from: .5},
  {at: [-215, 250, 62], turn: 1.2, lean: .19, colors: CREW[5]!, from: .6},
  {at: [40, 300, -34], turn: .1, lean: .2, colors: CREW[6]!, from: .3},
  {at: [70, -90, -12], turn: .9, lean: .2, colors: CREW[7]!, from: 0},
  {at: [-40, -130, -4], turn: 2.8, lean: .12, colors: CREW[8]!, from: 0},
];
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
  const at: Vec = [side + (Math.abs(side) < 22 ? 40 * Math.sign(side || 1) : 0), deep, -16 + random() * (24 + deep * .20)], b = {at, turn: random() * 6, lean: .1 + random() * .12,
    colors: CREW[Math.floor(random() * CREW.length)]!, from: 1.02 + random() * .5};
  if (free(at)) {
    far.push(b);
  }
}
export const crew: Balloon[] = [MARK, HELPER, ...near, ...far];
export const HUES = crew.map(b => dyes(b.colors).slice(0, 3).flat());

export interface Pose {at: Vec, turn: number, lean: number, own: number}

// They come up out of the clouds, fast at first, and then float.
export function poses(m: Moment): Pose[] {
  return crew.map((b, i) => {
    let up = smooth(b.from, b.from + .45, m.swarm), [x, y, z] = b.at;
    if (b === MARK) {
      up = smooth(28.7, 30.4, m.bar);
      x -= (1 - up) * 3;
    } else if (b === HELPER) {
      up = m.helper;
      z += 1.6 * smooth(26.2, 27.2, m.bar) + 14 * smooth(27, 28.4, m.bar);
      x += 26 * smooth(27, 28.6, m.bar);
    }
    const float = Math.sin(m.time * .4 + i * 1.7);
    return {at: [x, y, z - (1 - up) * (1 - up) * 90 - (up <= 0 ? 400 : 0) + .5 * float - m.rise], turn: b.turn + .06 * Math.sin(m.time * .3 + i), lean: b.lean + .025 * Math.sin(m.time * .5 + i),
      own: b === HELPER ? m.ask : clamp(.12 + 1.1 * Math.max(0, Math.sin(m.time * .9 + i * 2.4)) ** 6)};
  });
}
