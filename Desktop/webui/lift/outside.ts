// Balloons, ropes and the sail, seen from outside. Here z is up and the person
// looks along y.

import type {Weave} from './cloth.js';
import {GORES, PIVOT, ROWS} from './envelope.js';
import {FILM, NYLON} from './light.js';
import type {Vec} from './math.js';

export const HULL: Vec = [0, 1.2, 5.9];  // the mouth of the person's balloon
export const RING: Vec = [0, 1.2, 4.75];
export const WIDE = 11.2;
export const HEM = 8;  // rows of points around the hem
export const EYELETS = [.012, .18, .34, .5, .66, .82, .988];

export const EYE = `
uniform mat4 uView;
uniform vec3 uEye;`;

export const HULL_SHAPE = `
uniform sampler2D uRest;
uniform float uTwist;
// The wind leans a balloon together with its ropes.
vec3 lean(vec3 p, vec2 by) { return vec3(p.x * by.x + p.z * by.y, p.y, p.z * by.x - p.x * by.y); }
// The thick hem around the mouth. t runs from its inner side to its top.
vec3 hem(float a, float t, float mouth, float thick, out vec3 normal) {
  float turn = 3.14159265 * (1. + 1.4 * t);
  normal = vec3(vec2(cos(a), sin(a)) * cos(turn), sin(turn));
  return vec3(vec2(cos(a), sin(a)) * mouth, 0.) + normal * thick;
}
vec3 hull(vec2 cell, vec2 cells, float gores, out vec3 normal, out vec2 at) {
  // Stripe 8 looks at the person, as it does inside.
  float a = cell.x / cells.x * 6.2831853 + 1.374 + uTwist * (cell.y / cells.y - ${PIVOT}), row = cell.y / cells.y * ${ROWS - 1}.;
  float g = cell.x / cells.x * gores;
  int j = min(int(row), ${ROWS - 2});
  vec4 p = texelFetch(uRest, ivec2(j, 0), 0), q = texelFetch(uRest, ivec2(j + 1, 0), 0);
  vec3 r = mix(p.xyz, q.xyz, row - float(j));
  float full = pow(abs(sin(3.14159265 * g)), .75);
  float size = r.x * (.95 + .075 * full);
  vec2 rise = normalize(vec2(q.y - p.y, p.x - q.x));
  float lean = cos(3.14159265 * g) * sign(sin(3.14159265 * g)) * .42 * (.35 + .65 * full);
  vec3 out_ = vec3(cos(a), sin(a), 0.), round_ = vec3(-sin(a), cos(a), 0.);
  normal = normalize((out_ - round_ * lean) * rise.x + vec3(0., 0., rise.y));
  at = vec2(g, r.z);
  return out_ * size + vec3(0., 0., r.y);
}`;

export const HULL_VERTEX = `
layout(location = 0) in vec2 aCell;
${EYE}${HULL_SHAPE}
uniform vec2 uCells;
uniform vec3 uHull;
uniform vec3 uKnot;
uniform vec2 uLean;
out vec3 vPlace;
out vec3 vNormal;
out vec2 vCloth;
void main() {
  // The first rows are the hem.
  float row = aCell.y - ${HEM}.;
  vec3 p = row < 0. ? hem(aCell.x / uCells.x * 6.2831853, aCell.y / ${HEM - 1}., 1.75, .13, vNormal) : hull(vec2(aCell.x, row), uCells, ${GORES}., vNormal, vCloth);
  if (row < 0.) vCloth = vec2(aCell.x / uCells.x * ${GORES}., -1.);
  vPlace = lean(p + uHull - uKnot, uLean) + uKnot;
  vNormal = lean(vNormal, uLean);
  gl_Position = uView * vec4(vPlace, 1.);
}`;

export const DAY = `
uniform vec3 uSunward;
uniform vec3 uDaylight;
uniform float uNight;
vec3 shell(vec3 n) {
  vec3 day = mix(vec3(.62, .52, .40), vec3(.34, .54, .80), smoothstep(-.7, .8, n.z)) * .62;
  return mix(day, mix(vec3(.050, .040, .085), vec3(.030, .045, .115), smoothstep(-.7, .8, n.z)), uNight);
}`;

