// The world outside: the sky, the sea of clouds, the other balloons, our own
// balloon from the outside, and the sail.

import {Cloth, surface} from './cloth.js';
import {FLEET, FLEET_CLOTH, FLEET_COLUMNS, FLEET_ROWS, FLEET_VERTEX, leaning, poses, ropes} from './fleet.js';
import {FULL} from './gl.js';
import type {Device, Grid, Program, Target, Uniforms} from './gl.js';
import {add, blend, cross, scale, sub, unit} from './math.js';
import type {Vec} from './math.js';
import {
  EYELETS, FIRE, FIRE_VERTEX, HEM, HULL, HULL_CLOTH, HULL_VERTEX, LINE, LINES, LINE_VERTEX, RING, SAIL, SAIL_COLUMNS, SAIL_ROWS, WIDE, sail,
  sailVertex} from './outside.js';
import type {Eye, Weather} from './scene.js';
import {BACKDROP, CLOUD_HEIGHT, CLOUD_LIGHT, OUTSIDE} from './sky.js';
import {BRASS, CORD, LINE as LINE_COLOR, dyes} from './tokens.js';

const SAIL_CELLS: [number, number] = [168, 108];
const BRASSES = 41;
const SUNWARD = unit([.72, -.55, .42]);
const hues = (fleet: typeof FLEET) => fleet.flatMap(({colors}) => dyes(colors).slice(0, 3).flat());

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
  sail: Cloth;
  clouds: Target;
  quad: Grid;
}

// Builds one piece at a time, so that the page can answer between two pieces.
export function* build(device: Device, quad: Grid, tall: number, others = FLEET): Generator<void, Away> {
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
  return new Away(device, {sky, backdrop, hull, fleet, line, fire, sheet, sail: cloth, clouds, quad}, tall, others);
}

// The direction through each point of the picture.
function spread(eye: Eye, wide: number): number[] {
  const f = unit(sub(eye.look, eye.at)), r = unit(cross(f, eye.up)), u = cross(r, f);
  return [...scale(r, eye.tall * wide), 0, ...scale(u, eye.tall), 0, ...f, 0, 0, 0, 0, 1];
}

export class Away {
  private hull: Grid;
  private fleet: Grid;
  private lines: Grid;
  private sheet: Grid;
  private pages: WebGLTexture[];
  private hues: number[];
  private backdrop: Target|undefined;
  private lengths = {fleet: new Float32Array(FLEET.length * 4), leans: new Float32Array(FLEET.length * 4),
    from: new Float32Array(LINES * 4), to: new Float32Array(LINES * 4), brass: new Float32Array(BRASSES * 4), next: new Float32Array(BRASSES * 4)};

