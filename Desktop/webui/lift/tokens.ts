// The colors of the big balloon, before a person picks one. The pages and the
// Spaces take theirs from sidebar/tokens.css.

import type {Vec} from './math.js';

const linear = (hex: string): Vec => [1, 3, 5].map(i => {
  const c = parseInt(hex.slice(i, i + 2), 16) / 255;
  return c <= .04045 ? c / 12.92 : ((c + .055) / 1.055) ** 2.4;
}) as Vec;

export const FLAME = '#f4552b';
export const STRIPES = ['#1488c9', '#ffb52b', '#fff3dc', '#2a4aa0', '#e23b2e', '#1fa67a', '#fff3dc', '#ff6a1f'];
export const CORD = linear('#f3e7cf');
export const LINE = linear('#f0e2c6');
export const BRASS = linear('#ffb648');

export const dyes = (colors: readonly string[]): Vec[] =>
    Array.from({length: 8}, (_, i) => linear(colors[i % colors.length]!));
