// Every color of the Lift world. The shared design tokens replace this list.

import type {Vec} from './math.js';

const linear = (hex: string): Vec => [1, 3, 5].map(i => {
  const c = parseInt(hex.slice(i, i + 2), 16) / 255;
  return c <= .04045 ? c / 12.92 : ((c + .055) / 1.055) ** 2.4;
}) as Vec;

export const STRIPES = ['#ffb52b', '#e23b2e', '#fff3dc', '#1488c9', '#ff7a1a', '#1fa67a', '#fff3dc', '#2a4aa0'];
export const CROWN = linear('#ff8a00');
export const CORD = linear('#f3e7cf');
export const LINE = linear('#8a5a34');
export const BRASS = linear('#ffb648');

export const dyes = (colors: readonly string[]): Vec[] =>
    Array.from({length: 8}, (_, i) => linear(colors[i % colors.length]!));
