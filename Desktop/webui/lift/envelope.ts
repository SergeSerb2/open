// The balloon, lying on its side with the mouth toward the person: x is right,
// y runs from the mouth to the crown, z is up. Sizes are metres.

import type {Weave} from './cloth.js';
import type {Vec} from './math.js';
import {dot, mix, noise, smooth} from './math.js';

export const GORES = 16;
export const COLUMNS = GORES * 12;
export const ROWS = 160;
export const LENGTH = 22.3;
export const CROWN = 1.25;
export const PIVOT = .6;

const PROFILE: Array<[number, number]> = [
  [0, 1.75], [.08, 2.6], [.2, 4.4], [.36, 6.5], [.54, 7.9], [.68, 8.2], [.82, 7.35], [.93, 4.9], [.98, 2.5], [1, CROWN]];
const DISTANCE: Array<[number, number]> = [[0, 0], [.5, 13], [.8, 19.6], [.94, 21.6], [1, LENGTH]];

// A smooth line through the points that never overshoots them.
function smoothly(points: Array<[number, number]>, x: number): number {
  const steps = points.slice(1).map(([px, py], i) => (py - points[i]![1]) / (px - points[i]![0]));
  const slope = (i: number) => {
    const a = steps[i - 1], b = steps[i];
    if (a === undefined || b === undefined) {
      return (a ?? b)!;
    }
    return a * b <= 0 ? 0 : 2 * a * b / (a + b);
  };
  let i = 1;
  while (i < points.length - 1 && points[i]![0] < x) {
    i++;
  }
  const [x0, y0] = points[i - 1]!, [x1, y1] = points[i]!, w = x1 - x0, t = (x - x0) / w;
  return (1 + 2 * t) * (1 - t) ** 2 * y0 + t * (1 - t) ** 2 * w * slope(i - 1) + t * t * (3 - 2 * t) * y1 + t * t * (t - 1) * w * slope(i);
}

// Radius and distance from the mouth for a place t between mouth and crown.
export const profile = (t: number) => ({radius: smoothly(PROFILE, t), y: smoothly(DISTANCE, t)});

const rest = new Float32Array(ROWS * 4);
for (let j = 0, length = 0; j < ROWS; j++) {
  const {radius, y} = profile(j / (ROWS - 1));
  if (j) {
    length += Math.hypot(radius - rest[j * 4 - 4]!, y - rest[j * 4 - 3]!);
  }
  rest.set([radius, y, length, 2 * Math.PI * radius / COLUMNS * 1.02], j * 4);
}
export const REACH = rest[ROWS * 4 - 2]!;

const random = noise(4);
const waves = (count: number, frequency: [number, number], turns: [number, number]) =>
    new Float32Array(Array.from({length: count}, () => [
      frequency[0] + random() * (frequency[1] - frequency[0]), Math.floor(turns[0] + random() * (turns[1] - turns[0])),
      random() * 6.28, .4 + random() * .6]).flat());
export const SWELLS = waves(12, [.5, 2.2], [1, 6]);
export const RIPPLES = waves(16, [3, 9], [8, 30]);

// Where the crown ring is. The cloth hangs from it, the disc fills it. It
// stays off the grass, so the stripes reach it in smooth lines.
export function crown(lift: number, upright: number, time: number): Vec {
  return [.05 * Math.sin(time * .7), LENGTH, mix(1.9 + 2.3 * lift, 3.25, upright) + .04 * Math.sin(time * 1.1)];
}

const SHAPE = `
uniform vec4 uSwells[12];
uniform vec4 uRipples[16];
uniform float uTime;
uniform float uFront;
uniform float uFill;
uniform float uUpright;
uniform float uTwist;
uniform vec3 uCrown;
const float PI = 3.14159265;
float air(float y) { return uFill * smoothstep(0., 8., uFront - y); }
vec3 shape(ivec2 c, vec4 rest) {
  float t = float(c.y) / float(ROWS - 1), y = rest.y;
  float seat = -PI + 2. * PI * float(c.x) / float(COLUMNS);
  // The stripes turn around the balloon. The letters are where they stay upright.
  float a = seat + uTwist * (t - ${PIVOT});
  float fill = air(y);
  if (c.y == ROWS - 1) return uCrown + vec3(sin(a), 0., cos(a)) * ${CROWN};
  float g = seat / (2. * PI) * ${GORES}. + .5;
  float bulge = pow(abs(sin(PI * g)), .75);
  float r = rest.x * (.95 + .075 * bulge);
  float swell = 0., ripple = 0.;
  for (int i = 0; i < 12; i++) {
    vec4 w = uSwells[i];
    swell += w.w * sin(w.x * y * .55 + w.y * a + w.z - uTime * (1.1 + .25 * w.x));
  }
  for (int i = 0; i < 16; i++) {
    vec4 w = uRipples[i];
    ripple += w.w * sin(w.x * y * .6 + w.y * a + w.z - uTime * 2.2);
  }
  swell /= 6.;
  ripple /= 8.;
  float low = clamp(-cos(a), 0., 1.);
  // The last metres before the crown are tight: no folds around the point.
  float tidy = smoothstep(15., 20., y);
  float slack = (1. - fill) * (.35 + .65 * (1. - low)) * (1. - tidy);
  r += (swell * (.10 + .95 * slack) * min(1., r / 4.) + ripple * (.035 + .13 * slack) * (.4 + .6 * bulge)) * (1. - tidy);
  vec3 p = vec3(sin(a) * r * (1. + .14 * (1. - fill)), y, cos(a) * r * mix(.62, 1., fill));
  float floorAt = mix(-2.05, -9.5, uUpright) - .10 * ripple * (1. - low);
  p.z += (uCrown.z - 2.05) * smoothstep(12., 21.5, y);
  p.z = floorAt + .9 * log(1. + exp((p.z - floorAt) / .9)) + 2.05;
  // Without air the cloth is a low tunnel. The crew holds a line along its top.
  float loose = 1. - smoothstep(.04, .62, fill);
  float x = sin(a) * rest.x * .7;
  float ridge = .42 + (1.42 + .2 * swell + .75 * smoothstep(8., 20., y)) * exp(-x * x / 2.6) + .2 * swell + .10 * ripple;
  vec3 flat_ = vec3(x, y, mix(.03 + .05 * abs(ripple), ridge, smoothstep(-.25, .25, cos(a))));
  loose *= smoothstep(.6, 5., y) * (1. - tidy);
  return mix(p, flat_, loose);
}`;

