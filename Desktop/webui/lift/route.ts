// The way of an eye through a row of stops, for pages that scroll through the
// scene.

import {clamp, mix, smooth} from './math.js';
import type {Vec} from './math.js';
import type {Eye} from './scene.js';

export type Stop = [at: Vec, look: Vec, tall: number];
export type Size = [width: number, height: number];

const UP: Vec = [0, 0, 1];

export const portrait = ([width, height]: Size) => width / height < .9;

export function stop([at, look, tall]: Stop, size: Size): Eye {
  const aspect = size[0] / size[1], least = portrait(size) ? .5 : 1.6;
  return {at, look, up: UP, tall: tall * Math.max(1, least / aspect)};
}

// A smooth line through the stops; it slows down at each one.
export function along(eyes: Eye[], x: number): Eye {
  const i = clamp(Math.floor(x), 0, eyes.length - 2), f = x - i, t = mix(f, smooth(0, 1, f), .85);
  const [a, b, c, d] = [eyes[i - 1] ?? eyes[i]!, eyes[i]!, eyes[i + 1]!, eyes[i + 2] ?? eyes[i + 1]!];
  const curve = (p: number, q: number, r: number, s: number) =>
      .5 * (2 * q + (r - p) * t + (2 * p - 5 * q + 4 * r - s) * t * t + (3 * q - p - 3 * r + s) * t ** 3);
  const line = (key: 'at'|'look') => [0, 1, 2].map(k => curve(a[key][k]!, b[key][k]!, c[key][k]!, d[key][k]!)) as Vec;
  return {at: line('at'), look: line('look'), up: UP, tall: curve(a.tall, b.tall, c.tall, d.tall)};
}
