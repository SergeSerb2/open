// "HELLO" as cut cloth: five shapes, one for each stripe, drawn here and not
// taken from a font.

const BAR = .27, FOOT = .82, TOP = 1.45, BOTTOM = 6.9;

export function letters(): OffscreenCanvas {
  const canvas = new OffscreenCanvas(1280, 1024);
  const pen = canvas.getContext('2d')!;
  // The crown end is the foot of each letter.
  pen.scale(1280 / 5, 1024 / 9);
  pen.fillStyle = '#fff';
  pen.filter = 'blur(7px)';
  const box = (at: number, x0: number, y0: number, x1: number, y1: number) => pen.fillRect(at + x0, y0, x1 - x0, y1 - y0);
  const left = .13, right = .87, middle = (TOP + BOTTOM) / 2;
  // H
  box(0, left, TOP, left + BAR, BOTTOM);
  box(0, right - BAR, TOP, right, BOTTOM);
  box(0, left, middle - FOOT / 2, right, middle + FOOT / 2);
  // E
  box(1, left, TOP, left + BAR, BOTTOM);
  for (const y of [TOP, middle - FOOT / 2, BOTTOM - FOOT]) {
    box(1, left, y, right - (y > TOP && y < 5 ? .06 : .02), y + FOOT);
  }
  // L L
  for (const at of [2, 3]) {
    box(at, left + .03, TOP, left + BAR + .03, BOTTOM);
    box(at, left + .03, BOTTOM - FOOT, right, BOTTOM);
  }
  // O
  const oval = (inset: number, drop: number) => {
    const x0 = 4 + left + inset, x1 = 4 + right - inset, y0 = TOP + drop, y1 = BOTTOM - drop, r = (x1 - x0) * .5, s = (y1 - y0) * .33;
    pen.beginPath();
    pen.moveTo(x0 + r, y0);
    pen.bezierCurveTo(x1 - r * .3, y0, x1, y0 + s * .4, x1, y0 + s);
    pen.lineTo(x1, y1 - s);
    pen.bezierCurveTo(x1, y1 - s * .4, x1 - r * .3, y1, x0 + r, y1);
    pen.bezierCurveTo(x0 + r * .3, y1, x0, y1 - s * .4, x0, y1 - s);
    pen.lineTo(x0, y0 + s);
    pen.bezierCurveTo(x0, y0 + s * .4, x0 + r * .3, y0, x0 + r, y0);
    pen.fill();
  };
  oval(0, 0);
  pen.globalCompositeOperation = 'destination-out';
  oval(BAR * .95, FOOT * 1.05);
  return canvas;
}
