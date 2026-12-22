// The film of the scene: what the air, the sun and the eye do over time.

import type {Vec} from './math.js';
import {add, blend, mix, scale, smooth, sub, unit} from './math.js';
import {HULL} from './outside.js';
import type {Eye, Weather} from './scene.js';
import {STRIPES} from './tokens.js';

export const FULL_ROOM: Eye = {at: [.35, 2.6, 1.75], look: [-1.3, 16, 4.6], up: [0, 0, 1], tall: .62};
// The person lies on the back. The cloth is close above the face, and the far
// end is not in the picture.
const TUNNEL: Eye = {at: [.7, 2.3, .8], look: [-2.4, 7.4, 9.4], up: [0, 0, 1], tall: .62};

export function between(a: Eye, b: Eye, t: number): Eye {
  return {at: blend(a.at, b.at, t), look: blend(a.look, b.look, t), up: blend(a.up, b.up, t) as Vec, tall: mix(a.tall, b.tall, t)};
}

export function opening(t: number): {weather: Partial<Weather>, eye: Eye} {
  // The cloth goes up close to the eye. The eye follows it and opens wide, so
  // the greeting stays whole.
  const rise = smooth(3.2, 8.4, t), down = smooth(3.5, 6.4, t), wide = smooth(3.1, 4.7, t) * (1 - smooth(5.6, 9.4, t));
  const eye = between(TUNNEL, FULL_ROOM, rise);
  return {
    weather: {
      front: -4 + 5 * Math.max(0, t - 1.3) + .3 * Math.max(0, t - 1.3) ** 2,
      fill: 1,
      upright: 0,
      fan: smooth(.9, 2.6, t) * mix(1, .4, smooth(7, 11, t)),
      dawn: smooth(2.6, 9.5, t),
      twist: mix(.05, .3, smooth(3, 9, t)),
      veil: 0,
      sewn: smooth(3.1, 4.2, t),
      creased: 1,
      flame: 0,
      mist: mix(.55, .2, smooth(3, 9, t)),
      exposure: mix(1.5, 1.09, smooth(3, 8, t)),
    },
    eye: {...eye, look: blend(TUNNEL.look, add(FULL_ROOM.look, [0, 0, 2.6 * wide]), down), tall: eye.tall + .17 * wide},
  };
}

export const HANGING: Eye = {at: [-3.2, -13, -.6], look: [.05, 0, .95], up: [0, 0, 1], tall: .45};

// The balloon stands up and lifts. The eye goes back, through the cloth of one
// stripe, and sees the balloon from outside. Inside, the way to the crown is y.
// Outside it is z, and the person looks along y.
const CLIMB = 3.1, WALL = 9.9, HIGH = 12.4;

export function arrival(t: number, square: Eye): {weather: Partial<Weather>, eye: Eye} {
  const flame = smooth(0, .25, t) * (1 - smooth(2.1, 2.9, t));
  const twist = mix(.3, 1.45, smooth(.3, 4.2, t));
  if (t < CLIMB) {
    const stand = smooth(.2, 2.3, t) * Math.PI / 2, up = smooth(.3, CLIMB, t), back = (t / CLIMB) ** 3;
    const from = FULL_ROOM.at, at: Vec = [mix(from[0], 0, up), mix(from[1], HIGH, up), mix(from[2], WALL - .3, back)];
    const ahead = unit(sub(FULL_ROOM.look, FULL_ROOM.at)), k = smooth(0, 1.6, t);
    const way: Vec = [ahead[0] * (1 - k), mix(ahead[1], Math.cos(stand), k), mix(ahead[2], -Math.sin(stand), k)];
    return {
      weather: {front: 60, fill: 1, upright: smooth(.1, 1.9, t), fan: .4 * (1 - smooth(.3, 1.6, t)), dawn: 1, flame, twist, sewn: 1, mist: .2, creased: mix(1, .6, smooth(.1, 1.7, t)),
        exposure: 1.09, veil: smooth(CLIMB - .5, CLIMB, t), blind: 1.25, outside: false, wind: 1, calm: 0},
      eye: {at, look: add(at, scale(way, 13)), up: [0, Math.sin(stand), Math.cos(stand)], tall: mix(FULL_ROOM.tall, .5956, k)},
    };
  }
  // It goes on at the speed that it had inside.
  const s = t - CLIMB, u = Math.min(1, s / 3.2), away = .85 * u * (1 - u) ** 2 + u * u * (3 - 2 * u);
  const down = smooth(2.9, 5.8, s), hold = smooth(5.4, 8.6, s), calm = smooth(8.2, 11.4, s);
  const back: Vec = [mix(0, -2.4, away), HULL[1] - 8.3 - 30 * away, HULL[2] + mix(HIGH, 4.5, away)];
  const at = blend(blend(back, blend(HANGING.at, [-1.5, -13.6, -.2], hold), down), square.at, calm);
  const ahead: Vec = [at[0], 0, mix(at[2], HULL[2] + 6.2, away)];
  const look = blend(blend(ahead, HANGING.look, down), square.look, calm);
  // Free of the ground, the balloon leans into the wind.
  const lean = smooth(.3, 3.6, s) * (.17 + .02 * Math.sin(s * .8));
  return {
    weather: {outside: true, lean, flame, twist, veil: 1 - smooth(0, .4, s), blind: mix(1.25, 1, smooth(0, 1.2, s)), wind: 1 - .8 * smooth(6.6, 9, s), calm: smooth(9.2, 11.6, s)},
    eye: {at, look, up: [0, 0, 1], tall: mix(mix(.5956, HANGING.tall, down), square.tall, calm)},
  };
}

// The whole way, as a film: the cloth fills, a hand plays with it, the colors
// change, the burner fires, and the sail becomes the window.
export const PLAY = 11.4, BURN = 21.6, LANDED = BURN + 15.2;
export const MORNING = STRIPES;
export const EVENING = ['#0f8f8c', '#fff3dc', '#5a48b8', '#fff3dc', '#0f8f8c', '#ffb52b', '#fff3dc', '#5a48b8'];

export function journey(t: number, square: Eye) {
  return t < BURN ? opening(t) : arrival(t - BURN, square);
}

// Where the hand is, from -1 to 1, or away.
export function hand(t: number): [number, number, boolean]|[] {
  const s = t - PLAY;
  if (s < 0 || s > 8.6) {
    return [];
  }
  return [.62 * Math.sin(s * 1.15 - .4), .30 + .34 * Math.sin(s * 1.9 + .5), s % 4.3 > 1.6 && s % 4.3 < 2.6];
}
