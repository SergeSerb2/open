// The world outside for the film: low sun, a crew that comes out of the clouds,
// the sail that falls open, and the small cloths that come to it.

import {Cloth, surface} from '../../webui/lift/cloth.js';
import {FLEET, FLEET_COLUMNS, FLEET_ROWS, leaning, ropes} from '../../webui/lift/fleet.js';
import {FULL} from '../../webui/lift/gl.js';
import type {Device, Grid, Program, Target, Uniforms} from '../../webui/lift/gl.js';
import {add, blend, cross, mix, scale, smooth, sub, unit} from '../../webui/lift/math.js';
import type {Vec} from '../../webui/lift/math.js';
import {EYELETS, HEM, HULL, HULL_VERTEX, LINES, RING, SAIL_COLUMNS, SAIL_ROWS, WIDE, sail} from '../../webui/lift/outside.js';
import type {Eye} from '../../webui/lift/scene.js';
import {CLOUD_HEIGHT, CLOUD_LIGHT} from '../../webui/lift/sky.js';
import {BRASS, CORD, LINE as LINE_COLOR} from '../../webui/lift/tokens.js';
import * as own from './cloths.js';
import {HELPER, HUES, crew, poses} from './crew.js';
import {FLAME, FLAME_VERTEX} from './flame.js';
import type {Moment} from './moment.js';

export const TALL = WIDE * 10 / 16;
const SAIL_CELLS: [number, number] = [168, 144], BRASSES = 41, BATCH = FLEET.length, SPEED = 3.4;

export interface Picture {texture: WebGLTexture, width: number, height: number}

// A part of the window, 1280 x 800, as a place on the sail in metres.
export const onSail = (x: number, y: number, width: number, height: number) => ({
  at: [((x + width / 2) / 1280 - .5) * WIDE, 0, (.5 - (y + height / 2) / 800) * TALL] as Vec, span: [width / 1280 * WIDE, height / 800 * TALL] as [number, number]});
export const SIDEBAR = 230;
const PANE = onSail(755, 8, 517, 784), PEEK = onSail(344.6, 30, 812.8, 740), STRIP = onSail(0, 0, SIDEBAR, 800);

interface Banner {picture: Picture, at: Vec, span: [number, number], turn?: number, tip?: number, wave: number, there?: number, sew?: number, glow?: number}

function spread(eye: Eye, wide: number): number[] {
  const f = unit(sub(eye.look, eye.at)), r = unit(cross(f, eye.up)), u = cross(r, f);
  return [...scale(r, eye.tall * wide), 0, ...scale(u, eye.tall), 0, ...f, 0, 0, 0, 0, 1];
}
export const sunward = (high: number) => unit([.72, -.55, Math.hypot(.72, .55) * Math.tan(high)]);

export class Outdoors {
  readonly sail: Cloth;
  private p: Record<'height'|'light'|'sky'|'backdrop'|'hull'|'cap'|'crew'|'line'|'fire'|'sheet'|'banner'|'words', Program>;
  private hull: Grid;
  private cap: Grid;
  private balloon: Grid;
  private lines: Grid;
  private sheet: Grid;
  private cloth: Grid;
  private quad: Grid;
  private heights: Target;
  private clouds: Target;
  private backdrop: Target|undefined;
  private high = -1;

  constructor(private device: Device, private pictures: Map<string, Picture>, private share: {rest: WebGLTexture, creases: WebGLTexture, letters: WebGLTexture}, private small: number) {
    const {gl} = device, weave = sail(TALL);
    this.sail = new Cloth(device, 'sail', weave);
    this.sail.wake();
    this.p = {
      height: device.program('cloud height', FULL, CLOUD_HEIGHT), light: device.program('cloud light', FULL, CLOUD_LIGHT),
      sky: device.program('sky', FULL, own.SKY_SMALL), backdrop: device.program('backdrop', FULL.replace('0., 1.)', '1., 1.)'), own.SKY_LARGE),
      hull: device.program('hull', HULL_VERTEX, own.HULL_SKIN), cap: device.program('cap', own.CAP_VERTEX, own.HULL_SKIN),
      crew: device.program('crew', own.CREW_VERTEX, own.CREW_SKIN), line: device.program('line', own.ROPE_VERTEX, own.ROPE),
      fire: device.program('flame', FLAME_VERTEX, FLAME), sheet: device.program('sheet', own.sheetVertex(surface(weave)), own.SHEET),
      banner: device.program('banner', own.BANNER_VERTEX, own.BANNER), words: device.program('sky words', own.WORDS_VERTEX, own.WORDS)};
    this.hull = device.grid(192, HEM + 96);
    this.cap = device.grid(96, 10);
    this.balloon = device.grid(FLEET_COLUMNS, FLEET_ROWS);
    this.lines = device.grid(8, 1);
    this.sheet = device.grid(...SAIL_CELLS);
    this.cloth = device.grid(48, 32);
    this.quad = device.grid(1, 1);
    this.heights = device.target(1024, 1024, gl.R16F, gl.LINEAR_MIPMAP_LINEAR, gl.REPEAT);
    this.clouds = device.target(1024, 1024, gl.RGBA8, gl.LINEAR_MIPMAP_LINEAR, gl.REPEAT);
  }