  constructor(private device: Device, private parts: Parts, private tall: number, private others: typeof FLEET) {
    this.hues = hues(others);
    this.hull = device.grid(128, HEM + 96);
    this.fleet = device.grid(FLEET_COLUMNS, FLEET_ROWS);
    this.lines = device.grid(8, 1);
    this.sheet = device.grid(SAIL_CELLS[0], SAIL_CELLS[1]);
    // White cloth until there is a picture.
    this.pages = [device.picture(new ImageData(new Uint8ClampedArray([255, 252, 245, 255]), 1, 1), 1, 1)];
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
  drawSky({eye, time, size: [width, height], weather}: Look) {
    const {device, device: {gl}, parts} = this, rays = spread(eye, width / height);
    this.backdrop = device.smaller(this.backdrop, width / 3, height / 3);
    gl.disable(gl.DEPTH_TEST);
    device.into(this.backdrop);
    parts.sky.use({
      uClouds: parts.clouds.texture, uSunward: SUNWARD, uDrift: time * 2.2, uEye: eye.at, uNight: weather.night, uRays: rays,
    });
    device.fill();
  }

  draw(look: Look) {
    this.passes(look).forEach(pass => pass());
  }

  // The driver makes a pass ready when it draws for the first time, and that
  // costs a frame. So each pass can also draw alone, before it is needed.
  // The front comes first and the sky last, so that hidden parts cost nothing.
  passes({weather: w, eye, time, size, shared}: Look): Array<() => void> {
    const {device, device: {gl}, parts, tall, pages} = this, page = Math.floor(w.page), first = pages[page] ?? pages[0]!;
    const rigging = this.rigging(time, tall, w.lean);
    const common = {
      ...shared, uSunward: SUNWARD, uDaylight: blend([1.32, 1.08, .79], [.10, .12, .25], w.night), uNight: w.night, uExposure: 1, uTime: time,
      uFlame: scale([1, .46, .12], w.flame * 3.4 + .25), uHull: HULL,
    };
    const solid = () => {
      gl.enable(gl.DEPTH_TEST);
      gl.disable(gl.BLEND);
    };
    const clear = (from: number) => {
      gl.enable(gl.DEPTH_TEST);
      gl.enable(gl.BLEND);
      gl.blendFunc(from, gl.ONE_MINUS_SRC_ALPHA);
    };
    return [
      () => {
        solid();
        parts.sheet.use({
          ...common, uCloth: parts.sail.texture, uRest: parts.sail.rest, uPage: first, uNextPage: pages[page + 1] ?? first, uPrint: w.page - page, uCalm: w.calm, uSpan: [WIDE, tall],
          uCells: [(SAIL_COLUMNS - 1) / SAIL_CELLS[0], (SAIL_ROWS - 1) / SAIL_CELLS[1]]});
        device.draw(this.sheet);
      },
      () => {
        solid();
        parts.hull.use({...common, uCells: [128, 96], uSewn: 0, uKnot: RING, uLean: [Math.cos(w.lean), Math.sin(w.lean)], uCord: CORD});
        device.draw(this.hull);
      },
      () => {
        solid();
        parts.fleet.use({...common, uFleet: rigging.fleet, uLeans: rigging.leans, uHues: this.hues, uCord: CORD});
        device.draw(this.fleet, FLEET.length);
      },
      () => {
        solid();
        gl.depthFunc(gl.LEQUAL);
        parts.backdrop.use({...common, uBackdrop: this.backdrop!.texture, uBlind: w.blind, uRays: spread(eye, size[0] / size[1])});
        device.fill();
        gl.depthFunc(gl.LESS);
      },
      () => {
        clear(gl.SRC_ALPHA);
        parts.line.use({...common, uFrom: rigging.from, uTo: rigging.to, uThin: eye.tall / size[1] * 1.1, uCord: LINE_COLOR, uCalm: w.calm});
        device.draw(this.lines, rigging.count);
        parts.line.use({...common, uFrom: rigging.brass, uTo: rigging.next, uThin: 0, uCord: BRASS, uCalm: w.calm});
        device.draw(this.lines, BRASSES);
        gl.disable(gl.BLEND);
      },
      () => {
        clear(gl.ONE);
        gl.depthMask(false);
        parts.fire.use({...common, uRing: RING, uTall: 1 + 3.6 * w.flame});
        device.draw(parts.quad);
        gl.depthMask(true);
        gl.disable(gl.BLEND);
      },
    ];
  }

  // Where each rope is now. The ring leans half as far as the balloon above it.
  private rigging(time: number, tall: number, lean: number) {
    const {fleet, leans, from, to, brass, next} = this.lengths;
    let count = 0;
    const run = (a: Vec, b: Vec, thick: number, sag: number) => {
      from.set([...a, thick], count * 4);
      to.set([...b, sag], count++ * 4);
    };
    const onRing = (angle: number) => add(RING, leaning([Math.cos(angle) * 1.45, Math.sin(angle) * 1.015, 0], lean / 2));
    // The last piece is the burner, in the middle of the ring.
    for (let i = 0; i < BRASSES - 1; i++) {
      brass.set([...onRing(i / (BRASSES - 1) * 2 * Math.PI), .055], i * 4);
      next.set([...onRing((i + 1.1) / (BRASSES - 1) * 2 * Math.PI), 0], i * 4);
    }
    brass.set([...add(RING, leaning([0, 0, -.18], lean / 2)), .17], BRASSES * 4 - 4);
    next.set([...add(RING, leaning([0, 0, .36], lean / 2)), 0], BRASSES * 4 - 4);
    for (const e of EYELETS) {
      run([(e - .5) * WIDE, 0, tall * .485], onRing((1 + e) * Math.PI), .032, .05);
    }
    for (const corner of [.25, .75, 1.25, 1.75]) {
      const angle = corner * Math.PI, mouth = add(sub(HULL, RING), [Math.cos(angle) * 1.75, Math.sin(angle) * 1.75, 0]);
      run(onRing(angle), add(RING, leaning(mouth, lean)), .07, 0);
    }
    poses(time, this.others).forEach((pose, i) => {
      fleet.set([...pose.at, pose.turn], i * 4);
      leans.set([Math.cos(pose.lean), Math.sin(pose.lean)], i * 4);
      ropes(pose).forEach(([a, b]) => run(a, b, .13, 0));
    });
    return {fleet, leans, from, to, brass, next, count};
  }
}
