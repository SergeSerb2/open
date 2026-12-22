// The flight of "What is new". A place on the way is a number: 0 is the whole
// balloon with the version on its sail, and each change is one stop after it.

import {clamp, mix, smooth} from '../lift/math.js';
import type {Vec} from '../lift/math.js';
import {arrival, between, opening} from '../lift/reel.js';
import {along, portrait, stop} from '../lift/route.js';
import type {Size, Stop} from '../lift/route.js';
import type {Eye, Weather} from '../lift/scene.js';

const INSIDE = 6.4;                   // film seconds until the burner fires
const OUT = 6.3;                      // seconds from there to the whole balloon
export const BEGIN = 1.6, FILM = INSIDE + OUT;

// The words are at the lower left, so the sail is above them and to the right.
const COVER: Stop = [[-7.4, -29, 3.6], [-6.4, 0, 3.6], .45];
const WIDE_STOPS: Stop[] = [
  [[-4.6, -13.2, 1.4], [-1.9, 0, -.15], .45],
  [[4.6, -14.4, -1.6], [-1.5, 0, .1], .45],
  [[-2.2, -12.6, -4.8], [-1.7, 0, .2], .46],
  [[-7.6, -13.4, 3.6], [-2.1, 0, -.4], .45],
  [[2.2, -16.5, 2.4], [-2.4, 0, .1], .45],
];
const TALL_COVER: Stop = [[-2.4, -46, 6], [0, 0, 1], .45];
const TALL_STOPS: Stop[] = [
  [[-2.4, -20, 1], [0, 0, -3.4], .5],
  [[2.6, -20, -1.4], [0, 0, -3.4], .5],
  [[-1.4, -19, 2.6], [0, 0, -3.6], .5],
];

export interface Moment {
  place: number;
  film: number;          // seconds of the opening, up to FILM
  stops: number;
  time: number;
  size: Size;
  night: boolean;        // the whole flight is at night
}

const bump = (x: number, at: number, wide: number) => Math.exp(-(((x - at) / wide) ** 2));

// Every second way goes once around the balloon, so the sail comes back with
// the next picture. The others go past it with a push of the burner.
const around = (leg: number) => leg % 2 === 1;

function circle(eye: Eye, turn: number, size: Size): Eye {
  const s = Math.sin(turn), c = Math.cos(turn), high = Math.sin(turn / 2) ** 2;
  const spin = ([x, y, z]: Vec): Vec => [x * c - y * s, x * s + y * c, z];
  const at = spin(eye.at), look = spin(eye.look), near = 1 + (portrait(size) ? .1 : .34) * high;
  return {...eye, at: [at[0] * near, at[1] * near, at[2] + 1.5 * high], look: [look[0], look[1], look[2] + 1.2 * high]};
}

export function flight({place, film, stops, time, size, night}: Moment): {weather: Partial<Weather>, eye: Eye} {
  const narrow = portrait(size), row = narrow ? TALL_STOPS : WIDE_STOPS;
  const eyes = [narrow ? TALL_COVER : COVER, ...Array.from({length: Math.max(1, stops)}, (_, i) => row[i % row.length]!)].map(each => stop(each, size));
  if (film < INSIDE) {
    const {weather, eye} = opening(film);
    // Before it lifts off, the light of the burner fills the room.
    return {
      weather: {...weather, outside: false, calm: 0, wind: 1, page: 0, night: 0, dawn: night ? .3 * weather.dawn! : weather.dawn, flame: .5 * bump(film, 5.4, .5)},
      eye: {...eye, tall: eye.tall * (narrow ? 1.9 : 1)},
    };
  }
  const dark = night ? 1 : smooth(.45, 1, place / Math.max(1, stops));
  if (film < FILM) {
    const t = film - INSIDE, seen = arrival(t, eyes[0]!), k = smooth(3.8, OUT, t), eye = between(seen.eye, eyes[0]!, k);
    return {weather: {...seen.weather, wind: 1, calm: 0, page: 0, night: dark}, eye: {...eye, tall: mix(seen.eye.tall * (narrow ? 1.3 : 1), eyes[0]!.tall, k)}};
  }
  const leg = Math.min(Math.floor(place), eyes.length - 1), on = clamp(place - leg), last = leg === eyes.length - 1;
  let eye = last && !on ? eyes.at(-1)! : along(eyes, Math.min(place, eyes.length - 1));
  const turning = !last && around(leg);
  if (turning) {
    eye = circle(eye, 2 * Math.PI * smooth(0, 1, on) * (leg % 4 === 1 ? 1 : -1), size);
  }
  const float = .09;
  eye = {...eye, at: [eye.at[0] + Math.sin(time * .43) * float, eye.at[1], eye.at[2] + Math.sin(time * .61) * float]};
  const puff = Math.max(0, Math.sin(time * .9)) ** 6 * (night || dark > .5 ? .8 : .35) * smooth(0, .3, Math.abs(on - .5) + (last ? 1 : 0));
  return {
    weather: {
      outside: true, wind: 1, calm: 0, veil: 0, blind: 1, night: dark,
      page: leg + (last ? 0 : turning ? smooth(.44, .56, on) : smooth(.28, .74, on)),
      lean: .19 + .015 * Math.sin(time * .5), twist: 1.45 + .25 * place,
      flame: last ? puff : Math.max(puff, .7 * bump(on, .42, .2)),
    },
    eye,
  };
}
