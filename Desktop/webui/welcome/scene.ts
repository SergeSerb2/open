// What stands behind the setup: the live balloon, or still pictures of it. The
// setup says where the person is. The scene decides what air, light and eye do.

import {Lift, pixels} from '../lift/scene.js';
import type {Eye} from '../lift/scene.js';
import {mix, smooth} from '../lift/math.js';
import {arrival, opening} from '../lift/reel.js';
import {Sound} from '../lift/sound.js';

export interface Scene {
  // The words of a step, in the place of the real text. False means that the
  // real text has to show itself.
  say(words?: HTMLElement): boolean;
  // The person is at this question, from 0. The room opens without delay, the
  // greeting goes, and each question is one step nearer to the crown.
  go(question: number): void;
  dye(colors: readonly string[]): void;
  answer(how: Answer): void;
  sound(on: boolean): void;
  // Lifts off and ends as the browser window. The picture of the window can
  // come during the flight.
  land(picture: Promise<HTMLImageElement|undefined>): Promise<void>;
  close(): void;
}

// What the balloon does when the person decides something: air blows in, the
// burner breathes, or the floor moves because a weight is gone.
export type Answer = 'air'|'fire'|'weight';

const FIRST = .9;        // the film second of the first picture
const OPEN = 10.6;       // here the room is full
const ARRIVAL = 15.2;    // seconds from the burner to the window
const READY = 4000;      // milliseconds until the balloon must be there
const TRIAL = 1500;      // then it has this time to show
const SMOOTH = 38;       // this many pictures
const STRIDE = .55;      // metres from one question to the next
const FACE = .45;        // tangent of half the angle that sees the window

// Null means that this computer cannot show the live scene.
export function live(place: HTMLElement, giveUp: () => void): Scene|null {
  const canvas = document.createElement('canvas');
  fit(canvas);
  let lift: Lift;
  try {
    lift = new Lift(canvas);
  } catch {
    return null;
  }
  place.append(canvas);
  return new Live(lift, giveUp);
}

function fit(canvas: HTMLCanvasElement) {
  [canvas.width, canvas.height] = pixels(innerWidth, innerHeight, devicePixelRatio);
}

class Live implements Scene {
  private at = FIRST;
  private pace = 1;
  private question = -1;
  private walked = 0;    // metres from the place where the person stood first
  private greeting = 1;
  private last = 0;
  private pictures = 0;
  private trial = 0;     // milliseconds that the pictures count
  private worked = 0;    // when the last piece of work was done
  private busy = 0;      // when the person last touched something
  private air = 0;
  private fire = 0;
  private floor = {at: 0, speed: 0};
  private hand: [number, number, boolean]|undefined;
  private noise: Sound|undefined;
  private loud = true;
  private gone = false;
  private words: HTMLElement|undefined;
  private flight: {at: number, over: () => void}|undefined;
  private off = new AbortController();

  constructor(private lift: Lift, private giveUp: () => void) {
    const {signal} = this.off;
    addEventListener('pointermove', event => this.touch(event), {signal});
    addEventListener('pointerdown', event => this.touch(event), {signal});
    addEventListener('pointerup', event => this.touch(event), {signal});
    document.documentElement.addEventListener('pointerleave', () => {
      this.hand = undefined;
      lift.touch();
    }, {signal});
    addEventListener('keydown', () => this.busy = performance.now(), {signal});
    addEventListener('resize', () => {
      fit(lift.canvas);
      this.write();
    }, {signal});
    document.addEventListener('visibilitychange', () => this.sound(this.loud), {signal});
    // The graphics process can end. Its pictures are gone then.
    lift.canvas.addEventListener('webglcontextlost', () => this.fail(), {signal});
    setTimeout(() => lift.awake || document.hidden || this.fail(), READY);
    this.pose();
    lift.begin().then(() => requestAnimationFrame(now => this.frame(now)));
  }

  say(words?: HTMLElement): boolean {
    this.words = words;
    if (this.lift.awake) {
      this.write();
    }
    return true;
  }

  go(question: number) {
    this.question = question;
    this.busy = performance.now();
  }

  dye(colors: readonly string[]) {
    this.lift.dye(colors);
    this.busy = performance.now();
  }

