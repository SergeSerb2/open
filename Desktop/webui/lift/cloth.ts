// Cloth on the GPU. Each texel is one point of the cloth: position and mobility
// (0 is held, 1 is free). A step moves the points, then relaxes the threads
// between them, so the cloth keeps its size, folds where it is loose and
// passes a push on to its neighbours.

import type {Device, Program, Target} from './gl.js';
import {FULL} from './gl.js';

export interface Weave {
  columns: number;
  rows: number;
  wrap: boolean;
  // One RGBA row per cloth row: two free values, length from the first row in
  // metres, distance between two columns in metres.
  rest: Float32Array;
  // GLSL: vec4 move(ivec2 cell, vec3 now, vec3 before, vec4 rest)
  move: string;
}

export const STEP = 1 / 120;

export class Cloth {
  readonly rest: WebGLTexture;
  private states: Target[];
  private move: Program|undefined;
  private relax: Program|undefined;
  private moves = false;

  constructor(private device: Device, private name: string, readonly weave: Weave) {
    const {gl} = device, {columns, rows} = weave;
    this.rest = device.texture(rows, 1, gl.RGBA32F, gl.NEAREST, gl.CLAMP_TO_EDGE, weave.rest);
    this.states = Array.from({length: 4}, () =>
        device.target(columns, rows, gl.RGBA32F, gl.NEAREST, gl.CLAMP_TO_EDGE));
  }

  // Builds the two passes that move the cloth. A still picture does without.
  wake() {
    const {device, name, weave} = this;
    this.move = device.program(name + ' move', FULL, neighbours(weave) + `
uniform sampler2D uBefore;
out vec4 outPoint;
vec3 across(ivec2 c) {
  vec3 a = point(c + ivec2(1, 0)).xyz - point(c - ivec2(1, 0)).xyz;
  vec3 b = point(c + ivec2(0, 1)).xyz - point(c - ivec2(0, 1)).xyz;
  vec3 n = cross(a, b);
  return n / max(length(n), 1e-6);
}
${weave.move}
void main() {
  ivec2 c = ivec2(gl_FragCoord.xy);
  outPoint = move(c, texelFetch(uNow, c, 0).xyz, texelFetch(uBefore, c, 0).xyz, texelFetch(uRest, ivec2(c.y, 0), 0));
}`);
    this.relax = device.program(name + ' relax', FULL, neighbours(weave) + `
out vec4 outPoint;
vec3 pull;
float held;
void thread(ivec2 c, ivec2 o, vec4 p, vec4 here, float push) {
  if (!inside(c.y + o.y)) return;
  vec4 q = point(c + o);
  vec4 there = texelFetch(uRest, ivec2(c.y + o.y, 0), 0);
  float span = length(vec2(float(o.x) * .5 * (here.w + there.w), there.z - here.z));
  vec3 d = q.xyz - p.xyz;
  float l = max(length(d), 1e-5), e = l - span;
  float k = e > 0. ? 1. : push;
  pull += d * (e / l) * k * p.w / (p.w + q.w + 1e-5);
  held += k;
}
void main() {
  ivec2 c = ivec2(gl_FragCoord.xy);
  vec4 p = texelFetch(uNow, c, 0);
  vec4 here = texelFetch(uRest, ivec2(c.y, 0), 0);
  pull = vec3(0.);
  held = .001;
  // Near the crown there is more cloth than way. It gathers without a push,
  // or it would fold at each row of points.
  float stiff = 1. - smoothstep(9., 14., here.y);
  if (p.w > 0.) {
    for (int i = 0; i < 4; i++) {
      ivec2 s = ivec2(i == 0 ? 1 : i == 1 ? -1 : 0, i == 2 ? 1 : i == 3 ? -1 : 0);
      thread(c, s, p, here, i < 2 ? .35 : .03 * stiff);
      thread(c, s * 2, p, here, i < 2 ? .12 : .04 * stiff);
      thread(c, s * 7, p, here, 0.);
      thread(c, ivec2(i < 2 ? 1 : -1, (i & 1) == 0 ? 1 : -1), p, here, .08 * stiff);
    }
  }
  outPoint = vec4(p.xyz + pull * (1.35 / max(held, 3.)), p.w);
}`);
  }

