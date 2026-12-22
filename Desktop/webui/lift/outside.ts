// Balloons, ropes and the sail, seen from outside. Here z is up and the person
// looks along y.

import type {Weave} from './cloth.js';
import {GORES, PIVOT, ROWS} from './envelope.js';
import {FILM, NYLON} from './light.js';
import type {Vec} from './math.js';
import {SKY} from './sky.js';
import {FLAME} from './tokens.js';

export const HULL: Vec = [0, 1.2, 5.9];  // the mouth of the person's balloon
export const RING: Vec = [0, 1.2, 4.75];
export const WIDE = 11.2;
export const EYELETS = [.012, .18, .34, .5, .66, .82, .988];

export const FLEET: Array<{at: Vec, turn: number, colors: [string, string, string]}> = [
  {at: [-62, 130, 6], turn: .4, colors: ['#1488c9', '#fff3dc', '#1488c9']},
  {at: [70, 190, -22], turn: 1.2, colors: ['#1488c9', '#fff3dc', '#24408f']},
  {at: [-150, 330, -40], turn: 2.2, colors: ['#1fa67a', '#ffb52b', '#1fa67a']},
  {at: [124, 420, 52], turn: .1, colors: ['#ff7a1a', '#fff3dc', '#e23b2e']},
  {at: [-34, 520, -78], turn: 1.9, colors: ['#24408f', '#ffb52b', '#24408f']},
  {at: [28, 760, 26], turn: 2.8, colors: ['#e23b2e', '#ffb52b', '#e23b2e']},
  {at: [23, 44, -19], turn: .7, colors: ['#e23b2e', '#ffb52b', '#fff3dc']},
  {at: [-30, 72, 10], turn: 1.4, colors: [FLAME, '#fff3dc', FLAME]},
  {at: [52, 260, 24], turn: 2.0, colors: ['#1fa67a', '#fff3dc', '#1fa67a']},
  {at: [44, 118, 30], turn: 0, colors: ['#ffb52b', '#fff3dc', '#ffb52b']},
  {at: [-88, 240, 44], turn: .9, colors: ['#ff7a1a', '#24408f', '#fff3dc']},
];

const EYE = `
uniform mat4 uView;
uniform vec3 uEye;`;

const HULL_SHAPE = `
uniform sampler2D uRest;
uniform float uTwist;
vec3 hull(vec2 cell, vec2 cells, out vec3 normal, out vec2 at) {
  // Stripe 8 looks at the person, as it does inside.
  float a = cell.x / cells.x * 6.2831853 + 1.374 + uTwist * (cell.y / cells.y - ${PIVOT}), row = cell.y / cells.y * ${ROWS - 1}.;
  float g = cell.x / cells.x * ${GORES}.;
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
out vec3 vPlace;
out vec3 vNormal;
out vec2 vCloth;
void main() {
  vPlace = hull(aCell, uCells, vNormal, vCloth) + uHull;
  gl_Position = uView * vec4(vPlace, 1.);
}`;

const DAY = `
uniform vec3 uSunward;
uniform vec3 uDaylight;
vec3 shell(vec3 n) {
  return mix(vec3(.62, .52, .40), vec3(.34, .54, .80), smoothstep(-.7, .8, n.z)) * .62;
}`;

export const HULL_CLOTH = FILM + EYE + NYLON + DAY + `
in vec3 vPlace;
in vec3 vNormal;
in vec2 vCloth;
uniform sampler2D uCreases;
uniform vec3 uFlame;
uniform vec3 uHull;
uniform vec4 uVeil;
out vec4 outColor;
void main() {
  Nylon c = nylon(vCloth, fwidth(vCloth));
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
  vec3 warm = uFlame * 22. / (9. + fd);
  float shine = pow(max(dot(n, normalize(view + uSunward)), 0.), 40.) * .10;
  outColor = vec4(mix(film(mix(out_ + uDaylight * shine + stain * warm * .5, in_ + dye * warm, within)), uVeil.rgb, uVeil.a), 1.);
}`;

