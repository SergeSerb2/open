// The Lift world, live. The scene knows air, light, colors, a hand and an eye.
// It does not know the setup steps, so other pages can use it.

import {build} from './away.js';
import type {Away, Look} from './away.js';
import {Cloth, STEP, surface} from './cloth.js';
import {ENVELOPE, PLACE, RIPPLES, SWELLS, crown, room} from './envelope.js';
import {Device, FULL, nextFrame} from './gl.js';
import type {Grid, Program, Target} from './gl.js';
import {CLOTH, CROWN, CROWN_VERTEX, HAZE, SHADE, WORDS, WORDS_VERTEX, clothVertex} from './interior.js';
import {letters} from './letters.js';
import {CREASE_BAKE, SUN_FRAGMENT, sunVertex} from './light.js';
import {FLEET} from './fleet.js';
import {HULL, WIDE} from './outside.js';
import type {Vec} from './math.js';
import {add, blend, clamp, cross, multiply, perspective, scale, smooth, sub, unit, view} from './math.js';
import {STRIPES, dyes} from './tokens.js';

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
  lean: number;      // how far the wind leans the balloon, in radians
  calm: number;      // 1 is a flat sail with the true colors of the page
  night: number;     // outside: 0 is day, .5 is dusk, 1 is night with lit balloons
  page: number;      // which picture is on the sail; 1.5 is halfway from picture 1 to 2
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
    twist: .3, veil: 0, blind: 1, outside: false, wind: 1, lean: 0, calm: 0, night: 0, page: 0};
  // What the world outside is built with. A page can give the sail its own height
  // for each metre of width, and place the other balloons; there are always eleven.
  world: {shape?: number, others: typeof FLEET} = {others: FLEET};
  // The room is darker from the lower left corner on, where a page has its
  // words: how much, and how far it goes, in parts of the picture.
  shade = {deep: 0, across: 1, up: 1};
  eye: Eye = {at: [.35, 2.6, 1.75], look: [.1, 16, 4.1], up: [0, 0, 1], tall: .5956};
  time = 0;
  awake = false;  // true when all inside the balloon is ready

  private gl: WebGL2RenderingContext;
  private device: Device;
  private cloth: Cloth;
  private place: Program;
  private bake: Program;
  private sunPass: Program;
  private hazePass: Program;
  private clothPass: Program;
  private crownPass: Program;
  private wordsPass: Program|undefined;
  private shadePass: Program|undefined;
  private away: Away|undefined;
  private gone = false;
  private left: Generator<void, void>|undefined;
  private sheet: Grid;
  private farSheet: Grid;
  private disc: Grid;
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
    // A computer without a real GPU gets no context.
    const gl = canvas.getContext('webgl2', {alpha: false, antialias: true, depth: true, powerPreference: 'high-performance', failIfMajorPerformanceCaveat: true});
    if (!gl) {
      throw new Error('This computer has no WebGL2.');
    }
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
    this.sunMap = device.target(SUN_SIZE, SUN_SIZE, gl.RGBA16F, gl.LINEAR_MIPMAP_LINEAR, gl.CLAMP_TO_EDGE, true, 5);
    this.creases = device.target(1024, 1024, gl.RGBA8, gl.LINEAR_MIPMAP_LINEAR, gl.REPEAT);
    if (aniso) {
      gl.bindTexture(gl.TEXTURE_2D, this.creases.texture);
      gl.texParameterf(gl.TEXTURE_2D, aniso.TEXTURE_MAX_ANISOTROPY_EXT, 8);
    }
    this.words = {texture: device.texture(1, 1, gl.RGBA8, gl.LINEAR, gl.CLAMP_TO_EDGE), box: [0, 0, 0, 0]};
    this.letters = device.texture(1280, 1024, gl.R8, gl.LINEAR_MIPMAP_LINEAR, gl.CLAMP_TO_EDGE);
    this.sew(letters());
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

  // Does one piece of the work that is left, before a frame. A piece can hold
  // up the picture on a computer that never drew it before. So the page calls
  // this while nothing moves much. False means that all is ready.
  work(): boolean {
    this.left ??= this.pieces();
    return !this.left.next().done;
  }

  // Does all of the work that is left, one piece in each frame.
  async complete() {
    while (!this.gone && this.work()) {
      this.frame(0);
      await nextFrame();
    }
  }

  private *pieces(): Generator<void, void> {
    const {canvas, device, world} = this;
    this.cloth.wake();
    while (!device.ready()) {
      yield;
    }
    this.cloth.step(this.air(), 1);
    yield;
    this.wordsPass = device.program('words', WORDS_VERTEX, WORDS);
    this.shadePass = device.program('shade', WORDS_VERTEX, SHADE);
    while (!device.ready()) {
      yield;
    }
    // Draws the empty words once.
    this.shown = this.shown || -.001;
    yield;
    this.awake = true;
    yield;
    const away = yield* build(device, this.quad, WIDE * (world.shape ?? canvas.height / canvas.width), world.others);
    away.step(this.touching(1), this.weather, 0);
    yield;
    away.drawSky(this.look());
    for (const pass of away.passes(this.look())) {
      yield;
      device.into(null, canvas.width, canvas.height);
      pass();
    }
    this.away = away;
  }

  // The new colors run along the cloth, from the person to the crown.
  dye(colors: readonly string[]) {
    this.colors = this.next;
    this.next = dyes(colors);
    this.turn = -2;
  }

  // The picture on the sail: what the browser window shows after the setup.
  // weather.page goes through the pictures.
  show(picture: TexImageSource, width: number, height: number, page = 0) {
    this.away!.show(picture, width, height, page);
  }

  // Other letters on the cloth. Change them while weather.sewn is 0.
  sew(picture: OffscreenCanvas) {
    const {gl} = this;
    gl.bindTexture(gl.TEXTURE_2D, this.letters);
    gl.pixelStorei(gl.UNPACK_PREMULTIPLY_ALPHA_WEBGL, true);
    gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, 1280, 1024, gl.RED, gl.UNSIGNED_BYTE, picture);
    gl.pixelStorei(gl.UNPACK_PREMULTIPLY_ALPHA_WEBGL, false);
    gl.generateMipmap(gl.TEXTURE_2D);
  }

  // Words in the room. The box is left, bottom, width and height, from -1 to 1.
  // The page keeps the same words as real text for reading aids. Soft words come
  // slowly.
  say(words?: OffscreenCanvas, box: number[] = [], soft = true) {
    if (!words) {
      this.shown = -Math.abs(this.shown);
      return;
    }
    this.device.drop(this.words.texture);
    this.words = {texture: this.device.picture(words, words.width, words.height), box};
    this.shown = soft ? .001 : 1;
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
      uRoom: room(inside, sun, scale(sunLight, .56), scale(sky, .5)), uSky: scale(sky, .55), uGlow: ground, uMouth: mouth,
      uEarly: scale([1, .86, .74], .16 * (1 - w.dawn) ** 2),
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
    if (this.wordsPass && this.shadePass && (this.shown || this.shade.deep)) {
      const {eye, shade} = this, f = unit(sub(eye.look, eye.at)), side = unit(cross(f, eye.up)), top = cross(side, f);
      gl.disable(gl.DEPTH_TEST);
      gl.enable(gl.BLEND);
      gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
      this.shadePass.use({uBox: [-1, -1, 2 * shade.across, 2 * shade.up], uDeep: shade.deep});
      device.draw(this.quad);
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
}
