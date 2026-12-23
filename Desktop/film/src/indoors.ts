// Inside the balloon, with the cloth, the light and the air of the onboarding
// (../../webui/lift). New here: the names come one by one, the top opens, and
// the burner is in the picture.

import {Cloth, surface} from '../../webui/lift/cloth.js';
import {ENVELOPE, PLACE, RIPPLES, SWELLS, crown, room} from '../../webui/lift/envelope.js';
import {FULL} from '../../webui/lift/gl.js';
import type {Device, Grid, Program, Target, Uniforms} from '../../webui/lift/gl.js';
import {CLOTH, CROWN, CROWN_VERTEX, HAZE, clothVertex} from '../../webui/lift/interior.js';
import {CREASE_BAKE, SUN_FRAGMENT, sunVertex} from '../../webui/lift/light.js';
import type {Vec} from '../../webui/lift/math.js';
import {add, blend, clamp, cross, scale, smooth, unit, view} from '../../webui/lift/math.js';
import {LINE, LINES, LINE_VERTEX} from '../../webui/lift/outside.js';
import type {Moment} from './moment.js';
import {FLAME, FLAME_VERTEX} from './flame.js';
import {patch} from './patch.js';

const SUN_HALF = 15.5, SUN_CENTER: Vec = [0, 11, 5];
const CREAM_SKY: Vec = [1, .93, .80];

// Each name has its own moment.
const byName = (shader: string) => patch(shader, ['smoothstep(.5 - e, .5 + e, s) * uSewn', 'smoothstep(.5 - e, .5 + e, s) * clamp(uSewn * 5. - floor(l.x * 5.), 0., 1.)']);

export class Indoors {
  readonly creases: Target;
  readonly cloth: Cloth;
  private place: Program;
  private bake: Program;
  private sunPass: Program;
  private hazePass: Program;
  private clothPass: Program;
  private crownPass: Program;
  private fire: Program;
  private pipes: Program;
  private line: Grid;
  private sheet: Grid;
  private far: Grid;
  private disc: Grid;
  private quad: Grid;
  private sunMap: Target;
  private haze: Target|undefined;

  constructor(private device: Device, private letters: WebGLTexture, private cells: [number, number], private farCells: [number, number]) {
    const {gl} = device, drape = surface(ENVELOPE);
    this.cloth = new Cloth(device, 'envelope', ENVELOPE);
    this.cloth.wake();
    this.place = device.program('place', FULL, PLACE);
    this.bake = device.program('creases', FULL, CREASE_BAKE);
    this.sunPass = device.program('sun', sunVertex(drape), byName(SUN_FRAGMENT));
    this.hazePass = device.program('haze', clothVertex(drape), HAZE);
    this.clothPass = device.program('cloth', clothVertex(drape), byName(CLOTH));
    this.crownPass = device.program('crown', CROWN_VERTEX, patch(byName(CROWN), ['uniform float uTwist;', 'uniform float uTwist;\nuniform float uVent;'],
      ['  Nylon c = nylon(vec2(turn', '  if (r < uVent) discard;\n  Nylon c = nylon(vec2(turn']));
    this.fire = device.program('inner flame', FLAME_VERTEX, FLAME);
    this.pipes = device.program('pipes', LINE_VERTEX, patch(LINE, ['mix(1., .6 + .5 * ply, fade);', '1. + 0. * fade * ply;\n  // Copper: the fire is one hard line on it.\n  c += uDaylight * vec3(1., .72, .45) * 1.6 * pow(max(dot(reflect(-view, n), uSunward), 0.), 9.);']));
    this.line = device.grid(8, 1);
    this.sheet = device.grid(...cells);
    this.far = device.grid(...farCells);
    this.disc = device.grid(48, 6);
    this.quad = device.grid(1, 1);
    this.sunMap = device.target(1024, 1024, gl.RGBA16F, gl.LINEAR_MIPMAP_LINEAR, gl.CLAMP_TO_EDGE, true, 5);
    this.creases = device.target(1024, 1024, gl.RGBA8, gl.LINEAR_MIPMAP_LINEAR, gl.REPEAT);
    const aniso = gl.getExtension('EXT_texture_filter_anisotropic');
    if (aniso) {
      gl.bindTexture(gl.TEXTURE_2D, this.creases.texture);
      gl.texParameterf(gl.TEXTURE_2D, aniso.TEXTURE_MAX_ANISOTROPY_EXT, 8);
    }
  }

