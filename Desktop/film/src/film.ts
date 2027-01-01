// The film: one picture for each frame number, and always the same one.
//
// The cloth has a memory, so a frame is reached by the same steps from the same
// start: advance() goes there without drawing. The part inside the balloon and
// the part outside each have their own start.

import {names, ready} from '../../site/src/names.js';
import {STEP} from '../../webui/lift/cloth.js';
import {Device, FULL} from '../../webui/lift/gl.js';
import type {Program, Target, Uniforms} from '../../webui/lift/gl.js';
import {mix, multiply, perspective, smooth, sub, view} from '../../webui/lift/math.js';
import type {Eye} from '../../webui/lift/scene.js';
import {BAR, COMPARE, FPS, OUT, cuts} from '../timeline.js';
import type {Cut, Title} from '../timeline.js';
import {NAMES, NOTE, facts, label, slotOf} from './compare.js';
import {BRIGHT, FINISH, WORDS, WORDS_VERTEX} from './cloths.js';
import {Indoors} from './indoors.js';
import type {Moment} from './moment.js';
import {at, moment} from './moment.js';
import {Outdoors, sunward} from './outdoors.js';
import type {Picture} from './outdoors.js';
import {Words} from './words.js';

export interface Quality {
  width: number;
  height: number;
  fine: boolean;      // the final film: 16 pictures where the eye is fast, 4 everywhere else
  blur: number;       // pictures for each frame while the shutter is open; 0: the timeline decides
  sheet: [number, number];
  far: [number, number];
  sky: number;        // the sky is this much smaller than the picture
}
const SHUTTER = .5;   // of a frame
const BEATS = BAR * FPS, COMPARE_AT = COMPARE.at;   // frames in a bar
const STEPS = Math.round(1 / FPS / STEP);
const PAPER = [.957, .925, .863];

class Film {
  private device: Device;
  private indoors: Indoors;
  private outdoors: Outdoors;
  private words: Words;
  private at = {inside: -1, outside: -1};
  private screen!: {frame: WebGLFramebuffer, picture: Target};
  private sum: Target;
  private bright: Target;
  private add: Program;
  private brightPass: Program;
  private finish: Program;
  private clear: WebGLTexture;
  private pictures = new Map<string, Picture>();

