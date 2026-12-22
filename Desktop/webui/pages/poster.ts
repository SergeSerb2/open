// The pictures on the sail of "What is new": a poster for the version and one
// for each change. A release brings only words, so the posters are made of
// cloth: large letters on simple shapes, in the dyes of the balloon.

import {DYE, FLAME} from '../lift/tokens.js';

const WIDE = 1600, TALL = 1000, EDGE = 104;
const INK = '#231a12', PALE = DYE.cream;

type Pen = CanvasRenderingContext2D;
type Dyes = [ground: string, letters: string, a: string, b: string, c: string];

const DYES: Dyes[] = [
  [FLAME, INK, DYE.sun, PALE, DYE.navy],
  [DYE.navy, PALE, DYE.sky, DYE.sun, FLAME],
  [DYE.sun, INK, DYE.red, PALE, DYE.sky],
  [DYE.cream, INK, DYE.green, DYE.sky, DYE.orange],
  [DYE.violet, PALE, DYE.red, DYE.sun, DYE.sky],
  [DYE.sky, INK, PALE, DYE.sun, DYE.navy],
];

const fill = (pen: Pen, color: string, draw: () => void) => {
  pen.fillStyle = color;
  pen.beginPath();
  draw();
  pen.fill();
};

// The stripes of a balloon that stands behind the letters.
function gores(pen: Pen, [, , a, b, c]: Dyes) {
  const x = 1160, y = 1260, r = 700, colors = [a, b, c, b, a, b, c, b, a];
  pen.save();
  pen.beginPath();
  pen.ellipse(x, y, r * .82, r, 0, 0, 7);
  pen.clip();
  colors.forEach((color, i) => {
    const side = (k: number) => Math.sin((k / colors.length - .5) * Math.PI) * r * .82;
    fill(pen, color, () => pen.rect(x + side(i), y - r, side(i + 1) - side(i) + 1, 2 * r));
  });
  pen.restore();
}

// A sun that comes up, with rays.
function sun(pen: Pen, [, , a, b]: Dyes) {
  const x = 1120, y = 1010, far = 420;
  for (let i = 0; i < 24; i++) {
    const at = i / 24 * 2 * Math.PI, half = Math.PI / 24;
    fill(pen, i % 2 ? a : b, () => {
      pen.moveTo(x, y);
      pen.arc(x, y, far, at - half, at + half);
    });
  }
  fill(pen, b, () => pen.arc(x, y, 250, 0, 7));
  fill(pen, a, () => pen.arc(x, y, 190, 0, 7));
}

// Rows of cloud, one on the other.
function clouds(pen: Pen, [, , a, b, c]: Dyes) {
  [a, b, c].forEach((color, row) => {
    const y = 690 + row * 118, r = 122;
    for (let x = row % 2 ? -r : 0; x < WIDE + r; x += 2 * r) {
      fill(pen, color, () => pen.arc(x, y, r, 0, 7));
    }
    fill(pen, color, () => pen.rect(0, y, WIDE, TALL));
  });
}

// Flags on a line, as on a launch field.
function flags(pen: Pen, [, , a, b, c]: Dyes) {
  for (const [row, count] of [[0, 7], [1, 7]] as const) {
    const wide = WIDE / count;
    for (let i = -1; i <= count; i++) {
      fill(pen, [a, b, c][(i + row + 3) % 3]!, () => {
        const x = (i + row / 2) * wide, y = 600 + row * 205;
        pen.moveTo(x, y);
        pen.lineTo(x + wide, y);
        pen.lineTo(x + wide / 2, y + 190);
      });
    }
  }
}

// Quarter circles, like cut pieces before they are sewn.
function pieces(pen: Pen, [, , a, b, c]: Dyes) {
  const size = 250;
  for (let i = 0; i < 12; i++) {
    const x = WIDE - size * (1 + i % 4), y = TALL - size * (1 + Math.floor(i / 4)), turn = (i * 7 + 1) % 4;
    if (i > 9 || i === 7) {
      continue;
    }
    const [cx, cy] = [x + (turn % 3 ? size : 0), y + (turn > 1 ? size : 0)];
    fill(pen, [a, b, c][i % 3]!, () => {
      pen.moveTo(cx, cy);
      const from = cx > x ? (cy > y ? Math.PI : Math.PI / 2) : cy > y ? Math.PI * 1.5 : 0;
      pen.arc(cx, cy, size, from, from + Math.PI / 2);
    });
  }
}

