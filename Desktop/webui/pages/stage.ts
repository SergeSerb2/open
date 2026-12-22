// Runs the balloon behind "What is new". It draws only while the tab is seen
// and something moves, and it stops for good when the computer is too slow.

import {FLEET} from '../lift/fleet.js';
import {clamp} from '../lift/math.js';
import type {Size} from '../lift/route.js';
import {Lift, pixels} from '../lift/scene.js';
import {Speed} from '../lift/speed.js';
import {EVENING} from '../lift/tokens.js';

import {BEGIN, FILM, flight} from './flight.js';

export interface Show {
  pictures: HTMLCanvasElement[];      // for the sail, in the order of the stops
  greeting: OffscreenCanvas;          // for the cloth inside
  night: boolean;
  goal(): number;                     // where the person has scrolled to
  covered(): boolean;                 // nothing of the scene is in the window
  failed(): void;
}

const PATIENCE = 5000;  // milliseconds until the first live picture must be there
const REST = 60;        // seconds without a hand before the scene comes to rest
const PACE = .5;        // stops in a second
const HEIGHT = 10 / 16;

export class Stage {
  private lift: Lift;
  private speed = new Speed();
  private view: Size = [1, 1];
  private place = 0;
  private film = BEGIN;
  private last = 0;
  private idle = 0;
  private pace = 1;
  private running = 0;
  private push = 0;
  private gone = false;
  private off = new AbortController();

  // Throws if this computer has no WebGL2.
  constructor(private canvas: HTMLCanvasElement, private show: Show) {
    this.size();
    this.lift = new Lift(canvas);
    canvas.addEventListener('webglcontextlost', () => this.fail());
  }

  async begin() {
    const {lift, show, off: {signal}} = this;
    lift.sew(show.greeting);
    if (show.night) {
      lift.dye(EVENING);
    }
    this.pose();
    setTimeout(() => this.canvas.classList.contains('lit') || document.hidden || this.fail(), PATIENCE);
    await lift.begin();
    if (this.gone) {
      return;
    }
    this.canvas.classList.add('lit');
    lift.world = {shape: HEIGHT, others: FLEET};
    await lift.complete();
    if (this.gone) {
      return;
    }
    show.pictures.forEach((picture, i) => lift.show(picture, picture.width, picture.height, i));
    addEventListener('resize', () => {
      this.size();
      this.wake();
    }, {signal});
    addEventListener('scroll', () => this.wake(), {passive: true, signal});
    document.addEventListener('visibilitychange', () => this.wake(), {signal});
    addEventListener('pointermove', event => {
      if (event.pointerType === 'mouse') {
        lift.touch(event.clientX / innerWidth * 2 - 1, 1 - event.clientY / innerHeight * 2, event.buttons > 0);
        this.wake();
      }
    }, {passive: true, signal});
    document.documentElement.addEventListener('pointerleave', () => lift.touch(), {signal});
    this.wake();
  }

  // The person fires the burner.
  fire() {
    this.push = 1;
    this.wake();
  }

  private wake() {
    this.idle = 0;
    if (!this.running && !this.gone && !document.hidden && !this.show.covered()) {
      this.last = 0;
      this.running = requestAnimationFrame(now => this.tick(now));
    }
  }

  private size() {
    const {canvas} = this, box = canvas.getBoundingClientRect(), [width, height] = pixels(box.width, box.height, Math.min(devicePixelRatio, 2)), k = this.speed.sharp;
    this.view = [box.width, box.height];
    canvas.width = Math.round(width * k);
    canvas.height = Math.round(height * k);
  }

  private tick(now: number) {
    this.running = 0;
    if (this.gone || document.hidden || this.show.covered()) {
      return;
    }
    const gap = this.last ? (now - this.last) / 1000 : 1 / 60, dt = Math.min(gap, .05);
    const verdict = this.last ? this.speed.watch(gap) : 'go on';
    if (verdict === 'stop') {
      this.fail();
      return;
    }
    if (verdict === 'smaller') {
      this.size();
    }
    this.last = now;
    this.idle += dt;
    // Someone who scrolls does not wait for the film.
    const goal = this.show.goal(), away = this.film < FILM ? 0 : goal - this.place, real = Math.min(gap, .3);
    this.film = Math.min(FILM, this.film + dt * (goal > .04 ? 3.5 : 1.15));
    const step = away * (1 - Math.exp(-real * 5)), most = real * PACE * Math.max(1, Math.abs(away));
    this.place = Math.abs(away) < .0004 ? this.place + away : this.place + clamp(step, -most, most);
    this.push *= Math.exp(-dt * 1.4);
    this.pace += ((this.idle > REST ? 0 : 1) - this.pace) * (1 - Math.exp(-dt * 2.5));
    this.pose();
    this.lift.frame(dt * this.pace);
    if (this.pace > .004 || away || this.film < FILM) {
      this.running = requestAnimationFrame(next => this.tick(next));
    }
  }

  private pose() {
    const {lift, show, place, film} = this;
    const {weather, eye} = flight({place, film, stops: show.pictures.length - 1, time: lift.time, size: this.view, night: show.night});
    Object.assign(lift.weather, weather);
    lift.weather.flame = Math.max(lift.weather.flame, this.push > .02 ? this.push : 0);
    lift.eye = eye;
  }

  close() {
    if (!this.gone) {
      this.gone = true;
      this.off.abort();
      this.lift.dispose();
      this.canvas.remove();
    }
  }

  private fail() {
    if (!this.gone) {
      this.close();
      this.show.failed();
    }
  }
}