export const HULL_CLOTH = FILM + EYE + NYLON + DAY + `
in vec3 vPlace;
in vec3 vNormal;
in vec2 vCloth;
uniform sampler2D uCreases;
uniform vec3 uFlame;
uniform vec3 uHull;
uniform vec4 uVeil;
uniform vec3 uCord;
out vec4 outColor;
void main() {
  Nylon c = nylon(vCloth, fwidth(vCloth));
  if (vCloth.y < -.5) c = Nylon(uCord, 0., 0.);
  vec3 view = normalize(uEye - vPlace);
  vec3 n = normalize(vNormal);
  float within = step(dot(n, view), 0.);
  vec3 side = normalize(vec3(-n.y, n.x, 0.001)), up = cross(n, side);
  vec2 slope = (texture(uCreases, vCloth * vec2(.5, .125)).xy - .5) * .20;
  n = normalize(n - side * slope.x - up * slope.y);
  float lit = max(0., dot(n, uSunward)), behind = max(0., -dot(n, uSunward));
  vec3 dye = c.dye * (1. - .35 * c.dense), stain = pow(c.dye, vec3(1.12)) * (1. - .8 * c.dense);
  vec3 fire = uHull + vec3(0., 0., 2.) - vPlace;
  float fd = dot(fire, fire);
  vec3 out_ = dye * (uDaylight * lit * .92 + shell(n)) + stain * uDaylight * behind * .16;
  vec3 in_ = stain * (uDaylight * lit * .78 + shell(n) * .4) + dye * uDaylight * behind * .18 + dye * vec3(.30, .24, .18);
  vec3 warm = uFlame * 22. / (9. + fd) * (1. - .55 * uNight);
  float shine = pow(max(dot(n, normalize(view + uSunward)), 0.), 40.) * .10;
  // At night the burner lights the whole balloon from within, like a lamp.
  vec3 lamp = stain * vec3(1.25, .86, .52) * uNight * (.42 + .10 * uFlame.r) * (.45 + 20. / (24. + fd));
  out_ += lamp;
  in_ += lamp;
  outColor = vec4(mix(film(mix(out_ + uDaylight * shine + stain * warm * .5, in_ + dye * warm, within)), uVeil.rgb, uVeil.a), 1.);
}`;

// Straight lines: from the sail to the ring, and the ropes of each balloon.
export const LINES = 64;
export const LINE_VERTEX = `
layout(location = 0) in vec2 aCell;
${EYE}
uniform vec4 uFrom[${LINES}];
uniform vec4 uTo[${LINES}];
uniform float uThin;
out vec2 vLine;
out vec3 vPlace;
out vec3 vSide;
out float vCover;
void main() {
  vec4 a = uFrom[gl_InstanceID], b = uTo[gl_InstanceID];
  float t = aCell.x / 8.;
  vPlace = mix(a.xyz, b.xyz, t) - vec3(0., 0., b.w * 4. * t * (1. - t));
  vSide = normalize(cross(b.xyz - a.xyz, uEye - vPlace));
  float s = aCell.y * 2. - 1.;
  float floor_ = distance(uEye, vPlace) * uThin;
  vCover = min(1., a.w / floor_);
  vPlace += vSide * s * max(a.w, floor_);
  vLine = vec2(s, t * distance(a.xyz, b.xyz));
  gl_Position = uView * vec4(vPlace, 1.);
}`;

export const LINE = FILM + EYE + DAY + `
in vec2 vLine;
in vec3 vPlace;
in vec3 vSide;
in float vCover;
uniform vec3 uCord;
uniform float uCalm;
out vec4 outColor;
void main() {
  vec3 view = normalize(uEye - vPlace);
  vec3 n = normalize(vSide * vLine.x + view * sqrt(max(0., 1. - vLine.x * vLine.x)));
  float twist = vLine.y * 22. + vLine.x * .8, ply = abs(fract(twist) - .5) * 2.;
  float fade = clamp(1.5 - fwidth(twist) * 1.5, 0., 1.);
  vec3 c = uCord * (uDaylight * max(0., dot(n, uSunward)) + shell(n)) * mix(1., .6 + .5 * ply, fade);
  outColor = vec4(film(c), vCover * (1. - uCalm));
}`;