export const ENVELOPE: Weave = {
  columns: COLUMNS,
  rows: ROWS,
  wrap: true,
  rest,
  move: SHAPE + `
uniform vec3 uEye;
uniform vec3 uRay;
uniform vec3 uStroke;
uniform float uPress;
uniform float uFan;
const float H = 1. / 120.;
vec4 move(ivec2 c, vec3 now, vec3 before, vec4 rest) {
  vec3 goal = shape(c, rest);
  if (c.y == 0 || c.y == ROWS - 1) return vec4(goal, 0.);
  float fill = air(rest.y);
  vec3 out_ = -across(c);
  vec3 speed = (now - before) / H;
  float hang = 1. - uUpright;
  vec3 force = vec3(0., 0., -4.2 * hang);
  force += out_ * 5.5 * fill;
  // The fan blows along the tunnel. The gusts are longer than the ripples.
  float a = float(c.x) / float(COLUMNS) * 6.2832;
  float gust = sin(rest.y * .8 - uTime * 5.1 + sin(a * 2. + uTime * 1.3) * 1.7) * .6
             + sin(rest.y * 1.9 - uTime * 8.3 + a * 3.) * .4;
  float edge = smoothstep(9., 0., abs(uFront - rest.y - 3.)) * uFan;
  vec3 wind = vec3(.8 * sin(a + uTime), 3., 1.4 * gust) * uFan * (.25 + .4 * (1. - fill)) + out_ * gust * (1.2 + 9. * edge) * uFan;
  force += out_ * dot(out_, wind - speed) * 2.6 - speed * .35;
  vec3 p = now + (now - before) + force * H * H;
  // The seams and the crew keep the balloon in place.
  float down = smoothstep(.55, .95, -cos(a - PI)) * hang;
  p = mix(p, goal, mix(.010, mix(.022, .10, down), fill));
  // The hand: a push along the line of sight, and a drag along the cloth. The
  // ring of the crown holds, so nothing bends around the point.
  vec3 to = now - uEye;
  float far = dot(to, uRay);
  float off = length(to - uRay * far);
  float reach = .35 + .105 * far;
  float hand = exp(-off * off / (reach * reach)) * step(0., far) * uPress * (1. - smoothstep(12., 19., rest.y));
  p += (uRay * .0052 * far + uStroke * far * .35) * hand;
  // The cloth lies on the grass, and on the person.
  vec3 head = p - uEye;
  float near = length(head);
  float room = .62;
  if (near < room) p = uEye + head * (room / max(near, 1e-3));
  float top = step(0., cos(a - PI));
  float ground = mix(.02 + top * .10, -30., uUpright);
  if (p.z < ground) {
    p.z = ground;
    p.xy = mix(p.xy, now.xy, .5);
  }
  return vec4(p, 1.);
}`,
};

export const PLACE = `
#define COLUMNS ${COLUMNS}
#define ROWS ${ROWS}
uniform sampler2D uRest;
out vec4 outPoint;
${SHAPE}
void main() {
  ivec2 c = ivec2(gl_FragCoord.xy);
  outPoint = vec4(shape(c, texelFetch(uRest, ivec2(c.y, 0), 0)), c.y == 0 || c.y == ROWS - 1 ? 0. : 1.);
}`;

// The light inside: what the lit stripes throw into the room, as a constant and
// three directions. This is why a new color changes the whole room.
export function room(dyes: readonly Vec[], sun: Vec, light: Vec, sky: Vec): Float32Array {
  const out = new Float32Array(12);
  for (let g = 0; g < GORES; g++) {
    const a = (g - GORES / 2) / GORES * 2 * Math.PI;
    const dye = dyes[(g + GORES) % dyes.length]!;
    for (const [tilt, share] of [[-.35, .3], [.05, .4], [.5, .3]] as const) {
      const n: Vec = [Math.sin(a) * Math.cos(tilt), Math.sin(tilt), Math.cos(a) * Math.cos(tilt)];
      const lit = Math.max(0, dot(n, sun)), open = smooth(-.5, .6, n[2]);
      for (let k = 0; k < 3; k++) {
        const glow = dye[k]! ** 1.15 * (lit * light[k]! + open * sky[k]!) * share / GORES;
        out[k]! += glow;
        for (let d = 0; d < 3; d++) {
          out[3 + d * 3 + k]! += glow * n[d]! * 1.5;
        }
      }
    }
  }
  return out;
}
