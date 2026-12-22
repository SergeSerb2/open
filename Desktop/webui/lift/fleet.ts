// The other balloons in the sky. They have the build of our mark: a round
// envelope with wide turned stripes, a thick hem, four ropes, a square basket
// with a round rim, and one lean for all of it.

import {FILM} from './light.js';
import type {Vec} from './math.js';
import {add} from './math.js';
import {DAY, EYE, HULL_SHAPE} from './outside.js';
import {SKY} from './sky.js';
import {FLAME} from './tokens.js';

interface Balloon {
  at: Vec;       // the middle of the mouth
  turn: number;
  lean: number;
  colors: [string, string, string];
}

export const FLEET: Balloon[] = [
  {at: [-62, 130, 6], turn: .4, lean: .15, colors: ['#1488c9', '#fff3dc', '#1488c9']},
  {at: [70, 190, -22], turn: 1.2, lean: .19, colors: ['#1488c9', '#fff3dc', '#24408f']},
  {at: [-150, 330, -40], turn: 2.2, lean: .13, colors: ['#1fa67a', '#ffb52b', '#1fa67a']},
  {at: [124, 420, 52], turn: .1, lean: .2, colors: ['#ff7a1a', '#fff3dc', '#e23b2e']},
  {at: [-34, 520, -78], turn: 1.9, lean: .16, colors: ['#24408f', '#ffb52b', '#24408f']},
  {at: [28, 760, 26], turn: 2.8, lean: .12, colors: ['#e23b2e', '#ffb52b', '#e23b2e']},
  {at: [23, 44, -19], turn: .7, lean: .17, colors: ['#e23b2e', '#ffb52b', '#fff3dc']},
  {at: [-30, 72, 10], turn: 1.4, lean: .22, colors: [FLAME, '#fff3dc', FLAME]},
  {at: [52, 260, 24], turn: 2.0, lean: .18, colors: ['#1fa67a', '#fff3dc', '#1fa67a']},
  {at: [44, 118, 30], turn: 0, lean: .14, colors: ['#ffb52b', '#fff3dc', '#ffb52b']},
  {at: [-88, 240, 44], turn: .9, lean: .2, colors: ['#ff7a1a', '#24408f', '#fff3dc']},
];

const GORES = 12;
const MOUTH = 1.85;
const HALF = 1.6;    // half the width of the basket at its rim
const RIM = -2.7;    // the height of the rim
const TALL = 2.1;

// The outline from the foot of the basket to the hem: how far out, how high,
// the way it looks, and what it is made of.
const WICKER = 0, EDGE = 1, DARK = 2, HEM = 3, CLOTH = 4;
type Cut = [number, number, number, number, number];

const cord = (out: number, up: number, thick: number, from: number, to: number, steps: number, made: number): Cut[] =>
    Array.from({length: steps + 1}, (_, i) => {
      const a = (from + (to - from) * i / steps) * Math.PI, c = Math.cos(a), s = Math.sin(a);
      return [out + thick * c, up + thick * s, c, s, made];
    });

const OUTLINE: Cut[] = [
  [0, RIM - TALL - .1, 0, -1, EDGE],
  ...cord(HALF * .8, RIM - TALL, HALF * .085, -.5, .4, 5, EDGE),
  [HALF * .79, RIM - TALL + .1, .98, -.17, WICKER],
  [HALF * .98, RIM - .12, .98, -.17, WICKER],
  ...cord(HALF * .98, RIM, HALF * .15, -.4, 1, 8, EDGE),
  [HALF * .8, RIM - .9, -1, 0, DARK],
  [0, RIM - 1, 0, 1, DARK],
  // From here the outline goes on inside the mouth.
  [0, 2.2, 0, -1, DARK],
  ...cord(MOUTH, 0, .2, 1, 2.4, 7, HEM),
];
const BODY = 28;
export const FLEET_COLUMNS = GORES * 6;
export const FLEET_ROWS = OUTLINE.length + BODY;

const list = (type: string, values: string[]) => `${type}[${OUTLINE.length}](${values.join(', ')})`;
const real = (x: number) => x.toFixed(4);