  prepare() {
    this.device.into(this.creases);
    this.bake.use({});
    this.device.fill();
    this.device.mips(this.creases.texture);
  }

  // Puts the cloth where the air wants it. A film starts here once.
  begin(m: Moment) {
    this.cloth.begin(this.place, this.air(m));
  }

  step(m: Moment) {
    this.cloth.step({...this.air(m), uEye: m.eye.at, uRay: [0, 1, 0], uStroke: [0, 0, 0], uPress: 0}, 6);
  }

  private crownAt(m: Moment): Vec {
    return crown(smooth(14, 26, m.front), m.upright, m.time);
  }

  private air(m: Moment): Uniforms {
    return {uTwist: m.twist, uSwells: SWELLS, uRipples: RIPPLES, uTime: m.time, uFront: m.front, uFill: 1, uUpright: m.upright, uFan: m.fan, uCrown: this.crownAt(m)};
  }

  // The burner: a coil of pipe, a ring for the gas and the pipe that brings it.
  private metal(values: Uniforms, at: Vec, way: Vec, flame: number) {
    const {device, device: {gl}} = this, side: Vec = [1, 0, 0], up = cross(side, way);
    const pipes: Array<[Vec, Vec, number]> = [], pipe = (a: Vec, b: Vec, thick: number) => { pipes.push([a, b, thick]); };
    const round = (turn: number, radius: number, along: number) => add(at, add(scale(way, along), add(scale(side, Math.cos(turn) * radius), scale(up, Math.sin(turn) * radius))));
    const STEP = 2 * Math.PI / 48;
    for (let i = 0; i < 136; i++) {
      pipe(round(i * STEP, .17, -.03 - i * .0014), round((i + 1.08) * STEP, .17, -.03 - (i + 1.08) * .0014), .017);
    }
    for (let i = 0; i < 48; i++) {
      pipe(round(i * STEP, .075, -.02), round((i + 1.08) * STEP, .075, -.02), .020);
    }
    pipe(add(at, scale(way, -.05)), add(at, scale(way, -.9)), .030);
    pipe(round(-1.2, .17, -.2), round(-1.2, .20, -.9), .014);
    pipe(round(1.6, .17, -.05), round(1.6, .06, -.9), .014);
    gl.depthMask(true);
    gl.blendFunc(gl.SRC_ALPHA, gl.ONE_MINUS_SRC_ALPHA);
    const glow = add(scale([.9, .42, .12], .9 * flame), scale([.10, .26, .75], .16));
    for (let first = 0; first < pipes.length; first += LINES) {
      const part = pipes.slice(first, first + LINES), from = new Float32Array(LINES * 4), to = new Float32Array(LINES * 4);
      part.forEach(([a, b, thick], i) => {
        from.set([...a, thick], i * 4);
        to.set([...b, 0], i * 4);
      });
      this.pipes.use({...values, uFrom: from, uTo: to, uThin: 0, uCord: [.80, .36, .14], uCalm: 0, uSunward: unit(add(way, scale(up, .7))), uDaylight: glow, uNight: 1, uExposure: 1.5});
      device.draw(this.line, part.length);
    }
    gl.depthMask(false);
  }

