// The light comparison. All names, numbers and their order come from
// data/compare.json. Each browser is a balloon; less is better in every fact, so
// a larger number is more weight and the balloon hangs lower, in true proportion.

import data from '../data/compare.json';
import type {Vec} from '../../webui/lift/math.js';
import {clamp, mix, smooth} from '../../webui/lift/math.js';
import {COMPARE} from '../timeline.js';

interface Fact {id: string, line: string, unit: string, show: boolean, values: Record<string, number|null>}
export const PLACEHOLDER: boolean = data.placeholder, NOTE = data.note, NAMES: string[] = data.browsers;
export const facts = (data.facts as Fact[]).filter(f => f.show);
if (facts.length > 3 || NAMES[0] !== 'Open' || NAMES.length > 5) {
  throw new Error('compare.json: at most 3 facts and 5 names, and Open comes first.');
}
for (const f of facts) {
  const known = NAMES.filter(n => f.values[n] != null);
  if (PLACEHOLDER ? known.length : f.values.Open == null || known.length < 2) {
    throw new Error(`compare.json, ${f.id}: ${PLACEHOLDER ? 'a preview has no numbers' : 'a number for Open and for one more is missing'}.`);
  }
  if (!PLACEHOLDER && known.some(n => n !== 'Open' && f.values[n]! <= f.values.Open!)) {
    throw new Error(`compare.json, ${f.id}: Open does not lead here. Set "show" to false.`);
  }
}

// A preview shows 00 and even steps, so that nobody takes it for a result.
const value = (f: Fact, i: number) => PLACEHOLDER ? 1 + i : f.values[NAMES[i]!] ?? null;
export const label = (f: Fact, i: number) => PLACEHOLDER ? `00 ${f.unit}` : `${f.values[NAMES[i]!]} ${f.unit}`;
export const has = (f: Fact, i: number) => value(f, i) !== null;

const slot = COMPARE.bars / Math.max(1, facts.length);
export const factAt = (plus: number) => clamp(Math.floor(plus / slot), 0, facts.length - 1);
export const slotOf = (k: number): [number, number] => [k * slot, (k + 1) * slot];

// How far below our balloon this one hangs, in metres.
const DEEPEST = 13;
const drop = (f: Fact, i: number) => {
  const all = NAMES.map((_, k) => value(f, k)).filter(v => v !== null), v = value(f, i);
  return v === null ? 90 : DEEPEST * (v - value(f, 0)!) / Math.max(...all);
};
export function hang(i: number, plus: number): number {
  const k = factAt(plus), [from] = slotOf(k), now = drop(facts[k]!, i);
  return k ? mix(drop(facts[k - 1]!, i), now, smooth(from - .02, from + .24, plus)) : now;
}
// The balloons stand in a row next to ours in the wide film, and in two columns
// in the tall one, two above and two below.
const STEP = clamp(66 / (NAMES.length - 1), 17.5, 30);
export const SAILS = Math.min(18, STEP - 1);   // how wide the small sails are
export const standing = (i: number, tall: boolean): Vec => tall ? ([[19, 4, 1], [1, -14, -25], [17.5, -14, -25], [9, -30, -46]] as Vec[])[i - 1]! : [STEP * i, 5, 4];
