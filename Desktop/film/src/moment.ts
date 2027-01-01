// Everything the film knows at one point in time. It depends on the time only.

import type {Vec} from '../../webui/lift/math.js';
import {clamp, mix, smooth, unit} from '../../webui/lift/math.js';
import type {Eye} from '../../webui/lift/scene.js';
import {DYE, STRIPES, dyes} from '../../webui/lift/tokens.js';
import {BAR, COMPARE, FIRST_PAGE, OUT, asks, burns, cuts, prints, tracks, typed} from '../timeline.js';
import type {Cut, Key, Step} from '../timeline.js';

type Values = {[name in keyof typeof tracks]: number};
export interface Moment extends Values {
  bar: number;         // of the story
  film: number;        // the bar of this cut
  plus: number;        // the bar of the comparison: below 0 before it, and as long as it is after it
  late: number;        // how many bars the comparison has put in
  compare: boolean;    // this cut has a comparison
  tallCut: boolean;
  passers: boolean;    // single balloons come near the eye; a short cut has no room for them
  wipe: [index: number, way: number]|null;   // a balloon that flies past the lens, from -1 to 1
  time: number;        // seconds
  outside: boolean;
  eye: Eye;
  flame: number;
  ask: number;         // the burner of the helper
  dyes: Vec[];         // the cloth before and after the color runs through it
  next: Vec[];
  page: {now: string, next: string, print: number};
  bars: string;        // the picture of the command bar
}

// Raw cloth: no color yet.
const RAW = dyes(['#4d453c', '#564d43', '#5e564b', '#463f38', '#51483f', '#4a433b', '#5b5348', '#544b41']), COLORS = dyes(STRIPES);
export const CREW: Array<[string, string, string]> = [
  [DYE.red, DYE.sun, DYE.cream], [DYE.sky, DYE.cream, DYE.sky], [DYE.sun, DYE.cream, DYE.sun], [DYE.green, DYE.cream, DYE.green],
  [DYE.navy, DYE.sun, DYE.navy], [DYE.sky, DYE.cream, DYE.navy], [DYE.orange, DYE.cream, DYE.red], [DYE.orange, DYE.navy, DYE.cream],
  [DYE.red, DYE.sun, DYE.red], [DYE.teal, DYE.cream, DYE.teal], [DYE.green, DYE.sun, DYE.cream]];

export function track(steps: readonly Step[], bar: number): number {
  if (bar <= steps[0]![0]) {
    return steps[0]![1];
  }
  for (let i = 1; i < steps.length; i++) {
    const [from, a] = steps[i - 1]!, [to, b, way] = steps[i]!;
    if (bar < to) {
      const t = (bar - from) / (to - from);
      return mix(a, b, way === 'line' ? t : way === 'in' ? t * t : way === 'out' ? 1 - (1 - t) ** 2 : t * t * (3 - 2 * t));
    }
  }
  return steps.at(-1)![1];
}

// A smooth way through all keys. At each key the speed is the mean of the way
// before and after it, so the eye never stops by accident.
function way(all: readonly Key[], bar: number): Eye {
  // Where the picture is only light, the eye may start again at another place.
  const start = Math.max(0, all.findLastIndex(k => k.cut && k.bar <= bar)), stop = all.findIndex((k, i) => i > start && k.cut), keys = all.slice(start, stop < 0 ? undefined : stop);
  const values = keys.map(k => [...k.at, ...k.look, k.tall, ...(k.up ?? [0, 0, 1])]);
  let i = keys.findLastIndex(k => k.bar <= bar);
  i = clamp(i, 0, keys.length - 2);
  const [a, b] = [keys[i]!, keys[i + 1]!], h = b.bar - a.bar, t = clamp((bar - a.bar) / h);
  const speed = (at: number, k: number) => {
    const here = keys[at]!, before = keys[at - 1], after = keys[at + 1];
    if (here.still) {
      return 0;
    }
    if (!before || !after) {
      const [p, q] = before ? [at - 1, at] : [at, at + 1];
      return (values[q]![k]! - values[p]![k]!) / (keys[q]!.bar - keys[p]!.bar);
    }
    const l = here.bar - before.bar, r = after.bar - here.bar;
    const u = (values[at]![k]! - values[at - 1]![k]!) / l, v = (values[at + 1]![k]! - values[at]![k]!) / r;
    return (u * r + v * l) / (l + r);
  };
  const v = values[i]!.map((p, k) => {
    const q = values[i + 1]![k]!;
    return (1 + 2 * t) * (1 - t) ** 2 * p + t * (1 - t) ** 2 * h * speed(i, k) + t * t * (3 - 2 * t) * q + t * t * (t - 1) * h * speed(i + 1, k);
  });
  return {at: [v[0]!, v[1]!, v[2]!], look: [v[3]!, v[4]!, v[5]!], tall: v[6]!, up: unit([v[7]!, v[8]!, v[9]!])};
}

const fires = (list: typeof burns, bar: number, time: number) => clamp(list.reduce((sum, [at, long, power]) => {
  const t = bar - at;
  return Math.max(sum, power * smooth(0, .035, t) * (1 - smooth(long * .55, long, t)));
}, 0) * (.93 + .05 * Math.sin(time * 37) + .04 * Math.sin(time * 61)), 0, 1.4);

export function moment(time: number, cut: Cut = cuts.film!): Moment {
  const film = time / BAR, part = cut.parts.findLast(p => p.at <= film + 1e-9) ?? cut.parts[0]!, bar = part.moment ? part.from : part.from + film - part.at;
  return at(bar, film, time, cut, part.moment ? film - part.at : bar < COMPARE.at || !cut.compare ? bar - COMPARE.at : COMPARE.bars);
}

const WIPE = .20;   // bars before and after the join
function wiped(cut: Cut, film: number): Moment['wipe'] {
  const i = (cut.wipes ?? []).findIndex(at => Math.abs(film - at) < WIPE);
  return i < 0 ? null : [i, (film - cut.wipes![i]!) / WIPE];
}

// The world at a bar of the story.
export function at(bar: number, film: number, time: number, cut: Cut, plus: number): Moment {
  const out = bar >= OUT;
  const values = Object.fromEntries(Object.entries(tracks).map(([name, steps]) => [name, track(steps as readonly Step[], bar)])) as Values;
  if (cut.white) {
    values.white = Math.max(values.white, track(cut.white, film));
  }
  const eye = way(cut.eyes, film);
  // A camera in the air is never quite still.
  const float = out ? .05 * smooth(7, 9, bar) * (1 - smooth(27.6, 28.6, bar)) : .012;
  const sway: Vec = [Math.sin(time * .83) * float, 0, Math.sin(time * 1.17 + 1) * float];
  eye.at = [eye.at[0] + sway[0], eye.at[1], eye.at[2] + sway[2]];
  const last = prints.findLastIndex(p => p.from <= bar), print = prints[last];
  const before = prints[last - 1]?.page ?? FIRST_PAGE;
  return {
    ...values, bar, film, plus, late: cut.compare && plus > 0 ? Math.min(plus, COMPARE.bars) : 0, compare: cut.compare, tallCut: cut.shape === 'tall', passers: !cut.wipes, wipe: wiped(cut, film), time, outside: out, eye, flame: fires(burns, bar, time), ask: fires(asks, bar, time + 3), dyes: RAW, next: COLORS,
    page: print ? {now: before, next: print.page, print: clamp((bar - print.from) / (print.to - print.from))} : {now: FIRST_PAGE, next: FIRST_PAGE, print: 0},
    bars: typed.findLast(([at]) => at <= bar)?.[1] ?? typed[0]![1],
  };
}