  draw(m: Moment, screen: () => void, camera: Uniforms, size: [number, number]) {
    const {device, device: {gl}} = this, {dawn, gloom} = m;
    const sun = unit(blend([.93, .30, .06], [.70, .36, .50], dawn)), day = dawn * dawn;
    const sunLight = scale(blend([1, .52, .26], [1, .85, .64], dawn), 1.75 * (.05 + .95 * day) * gloom);
    const sky = scale(blend([.10, .13, .34], [.36, .58, .82], dawn), (.24 + .5 * day) * gloom);
    const ground = scale([.10, .17, .05], (.04 + .5 * day) * gloom);
    const mouth = scale(blend([.16, .22, .42], [1, .92, .80], dawn), (.02 + .42 * day) * gloom);
    const sunView = view(add(SUN_CENTER, scale(sun, 30)), scale(sun, -1), [0, 0, 1]);
    const lit = m.dyes.map((c, i) => blend(c, m.next[i]!, clamp(m.dye / 24)));
    const light: Uniforms = {
      uSunMap: this.sunMap.texture, uSunView: sunView, uSunRange: [10, 50], uHalf: SUN_HALF, uSun: sun, uSunLight: sunLight,
      uDyes: m.dyes.flat(), uNext: m.next.flat(), uTurn: m.dye, uLetters: this.letters, uSewn: m.sewn,
      uRoom: room(lit, sun, scale(sunLight, .56), scale(sky, .5)), uSky: scale(sky, .55), uGlow: ground, uMouth: mouth,
      uEarly: scale([1, .80, .62], .16 * (1 - dawn) ** 2 * gloom), uCrown: this.crownAt(m), uTwist: m.twist,
      uFlame: scale([1, .46, .12], m.flame * 3.3), uExposure: m.exposure, uCloth: this.cloth.texture, uRest: this.cloth.rest, uTime: m.time,
      uVeil: [1, 1, 1, 0], uVent: m.vent, uCreases: this.creases.texture,
    };
    gl.disable(gl.BLEND);
    gl.enable(gl.DEPTH_TEST);
    device.into(this.sunMap);
    gl.clearColor(1, 1, 1, 1);
    gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
    const cells = ([c, r]: [number, number]) => [ENVELOPE.columns / c, (ENVELOPE.rows - 1) / r];
    this.sunPass.use({...light, uCells: cells(this.farCells)});
    device.draw(this.far);
    device.mips(this.sunMap.texture);

    this.haze = device.smaller(this.haze, size[0] / 4, size[1] / 4);
    gl.disable(gl.DEPTH_TEST);
    device.into(this.haze);
    gl.clearColor(0, 0, 0, 0);
    gl.clear(gl.COLOR_BUFFER_BIT);      // no mist of the frame before where there is no cloth
    this.hazePass.use({...light, ...camera, uCells: cells(this.farCells), uMist: m.mist});
    device.draw(this.far);

    screen();
    const open = m.vent > 0 ? 1 : 0;
    gl.clearColor(CREAM_SKY[0] * open, CREAM_SKY[1] * open, CREAM_SKY[2] * open, 1);
    gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
    gl.enable(gl.DEPTH_TEST);
    const inner = {...light, ...camera, uHaze: this.haze.texture};
    this.clothPass.use({...inner, uCells: cells(this.cells), uCreased: m.creased});
    device.draw(this.sheet);
    this.crownPass.use(inner);
    device.draw(this.disc);
    if (m.bar < 4) {
      gl.enable(gl.BLEND);
      gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
      gl.depthMask(false);
      // The gas burns at the coil. The small blue flame next to it never goes out.
      const from: Vec = [0, -.35, 1.9], way = unit([0, 1, .12]), heat = .10 + 1.6 * m.flame;
      this.metal(inner, from, way, m.flame);
      gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
      this.fire.use({...inner, uFrom: from, uWay: way, uLong: 4.6, uBroad: 1.15, uPower: m.flame, uPilot: 0});
      device.draw(this.quad);
      this.fire.use({...inner, uFrom: add(from, [.04, -.02, .13]), uWay: [0, .25, .97], uLong: .62, uBroad: .10, uPower: 0, uPilot: 1.1 - .5 * Math.min(1, heat)});
      device.draw(this.quad);
      gl.depthMask(true);
      gl.disable(gl.BLEND);
    }
  }
}
