// The words of the film, drawn for one moment. They come up line by line out of
// a straight edge, like a sail that is pulled up, and go as calmly.

import {clamp} from '../../webui/lift/math.js';
import type {Title} from '../timeline.js';
import type {Moment} from './moment.js';

const INK = {dark: '#241c12', light: '#fff3dc'};
const settle = (t: number) => 1 - (1 - clamp(t)) ** 4;

export class Words {
  readonly canvas: OffscreenCanvas;
  private pen: OffscreenCanvasRenderingContext2D;
  constructor(private width: number, private height: number, private titles: Title[]) {
    this.canvas = new OffscreenCanvas(width, height);
    this.pen = this.canvas.getContext('2d')!;
  }

  // The words behind the balloons, or false if there are none now.
  title(m: Moment): boolean {
    const shape = this.width > this.height ? 'wide' : 'tall', {pen, width, height} = this;
    const now = this.titles.filter(t => m.film > t.from && m.film < t.to);
    if (!now.length) {
      return false;
    }
    pen.clearRect(0, 0, width, height);
    for (const {from, to, lines, small, ink, note, ...place} of now) {
      const little = note ? height * (shape === 'wide' ? .030 : .0165) : 0;
      const {x, y, size} = place[shape], px = size * height, gone = clamp((m.film - to + .16) / .16);
      pen.fillStyle = INK[place[shape].ink ?? ink];
      [...lines.map(line => ({line, font: `400 ${px}px "Dela Gothic One"`, high: px * 1.03, space: -.03 * px, down: .16})),
        ...(small ?? []).map(line => ({line, font: `500 ${little || Math.max(px * .30, height * (shape === 'wide' ? .038 : .024))}px "Instrument Sans"`, high: (little || Math.max(px * .30, height * (shape === 'wide' ? .038 : .024))) * 1.75, space: 0, down: .3}))]
          .reduce((base, {line, font, high, space, down}, i) => {
            const top = i ? base + high : base, up = settle((m.film - from - i * .07) / .32);
            pen.save();
            pen.beginPath();
            pen.rect(0, top - high * .98, width, high * (1.0 + down));
            pen.clip();
            pen.globalAlpha = clamp(up * 1.6) * (1 - gone);
            pen.font = font;
            pen.letterSpacing = `${space}px`;
            pen.fillText(line, x * width, top + (1 - up) * high * 1.05 - gone * high * .12);
            pen.restore();
            return top;
          }, y * height);
    }
    return true;
  }

  // The name next to the icon.
  name(m: Moment, x: number, y: number, size: number, stacked: boolean): boolean {
    if (m.word <= 0) {
      return false;
    }
    const {pen, width, height} = this, px = size * height, up = settle(m.word);
    pen.clearRect(0, 0, width, height);
    pen.fillStyle = INK.dark;
    pen.textAlign = stacked ? 'center' : 'left';
    pen.save();
    pen.beginPath();
    pen.rect(0, y * height - px, width, px * 1.3);
    pen.clip();
    pen.globalAlpha = clamp(up * 1.6);
    pen.font = `400 ${px}px "Dela Gothic One"`;
    pen.letterSpacing = `${-.03 * px}px`;
    pen.fillText('Open', x * width, y * height + (1 - up) * px);
    pen.restore();
    pen.globalAlpha = settle(m.invite) * .82;
    pen.font = `500 ${px * .25}px "Instrument Sans"`;
    pen.letterSpacing = '0px';
    pen.fillText('Climb in.', x * width + (stacked ? 0 : px * .05), y * height + px * .46);
    pen.globalAlpha = 1;
    pen.textAlign = 'left';
    return true;
  }
}