export const FIRE_VERTEX = `
layout(location = 0) in vec2 aCell;
${EYE}
uniform vec3 uRing;
uniform float uTall;
out vec2 vFire;
void main() {
  vec3 base = uRing + vec3(0., 0., .35);
  vec3 side = normalize(cross(vec3(0., 0., 1.), uEye - base));
  vFire = vec2(aCell.x * 2. - 1., aCell.y);
  gl_Position = uView * vec4(base + side * vFire.x * (.42 + .1 * uTall) + vec3(0., 0., vFire.y * uTall), 1.);
}`;

export const FIRE = `
in vec2 vFire;
uniform float uTime;
uniform float uTall;
out vec4 outColor;
void main() {
  float y = vFire.y, sway = sin(y * 7. - uTime * 31.) * .10 * y + sin(y * 13. - uTime * 53.) * .05 * y;
  float width = .36 * sqrt(max(0., y * 6.)) * pow(1. - y, .8) + .02;
  float d = abs(vFire.x + sway) / width;
  float body = smoothstep(1., .25, d) * smoothstep(0., .04, y);
  vec3 c = mix(vec3(.10, .22, 1.), vec3(1., .42, .07), smoothstep(.0, .22, y)) + vec3(1., .8, .5) * smoothstep(.55, .0, d) * (1. - y);
  outColor = vec4(c * body * 1.15, body * .4);
}`;

// The sail: the browser window, cut from the same cloth.
export const SAIL_COLUMNS = 112;
export const SAIL_ROWS = 72;

export function sail(tall: number): Weave {
  const rest = new Float32Array(SAIL_ROWS * 4);
  for (let j = 0; j < SAIL_ROWS; j++) {
    rest.set([0, 0, tall * j / (SAIL_ROWS - 1), WIDE / (SAIL_COLUMNS - 1)], j * 4);
  }
  return {
    columns: SAIL_COLUMNS, rows: SAIL_ROWS, wrap: false, rest,
    move: `
uniform float uTime;
uniform float uWind;
uniform float uCalm;
uniform float uTall;
uniform vec3 uEye;
uniform vec3 uRay;
uniform vec3 uStroke;
uniform float uPress;
const float H = 1. / 120.;
vec4 move(ivec2 c, vec3 now, vec3 before, vec4 rest) {
  vec2 at = vec2(c) / vec2(float(COLUMNS - 1), float(ROWS - 1));
  vec3 goal = vec3((at.x - .5) * ${WIDE}, 0., (at.y - .5) * uTall);
  bool held = false;
  if (c.y == ROWS - 1) {
    ${EYELETS.map(e => `held = held || c.x == ${Math.round(e * (SAIL_COLUMNS - 1))};`).join('\n    ')}
  }
  if (held || uCalm >= 1.) return vec4(goal, held ? 0. : 1.);
  vec3 face = across(c);
  vec3 speed = (now - before) / H;
  float loose = smoothstep(.25, 1., at.x) * (1.1 - at.y * .75);
  float gust = sin(at.x * 7.5 - uTime * 4.1 + at.y * 2.4) + .55 * sin(at.x * 15. - uTime * 7.3 - at.y * 4.) + .35 * sin(uTime * 1.9 + at.y * 5.);
  vec3 wind = vec3(3.6, 1.5 + 5.2 * gust * (.25 + loose), .5 * gust) * uWind;
  vec3 force = vec3(0., 0., -6.5) + face * dot(face, wind - speed) * 3.4 - speed * .25;
  vec3 p = now + (now - before) + force * H * H;
  // The left edge has a cord in it, so the sidebar stays open to read.
  p = mix(p, goal, mix(.004 + .06 * exp(-at.x * 9.), .07, uCalm) + uCalm * uCalm * .35);
  vec3 to = now - uEye;
  float far = dot(to, uRay), off = length(to - uRay * far), reach = .05 * far;
  float hand = exp(-off * off / (reach * reach)) * step(0., far) * uPress * (1. - uCalm);
  p += (uRay * .0016 * far + uStroke * far * .3) * hand;
  return vec4(p, 1.);
}`,
  };
}

export const sailVertex = (surface: string) => `
layout(location = 0) in vec2 aCell;
${surface}
${EYE}
uniform vec2 uCells;
out vec3 vPlace;
out vec3 vAcross;
out vec2 vAt;
void main() {
  vec2 cell = aCell * uCells;
  vec3 a, b;
  drape(cell, vPlace, a, b);
  // The smooth surface pulls in at the rim. The rim itself is on the points.
  vAcross = normalize(cross(a, b));
  vAt = cell / vec2(${SAIL_COLUMNS - 1}., ${SAIL_ROWS - 1}.);
  gl_Position = uView * vec4(vPlace, 1.);
}`;