// Other people's balloons: envelope, basket and lines in one shape. Rows 0-3
// are the basket, the others the envelope.
export const FLEET_ROWS = 28;
export const FLEET_VERTEX = `
layout(location = 0) in vec2 aCell;
${EYE}${HULL_SHAPE}
uniform vec4 uFleet[11];
uniform vec3 uHues[33];
uniform float uTime;
out vec3 vPlace;
out vec3 vNormal;
out vec2 vGore;
flat out vec3 vHue[3];
flat out float vBasket;
void main() {
  vec4 at = uFleet[gl_InstanceID];
  for (int i = 0; i < 3; i++) vHue[i] = uHues[gl_InstanceID * 3 + i];
  vec2 cloth;
  vec3 p;
  vBasket = aCell.y < 4. ? 1. : 0.;
  if (aCell.y < 4.) {
    float a = aCell.x / 64. * 6.2831853;
    vec2 c = vec2(cos(a), sin(a));
    float square = min(1. / max(abs(c.x), abs(c.y)), 1.25);
    float r = aCell.y < 1. ? 0. : .85;
    p = vec3(c * square * r, -4.05 + (aCell.y > 2. ? 1.3 : 0.));
    vNormal = vec3(c, .1);
    cloth = vec2(aCell.x * .5, aCell.y > 2. ? 6. : 0.);
    if (aCell.y > 2.) p.xy *= 1.08;
  } else {
    p = hull(vec2(aCell.x, aCell.y - 4.), vec2(64., ${FLEET_ROWS - 4}.), vNormal, cloth);
  }
  vGore = cloth;
  float a = at.w + .05 * sin(uTime * .13 + at.x), s = sin(a), k = cos(a);
  mat3 turn = mat3(k, s, 0., -s, k, 0., 0., 0., 1.);
  vNormal = turn * vNormal;
  vPlace = turn * p + at.xyz + vec3(0., 0., .5 * sin(uTime * .21 + at.y));
  gl_Position = uView * vec4(vPlace, 1.);
}`;

export const FLEET_CLOTH = FILM + EYE + SKY + DAY.replace('uniform vec3 uSunward;', '') + `
in vec3 vPlace;
in vec3 vNormal;
in vec2 vGore;
flat in vec3 vHue[3];
flat in float vBasket;
out vec4 outColor;
void main() {
  vec3 n = normalize(vNormal), ray = vPlace - uEye;
  float far = length(ray);
  int i = int(mod(floor(vGore.x), 3.));
  if (vHue[0] == vHue[2]) i = int(mod(floor(vGore.x), 2.));
  // Wicker: rows of bent cane, and a round rim.
  float row = floor(vGore.y), fine = clamp(1.5 - fwidth(vGore.y) * 2., 0., 1.);
  float cane = sqrt(max(0., 1. - pow(fract(vGore.y) * 2. - 1., 2.))) * (.8 + .2 * sin((vGore.x + row * .5) * 6.2831853));
  vec3 basket = row > 4. ? vec3(.30, .075, .022) : vec3(.62, .27, .075) * mix(.72, .35 + .65 * cane, fine);
  vec3 dye = mix(vHue[i], basket, vBasket);
  float lit = max(0., dot(n, uSunward)), behind = max(0., -dot(n, uSunward));
  float seam = smoothstep(.06, .0, min(fract(vGore.x), 1. - fract(vGore.x))) * (1. - vBasket);
  vec3 c = dye * (1. - .3 * seam) * (uDaylight * lit * .92 + shell(n) + uDaylight * behind * .12);
  outColor = vec4(film(mix(c, heaven(vec3(ray.xy / far, .05)), 1. - exp(-far * .0009))), 1.);
}`;

// Straight lines: ropes, the ring's lines, and the lines of the other baskets.
export const LINE_VERTEX = `
layout(location = 0) in vec2 aCell;
${EYE}
uniform vec4 uFrom[104];
uniform vec4 uTo[104];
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
  vec2 g = abs(fract(m * 11.5) - .5);
  vec2 weave = smoothstep(.5 - w * 11.5 - .035, vec2(.5), g);
  float rip = max(weave.x, weave.y) * clamp(1.3 - max(w.x, w.y) * 26., 0., 1.);
  vec2 edge = min(m, uSpan - m);
  float hem = 1. - smoothstep(.055, .055 + w.x * 1.5, min(edge.x, edge.y));
  float stitch = (1. - smoothstep(.008, .008 + w.x * 1.5, abs(min(edge.x, edge.y) - .075))) * step(.35, fract((edge.x < edge.y ? m.y : m.x) * 9.));
  ink *= 1. - .05 * rip - .20 * hem - .22 * stitch;
  float lit = max(0., dot(n, uSunward)), behind = max(0., -dot(n, uSunward));
  vec3 c = ink * (uDaylight * (lit * .86 + behind * .5 + .14) + shell(n) * .70);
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