export const FLEET_VERTEX = `
layout(location = 0) in vec2 aCell;
${EYE}${HULL_SHAPE}
uniform vec4 uFleet[${FLEET.length}];
uniform vec4 uLeans[${FLEET.length}];
uniform vec3 uHues[${FLEET.length * 3}];
out vec3 vPlace;
out vec3 vNormal;
out vec2 vGore;
out float vMade;
flat out vec3 vHue[3];
const vec4 CUT[${OUTLINE.length}] = ${list('vec4', OUTLINE.map(c => `vec4(${c.slice(0, 4).map(real).join(', ')})`))};
const float MADE[${OUTLINE.length}] = ${list('float', OUTLINE.map(c => real(c[4])))};
void main() {
  for (int i = 0; i < 3; i++) vHue[i] = uHues[gl_InstanceID * 3 + i];
  int row = int(aCell.y);
  vec3 p;
  if (row < ${OUTLINE.length}) {
    vec4 cut = CUT[row];
    float a = aCell.x / ${FLEET_COLUMNS}. * 6.2831853;
    vec2 c = vec2(cos(a), sin(a)), way = c;
    vMade = MADE[row];
    if (vMade < 2.5) {
      // The basket is a square with round corners.
      vec2 six = c * c * c * c * c * c;
      c *= pow(six.x + six.y, -1. / 6.);
      way = normalize(c * c * c * c * c);
    }
    p = vec3(c * cut.x, cut.y);
    vNormal = vec3(way * cut.z, cut.w);
    vGore = vec2(aCell.x * ${real(14 / FLEET_COLUMNS)}, clamp((cut.y - ${real(RIM - TALL)}) / ${real(TALL)}, 0., 1.) * 7.);
  } else {
    p = hull(vec2(aCell.x, aCell.y - ${OUTLINE.length}.), vec2(${FLEET_COLUMNS}., ${BODY}.), ${GORES}., vNormal, vGore) * vec3(1.05, 1.05, .87);
    vMade = ${CLOTH}.;
  }
  vec4 at = uFleet[gl_InstanceID];
  float s = sin(at.w), k = cos(at.w);
  mat3 turn = mat3(k, s, 0., -s, k, 0., 0., 0., 1.);
  vec2 by = uLeans[gl_InstanceID].xy;
  vNormal = lean(turn * vNormal, by);
  vPlace = lean(turn * p, by) + at.xyz;
  gl_Position = uView * vec4(vPlace, 1.);
}`;

export const FLEET_CLOTH = FILM + EYE + SKY + DAY.replace('uniform vec3 uSunward;', '').replace('uniform float uNight;', '') + `
in vec3 vPlace;
in vec3 vNormal;
in vec2 vGore;
in float vMade;
flat in vec3 vHue[3];
uniform vec3 uCord;
uniform float uTime;
out vec4 outColor;
void main() {
  vec3 n = normalize(vNormal), ray = vPlace - uEye, dye;
  float far = length(ray), seam = 0.;
  if (vMade > 3.5) {
    int i = vHue[0] == vHue[2] ? int(mod(floor(vGore.x), 2.)) : int(mod(floor(vGore.x), 3.));
    seam = smoothstep(.05, .0, min(fract(vGore.x), 1. - fract(vGore.x)));
    dye = vHue[i] * (.72 + .28 * smoothstep(0., 2.5, vGore.y));
  } else if (vMade > 2.5) {
    dye = uCord;
  } else if (vMade > 1.5) {
    dye = vec3(.06, .022, .008);
  } else if (vMade > .5) {
    dye = vec3(.392, .080, .012);
  } else {
    // Seven rows of cane that go over and under.
    float row = floor(vGore.y), f = fract(vGore.y), fine = clamp(1.5 - fwidth(vGore.y) * 2., 0., 1.);
    float cane = sqrt(max(0., 4. * f * (1. - f))) * (.62 + .38 * sin((vGore.x + row) * 3.14159265));
    dye = vec3(.60, .235, .046) * mix(.72, .28 + .85 * cane, fine);
  }
  float lit = max(0., dot(n, uSunward)), behind = max(0., -dot(n, uSunward));
  vec3 c = dye * (1. - .3 * seam) * (uDaylight * lit * .92 + shell(n) + uDaylight * behind * .12);
  // At night each balloon glows when its own burner fires.
  if (uNight > 0. && vMade > 2.5) {
    float own = dot(vHue[0], vec3(3.1, 7.7, 5.3)) + dot(vHue[1], vec3(2.3, 4.1, 9.7));
    float fire = .85 + 1.3 * pow(max(0., sin(uTime * .8 + own * 6.)), 3.);
    c += dye * vec3(1.35, .95, .60) * uNight * fire * mix(1.15, .5, clamp(vGore.y / 7., 0., 1.));
  }
  outColor = vec4(film(mix(c, heaven(vec3(ray.xy / far, .05)), 1. - exp(-far * .0009))), 1.);
}`;

export interface Pose {
  at: Vec;
  turn: number;
  lean: number;
}

// The same lean as in the shader, for the ropes.
export const leaning = ([x, y, z]: Vec, by: number): Vec =>
    [x * Math.cos(by) + z * Math.sin(by), y, z * Math.cos(by) - x * Math.sin(by)];

// Each balloon floats a little on its own.
export const poses = (time: number, fleet = FLEET): Pose[] => fleet.map(({at, turn, lean}) => ({
  at: add(at, [0, 0, .5 * Math.sin(time * .21 + at[1])]),
  turn: turn + .05 * Math.sin(time * .13 + at[0]),
  lean: lean + .025 * Math.sin(time * .31 + at[0]),
}));

// Four ropes, from the corners of the basket into the hem.
export function ropes({at, turn, lean}: Pose): Array<[Vec, Vec]> {
  const place = (radius: number, angle: number, up: number) =>
      add(at, leaning([Math.cos(angle) * radius, Math.sin(angle) * radius, up], lean));
  return [.25, .75, 1.25, 1.75].map(corner => {
    const angle = turn + corner * Math.PI;
    return [place(HALF * 1.16, angle, RIM), place(MOUTH, angle, 0)];
  });
}
