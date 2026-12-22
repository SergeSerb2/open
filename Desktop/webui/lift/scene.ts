// The Lift world, live. The scene knows air, light, colors, a hand and an eye.
// It does not know the setup steps, so other pages can use it.

import {build} from './away.js';
import type {Away, Look} from './away.js';
import {Cloth, STEP, surface} from './cloth.js';
import {ENVELOPE, PLACE, RIPPLES, SWELLS, crown, room} from './envelope.js';
import {Device, FULL, nextFrame} from './gl.js';
import type {Grid, Program, Target} from './gl.js';
import {CLOTH, CROWN, CROWN_VERTEX, HAZE, ROPE, ROPE_VERTEX, WORDS, WORDS_VERTEX, clothVertex} from './interior.js';
import {letters} from './letters.js';
import {CREASE_BAKE, SUN_FRAGMENT, sunVertex} from './light.js';
import {HULL, WIDE} from './outside.js';
import type {Vec} from './math.js';
import {add, blend, clamp, cross, mix, multiply, perspective, scale, smooth, sub, unit, view} from './math.js';
import {CORD, STRIPES, dyes} from './tokens.js';

export interface Weather {
  front: number;     // how far the air of the fan has come, in metres
  fill: number;      // 0 is loose cloth, 1 is a full balloon
  upright: number;   // 0 lies on the grass, 1 stands in the air
  fan: number;
  dawn: number;      // 0 is before sunrise, 1 is morning
  flame: number;
  sewn: number;      // the letters
  mist: number;
  creased: number;
  exposure: number;
  twist: number;     // how far the stripes turn around the balloon, in radians
  veil: number;      // the cloth of one stripe in front of the eye, 1 hides all
  blind: number;     // how bright the sky is for eyes that come from inside
  outside: boolean;
  wind: number;
  calm: number;      // 1 is a flat sail with the true colors of the page
}

export interface Eye {
  at: Vec;
  look: Vec;
  up: Vec;
  tall: number;
}

const SUN_SIZE = 1024, SUN_HALF = 15.5;
const SUN_CENTER: Vec = [0, 11, 5];
const CELLS: [number, number] = [240, 144];
const FAR_CELLS: [number, number] = [160, 96];

// The scene keeps its speed on a large display: above this it draws fewer
// pixels, and the page makes the picture larger.
const PIXELS = 3.5e6;

export function pixels(width: number, height: number, ratio: number): [number, number] {
  const k = Math.min(ratio, Math.sqrt(PIXELS / (width * height)));
  return [Math.round(width * k), Math.round(height * k)];
}


export class Lift {
  readonly weather: Weather = {
    front: 60, fill: 1, upright: 0, fan: .4, dawn: 1, flame: 0, sewn: 1, mist: .2, creased: 1, exposure: 1.09,
    twist: .3, veil: 0, blind: 1, outside: false, wind: 1, calm: 0};
  eye: Eye = {at: [.35, 2.6, 1.75], look: [.1, 16, 4.1], up: [0, 0, 1], tall: .5956};
  time = 0;

  private gl: WebGL2RenderingContext;
  private device: Device;
  private cloth: Cloth;
  private place: Program;
  private bake: Program;
  private sunPass: Program;
  private hazePass: Program;
  private clothPass: Program;
  private crownPass: Program;
  private ropePass: Program|undefined;
  private wordsPass: Program|undefined;
  private away: Away|undefined;
  private gone = false;
  private sheet: Grid;
  private farSheet: Grid;
  private disc: Grid;
  private cord: Grid;
  private quad: Grid;
  private words: {texture: WebGLTexture, box: number[]};
  private shown = 0;
  private sunMap: Target;
  private creases: Target;
  private haze: Target|undefined;
  private letters: WebGLTexture;
  private colors = dyes(STRIPES);
  private next = dyes(STRIPES);
  private turn = -10;
  private hand = {ray: [0, 1, 0] as Vec, stroke: [0, 0, 0] as Vec, press: 0, goal: 0, on: false};
  private owed = 0;