  prepare() {
    this.device.into(this.heights);
    this.p.height.use({});
    this.device.fill();
    this.device.mips(this.heights.texture);
  }

  // The sail hangs flat at its lines when the film starts to look at it.
  step(m: Moment) {
    this.sail.step({uEye: m.eye.at, uRay: [0, 1, 0], uStroke: [0, 0, 0], uPress: 0, uTime: m.time, uWind: m.wind, uCalm: m.calm, uTall: TALL}, 5);
  }

  draw(m: Moment, screen: () => void, camera: (eye: Eye) => Uniforms, size: [number, number], words: WebGLTexture|undefined) {
    const {device, device: {gl}, p, pictures} = this, sun = sunward(m.high);
    // The own balloon stays where it is, and the world moves down, when it jumps.
    const eye: Eye = {...m.eye, at: sub(m.eye.at, [0, 0, m.rise]), look: sub(m.eye.look, [0, 0, m.rise])};
    gl.disable(gl.BLEND);
    gl.disable(gl.DEPTH_TEST);
    // For each height of the sun: a limit here would make a frame depend on the ones before it.
    if (m.high !== this.high) {
      this.high = m.high;
      device.into(this.clouds);
      p.light.use({uHeights: this.heights.texture, uSun: sun});
      device.fill();
      device.mips(this.clouds.texture);
    }
    const wide = size[0] / size[1], rays = spread(eye, wide), drift = m.time * SPEED;
    this.backdrop = device.smaller(this.backdrop, size[0] / this.small, size[1] / this.small);
    device.into(this.backdrop);
    p.sky.use({uClouds: this.clouds.texture, uSunward: sun, uDrift: drift, uEye: eye.at, uNight: m.night, uEarly: m.early, uRays: rays});
    device.fill();

    screen();
    gl.clearColor(0, 0, 0, 1);
    gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
    gl.enable(gl.DEPTH_TEST);
    const lean = [Math.cos(m.lean), Math.sin(m.lean)];
    const common: Uniforms = {
      ...camera(eye), uDyes: m.next.flat(), uNext: m.next.flat(), uTurn: 60, uLetters: this.share.letters, uSewn: 0, uRest: this.share.rest, uCreases: this.share.creases,
      uTwist: m.twist, uVeil: [1, 1, 1, 0], uSunward: sun, uDaylight: blend(blend([1.32, 1.08, .79], [1.55, .82, .40], m.early), [.10, .12, .25], m.night), uNight: m.night, uEarly: m.early,
      uExposure: 1, uTime: m.time, uFlame: scale([1, .46, .12], m.flame * 3.4 + .25), uHull: HULL, uKnot: RING, uLean: lean, uCord: CORD, uClouds: this.clouds.texture, uDrift: drift,
      uVent: 1 - smooth(7.15, 7.6, m.bar)};

    const {now, next, print} = m.page, first = pictures.get(now)!, second = pictures.get(next)!, banners = this.banners(m), front = banners.find(b => b.picture !== pictures.get('strip') && b.at[0] < 9);
    if (m.bar > OUT_OF_SIGHT) {
      p.sheet.use({
        ...common, uCloth: this.sail.texture, uRest: this.sail.rest, uPage: first.texture, uNextPage: second.texture, uPrint: print, uCalm: m.calm, uSpan: [WIDE, TALL],
        uCells: [(SAIL_COLUMNS - 1) / SAIL_CELLS[0], (SAIL_ROWS - 1) / SAIL_CELLS[1]], uRolled: m.rolled, uTallness: TALL, uDim: m.dim, uPageFrom: SIDEBAR / 1280,
        uShade: front ? [front.at[0] - .35 * -front.at[1], front.at[2] - .45 * -front.at[1], front.span[0] / 2, front.span[1] / 2] : [0, 0, 0, 0],
        uDeep: front ? [.42 * (front.there ?? 1) * Math.exp(front.at[1] * .30), .12 + .30 * -front.at[1]] : [0, 1]});
      device.draw(this.sheet);
    }
    p.hull.use({...common, uCells: [192, 96]});
    device.draw(this.hull);
    p.cap.use(common);
    device.draw(this.cap);

    const all = poses(m), lines: Array<[Vec, Vec, number, number]> = [];
    for (let from = 0; from < crew.length; from += BATCH) {
      const some = all.slice(from, from + BATCH), pad = <T>(list: T[], empty: T) => [...list, ...Array<T>(BATCH - list.length).fill(empty)];
      p.crew.use({...common, uFleet: pad(some.map(b => [...b.at, b.turn]), [0, 0, -999, 0]).flat(), uLeans: pad(some.map(b => [Math.cos(b.lean), Math.sin(b.lean), b.own, 0]), [1, 0, 0, 0]).flat(),
        uHues: pad(HUES.slice(from, from + BATCH), Array<number>(9).fill(0)).flat()});
      device.draw(this.balloon, some.length);
    }
    all.forEach(b => b.at[2] > -110 && Math.hypot(...sub(b.at, eye.at)) < 260 && ropes(b).forEach(([a, c]) => lines.push([a, c, .13, 0])));

    gl.depthFunc(gl.LEQUAL);
    p.backdrop.use({...common, uBackdrop: this.backdrop.texture, uBlind: m.blind, uRays: rays});
    device.fill();
    if (words) {
      gl.enable(gl.BLEND);
      gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
      p.words.use({uWords: words});
      device.fill();
    }
    gl.depthFunc(gl.LESS);

    this.rigging(m, lines);
    gl.enable(gl.BLEND);
    gl.blendFunc(gl.SRC_ALPHA, gl.ONE_MINUS_SRC_ALPHA);
    for (const banner of banners) {
      if (banner.at[0] > 9 || banner.picture === pictures.get('crew')) {
        const by = all[1]!, basket = banner.picture === pictures.get('crew') ? add(banner.at, [9, 5, 14]) : add(by.at, leaning([0, 0, -4.4], by.lean));
        const loose = banner.picture === pictures.get('crew') ? m.dock : 0;
        if (loose < .999) {
          for (const s of [-1, 1]) {
            lines.push([add(banner.at, [s * banner.span[0] * .47, 0, banner.span[1] * .49]), add(basket, [s * .9, 0, 0]), .035, .02]);
          }
        }
      }
    }
    for (let from = 0; from < lines.length; from += LINES) {
      const some = lines.slice(from, from + LINES), fill = (i: 0|1, k: 2|3) => {
        const out = new Float32Array(LINES * 4);
        some.forEach((l, at) => out.set([...l[i], l[k]], at * 4));
        return out;
      };
      p.line.use({...common, uFrom: fill(0, 2), uTo: fill(1, 3), uThin: eye.tall / size[1] * 1.1, uCord: LINE_COLOR, uCalm: 0});
      device.draw(this.lines, some.length);
    }
    this.brass(m, common);
    gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
    for (const b of banners) {
      const turn = b.turn ?? 0, tip = b.tip ?? 0;
      p.banner.use({...common, uPage: b.picture.texture, uAt: b.at, uSpan: b.span, uAside: [Math.cos(turn), Math.sin(turn), 0], uAbove: [Math.sin(turn) * Math.sin(tip), -Math.cos(turn) * Math.sin(tip), Math.cos(tip)],
        uWave: b.wave, uThere: b.there ?? 1, uSew: b.sew ?? 1, uGlow: b.glow ?? 1});
      device.draw(this.cloth);
    }
    gl.depthMask(false);
    const fire = (from: Vec, power: number, by: number, big: number) => {
      p.fire.use({...common, uFrom: from, uWay: leaning([0, 0, 1], by), uLong: 5.2 * big, uBroad: 1.15 * big, uPower: power, uPilot: 1});
      device.draw(this.quad);
    };
    fire(add(RING, [0, 0, .25]), m.flame, m.lean, 1);
    fire(add(all[1]!.at, leaning([0, 0, -2.1], all[1]!.lean)), m.ask, all[1]!.lean, .75);
    gl.depthMask(true);
    gl.disable(gl.BLEND);
    void HELPER;
  }