  answer(how: Answer) {
    if (how === 'air') {
      this.air = 1;
    } else if (how === 'fire') {
      this.fire = 1;
    } else {
      this.floor.speed = .5;
    }
  }

  sound(on: boolean) {
    this.loud = on;
    if (on && !this.noise) {
      this.noise = new Sound(new AudioContext());
    }
    const context = this.noise?.context as AudioContext|undefined;
    if (on && !document.hidden) {
      void context!.resume();
    } else if (document.hidden) {
      void context?.suspend();
    }
    this.noise?.play(on);
  }

  async land(picture: Promise<HTMLImageElement|undefined>) {
    this.say();
    // The burner starts at once. What is still missing is built under the flame.
    this.fire = 1;
    while (!this.gone && this.lift.work()) {
      await new Promise(requestAnimationFrame);
    }
    if (this.gone) {
      return;
    }
    void picture.then(image => {
      if (image && !this.gone) {
        this.lift.show(image, image.naturalWidth, image.naturalHeight);
      }
    });
    await new Promise<void>(over => this.flight = {at: 0, over});
  }

  close() {
    if (this.gone) {
      return;
    }
    this.gone = true;
    this.off.abort();
    void this.noise?.dispose();
    this.lift.dispose();
    this.lift.canvas.remove();
    this.flight?.over();
  }

  private write() {
    if (this.words) {
      this.lift.say(...inked(this.words));
    } else {
      this.lift.say();
    }
  }

  private touch(event: PointerEvent) {
    // A hand on a control is not on the cloth.
    if (event.target instanceof Element && event.target.closest('.card, .tags')) {
      this.hand = undefined;
      this.lift.touch();
      return;
    }
    this.busy = performance.now();
    this.hand = [event.clientX / innerWidth * 2 - 1, 1 - event.clientY / innerHeight * 2, event.buttons > 0];
  }

  private frame(now: number) {
    if (this.gone) {
      return;
    }
    requestAnimationFrame(next => this.frame(next));
    const gap = this.last ? now - this.last : 0, seconds = Math.min(gap / 1000, .05);
    this.last = now;
    this.pace = mix(this.pace, this.question >= 0 && this.at < OPEN - 1 ? 2.4 : 1, 1 - Math.exp(-seconds * 4));
    if (this.flight) {
      this.flight.at += seconds;
      if (this.flight.at > ARRIVAL) {
        this.flight.over();
      }
    } else {
      this.at += seconds * this.pace;
    }
    this.air *= Math.exp(-seconds * 1.6);
    this.fire *= Math.exp(-seconds * 2.6);
    this.floor.speed += (-18 * this.floor.at - 2.6 * this.floor.speed) * seconds;
    this.floor.at += this.floor.speed * seconds;
    this.walked = mix(this.walked, this.flight ? 0 : STRIDE * Math.max(0, this.question), 1 - Math.exp(-seconds * (this.flight ? 4 : 1.7)));
    if (this.question >= 0 && this.at > OPEN - 1) {
      this.greeting = Math.max(0, this.greeting - seconds);
    }
    this.work(now);
    this.pose();
    if (this.hand) {
      this.lift.touch(...this.hand);
    }
    this.noise?.follow(this.lift.weather, this.at, this.hand ? 1 : 0);
    this.lift.frame(seconds);
    this.watch(gap);
  }

  // Inside, the rest is needed at once. The world outside is built while the
  // person reads: one piece at a time, and only when nothing moves much.
  private work(now: number) {
    const {lift} = this;
    if (!lift.awake) {
      lift.work();
      if (lift.awake) {
        this.write();
      }
    } else if (!this.flight && this.at > OPEN && now - this.worked > 350 && now - this.busy > 900) {
      this.worked = now;
      lift.work();
    }
  }

  // A computer that is too slow for the scene gets the still pictures.
  private watch(gap: number) {
    if (this.lift.awake && this.trial < TRIAL) {
      // A hidden page has long gaps too.
      this.trial += Math.min(gap, 250);
      this.pictures++;
      if (this.trial >= TRIAL && this.pictures < SMOOTH) {
        this.fail();
      }
    }
  }

  private fail() {
    if (!this.gone) {
      this.close();
      this.giveUp();
    }
  }

