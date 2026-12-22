// Runs the scene behind the page: it follows the scroll, draws only while there
// is something to see, and steps back to still pictures if the computer is slow.

import {clamp} from '../../webui/lift/math.js';
import {Lift, pixels} from '../../webui/lift/scene.js';
import {FILLED, LANDED, SHAPE, flight, portrait} from './flight.js';
import {fleet} from './fleet.js';
import {hello, names, ready} from './names.js';

export interface Page {
  canvas: HTMLCanvasElement;
  sections: HTMLElement[];
  window: HTMLElement;
  rope: HTMLElement;
  pictures: string[];             // what hangs on the sail, in order
  moved(place: number): void;     // the flight is at this place now
  failed(): void;                 // show the still pictures
}

const START = 1.1;                // the film second of the first picture
const REST = 75;                  // seconds without a hand before the scene comes to rest
const SHARP = [1, .72, .5];       // steps of picture size for slower computers

// The last picture lies behind the landed window of the page, so it has round
// corners too. They are a little rounder than the window (.window in style.css).
function rounded(picture: ImageBitmap): OffscreenCanvas {
  const {width, height} = picture, canvas = new OffscreenCanvas(width, height), pen = canvas.getContext('2d')!;
  pen.roundRect(0, 0, width, height, width * .019);
  pen.clip();
  pen.drawImage(picture, 0, 0);
  return canvas;
}

export class Stage {
  readonly lift: Lift;
  place = 0;
  private goal = 0;
  private filled = START;
  private pace = 1;
  private still = false;
  private running = 0;
  private last = 0;
  private idle = 0;
  private late: number[] = [];
  private spent = 0;
  private level = 0;
  private sewn = -1;
  private cut = [hello, names].map(ready);  // cut before the flight, because it takes longer than a frame
  private view: [number, number] = [1, 1];
  private rope = 0;
  private stops: Array<[from: number, to: number]> = [];
  private dead = false;

  constructor(private page: Page) {
    this.size();
    this.lift = new Lift(page.canvas);
    page.canvas.addEventListener('webglcontextlost', () => this.fail());
  }

  async begin() {
    const {lift, page} = this;
    this.measure();
    this.apply();
    await lift.begin();
    page.canvas.classList.add('lit');
    const pictures = page.pictures.map(url => fetch(url).then(r => r.blob()).then(createImageBitmap));
    lift.world = {shape: SHAPE, others: fleet};
    await lift.complete();
    for (const [i, picture] of pictures.entries()) {
      const bitmap = await picture;
      lift.show(i === pictures.length - 1 ? rounded(bitmap) : bitmap, bitmap.width, bitmap.height, i);
      bitmap.close();
    }
    // A page that opens in the middle does not play the beginning.
    this.follow();
    if (this.goal > .2) {
      this.place = this.goal;
      this.filled = FILLED;
    }
    addEventListener('resize', () => this.resize());
    addEventListener('scroll', () => this.wake(), {passive: true});
    document.addEventListener('visibilitychange', () => this.wake());
    addEventListener('pointermove', event => this.reach(event), {passive: true});
    document.documentElement.addEventListener('pointerleave', () => lift.touch());
    this.wake();
  }

  // Someone wants no motion now. The scroll still moves the eye.
  hold(still: boolean) {
    this.still = still;
    this.wake();
  }

  wake() {
    this.idle = 0;
    if (!this.running && !document.hidden && !this.dead) {
      this.last = 0;
      this.running = requestAnimationFrame(now => this.tick(now));
    }
  }

  private size() {
    const {canvas} = this.page, box = canvas.getBoundingClientRect(), narrow = portrait([box.width, box.height]);
    const [width, height] = pixels(box.width, box.height, Math.min(devicePixelRatio, narrow ? 1.5 : 2));
    const k = SHARP[this.level]!;
    this.view = [box.width, box.height];
    this.rope = this.page.rope.getBoundingClientRect().left;
    canvas.width = Math.round(width * k);
    canvas.height = Math.round(height * k);
  }

  private resize() {
    this.size();
    this.measure();
    this.wake();
  }