  // The small cloths of this moment.
  private banners(m: Moment): Banner[] {
    const out: Banner[] = [], get = (name: string) => this.pictures.get(name)!, {bar} = m;
    if (bar > 14.8 && bar < 16) {
      // The second page comes on two lines and goes to its place in the window.
      const t = m.dock, swing = (1 - t) ** 2;
      out.push({picture: get('crew'), at: [PANE.at[0] + 26 * swing, -.12 - 2.6 * Math.sin(Math.PI * Math.min(1, t)) * .5 - 2.2 * (1 - t), PANE.at[2] + 5.5 * swing + .5 * Math.sin(t * 9) * (1 - t)],
        span: PANE.span, turn: -.55 * (1 - t), tip: .14 * Math.sin(t * 11) * (1 - t), wave: .16 * (1 - t) + .015});
    }
    if (bar > 13.1 && bar < 14.75) {
      const open = m.command, picture = get(m.bars), wide = 6.7, high = wide * picture.height / picture.width;
      out.push({picture, at: [1.05, -.25 - 1.55 * open, .35 + 5.2 * (1 - open)], span: [wide, high], tip: .22 * Math.sin((1 - open) * 5) * (1 - open), wave: .012 + .05 * (1 - open), there: smooth(0, .25, open), sew: 0});
    }
    if (m.peek > 0) {
      const t = m.peek, from = onSail(560, 640, 180, 30), grow = smooth(0, .75, t);
      out.push({picture: get('inn'), at: [mix(from.at[0], PEEK.at[0], grow), -.05 - 2.5 * t, mix(from.at[2], PEEK.at[2], grow) + .2 * t], span: [PEEK.span[0] * mix(.12, .94, grow), PEEK.span[1] * mix(.12, .94, grow)],
        tip: -.10 * (1 - t), turn: .10 * t, wave: .03, there: smooth(0, .15, t), sew: 1});
    }
    if (bar >= 19 && bar < 20.4) {
      const s = (bar - 19) * 2.5;
      out.push({picture: get('strip'), at: [STRIP.at[0] - .55 * s, -.15 - 1.1 * s, STRIP.at[2] - 3.6 * s * s], span: STRIP.span, turn: -.35 * s, tip: .75 * s, wave: .02 + .28 * smooth(0, .8, s), sew: 1});
    }
    if (m.helper > .02 && bar < 28.5) {
      const by = poses(m)[1]!, bottom = add(by.at, leaning([0, 0, -5.1], by.lean));
      out.push({picture: get('helper'), at: add(bottom, [-.1, -.6, -3.15]), span: [7.2, 4.5], wave: .10, turn: .10, glow: .85 + .4 * m.ask});
    }
    return out;
  }

