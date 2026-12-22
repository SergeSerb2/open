// The world outside: the sky, the sea of clouds, the other balloons, our own
// balloon from the outside, and the sail.

import {Cloth, surface} from './cloth.js';
import {FULL} from './gl.js';
import type {Device, Grid, Program, Target, Uniforms} from './gl.js';
import {add, cross, scale, sub, unit} from './math.js';
import type {Vec} from './math.js';
import {
  EYELETS, FIRE, FIRE_VERTEX, FLEET, FLEET_CLOTH, FLEET_ROWS, FLEET_VERTEX, HULL, HULL_CLOTH, HULL_VERTEX, LINE, LINE_VERTEX, RING, SAIL,
  SAIL_COLUMNS, SAIL_ROWS, WIDE, sail, sailVertex} from './outside.js';
import type {Eye, Weather} from './scene.js';
import {BACKDROP, CLOUD_HEIGHT, CLOUD_LIGHT, OUTSIDE} from './sky.js';
import {BRASS, LINE as LINE_COLOR, dyes} from './tokens.js';

const SAIL_CELLS: [number, number] = [168, 108];
const SUNWARD = unit([.72, -.55, .42]);

export interface Look {
  eye: Eye;
  weather: Weather;
  time: number;
  size: [number, number];
  shared: Uniforms;   // camera, colors, letters, creases
}

interface Parts {
  sky: Program;
  backdrop: Program;
  hull: Program;
  fleet: Program;
  line: Program;
  fire: Program;
  sheet: Program;
  rope: Program;
  sail: Cloth;
  clouds: Target;
  cord: Grid;
  quad: Grid;
}

// Builds one piece at a time, so that the page can answer between two pieces.
export function* build(device: Device, rope: Program, cord: Grid, quad: Grid, tall: number, others: typeof FLEET): Generator<void, Away> {
  const {gl} = device;
  const weave = sail(tall);
  const cloth = new Cloth(device, 'sail', weave);
  cloth.wake();
  yield;
  const height = device.program('cloud height', FULL, CLOUD_HEIGHT);
  yield;
  const light = device.program('cloud light', FULL, CLOUD_LIGHT);
  yield;
  const sky = device.program('sky', FULL, OUTSIDE);
  yield;
  const backdrop = device.program('backdrop', FULL.replace('0., 1.)', '1., 1.)'), BACKDROP);
  yield;
  const hull = device.program('hull', HULL_VERTEX, HULL_CLOTH);
  yield;
  const fleet = device.program('fleet', FLEET_VERTEX, FLEET_CLOTH);
  yield;
  const line = device.program('line', LINE_VERTEX, LINE);
  yield;
  const fire = device.program('fire', FIRE_VERTEX, FIRE);
  yield;
  const sheet = device.program('sheet', sailVertex(surface(weave)), SAIL);
  while (!device.ready()) {
    yield;
  }

  const heights = device.target(1024, 1024, gl.R16F, gl.LINEAR_MIPMAP_LINEAR, gl.REPEAT);
  device.into(heights);
  height.use({});
  device.fill();
  device.mips(heights.texture);
  yield;
  const clouds = device.target(1024, 1024, gl.RGBA8, gl.LINEAR_MIPMAP_LINEAR, gl.REPEAT);
  device.into(clouds);
  light.use({uHeights: heights.texture, uSun: SUNWARD});
  device.fill();
  device.mips(clouds.texture);
  device.release(heights);
  yield;
  return new Away(device, {sky, backdrop, hull, fleet, line, fire, sheet, rope, sail: cloth, clouds, cord, quad}, tall, others);
}

export class Away {
  private hull: Grid;
  private fleet: Grid;
  private lines: Grid;
  private sheet: Grid;
  private pages: WebGLTexture[];
  private backdrop: Target|undefined;
  private rigging;

  constructor(private device: Device, private parts: Parts, private tall: number, others: typeof FLEET) {
    this.rigging = rigging(others);
    const {gl} = device;
    this.hull = device.grid(128, 96);
    this.fleet = device.grid(64, FLEET_ROWS);
    this.lines = device.grid(8, 1);
    this.sheet = device.grid(SAIL_CELLS[0], SAIL_CELLS[1]);
    this.pages = [device.texture(1, 1, gl.RGBA8, gl.LINEAR, gl.CLAMP_TO_EDGE)];
  }

  show(picture: TexImageSource, width: number, height: number, page = 0) {
    const old = this.pages[page];
    if (old) {
      this.device.drop(old);
    }
    this.pages[page] = this.device.picture(picture, width, height);
  }

  step(values: Uniforms, weather: Weather, time: number) {
    this.parts.sail.step({...values, uTime: time, uWind: weather.wind, uCalm: weather.calm, uTall: this.tall}, 5);
  }

