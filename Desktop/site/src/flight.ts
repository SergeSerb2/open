// The way through the scene. A place on the way is a number: 0 is inside the
// balloon, 9 is the landed window, and each whole number is one section.

import type {Vec} from '../../webui/lift/math.js';
import {add, clamp, cross, dot, mix, scale, smooth, sub, unit} from '../../webui/lift/math.js';
import {WIDE} from '../../webui/lift/outside.js';
import {arrival, between, opening} from '../../webui/lift/reel.js';
import type {Eye, Weather} from '../../webui/lift/scene.js';

export const SHAPE = 10 / 16;   // the window: height for each metre of width
export const FILLED = 9.4;      // the film second at which the balloon is full
export const LANDED = 9;
const FIRST = 2, TALL = .45, UP: Vec = [0, 0, 1];
const OUT = 6.3;                // the film second at which the whole balloon is in view

export interface Moment {
  place: number;
  filled: number;               // film seconds of the opening
  time: number;
  size: [number, number];       // of the picture, as the page sees it
  rope: number;                 // the left edge of the rope of the page, 0 if there is none
  window: () => DOMRect;        // where the page has the landed window
}

type Stop = [at: Vec, look: Vec, tall: number];

// Wide screens: the words have one side, the window the other.
export const WIDE_STOPS: Stop[] = [
  [[-7.5, -35, 7.5], [-6.6, 0, 6.6], .45],
  [[-10.6, -8.2, .5], [-6.0, 0, .35], .43],
  [[6.6, -15.2, -.6], [4.7, 0, .55], .45],
  [[-6.3, -14, 1.6], [-3.3, 0, .35], .45],
  [[2.4, -15.2, -3.2], [-.8, 0, -1.9], .45],
  [[27, 14, -3], [49, 58, -11], .5],
  [[1.2, -10.5, 1.0], [4.6, 1.2, 6.9], .5],
];

// Tall screens: the window is above, the words are below.
export const TALL_STOPS: Stop[] = [
  [[-2.4, -42, 9], [0, 0, 1.5], .45],
  [[-5.6, -12, .4], [-3.1, 0, -2.2], .52],
  [[.5, -19.5, 0], [0, 0, -3.8], .55],
  [[-1.6, -19, 1], [.2, 0, -3.8], .55],
  [[1.6, -19, -2.5], [0, 0, -3.4], .55],
  [[31, 16, -6], [51, 58, -26], .6],
  [[-3.6, -8.4, 1.4], [-.2, 1.2, 6.4], .75],
];

export const portrait = ([width, height]: [number, number]) => width / height < .9;

export function stop([at, look, tall]: Stop, size: [number, number]): Eye {
  const aspect = size[0] / size[1], least = portrait(size) ? .5 : 1.6;
  return {at, look, up: UP, tall: tall * Math.max(1, least / aspect)};
}

// The eye that sees the flat sail exactly on the rectangle of the page.
function landing(rect: DOMRect, [width, height]: [number, number]): Eye {
  const across = WIDE / 2 * width / rect.width, tall = TALL, away = across * height / width / tall;
  const x = -((rect.left + rect.width / 2) / width * 2 - 1) * across, z = ((rect.top + rect.height / 2) / height * 2 - 1) * away * tall;
  return {at: [x, -away, z], look: [x, 0, z], up: UP, tall};
}

// The rope of the page is at the right edge. The eye keeps the sail, with
// its text, to the left of it.
const WIND = 38;                // pixels that the wind moves the edge of the sail
function clear(eye: Eye, [width, height]: [number, number], rope: number): Eye {
  const f = unit(sub(eye.look, eye.at)), side = unit(cross(f, eye.up)), across = eye.tall * width / height;
  const right = Math.max(...[-1, 1].flatMap(x => [-SHAPE, SHAPE].map(z => {
    const to = sub([x * WIDE / 2, 0, z * WIDE / 2], eye.at);
    return dot(to, side) / dot(to, f) / across;
  })));
  const over = right - (2 * (rope - WIND) / width - 1), soft = .05;
  const away = over < -soft ? 0 : over > soft ? over : (over + soft) ** 2 / (4 * soft);
  // Half of the way by a wider view, so that the sail also stays off the words at the left.
  const wide = 1 + away / 2 / right, turn = away - right + right / wide;
  return {...eye, tall: eye.tall * wide, look: add(eye.at, scale(add(f, scale(side, turn * across * wide)), Math.hypot(...sub(eye.look, eye.at))))};
}

// A smooth line through the stops; it slows down at each one.
function along(eyes: Eye[], x: number): Eye {
  const i = clamp(Math.floor(x), 0, eyes.length - 2), f = x - i, t = mix(f, f * f * (3 - 2 * f), .85);
  const [a, b, c, d] = [eyes[i - 1] ?? eyes[i]!, eyes[i]!, eyes[i + 1]!, eyes[i + 2] ?? eyes[i + 1]!];
  const curve = (p: number, q: number, r: number, s: number) =>
      .5 * (2 * q + (r - p) * t + (2 * p - 5 * q + 4 * r - s) * t * t + (3 * q - p - 3 * r + s) * t ** 3);
  const line = (key: 'at'|'look') => [0, 1, 2].map(k => curve(a[key][k]!, b[key][k]!, c[key][k]!, d[key][k]!)) as Vec;
  return {at: line('at'), look: line('look'), up: UP, tall: curve(a.tall, b.tall, c.tall, d.tall)};
}