  constructor(readonly canvas: HTMLCanvasElement) {
    const gl = canvas.getContext('webgl2', {alpha: false, antialias: true, depth: true, powerPreference: 'high-performance'})!;
    gl.getExtension('EXT_color_buffer_float');
    const aniso = gl.getExtension('EXT_texture_filter_anisotropic');
    this.gl = gl;
    const device = this.device = new Device(gl);
    this.cloth = new Cloth(device, 'envelope', ENVELOPE);
    const drape = surface(ENVELOPE);
    this.place = device.program('place', FULL, PLACE);
    this.bake = device.program('creases', FULL, CREASE_BAKE);
    this.sunPass = device.program('sun', sunVertex(drape), SUN_FRAGMENT);
    this.hazePass = device.program('haze', clothVertex(drape), HAZE);
    this.clothPass = device.program('cloth', clothVertex(drape), CLOTH);
    this.crownPass = device.program('crown', CROWN_VERTEX, CROWN);
    this.quad = device.grid(1, 1);
    this.sheet = device.grid(CELLS[0], CELLS[1]);
    this.farSheet = device.grid(FAR_CELLS[0], FAR_CELLS[1]);
    this.disc = device.grid(48, 6);
    this.cord = device.grid(128, 1);
    this.sunMap = device.target(SUN_SIZE, SUN_SIZE, gl.RGBA16F, gl.LINEAR_MIPMAP_LINEAR, gl.CLAMP_TO_EDGE, true, 5);
    this.creases = device.target(1024, 1024, gl.RGBA8, gl.LINEAR_MIPMAP_LINEAR, gl.REPEAT);
    if (aniso) {
      gl.bindTexture(gl.TEXTURE_2D, this.creases.texture);
      gl.texParameterf(gl.TEXTURE_2D, aniso.TEXTURE_MAX_ANISOTROPY_EXT, 8);
    }
    this.words = {texture: device.texture(1, 1, gl.RGBA8, gl.LINEAR, gl.CLAMP_TO_EDGE), box: [0, 0, 0, 0]};
    this.letters = device.texture(1280, 1024, gl.R8, gl.LINEAR_MIPMAP_LINEAR, gl.CLAMP_TO_EDGE);
    gl.pixelStorei(gl.UNPACK_PREMULTIPLY_ALPHA_WEBGL, true);
    gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, 1280, 1024, gl.RED, gl.UNSIGNED_BYTE, letters());
    gl.pixelStorei(gl.UNPACK_PREMULTIPLY_ALPHA_WEBGL, false);
    gl.generateMipmap(gl.TEXTURE_2D);
  }

  // The first picture needs only the passes of the closed room. Each pass costs
  // time on a computer that never drew it before, so the rest comes later. This
  // comes back when the display has the picture: work that starts earlier would
  // stand in front of it.
  async begin() {
    const {device} = this;
    while (!device.ready()) {
      await nextFrame();
    }
    if (this.gone) {
      return;
    }
    device.into(this.creases);
    this.bake.use({});
    device.fill();
    device.mips(this.creases.texture);
    this.cloth.begin(this.place, this.air());
    this.drawInside();
    await device.drawn();
  }

  // Builds the world outside, one piece in each frame. The driver makes a pass
  // ready when it draws for the first time. That happens here, not in the film.
  async complete() {
    const {canvas, device, weather} = this;
    this.cloth.wake();
    await nextFrame();
    this.ropePass = device.program('rope', ROPE_VERTEX, ROPE);
    this.frame(STEP);
    await nextFrame();
    const work = build(device, this.ropePass, this.cord, this.quad, WIDE * canvas.height / canvas.width);
    let made = work.next();
    while (!made.done) {
      await nextFrame();
      if (this.gone) {
        return;
      }
      made = work.next();
    }
    this.away = made.value;
    const {shown} = this;
    this.wordsPass = device.program('words', WORDS_VERTEX, WORDS);
    this.away.step(this.touching(1), weather, 0);
    this.drawOutside(this.away);
    this.shown = 1;
    this.drawInside();
    this.shown = shown;
    this.drawInside();
    await nextFrame();
  }

  // The new colors run along the cloth, from the person to the crown.
  dye(colors: readonly string[]) {
    this.colors = this.next;
    this.next = dyes(colors);
    this.turn = -2;
  }

  // The picture on the sail: what the browser window shows after the setup.
  show(picture: TexImageSource, width: number, height: number) {
    this.away!.show(picture, width, height);
  }

  // Words in the room. The box is left, bottom, width and height, from -1 to 1.
  // The page keeps the same words as real text for reading aids.
  say(words?: OffscreenCanvas, box: number[] = []) {
    if (!words) {
      this.shown = -Math.abs(this.shown);
      return;
    }
    this.device.drop(this.words.texture);
    this.words = {texture: this.device.picture(words, words.width, words.height), box};
    this.shown = .001;
  }

  // x and y are -1 to 1 over the picture. Without them the hand is away.
  touch(x?: number, y?: number, firm = false) {
    const {hand} = this;
    if (x === undefined || y === undefined) {
      hand.goal = 0;
      hand.on = false;
      return;
    }
    const f = unit(sub(this.eye.look, this.eye.at)), r = unit(cross(f, this.eye.up)), u = cross(r, f);
    const {tall} = this.eye, wide = tall * this.canvas.width / this.canvas.height;
    const ray = unit(add(f, add(scale(r, x * wide), scale(u, y * tall))));
    if (hand.on) {
      hand.stroke = add(hand.stroke, sub(ray, hand.ray));
    }
    hand.ray = ray;
    hand.on = true;
    hand.goal = firm ? 2.2 : 1;
  }

  frame(seconds: number) {
    const {gl} = this;
    this.time += seconds;
    this.turn += seconds * 17;
    this.shown = this.shown > 0 ? Math.min(1, this.shown + seconds * 2.2) : Math.min(0, this.shown + seconds * 3);
    const {hand} = this;
    hand.press += (hand.goal - hand.press) * (1 - Math.exp(-seconds * 9));
    gl.disable(gl.DEPTH_TEST);
    gl.disable(gl.BLEND);
    this.owed = Math.min(this.owed + seconds, 4 * STEP);
    const steps = Math.floor(this.owed / STEP + .25);
    const touch = this.touching(steps), away = this.weather.outside && this.away;
    for (let i = 0; i < steps; i++) {
      if (away) {
        away.step(touch, this.weather, this.time);
      } else {
        this.cloth.step({...this.air(), ...touch}, 6);
      }
      this.owed -= STEP;
    }
    if (steps) {
      hand.stroke = [0, 0, 0];
    }
    if (away) {
      this.drawOutside(away);
    } else {
      this.drawInside();
    }
  }

  dispose() {
    this.gone = true;
    this.device.dispose();
  }

  // Where the eye is in the outside world. Inside, the way to the crown is the
  // way up.
  private outdoors(): Eye {
    const {eye, weather} = this;
    if (weather.outside) {
      return eye;
    }
    const center = this.crownAt()[2];
    const turn = ([x, y, z]: Vec): Vec => [x, center - z, y];
    return {at: add(turn(eye.at), HULL), look: add(turn(eye.look), HULL), up: [eye.up[0], -eye.up[2], eye.up[1]], tall: eye.tall};
  }

  private look(): Look {
    const {canvas, weather, time} = this, eye = this.outdoors();
    const shared = {
      ...this.camera(eye), ...this.colored(), uVeil: this.veil(), uTwist: this.weather.twist, uRest: this.cloth.rest, uCreases: this.creases.texture, uSunMap: this.sunMap.texture};
    return {eye, weather, time, size: [canvas.width, canvas.height], shared};
  }

  private colored() {
    return {uDyes: this.colors.flat(), uNext: this.next.flat(), uTurn: this.turn, uLetters: this.letters};
  }

  // The eye goes through the cloth of the stripe that looks at the person.
  private veil(): number[] {
    const [r, g, b] = this.next[0]!.map(c => Math.min(1, c * 1.5 + .05) ** (1 / 2.2)) as Vec;
    return [r, g, b, this.weather.veil];
  }

  private touching(steps: number) {
    const {hand} = this;
    return {uEye: this.eye.at, uRay: hand.ray, uStroke: scale(hand.stroke, 1 / Math.max(steps, 1)), uPress: hand.press};
  }

  private camera(eye = this.eye) {
    const {width, height} = this.canvas;
    return {
      uView: multiply(perspective(eye.tall, width / height, .08, 1600), view(eye.at, sub(eye.look, eye.at), eye.up)),
      uEye: eye.at, uSize: [width, height],
    };
  }

  private clear() {
    const {gl, device, canvas} = this;
    device.into(null, canvas.width, canvas.height);
    gl.clearColor(0, 0, 0, 1);
    gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
  }

  private drawOutside(away: Away) {
    const look = this.look();
    // The flat window hides everything behind it.
    if (look.weather.calm < 1) {
      away.drawSky(look);
    }
    this.clear();
    away.draw(look);
  }

  private air() {
    const w = this.weather;
    return {
      uTwist: w.twist, uSwells: SWELLS, uRipples: RIPPLES, uTime: this.time, uFront: w.front, uFill: w.fill, uUpright: w.upright,
      uFan: w.fan, uCrown: this.crownAt(),
    };
  }

  private crownAt(): Vec {
    return crown(smooth(14, 26, this.weather.front) * this.weather.fill, this.weather.upright, this.time);
  }

  private drawInside() {
    const {gl, device, canvas, weather: w} = this;
    const sun = unit(blend([.93, .30, .06], [.70, .36, .50], w.dawn));
    const day = w.dawn * w.dawn;
    const sunLight = scale(blend([1, .58, .30], [1, .85, .64], w.dawn), 1.75 * (.07 + .93 * day));
    const sky = scale(blend([.13, .14, .34], [.36, .58, .82], w.dawn), .24 + .5 * day);
    const ground = scale([.10, .17, .05], .04 + .5 * day);
    const mouth = scale(blend([.16, .22, .42], [1, .92, .80], w.dawn), .02 + .42 * day);
    const at = this.crownAt();
    const sunView = view(add(SUN_CENTER, scale(sun, 30)), scale(sun, -1), [0, 0, 1]);
    const inside = this.colors.map((c, i) => blend(c, this.next[i]!, clamp(this.turn / 24)));
    const light = {
      uSunMap: this.sunMap.texture, uSunView: sunView, uSunRange: [10, 50], uHalf: SUN_HALF, uSun: sun, uSunLight: sunLight,
      ...this.colored(), uSewn: w.sewn,
      uPassing: [-6.2, .30 * this.time % 30 - 5.5, 1.35, .10, 5.4, .22 * this.time % 30 - 3, .75, .07],
      uRoom: room(inside, sun, scale(sunLight, .56), scale(sky, .5)), uSky: scale(sky, .55), uGlow: ground, uMouth: mouth,
      uCrown: at, uTwist: w.twist, uFlame: scale([1, .46, .12], w.flame * 3.4),
      uExposure: w.exposure, uCloth: this.cloth.texture, uRest: this.cloth.rest, uTime: this.time,
    };

    gl.enable(gl.DEPTH_TEST);
    device.into(this.sunMap);
    gl.clearColor(1, 1, 1, 1);
    gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
    this.sunPass.use({...light, uCells: this.cells(FAR_CELLS)});
    device.draw(this.farSheet);
    device.mips(this.sunMap.texture);

    const camera = this.camera();
    this.haze = device.smaller(this.haze, canvas.width / 4, canvas.height / 4);
    gl.disable(gl.DEPTH_TEST);
    device.into(this.haze);
    this.hazePass.use({...light, ...camera, uCells: this.cells(FAR_CELLS), uMist: w.mist});
    device.draw(this.farSheet);

    this.clear();
    gl.enable(gl.DEPTH_TEST);
    const inner = {...light, ...camera, uHaze: this.haze.texture, uCreases: this.creases.texture, uVeil: this.veil()};
    this.clothPass.use({...inner, uCells: this.cells(CELLS), uCreased: w.creased});
    device.draw(this.sheet);
    this.crownPass.use(inner);
    device.draw(this.disc);
    if (this.ropePass) {
      this.ropePass.use({...inner, uKnots: this.line(at), uCord: CORD});
      device.draw(this.cord);
    }
    if (this.shown && this.wordsPass) {
      const {eye} = this, f = unit(sub(eye.look, eye.at)), side = unit(cross(f, eye.up)), top = cross(side, f);
      gl.disable(gl.DEPTH_TEST);
      gl.enable(gl.BLEND);
      gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
      this.wordsPass.use({
        ...inner, uWords: this.words.texture, uBox: this.words.box, uShown: smooth(0, 1, Math.abs(this.shown)), uInk: [1, .97, .90], uExposure: 1,
        uAhead: f, uRight: scale(side, eye.tall * canvas.width / canvas.height), uTop: scale(top, eye.tall)});
      device.draw(this.quad);
      gl.disable(gl.BLEND);
    }
  }

  private cells([columns, rows]: [number, number]) {
    return [ENVELOPE.columns / columns, (ENVELOPE.rows - 1) / rows];
  }

  // The crown line hangs from the disc, lies on the cloth and ends beside us.
  private line(from: Vec): Float32Array {
    const out = new Float32Array(128);
    const rise = 1 - smooth(0, 1, this.weather.upright), buried = 1 - smooth(6, 16, this.weather.front);
    // The person lets it go when the balloon stands up.
    const held = 1 - smooth(.06, .4, this.weather.upright);
    for (let i = 0; i < 32; i++) {
      const t = i / 31, y = mix(from[1] - .2, 1.2, t);
      const hang = Math.exp(-t * 7);
      const x = mix(from[0], .72 + .38 * Math.sin(y * .52 + .8) * t * (1 - t * .5) * 2, smooth(0, .35, t)) + .02 * Math.sin(y * 2.1 + this.time);
      const z = mix(.17 + .02 * Math.sin(y * 1.7), from[2], hang * .97 + .03) * rise - buried + (from[2] - 3.4 * t) * (1 - rise);
      out.set([x + 1.4 * t * (1 - rise), y, z, .011 * held], i * 4);
    }
    return out;
  }
}