  constructor(private canvas: HTMLCanvasElement, private q: Quality, private cut: Cut) {
    [canvas.width, canvas.height] = [q.width, q.height];
    const gl = canvas.getContext('webgl2', {alpha: false, antialias: false, depth: false, preserveDrawingBuffer: true})!;
    gl.getExtension('EXT_color_buffer_float');
    const device = this.device = new Device(gl);
    const letters = device.texture(1280, 1024, gl.R8, gl.LINEAR_MIPMAP_LINEAR, gl.CLAMP_TO_EDGE);
    gl.pixelStorei(gl.UNPACK_PREMULTIPLY_ALPHA_WEBGL, true);
    gl.bindTexture(gl.TEXTURE_2D, letters);
    gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, 1280, 1024, gl.RED, gl.UNSIGNED_BYTE, ready(names));
    gl.generateMipmap(gl.TEXTURE_2D);
    // The flag also changes tables of numbers, such as the measures of the cloth.
    gl.pixelStorei(gl.UNPACK_PREMULTIPLY_ALPHA_WEBGL, false);
    this.indoors = new Indoors(device, letters, q.sheet, q.far);
    this.outdoors = new Outdoors(device, this.pictures, {rest: this.indoors.cloth.rest, creases: this.indoors.creases.texture, letters}, q.sky);
    this.words = new Words(q.width, q.height, this.compared(cut));
    this.add = device.program('add', FULL, `in vec2 vAt; uniform sampler2D uPicture; uniform float uPart; out vec4 outColor; void main() { outColor = textureLod(uPicture, vAt, 0.) * uPart; }`);
    this.brightPass = device.program('bright', FULL, BRIGHT);
    this.finish = device.program('finish', FULL, FINISH);
    void WORDS; void WORDS_VERTEX;
    this.sum = device.target(q.width, q.height, gl.RGBA16F, gl.LINEAR_MIPMAP_LINEAR, gl.CLAMP_TO_EDGE);
    this.bright = device.target(Math.ceil(q.width / 4), Math.ceil(q.height / 4), gl.RGBA16F, gl.LINEAR_MIPMAP_LINEAR, gl.CLAMP_TO_EDGE);
    this.clear = device.texture(1, 1, gl.RGBA8, gl.LINEAR, gl.CLAMP_TO_EDGE);
    this.screens();
  }

  // The picture with smooth edges: four samples in each pixel, then one.
  private screens() {
    const {device, device: {gl}, q} = this, frame = gl.createFramebuffer();
    gl.bindFramebuffer(gl.FRAMEBUFFER, frame);
    for (const [format, place] of [[gl.RGBA8, gl.COLOR_ATTACHMENT0], [gl.DEPTH_COMPONENT24, gl.DEPTH_ATTACHMENT]] as const) {
      const buffer = gl.createRenderbuffer();
      gl.bindRenderbuffer(gl.RENDERBUFFER, buffer);
      gl.renderbufferStorageMultisample(gl.RENDERBUFFER, 4, format, q.width, q.height);
      gl.framebufferRenderbuffer(gl.FRAMEBUFFER, place, gl.RENDERBUFFER, buffer);
    }
    this.screen = {frame, picture: device.target(q.width, q.height, gl.RGBA8, gl.LINEAR, gl.CLAMP_TO_EDGE)};
  }

  async load(list: string[]) {
    const {gl} = this.device;
    await Promise.all(list.map(async name => {
      const image = new Image();
      image.src = `pictures/${name}.png`;
      await image.decode();
      gl.pixelStorei(gl.UNPACK_PREMULTIPLY_ALPHA_WEBGL, true);
      const [width, height] = [image.naturalWidth, image.naturalHeight], texture = this.device.picture(image, width, height);
      const aniso = gl.getExtension('EXT_texture_filter_anisotropic');
      if (aniso) {
        gl.texParameterf(gl.TEXTURE_2D, aniso.TEXTURE_MAX_ANISOTROPY_EXT, 8);
      }
      gl.pixelStorei(gl.UNPACK_PREMULTIPLY_ALPHA_WEBGL, false);
      this.pictures.set(name, {texture, width, height});
    }));
    this.tags();
    while (!this.device.ready()) {
      await new Promise(done => setTimeout(done, 20));
    }
    this.indoors.prepare();
    this.outdoors.prepare();
  }

  // The words of a cut, with those of the comparison.
  private compared(cut: Cut): Title[] {
    const start = cut.parts.find(p => p.moment)?.at;
    if (start === undefined) {
      return cut.titles;
    }
    const wide = {x: .045, y: .90, size: .066}, tall = {x: .07, y: .068, size: .040};
    return [...cut.titles, ...facts.map((f, k): Title => ({from: start + slotOf(k)[0] + (k ? .04 : -.04), to: start + slotOf(k)[1] - (k + 1 < facts.length ? 0 : .06), lines: [f.line], ink: 'dark', wide, tall})),
      {from: start, to: start + slotOf(facts.length - 1)[1] - .06, lines: [], small: [NOTE], note: true, ink: 'dark', wide: {x: .045, y: .955, size: .05}, tall: {x: .07, y: .972, size: .05}}];
  }

  // The small sails that carry a name and a number.
  private tags() {
    facts.forEach((fact, k) => NAMES.forEach((name, i) => {
      const [width, height] = [1024, 512], canvas = new OffscreenCanvas(width, height), pen = canvas.getContext('2d')!;
      pen.fillStyle = i ? '#f1e7d4' : '#ff5a1f';
      pen.fillRect(0, 0, width, height);
      pen.fillStyle = i ? '#2a2118' : '#fff6e6';
      pen.textAlign = 'center';
      const write = (text: string, size: number, y: number) => {
        pen.font = `400 ${size}px "Dela Gothic One"`;
        pen.font = `400 ${Math.min(size, size * 900 / pen.measureText(text).width)}px "Dela Gothic One"`;
        pen.fillText(text, width / 2, y);
      };
      write(name, 170, 205);
      write(label(fact, i), 200, 430);
      this.pictures.set(`tag-${k}-${i}`, {texture: this.upload(canvas), width, height});
    }));
  }

  private now(frame: number): Moment {
    return moment(frame / FPS, this.cut);
  }

  // Takes the cloth to this frame. A "rough" way starts a moment before the frame:
  // good for a look at the composition, never for the film.
  advance(frame: number, rough = false) {
    const {gl} = this.device, inside = this.now(frame).bar < OUT, side = inside ? 'inside' : 'outside', start = inside ? 0 : this.leaves();
    let from = this.at[side];
    gl.disable(gl.DEPTH_TEST);
    gl.disable(gl.BLEND);
    if (rough && (from < 0 || frame < from || frame - from > 60)) {
      from = -1;
    }
    if (from > frame) {
      throw new Error('The film only runs forward.');
    }
    if (from < 0) {
      from = rough ? Math.max(start, frame - (inside ? 14 : 60)) : start;
      const m = this.now(from);
      if (inside) {
        this.indoors.begin(rough ? m : at(0, 0, 0, this.cut, -COMPARE_AT));
      } else {
        for (let i = 0; i < 2; i++) {
          this.outdoors.step({...m, calm: 1});
        }
      }
      if (!rough) {
        this.skip(inside ? 0 : OUT, m.bar);
      }
    }
    for (let i = from + 1; i <= frame; i++) {
      const before = this.now(i - 1).bar, bar = this.now(i).bar;
      if (bar - before > 3 / BEATS) {
        this.skip(before, bar);
        continue;
      }
      for (let k = 0; k < STEPS; k++) {
        const m = this.now(i - 1 + (k + 1) / STEPS);
        inside && m.bar < OUT ? this.indoors.step(m) : inside || this.outdoors.step(m);
      }
    }
    this.at[side] = frame;
  }

  // The first frame of this cut that is outside the balloon.
  private leaves(): number {
    const {parts} = this.cut, i = parts.findIndex((p, k) => p.from + (parts[k + 1]?.at ?? 99) - p.at > OUT);
    return Math.ceil((parts[i]!.at + Math.max(0, OUT - parts[i]!.from)) * BEATS - 1e-6);
  }

  // A short cut leaves out parts of the story. The cloth lives through them.
  private skip(from: number, to: number) {
    for (let i = 1; i <= Math.round((to - from) * BEATS) * STEPS; i++) {
      const bar = from + i / STEPS / BEATS, m = at(Math.min(bar, to), bar, bar * BAR, this.cut, bar - COMPARE_AT);
      m.bar < OUT ? this.indoors.step(m) : this.outdoors.step(m);
    }
  }

  private camera = (eye: Eye): Uniforms => ({
    uView: multiply(perspective(eye.tall, this.q.width / this.q.height, .06, 1600), view(eye.at, sub(eye.look, eye.at), eye.up)), uEye: eye.at, uSize: [this.q.width, this.q.height]});

  private upload(source: OffscreenCanvas): WebGLTexture {
    const {gl} = this.device;
    gl.pixelStorei(gl.UNPACK_PREMULTIPLY_ALPHA_WEBGL, true);
    const texture = this.device.picture(source, source.width, source.height);
    gl.pixelStorei(gl.UNPACK_PREMULTIPLY_ALPHA_WEBGL, false);
    return texture;
  }

  draw(frame: number) {
    const {device, device: {gl}, q, screen} = this, size: [number, number] = [q.width, q.height];
    const m0 = this.now(frame), title = this.words.title(m0) ? this.upload(this.words.canvas) : undefined;
    const into = () => {
      gl.bindFramebuffer(gl.FRAMEBUFFER, screen.frame);
      gl.viewport(0, 0, ...size);
    };
    device.into(this.sum);
    gl.clearColor(0, 0, 0, 0);
    gl.clear(gl.COLOR_BUFFER_BIT);
    const fast = this.cut.fast.find(f => m0.film >= f.from && m0.film < f.to)?.pictures, blur = q.blur || (q.fine ? (fast ? 16 : 4) : fast ?? 1);
    for (let i = 0; i < blur; i++) {
      let m = this.now(frame + i / blur * SHUTTER);
      if (m.outside !== m0.outside) {
        m = m0;
      }
      if (m.outside) {
        this.outdoors.lit = sunward(m0.high, m0.round);
        this.outdoors.draw(m, into, this.camera, size, title);
      } else {
        this.indoors.draw(m, into, this.camera(m.eye), size);
      }
      gl.bindFramebuffer(gl.READ_FRAMEBUFFER, screen.frame);
      gl.bindFramebuffer(gl.DRAW_FRAMEBUFFER, screen.picture.frame);
      gl.blitFramebuffer(0, 0, ...size, 0, 0, ...size, gl.COLOR_BUFFER_BIT, gl.NEAREST);
      gl.disable(gl.DEPTH_TEST);
      device.into(this.sum);
      gl.enable(gl.BLEND);
      gl.blendFunc(gl.ONE, gl.ONE);
      this.add.use({uPicture: screen.picture.texture, uPart: 1 / blur});
      device.fill();
      gl.disable(gl.BLEND);
    }
    device.mips(this.sum.texture);
    device.into(this.bright);
    this.brightPass.use({uPicture: this.sum.texture});
    device.fill();
    device.mips(this.bright.texture);

    const wide = q.width > q.height, k = smooth(0, 1, m0.icon);
    const place = wide ? [mix(.5, .335, k), mix(.5, .5, k), mix(.5, .20, k), 0] : [.5, mix(.5, .58, k), mix(.5, .13, k), 0];
    const name = this.words.name(m0, wide ? .475 : .5, wide ? .545 : .70, wide ? .20 : .085, !wide) ? this.upload(this.words.canvas) : undefined;
    device.into(null, ...size);
    this.finish.use({
      uPicture: this.sum.texture, uBright: this.bright.texture, uWords: name ?? (!m0.outside && title || this.clear), uBloom: m0.outside ? mix(.12, 1.5, m0.night) + m0.early * .22 : mix(1, .35, m0.dawn), uQuiet: m0.outside ? 0 : smooth(4.8, 5.05, m0.bar) * (1 - smooth(5.8, 6, m0.bar)),
      uAspect: q.width / q.height, uFrame: frame % 97, uIcon: m0.icon, uWhite: m0.white, uPlace: place, uPaper: PAPER});
    device.fill();
    for (const texture of [title, name]) {
      if (texture) {
        device.drop(texture);
      }
    }
  }

  async picture(type: string, quality?: number): Promise<string> {
    const blob = await new Promise<Blob>(done => this.canvas.toBlob(b => done(b!), type, quality));
    const bytes = new Uint8Array(await blob.arrayBuffer());
    let text = '';
    for (let i = 0; i < bytes.length; i += 32768) {
      text += String.fromCharCode(...bytes.subarray(i, i + 32768));
    }
    return btoa(text);
  }
}

let film: Film;
Object.assign(window, {
  frames: (name: string) => cuts[name]!.bars * BEATS,
  async begin(q: Quality, pictures: string[], name: string) {
    await Promise.all(['400 100px "Dela Gothic One"', '500 20px "Instrument Sans"'].map(f => document.fonts.load(f)));
    film = new Film(document.querySelector('canvas')!, q, cuts[name]!);
    await film.load(pictures);
  },
  async shot(frame: number, type: string, quality?: number, rough = false) {
    film.advance(frame, rough);
    film.draw(frame);
    return film.picture(type, quality);
  },
});