// Which picture hangs on the sail. It changes while the eye is between two stops.
function picture(place: number): number {
  const next = (from: number) => smooth(from + .28, from + .74, place);
  return next(3) + next(4) + next(5) + smooth(8.2, 8.55, place);
}

const NAMES: Eye = {at: [.1, 4.2, 1.9], look: [-2.2, 16, 6.8], up: [.10, 0, 1], tall: .66};

function inside({place, filled, size}: Moment): {weather: Partial<Weather>, eye: Eye} {
  const seen = opening(filled), k = smooth(.15, 1, place), narrow = portrait(size);
  const eye = between(seen.eye, NAMES, k);
  return {
    weather: {
      ...seen.weather, outside: false, blind: 1.25, calm: 0, wind: 1, page: 0,
      twist: seen.weather.twist! + .25 * k,
      sewn: place < .5 ? 1 - smooth(.3, .48, place) : smooth(.54, .74, place),
    },
    // A phone looks wider and a little to the right, so that all letters are on it.
    eye: {...eye, look: [eye.look[0] + (narrow ? .9 : 0), eye.look[1], eye.look[2]], tall: eye.tall * (narrow ? 2.15 : Math.max(1, 1.6 * size[1] / size[0]))},
  };
}

export function flight(moment: Moment): {weather: Partial<Weather>, eye: Eye} {
  const {place, time, size, rope} = moment;
  if (place <= 1) {
    return inside(moment);
  }
  const eyes = (portrait(size) ? TALL_STOPS : WIDE_STOPS).map(s => stop(s, size));
  // A very wide window shows more sky on the right, not on the left behind the words.
  const more = clamp(size[0] / size[1] - 1.6, 0, .6) * eyes[0]!.tall * 35, [x, y, z] = eyes[0]!.look;
  eyes[0]!.look = [x + more, y, z];
  if (place < FIRST) {
    const t = (place - 1) * OUT, seen = arrival(t, eyes[0]!), room = inside({...moment, place: 1});
    if (!seen.weather.outside) {
      const k = smooth(0, 1.2, t);
      return {
        weather: {...seen.weather, page: 0, twist: Math.max(seen.weather.twist!, room.weather.twist!), sewn: 1 - k},
        eye: {...between(room.eye, seen.eye, k), tall: mix(room.eye.tall, seen.eye.tall * (portrait(size) ? 1.4 : 1), k)},
      };
    }
    const k = smooth(4, OUT, t), eye = between(seen.eye, eyes[0]!, k);
    return {weather: {...seen.weather, page: 0, wind: 1, calm: 0}, eye: {...eye, tall: mix(seen.eye.tall * (portrait(size) ? 1.4 : 1), eyes[0]!.tall, k)}};
  }
  const near = smooth(2.3, 2.9, place) * (1 - smooth(6.4, 7, place)), land = smooth(8.35, 8.95, place);
  const change = Math.max(...[3.5, 4.5, 5.5].map(p => Math.exp(-(((place - p) / .28) ** 2))));
  const puff = Math.max(0, Math.sin(time * 1.15)) ** 3 * smooth(7.4, 7.9, place) * (1 - smooth(8.15, 8.5, place));
  const rise = Math.exp(-(((place - 5.75) / .22) ** 2)), depart = 1 - smooth(2, 2.25, place);
  let eye: Eye;
  if (place > 8) {
    const f = clamp(place - 8);
    eye = between(eyes.at(-1)!, landing(moment.window(), size), f * f * f * (f * (f * 6 - 15) + 10));
  } else {
    eye = along(eyes, place - FIRST);
    if (rope && place < 6.3) {
      eye = between(eye, clear(eye, size, rope), smooth(FIRST, 2.2, place) * (1 - smooth(6, 6.3, place)));
    }
  }
  const float = (1 - land) * .09, lean = arrival(OUT, eyes[0]!).weather.lean! + .015 * Math.sin(time * .5) * smooth(2, 2.3, place);
  eye.at = [eye.at[0] + Math.sin(time * .43) * float, eye.at[1], eye.at[2] + Math.sin(time * .61) * float];
  return {
    weather: {
      outside: true, lean, veil: 0, sewn: 0, blind: 1, twist: 1.45, flame: Math.max(puff, rise * .9, depart * .15),
      wind: mix(mix(.75, .5, near) + change * .9, .15, land), calm: Math.max(near * .1 * (1 - change), smooth(8.45, 8.97, place) * .9999),
      page: picture(place),
    },
    eye,
  };
}