  // Each section holds its words for a while. The eye rests there, and it
  // travels while the words change.
  private measure() {
    const tall = innerHeight, top = scrollY;
    this.stops = this.page.sections.map(section => {
      const box = section.getBoundingClientRect(), from = box.top + top;
      return [from, Math.max(from, from + box.height - tall)];
    });
  }

  private follow() {
    const y = scrollY, {stops} = this, end = stops.length - 1;
    let i = 0;
    while (i < end && y >= stops[i + 1]![0]) {
      i++;
    }
    const [from, to] = stops[i]!, drift = .07;
    if (i === end) {
      this.goal = LANDED;
    } else if (y <= to) {
      this.goal = Math.max(0, i + (to > from ? (y - from) / (to - from) * 2 - 1 : 0) * (i ? drift : drift / 2) + (i ? 0 : drift / 2));
    } else {
      const next = stops[i + 1]![0], low = i + drift, high = i + 1 === end ? LANDED : i + 1 - drift;
      this.goal = low + (high - low) * (y - to) / (next - to);
    }
  }

  private reach({clientX, clientY, pointerType, buttons}: PointerEvent) {
    if (pointerType === 'mouse' && !this.still) {
      this.idle = 0;
      this.lift.touch(clientX / innerWidth * 2 - 1, 1 - clientY / innerHeight * 2, buttons > 0);
      this.wake();
    }
  }

  private tick(now: number) {
    this.running = 0;
    if (document.hidden || this.dead) {
      return;
    }
    const gap = this.last ? (now - this.last) / 1000 : 1 / 60, dt = Math.min(gap, .05);
    if (this.last) {
      this.watch(gap);
    }
    this.last = now;
    this.idle += dt;
    this.follow();
    const away = this.goal - this.place, inside = this.place > .98 && this.place < 1.6;
    // The way takes the same time on a slow computer: the download is at its end.
    const real = Math.min(gap, .3), step = away * (1 - Math.exp(-real * 6.5)), most = real * (inside ? 1.15 : 4.5);
    this.place = Math.abs(away) < .0004 ? this.goal : this.place + clamp(step, -most, most);
    const resting = this.still || this.idle > (this.place > LANDED - .01 ? 5 : REST);
    this.pace += ((resting ? 0 : 1) - this.pace) * (1 - Math.exp(-dt * 2.5));
    this.filled = Math.min(FILLED, this.filled + dt * (this.place > .04 ? 3 : 1) * (this.still ? 4 : 1));
    this.apply();
    this.lift.frame(this.still && this.filled < FILLED ? dt : dt * this.pace);
    this.page.moved(this.place);
    if (!resting || this.pace > .004 || this.place !== this.goal || this.filled < FILLED) {
      this.running = requestAnimationFrame(next => this.tick(next));
    }
  }

  private apply() {
    const {lift, page, place, filled} = this;
    const sewn = place < .51 ? 0 : 1;
    if (sewn !== this.sewn) {
      this.sewn = sewn;
      lift.sew(this.cut[sewn]!);
    }
    const {weather, eye} = flight({
      place, filled, time: lift.time, size: this.view, rope: this.rope, window: () => page.window.getBoundingClientRect()});
    Object.assign(lift.weather, weather);
    lift.eye = eye;
  }

  // Late pictures in a row make the picture smaller. If that does not help, the
  // page is better with stills.
  private watch(gap: number) {
    this.late.push(gap);
    this.spent += gap;
    if (this.late.length < 50 && (this.spent < 3 || this.late.length < 8)) {
      return;
    }
    const {late} = this, middle = late.sort((a, b) => a - b)[late.length >> 1]!;
    this.late = [];
    this.spent = 0;
    // A computer without a graphics chip: fewer pixels do not help enough.
    if (middle > .07) {
      this.fail();
      return;
    }
    if (middle < .021) {
      return;
    }
    if (++this.level < SHARP.length) {
      this.size();
    } else if (middle > .04) {
      this.fail();
    } else {
      this.level = SHARP.length - 1;
    }
  }

  private fail() {
    if (!this.dead) {
      this.dead = true;
      this.page.failed();
    }
  }
}