const DRAWINGS = [gores, clouds, sun, flags, pieces];

// The words as large as they can be in the box, in few lines.
function letters(pen: Pen, text: string, color: string, wide: number, tall: number, most: number): number {
  const words = text.split(' ');
  for (let size = most; ; size -= 4) {
    pen.font = `400 ${size}px "Dela Gothic One"`;
    pen.letterSpacing = `${-.028 * size}px`;
    const lines = [''];
    for (const word of words) {
      const longer = `${lines.at(-1)} ${word}`.trim();
      if (lines.at(-1) && pen.measureText(longer).width > wide) {
        lines.push(word);
      } else {
        lines[lines.length - 1] = longer;
      }
    }
    if ((lines.length * size * 1.04 > tall || lines.some(line => pen.measureText(line).width > wide)) && size > 40) {
      continue;
    }
    pen.fillStyle = color;
    pen.textBaseline = 'alphabetic';
    lines.forEach((line, i) => pen.fillText(line, EDGE - size * .04, 150 + size * (.80 + 1.04 * i)));
    return 150 + lines.length * size * 1.04;
  }
}

function canvas(): [HTMLCanvasElement, Pen] {
  const sail = document.createElement('canvas');
  sail.width = WIDE;
  sail.height = TALL;
  return [sail, sail.getContext('2d')!];
}

export const ready = () => document.fonts.load('100px "Dela Gothic One"');

export function poster(title: string, index: number): HTMLCanvasElement {
  const [sail, pen] = canvas(), dyes = DYES[index % DYES.length]!, calm = title.length > 34;
  fill(pen, dyes[0], () => pen.rect(0, 0, WIDE, TALL));
  DRAWINGS[index % DRAWINGS.length]!(pen, dyes);
  letters(pen, title, dyes[1], WIDE - 2 * EDGE, calm ? 430 : 400, 250);
  return sail;
}

// The number of the version, over all stripes of the balloon.
export function banner(version: string): HTMLCanvasElement {
  const [sail, pen] = canvas(), colors = [DYE.sky, DYE.sun, DYE.cream, DYE.navy, DYE.red, DYE.green, DYE.cream, DYE.orange];
  colors.forEach((color, i) => fill(pen, color, () => pen.rect(i * WIDE / 8, 0, WIDE / 8 + 1, TALL)));
  pen.font = '400 100px "Dela Gothic One"';
  pen.letterSpacing = '-3px';
  const size = Math.min(700, 100 * (WIDE - 200) / pen.measureText(version).width);
  pen.font = `400 ${size}px "Dela Gothic One"`;
  pen.letterSpacing = `${-.03 * size}px`;
  pen.textAlign = 'center';
  const y = 540 + size * .37;
  // Letters of cloth, sewn on with an edge.
  pen.lineJoin = 'round';
  pen.strokeStyle = pen.fillStyle = PALE;
  pen.lineWidth = size * .13;
  pen.strokeText(version, WIDE / 2, y);
  pen.fillStyle = INK;
  pen.fillText(version, WIDE / 2, y);
  return sail;
}

// The version as large letters inside the balloon, one for each stripe.
export function sewn(version: string): OffscreenCanvas {
  const picture = new OffscreenCanvas(1280, 1024), pen = picture.getContext('2d')!, signs = Array.from(version).slice(0, 5);
  pen.fillStyle = '#fff';
  pen.filter = 'blur(5px)';
  pen.font = '400 100px "Dela Gothic One"';
  signs.forEach((sign, i) => {
    const {actualBoundingBoxLeft: left, actualBoundingBoxRight: right, actualBoundingBoxAscent: above, actualBoundingBoxDescent: below} = pen.measureText(sign);
    const wide = sign === '.' ? 96 : 200, tall = sign === '.' ? 130 : 620, kx = wide / (left + right), ky = tall / (above + below);
    pen.setTransform(kx, 0, 0, ky, 256 * (i + .5 + (5 - signs.length) / 2) - wide / 2 + left * kx, 785 - below * ky);
    pen.fillText(sign, 0, 0);
  });
  return picture;
}
