// The cloth letters of the page. The five stripes
// with letters are 9 metres long here, and the crown is at the foot.

import {letters} from '../../webui/lift/letters.js';

const NAMES = ['HOME', 'WORK', 'TRIP', 'MUSIC', 'GARDEN'];
const LONG = 9, BROAD = 2.75;   // metres of one stripe in the picture

// HELLO is the greeting of the onboarding. Seen from the text of this page the
// foot of its O looks square, like a D, so the page cuts another O.
export function hello(): OffscreenCanvas {
  const canvas = letters(), pen = canvas.getContext('2d')!;
  pen.resetTransform();
  pen.globalCompositeOperation = 'source-over';
  pen.clearRect(1024, 0, 256, 1024);
  pen.setTransform(256, 0, 0, 1024 / LONG, 1024 + 128, 0);
  // The page looks along the cloth, so its metres get shorter toward the crown.
  // This is how far metre 1, 2, 3 ... 8 of the stripe is from metre 1 on the
  // screen. "along" goes back from the screen to the cloth.
  const SEEN = [0, 84, 154, 208, 251, 286, 325, 361];
  const along = (far: number) => {
    const at = far * 361, i = Math.min(6, SEEN.findLastIndex(seen => seen <= at));
    return 1 + i + (at - SEEN[i]!) / (SEEN[i + 1]! - SEEN[i]!);
  };
  const oval = (wide: number, from: number, to: number) => {
    pen.beginPath();
    for (let turn = 0; turn < 2 * Math.PI; turn += .05) {
      pen.lineTo(Math.sin(turn) * wide, along(from + (to - from) * (.5 - Math.cos(turn) / 2)));
    }
    pen.fill();
  };
  oval(.4, .03, .97);
  pen.globalCompositeOperation = 'destination-out';
  oval(.15, .27, .73);
  return canvas;
}

// The names of Spaces, one along each stripe.
export function names(): OffscreenCanvas {
  const canvas = new OffscreenCanvas(1280, 1024), pen = canvas.getContext('2d')!;
  pen.fillStyle = '#fff';
  pen.filter = 'blur(5px)';
  pen.textAlign = 'center';
  pen.textBaseline = 'middle';
  pen.font = '400 100px "Dela Gothic One"';
  NAMES.forEach((name, i) => {
    pen.setTransform(1280 / 5 / BROAD, 0, 0, 1024 / LONG, 1280 / 5 * (i + .5), 1024 * .47);
    // Every name reads from left to right, so the right half runs the other way.
    pen.rotate(i < 2.5 ? Math.PI / 2 : -Math.PI / 2);
    const size = pen.measureText(name), k = Math.min(1.75 / 100 * 1.25, 7.6 / size.width);
    pen.scale(k * 1.05, k);
    pen.fillText(name, 0, 4);
  });
  return canvas;
}

// The letters in main memory, so that the scene can take them at once.
export function ready(letters: () => OffscreenCanvas): OffscreenCanvas {
  const canvas = new OffscreenCanvas(1280, 1024), pen = canvas.getContext('2d', {willReadFrequently: true})!;
  pen.drawImage(letters(), 0, 0);
  pen.getImageData(0, 0, 1, 1);
  return canvas;
}