  get texture(): WebGLTexture {
    return this.states[0]!.texture;
  }

  get awake(): boolean {
    const {parallel} = this.device;
    return this.moves ||= !!this.move?.ready(parallel) && !!this.relax?.ready(parallel);
  }

  // Puts every point at its place in a start shape. The program writes outPoint.
  begin(place: Program, values: Parameters<Program['use']>[0]) {
    for (const state of this.states.slice(0, 2)) {
      this.device.into(state);
      place.use({...values, uRest: this.rest});
      this.device.fill();
    }
  }

  // Until the two passes are ready, the cloth keeps its shape.
  step(values: Parameters<Program['use']>[0], rounds: number) {
    const {device} = this;
    if (!this.awake) {
      return;
    }
    const [now, before, a, b] = this.states as [Target, Target, Target, Target];
    device.into(a);
    this.move!.use({...values, uNow: now.texture, uBefore: before.texture, uRest: this.rest});
    device.fill();
    let from = a, to = b;
    for (let i = 0; i < rounds; i++) {
      device.into(to);
      this.relax!.use({uNow: from.texture, uRest: this.rest});
      device.fill();
      [from, to] = [to, from];
    }
    this.states = [from, now, to, before];
  }
}

const neighbours = ({columns, rows, wrap}: Weave) => `
#define COLUMNS ${columns}
#define ROWS ${rows}
uniform sampler2D uNow;
uniform sampler2D uRest;
bool inside(int row) { return row >= 0 && row < ROWS; }
vec4 point(ivec2 c) {
  ${wrap ? 'c.x = (c.x + COLUMNS) % COLUMNS;' : 'c.x = clamp(c.x, 0, COLUMNS - 1);'}
  c.y = clamp(c.y, 0, ROWS - 1);
  return texelFetch(uNow, c, 0);
}`;

// For drawing: a smooth surface through the points, with its two directions.
export const surface = ({columns, rows, wrap}: Weave) => `
uniform sampler2D uCloth;
uniform sampler2D uRest;
vec4 weights(float t) {
  float s = 1. - t;
  return vec4(s * s * s, 4. - 6. * t * t + 3. * t * t * t, 4. - 6. * s * s + 3. * s * s * s, t * t * t) / 6.;
}
vec4 slopes(float t) {
  float s = 1. - t;
  return vec4(-s * s, 3. * t * t - 4. * t, 1. + 2. * t - 3. * t * t, t * t) * .5;
}
// Past the rim the cloth goes on straight, so the rim stays where it is held.
vec3 upright(int x, int y) {
  int cy = clamp(y, 0, ${rows - 1});
  vec3 p = texelFetch(uCloth, ivec2(x, cy), 0).xyz;
  return y == cy ? p : 2. * p - texelFetch(uCloth, ivec2(x, 2 * cy - y), 0).xyz;
}
vec3 knot(int x, int y) {
  ${wrap ? `x = (x + ${columns}) % ${columns};` : ''}
  int cx = clamp(x, 0, ${columns - 1});
  vec3 p = upright(cx, y);
  return x == cx ? p : 2. * p - upright(2 * cx - x, y);
}
void drape(vec2 cell, out vec3 place, out vec3 along, out vec3 up) {
  vec2 base = floor(cell), f = cell - base;
  vec4 wx = weights(f.x), wy = weights(f.y), dx = slopes(f.x), dy = slopes(f.y);
  place = along = up = vec3(0.);
  for (int j = 0; j < 4; j++) {
    vec3 row = vec3(0.), rise = vec3(0.);
    for (int i = 0; i < 4; i++) {
      vec3 p = knot(int(base.x) + i - 1, int(base.y) + j - 1);
      row += p * wx[i];
      rise += p * dx[i];
    }
    place += row * wy[j];
    along += rise * wy[j];
    up += row * dy[j];
  }
}
vec4 rested(float row) {
  float r = clamp(row, 0., ${rows - 1}.);
  int a = int(r);
  return mix(texelFetch(uRest, ivec2(a, 0), 0), texelFetch(uRest, ivec2(min(a + 1, ${rows - 1}), 0), 0), r - float(a));
}`;
