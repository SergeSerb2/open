// What stands behind the setup: the live balloon, or still pictures of it. The
// setup says where the person is. The scene decides what air, light and eye do.

import {Lift, pixels} from '../lift/scene.js';
import type {Eye} from '../lift/scene.js';
import {mix, smooth} from '../lift/math.js';
import {arrival, opening} from '../lift/reel.js';
import {Sound} from '../lift/sound.js';
import {DYE} from '../lift/tokens.js';
import {cloths} from '../sidebar/cloths.js';

export interface Scene {
  // The words of a step, in the light of the room. The class "sewn" is on them
  // while the scene shows them in the place of the real text.
  say(words?: HTMLElement): void;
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
const SHADE = .74;       // how much less light is where the words are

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
  private shade = {deep: 0, across: 1, up: 1};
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
      void this.write();
    }, {signal});
    document.addEventListener('visibilitychange', () => this.sound(this.loud), {signal});
    // The graphics process can end. Its pictures are gone then.
    lift.canvas.addEventListener('webglcontextlost', () => this.fail(), {signal});
    setTimeout(() => lift.awake || document.hidden || this.fail(), READY);
    this.pose();
    lift.begin().then(() => requestAnimationFrame(now => this.frame(now)));
  }

  say(words?: HTMLElement) {
    this.words = words;
    if (this.lift.awake) {
      words?.classList.add('sewn');
      void this.write();
    }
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

  private async write() {
    const {words, lift} = this;
    if (!words) {
      this.shade.deep = 0;
      lift.say();
      return;
    }
    const far = await reach(words);
    if (words === this.words && !this.gone) {
      this.shade = {deep: SHADE, ...far};
      // The first words are already there, as the real text.
      lift.say(...inked(words), words.classList.contains('sewn'));
      words.classList.add('sewn');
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
    // The first question takes the place of the letters on the cloth.
    if (this.question >= 0) {
      this.greeting = Math.max(0, this.greeting - 2 * seconds);
    }
    const {shade} = this.lift, near = 1 - Math.exp(-seconds * 3);
    shade.deep = mix(shade.deep, this.shade.deep, near);
    shade.across = mix(shade.across, this.shade.across, near);
    shade.up = mix(shade.up, this.shade.up, near);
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
        void this.write();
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
  const EDGE = 12;  // letters can be wider than their line
  const box = words.getBoundingClientRect(), k = Math.min(devicePixelRatio, 2);
  const width = box.width + 2 * EDGE, height = box.height + 2 * EDGE;
  const picture = new OffscreenCanvas(width * k, height * k), draw = picture.getContext('2d')!;
  draw.scale(k, k);
  draw.fillStyle = 'white';
  for (const line of words.children) {
    const style = getComputedStyle(line);
    draw.font = `${style.fontWeight} ${style.fontSize} ${style.fontFamily}`;
    draw.letterSpacing = style.letterSpacing === 'normal' ? '0px' : style.letterSpacing;
    const {fontBoundingBoxAscent: above, fontBoundingBoxDescent: below} = draw.measureText('x');
    for (const {text, x, y, height} of lines(line)) {
      draw.fillText(text, x - box.x + EDGE, y - box.y + EDGE + (height + above - below) / 2);
    }
  }
  const x = (box.x - EDGE) / innerWidth * 2 - 1, y = 1 - (box.bottom + EDGE) / innerHeight * 2;
  return [picture, [x, y, width / innerWidth * 2, height / innerHeight * 2]];
}

// How far the shade goes from the lower left corner, as parts of the window. The
// far corner of the words is still in it.
async function reach(words: HTMLElement) {
  await document.fonts.load(getComputedStyle(words.firstElementChild!).font);
  const range = document.createRange(), right = Math.max(...Array.from(words.children, text => {
    range.selectNodeContents(text);
    return range.getBoundingClientRect().right;
  }));
  return {across: right / innerWidth / .64, up: (1 - words.getBoundingClientRect().top / innerHeight) / .64};
}

// The lines of a text, as the page breaks them.
function lines(place: Element) {
  const found: Array<{text: string, x: number, y: number, height: number}> = [];
  const node = place.firstChild as Text, range = document.createRange();
  for (const {0: word, index} of node.data.matchAll(/\S+\s*/g)) {
    range.setStart(node, index);
    range.setEnd(node, index + word.trimEnd().length);
    const {x, y, height} = range.getBoundingClientRect(), last = found.at(-1);
    if (last && Math.abs(last.y - y) < height / 2) {
      last.text += word;
    } else {
      found.push({text: word, x, y, height});
    }
  }
  return found;
}

// Quiet pictures for a person who wants less motion, and for a computer that
// cannot show the live scene.
export function still(place: HTMLElement): Scene {
  const show = (name: 'room'|'sky') => {
    const picture = new Image();
    picture.alt = '';
    picture.src = `welcome/${name}.jpg`;
    place.append(picture);
    void picture.decode().then(() => picture.animate([{opacity: 0}, {opacity: 1}], {duration: 150}).finished).then(() => {
      while (place.firstElementChild !== picture) {
        place.firstElementChild!.remove();
      }
    });
  };
  show('room');
  return {
    say(words?: HTMLElement) {
      void (words && reach(words).then(({across, up}) => {
        place.style.setProperty('--across', `${across * 100}%`);
        place.style.setProperty('--up', `${up * 100}%`);
      }));
    },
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
  [cloths.Dawn]: [DYE.violet, DYE.teal],
  [cloths.Flame]: [DYE.navy, DYE.sun],
  [cloths.Sun]: [DYE.red, DYE.sky],
  [cloths.Meadow]: [DYE.sun, DYE.orange],
  [cloths.Lagoon]: [DYE.navy, DYE.sun],
  [cloths.Sky]: [DYE.navy, DYE.orange],
  [cloths.Dusk]: [DYE.teal, DYE.sun],
  [cloths.Canvas]: [cloths.Meadow, DYE.red],
};

export function stripes(color: string): string[] {
  const [friend, third] = FRIENDS[color] ?? [DYE.navy, DYE.sun];
  // Pink stays away from the folds and from the way out. It is in the window
  // and on the picker, and the cloth takes its two friends.
  const pink = color === cloths.Dawn, main = pink ? friend : color, other = pink ? third : friend;
  return [main, DYE.cream, other, DYE.cream, main, third, DYE.cream, other];
}