  // Sky and clouds, small. They have no hard edges.
  drawSky({eye, time, size: [width, height]}: Look) {
    const {device, device: {gl}, parts} = this;
    const f = unit(sub(eye.look, eye.at)), r = unit(cross(f, eye.up)), u = cross(r, f), wide = eye.tall * width / height;
    this.backdrop = device.smaller(this.backdrop, width / 3, height / 3);
    gl.disable(gl.DEPTH_TEST);
    device.into(this.backdrop);
    parts.sky.use({
      uClouds: parts.clouds.texture, uSunward: SUNWARD, uDrift: time * 2.2, uEye: eye.at,
      uRays: [...scale(r, wide), 0, ...scale(u, eye.tall), 0, ...f, 0, 0, 0, 0, 1],
    });
    device.fill();
  }

  // The front comes first and the sky last, so that hidden parts cost nothing.
  draw({weather: w, eye, time, size, shared}: Look) {
    const {device, device: {gl}, parts, tall, pages} = this, page = Math.floor(w.page), first = pages[page] ?? pages[0]!;
    const common = {
      ...shared, uSunward: SUNWARD, uDaylight: [1.32, 1.08, .79], uExposure: 1, uTime: time,
      uFlame: scale([1, .46, .12], w.flame * 3.4 + .25), uHull: HULL,
    };
    gl.enable(gl.DEPTH_TEST);
    parts.sheet.use({
      ...common, uCloth: parts.sail.texture, uRest: parts.sail.rest, uPage: first, uNextPage: pages[page + 1] ?? first, uPrint: w.page - page, uCalm: w.calm, uSpan: [WIDE, tall],
      uCells: [(SAIL_COLUMNS - 1) / SAIL_CELLS[0], (SAIL_ROWS - 1) / SAIL_CELLS[1]]});
    device.draw(this.sheet);
    parts.hull.use({...common, uCells: [128, 96], uSewn: 0});
    device.draw(this.hull);
    parts.fleet.use({...common, uFleet: this.rigging.fleet, uHues: this.rigging.hues});
    device.draw(this.fleet, FLEET.length);
    gl.depthFunc(gl.LEQUAL);
    parts.backdrop.use({...common, uBackdrop: this.backdrop!.texture, uBlind: w.blind});
    device.fill();
    gl.depthFunc(gl.LESS);

    gl.enable(gl.BLEND);
    gl.blendFunc(gl.SRC_ALPHA, gl.ONE_MINUS_SRC_ALPHA);
    const {from, to} = this.rigging.lines(tall);
    parts.line.use({...common, uFrom: from, uTo: to, uThin: eye.tall / size[1] * 1.1, uCord: LINE_COLOR, uCalm: w.calm});
    device.draw(this.lines, from.length / 4);
    parts.rope.use({...common, uKnots: this.rigging.ring, uCord: BRASS, uCrown: HULL});
    device.draw(parts.cord);
    parts.line.use({...common, uFrom: [...add(RING, [0, 0, -.18]), .17], uTo: [...add(RING, [0, 0, .36]), 0], uThin: 0, uCord: BRASS, uCalm: w.calm});
    device.draw(this.lines);
    gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
    gl.depthMask(false);
    parts.fire.use({...common, uRing: RING, uTall: 1 + 3.6 * w.flame});
    device.draw(parts.quad);
    gl.depthMask(true);
    gl.disable(gl.BLEND);
  }
}

// Lines that never move: sail to ring, ring to mouth, and the other balloons.
function rigging(others: typeof FLEET) {
  const LEGS = 8;
  const fleet = others.flatMap(({at, turn}) => [...at, turn]);
  const around = (center: Vec, radius: number, i: number, of: number, squash = 1): Vec =>
      [center[0] + Math.cos(i / of * 6.2832) * radius, center[1] + Math.sin(i / of * 6.2832) * radius * squash, center[2]];
  const ring = new Float32Array(128);
  for (let i = 0; i < 32; i++) {
    ring.set([...around(RING, 1.45, i % 31, 31, .7), .05], i * 4);
  }
  return {
    fleet, ring,
    hues: others.flatMap(({colors}) => dyes(colors).slice(0, 3).flat()),
    lines(tall: number) {
      const from: number[] = [], to: number[] = [];
      const run = (a: Vec, b: Vec, thick: number, sag: number) => {
        from.push(...a, thick);
        to.push(...b, sag);
      };
      for (const e of EYELETS) {
        run([(e - .5) * WIDE, 0, tall * .485], [RING[0] - Math.cos(e * Math.PI) * 1.45, RING[1] - Math.sin(e * Math.PI) * 1.015, RING[2]], .032, .05);
      }
      for (let i = 0; i < LEGS; i++) {
        run(around(RING, 1.45, i + .5, LEGS, .7), around(HULL, 1.75, i + .5, LEGS), .032, 0);
      }
      for (const {at} of others) {
        for (let i = 0; i < LEGS; i++) {
          run(around(add(at, [0, 0, -2.75]), 1.05, i, LEGS), around(at, 1.7, i, LEGS), .035, 0);
        }
      }
      return {from, to};
    },
  };
}