export const SAIL = FILM + EYE + DAY + `
in vec3 vPlace;
in vec3 vAcross;
in vec2 vAt;
uniform sampler2D uPage;
uniform sampler2D uNextPage;
uniform float uPrint;
uniform sampler2D uCreases;
uniform vec2 uSpan;
uniform float uCalm;
out vec4 outColor;
vec3 linear(vec3 c) { return mix(c / 12.92, pow((c + .055) / 1.055, vec3(2.4)), step(.04045, c)); }
void main() {
  vec2 spot = vec2(vAt.x, 1. - vAt.y);
  vec4 page = texture(uPage, spot);
  if (uPrint > 0.) {
    // The next picture runs through the cloth, with wet light at its front.
    float front = uPrint * 1.5 - .2 - vAt.x * .9 - spot.y * .1 - (texture(uCreases, vAt * vec2(.9, .5)).z - .5) * .12;
    page = mix(page, texture(uNextPage, spot), smoothstep(0., .035, front));
    page.rgb = mix(page.rgb, vec3(1., .93, .78), exp(-front * front * 900.) * .85);
  }
  if (page.a < .5) discard;
  if (uCalm >= 1.) {
    outColor = vec4(page.rgb, 1.);
    return;
  }
  vec3 ink = linear(page.rgb);
  vec3 view = normalize(uEye - vPlace), n = normalize(vAcross);
  if (dot(n, view) < 0.) n = -n;
  vec2 m = vAt * uSpan;
  vec2 w = fwidth(m);
  vec2 slope = (texture(uCreases, m * vec2(.21, .19)).xy - .5) * .085 * (1. - uCalm);
  n = normalize(n - vec3(slope.x, 0., slope.y));
  // A fine grain and no lines: a grid looks like graph paper.
  float grain = cos(m.x * 290.) * cos(m.y * 290.) * clamp(1.3 - max(w.x, w.y) * 140., 0., 1.);
  vec2 edge = min(m, uSpan - m);
  float hem = 1. - smoothstep(.055, .055 + w.x * 1.5, min(edge.x, edge.y));
  float stitch = (1. - smoothstep(.008, .008 + w.x * 1.5, abs(min(edge.x, edge.y) - .075))) * step(.35, fract((edge.x < edge.y ? m.y : m.x) * 9.));
  ink *= 1. - .02 * grain - .20 * hem - .22 * stitch;
  float lit = max(0., dot(n, uSunward)), behind = max(0., -dot(n, uSunward));
  vec3 c = ink * (uDaylight * (lit * .86 + behind * .5 + .14) + shell(n) * .70);
  // The light of the burner falls on the sail at night, more near the ring.
  c += ink * vec3(1.02, .84, .64) * uNight * (.50 + .32 * vAt.y) * (.72 + .28 * abs(dot(n, view)));
  float shine = pow(max(dot(n, normalize(view + uSunward)), 0.), 24.) * .05;
  c = film(c + uDaylight * shine);
  // Brass rings hold the lines.
  if (m.y > uSpan.y - .4) {
    vec2 d = vec2(9.);
    for (int i = 0; i < 7; i++) {
      float e = ${EYELETS.map((e, i) => (i < 6 ? `i == ${i} ? ${e} : ` : `${e}`)).join('')};
      vec2 to = (vAt - vec2(e, .985)) * uSpan;
      if (dot(to, to) < dot(d, d)) d = to;
    }
    float r = length(d), s = max(w.x, w.y);
    float ring = smoothstep(.10 + s, .10, r) * smoothstep(.052 - s, .052, r);
    float metal = .35 + 1.1 * max(0., dot(normalize(vec3(d.x, -.06, d.y) * sign(r - .076) + vec3(0., -.4, 0.)), uSunward));
    c = mix(c, film(vec3(1., .60, .20) * metal), ring);
    c = mix(c, vec3(.16, .30, .42), smoothstep(.052, .052 - s, r));
  }
  outColor = vec4(mix(c, page.rgb, uCalm * uCalm), 1.);
}`;