  private rigging(m: Moment, lines: Array<[Vec, Vec, number, number]>) {
    const onRing = this.ring(m);
    for (const e of EYELETS) {
      lines.push([[(e - .5) * WIDE, 0, TALL * .485], onRing((1 + e) * Math.PI), .032, .05]);
    }
    for (const corner of [.25, .75, 1.25, 1.75]) {
      const angle = corner * Math.PI, mouth = add(sub(HULL, RING), [Math.cos(angle) * 1.75, Math.sin(angle) * 1.75, 0]);
      lines.push([onRing(angle), add(RING, leaning(mouth, m.lean)), .07, 0]);
    }
  }

  private ring = (m: Moment) => (angle: number) => add(RING, leaning([Math.cos(angle) * 1.45, Math.sin(angle) * 1.015, 0], m.lean / 2));

  private brass(m: Moment, common: Uniforms) {
    const from = new Float32Array(LINES * 4), to = new Float32Array(LINES * 4), onRing = this.ring(m);
    for (let i = 0; i < BRASSES - 1; i++) {
      from.set([...onRing(i / (BRASSES - 1) * 2 * Math.PI), .055], i * 4);
      to.set([...onRing((i + 1.1) / (BRASSES - 1) * 2 * Math.PI), 0], i * 4);
    }
    from.set([...add(RING, leaning([0, 0, -.18], m.lean / 2)), .17], BRASSES * 4 - 4);
    to.set([...add(RING, leaning([0, 0, .36], m.lean / 2)), 0], BRASSES * 4 - 4);
    this.p.line.use({...common, uFrom: from, uTo: to, uThin: 0, uCord: BRASS, uCalm: 0});
    this.device.draw(this.lines, BRASSES);
  }
}
const OUT_OF_SIGHT = 7.2;