  private pose() {
    const {lift, flight} = this, {width, height} = lift.canvas;
    const square: Eye = {at: [0, -11.2 * height / width / 2 / FACE, 0], look: [0, 0, 0], up: [0, 0, 1], tall: FACE};
    const {weather, eye} = flight ? arrival(flight.at, square) : opening(Math.min(this.at, 14));
    Object.assign(lift.weather, {outside: false, lean: 0, calm: 0}, weather);
    Object.assign(lift.eye, eye);
    lift.weather.sewn *= smooth(0, 1, this.greeting);
    lift.eye.at = [eye.at[0], eye.at[1] + this.walked, eye.at[2] + this.floor.at];
    if (!flight) {
      lift.weather.fan = Math.min(1, lift.weather.fan + .5 * this.air);
      lift.weather.flame = .45 * this.fire;
    }
  }
}

// The same words at the same place as in the page, as a picture for the scene.
function inked(words: HTMLElement): [OffscreenCanvas, number[]] {
  const EDGE = 70;  // room for the shade around the words
  const box = words.getBoundingClientRect(), k = Math.min(devicePixelRatio, 2);
  const width = box.width + 2 * EDGE, height = box.height + 2 * EDGE;
  const picture = new OffscreenCanvas(width * k, height * k), draw = picture.getContext('2d')!;
  draw.scale(k, k);
  draw.fillStyle = 'white';
  for (const line of words.children) {
    const style = getComputedStyle(line), at = line.getBoundingClientRect();
    draw.font = `${style.fontWeight} ${style.fontSize} ${style.fontFamily}`;
    draw.letterSpacing = style.letterSpacing === 'normal' ? '0px' : style.letterSpacing;
    const {fontBoundingBoxAscent: above, fontBoundingBoxDescent: below} = draw.measureText('x');
    draw.fillText(line.textContent ?? '', at.x - box.x + EDGE, at.y - box.y + EDGE + (at.height + above - below) / 2);
  }
  const x = (box.x - EDGE) / innerWidth * 2 - 1, y = 1 - (box.bottom + EDGE) / innerHeight * 2;
  return [picture, [x, y, width / innerWidth * 2, height / innerHeight * 2]];
}

// Quiet pictures for a person who wants less motion, and for a computer that
// cannot show the live scene.
export function still(place: HTMLElement): Scene {
  const show = (name: 'room'|'sky') => {
    const picture = new Image();
    picture.alt = '';
    picture.src = `welcome/${name}.webp`;
    place.append(picture);
    void picture.decode().then(() => picture.animate([{opacity: 0}, {opacity: 1}], {duration: 150}).finished).then(() => {
      while (place.firstElementChild !== picture) {
        place.firstElementChild!.remove();
      }
    });
  };
  show('room');
  return {
    say: () => false,
    go: () => {},
    dye: () => {},
    answer: () => {},
    sound: () => {},
    land: async () => {
      show('sky');
      await new Promise(resolve => setTimeout(resolve, 900));
    },
    close: () => {},
  };
}

// The stripes for the color of the first Space. The color itself comes back
// each few stripes, with cream and one friend of it in between.
const FRIENDS: Record<string, [string, string]> = {
  '#ec6a9c': ['#5a48b8', '#0f8f8c'],
  '#ff5e0a': ['#2a4aa0', '#ffb52b'],
  '#f9b939': ['#e23b2e', '#1488c9'],
  '#2b7d44': ['#ffb52b', '#ff6a1f'],
  '#10d6c6': ['#2a4aa0', '#ffb52b'],
  '#5ca4e0': ['#2a4aa0', '#ff6a1f'],
  '#6941ea': ['#0f8f8c', '#ffb52b'],
  '#ccbb86': ['#2b7d44', '#e23b2e'],
};
const CREAM = '#fff3dc';

export function stripes(color: string): string[] {
  const [friend, third] = FRIENDS[color] ?? ['#2a4aa0', '#ffb52b'];
  // Pink stays away from the folds and from the way out. It is in the window
  // and on the picker, and the cloth takes its two friends.
  const main = color === '#ec6a9c' ? friend : color, other = color === '#ec6a9c' ? third : friend;
  return [main, CREAM, other, CREAM, main, third, CREAM, other];
}
