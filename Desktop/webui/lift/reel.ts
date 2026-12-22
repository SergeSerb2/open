// The film of the scene: what the air, the sun and the eye do over time.

import type {Vec} from './math.js';
import {blend, mix, smooth} from './math.js';
import type {Eye, Weather} from './scene.js';

export const FULL_ROOM: Eye = {at: [.35, 2.6, 1.75], look: [.1, 16, 4.1], up: [0, 0, 1], tall: .5956};
const TUNNEL: Eye = {at: [.1, 2.3, .74], look: [.0, 20, 1.5], up: [0, 0, 1], tall: .5956};

export function between(a: Eye, b: Eye, t: number): Eye {
  return {at: blend(a.at, b.at, t), look: blend(a.look, b.look, t), up: blend(a.up, b.up, t) as Vec, tall: mix(a.tall, b.tall, t)};
}

export function opening(t: number): {weather: Partial<Weather>, eye: Eye} {
  const rise = smooth(3.2, 8.4, t);
  return {
    weather: {
      front: -4 + 5 * Math.max(0, t - 1.3) + .3 * Math.max(0, t - 1.3) ** 2,
      fill: 1,
      upright: 0,
      fan: smooth(.9, 2.6, t) * mix(1, .4, smooth(7, 11, t)),
      dawn: smooth(2.6, 9.5, t),
      glow: mix(.25, 1, smooth(0, 1.6, t)),
      sewn: 1,
      creased: 1,
      flame: 0,
      mist: mix(.55, .2, smooth(3, 9, t)),
      exposure: mix(1.5, 1.09, smooth(3, 8, t)),
    },
    eye: between(TUNNEL, FULL_ROOM, rise),
  };
}

// Inside, the way to the crown is y. Outside it is z. Both name one place.
const CLIMB = 3.3;
export const HANGING: Eye = {at: [-3.2, -13, -.6], look: [.05, 0, .95], up: [0, 0, 1], tall: .45};

export function arrival(t: number, square: Eye): {weather: Partial<Weather>, eye: Eye} {
  const flame = smooth(0, .25, t) * (1 - smooth(2.1, 2.9, t));
  if (t < CLIMB) {
    const go = smooth(.7, CLIMB + 1.2, t) / smooth(.7, CLIMB + 1.2, CLIMB);
    const level = smooth(.4, 2, t);
    const at: Vec = [mix(.35, 0, level), mix(2.6, 23.6, go * go), mix(1.75, 3.25, level)];
    return {
      weather: {front: 60, fill: 1, upright: smooth(.1, 1.7, t), fan: .4 * (1 - level), dawn: 1, glow: 1, flame, sewn: 1, mist: .2, creased: mix(1, .5, smooth(.1, 1.7, t)), exposure: 1.09,
        opened: smooth(1.1, CLIMB - .25, t), blind: 2.2, outside: false, wind: 1, calm: 0},
      eye: {at, look: [at[0] + mix(-.25, 0, level), at[1] + 13.4, at[2] + mix(2.35, 0, level)], up: [0, 0, 1], tall: .5956},
    };
  }
  const s = t - CLIMB;
  const over = smooth(-.5, 2.1, s), fall = smooth(1.0, 5.2, s), hold = smooth(5.2, 8.6, s), calm = smooth(8.2, 11.4, s);
  // Out of the crown, over the edge, then down along the stripes.
  const out: Vec = [mix(0, -3.8, over), mix(1.2, -14.8, over), 29.5 + 2.2 * smooth(0, 1.6, s) * (1 - fall)];
  const rest = blend(HANGING.at, [-1.5, -13.6, -.2], hold);
  const at = blend(blend(out, rest, fall), square.at, calm);
  const tilt = mix(Math.PI / 2, -.12, smooth(-.45, 1.45, s));
  const ahead: Vec = [mix(0, .28, over), Math.cos(tilt), Math.sin(tilt)];
  const away: Vec = [at[0] + ahead[0] * 13, at[1] + ahead[1] * 13, at[2] + ahead[2] * 13];
  const look = blend(blend(away, HANGING.look, smooth(3.0, 5.4, s)), square.look, calm);
  const up: Vec = [0, -Math.sin(tilt) * (1 - fall), Math.cos(tilt) * (1 - fall) + fall];
  return {
    weather: {outside: true, opened: 1, flame, blind: mix(2.2, 1, smooth(0, 1.4, s)), wind: 1 - .8 * smooth(6.6, 9, s), calm: smooth(9.2, 11.6, s)},
    eye: {at, look, up, tall: mix(mix(.5956, HANGING.tall, fall), square.tall, calm)},
  };
}

// The whole way, as a film: the cloth fills, a hand plays with it, the colors
// change, the burner fires, and the sail becomes the window.
export const PLAY = 11.4, BURN = 21.6, LANDED = BURN + 15.2;
export const MORNING = ['#ffb52b', '#e23b2e', '#fff3dc', '#1488c9', '#ff7a1a', '#1fa67a', '#fff3dc', '#2a4aa0'];
export const EVENING = ['#fff3dc', '#e8487a', '#fff3dc', '#0f8f8c', '#ffb52b', '#0f8f8c', '#fff3dc', '#e8487a'];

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
