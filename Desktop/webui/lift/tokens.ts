// The colors of the cloth of the big balloon. The controls and texts of a page
// take theirs from sidebar/tokens.css.

import type {Vec} from './math.js';

const linear = (hex: string): Vec => [1, 3, 5].map(i => {
  const c = parseInt(hex.slice(i, i + 2), 16) / 255;
  return c <= .04045 ? c / 12.92 : ((c + .055) / 1.055) ** 2.4;
}) as Vec;

export const FLAME = '#f4552b';
export const DYE = {
  sky: '#1488c9',
  sun: '#ffb52b',
  cream: '#fff3dc',
  navy: '#2a4aa0',
  red: '#e23b2e',
  green: '#1fa67a',
  orange: '#ff6a1f',
  violet: '#5a48b8',
  teal: '#0f8f8c',
};
// The stripes before a person picks a color.
export const STRIPES = [DYE.sky, DYE.sun, DYE.cream, DYE.navy, DYE.red, DYE.green, DYE.cream, DYE.orange];
// The same balloon in the evening.
export const EVENING = [DYE.teal, DYE.cream, DYE.violet, DYE.cream, DYE.teal, DYE.sun, DYE.cream, DYE.violet];
export const CORD = linear('#f3e7cf');
export const LINE = linear('#f0e2c6');
export const BRASS = linear('#ffb648');

export const dyes = (colors: readonly string[]): Vec[] =>
    Array.from({length: 8}, (_, i) => linear(colors[i % colors.length]!));
