// The shaders of the film for the world outside: the ones of the app with a
// low sun, light that shines through the cloth, a sail that can be rolled up,
// and small extra cloths.

import {FLEET_CLOTH, FLEET_VERTEX} from '../../webui/lift/fleet.js';
import {FILM, NYLON} from '../../webui/lift/light.js';
import {DAY, EYE, HULL_CLOTH, HULL_SHAPE, LINE, LINE_VERTEX, SAIL, SAIL_ROWS, sailVertex} from '../../webui/lift/outside.js';
import {BACKDROP, DEEP, OUTSIDE, TOP, PERIOD} from '../../webui/lift/sky.js';
import {PIVOT} from '../../webui/lift/envelope.js';
import {patch} from './patch.js';

// The first light: gold at the edge of the clouds, a clean dark blue above.
const EARLY = `
uniform float uEarly;
vec3 early(float z) {
  vec3 c = mix(vec3(1.10, .40, .085), vec3(1.02, .53, .20), smoothstep(0., .035, z));
  c = mix(c, vec3(.60, .54, .40), smoothstep(.03, .13, z));
  c = mix(c, vec3(.14, .34, .47), smoothstep(.10, .30, z));
  return mix(c, vec3(.018, .085, .25), smoothstep(.26, .85, z));
}
uniform float uNoon;
vec3 noon(float z) {
  vec3 c = mix(vec3(.66, .84, .96), vec3(.36, .66, .93), smoothstep(0., .13, z));
  c = mix(c, vec3(.085, .37, .78), smoothstep(.10, .40, z));
  return mix(c, vec3(.012, .14, .50), smoothstep(.32, .95, z));
}
// The last hour of the day: honey at the edge, dust above it.
uniform float uGold;
vec3 gold(float z) {
  vec3 c = mix(vec3(1.22, .47, .10), vec3(1.12, .62, .22), smoothstep(0., .05, z));
  c = mix(c, vec3(.86, .60, .36), smoothstep(.04, .16, z));
  c = mix(c, vec3(.34, .40, .45), smoothstep(.13, .36, z));
  return mix(c, vec3(.05, .13, .28), smoothstep(.30, .90, z));
}`;
const lowSun = (shader: string) => patch(shader, ['vec3 heaven(vec3 d) {', `${EARLY}\nvec3 heaven(vec3 d) {`],
  ['  float s = max(dot(d, uSunward), 0.);', '  c = mix(mix(mix(c, early(z), uEarly), noon(z), uNoon), gold(z), uGold);\n  float s = max(dot(d, uSunward), 0.);'],
  // The evening goes from ember to a clean dark blue.
  ['vec3(.62, .20, .10) * last, vec3(.30, .10, .17) * last', 'vec3(.80, .27, .07) * last, vec3(.24, .11, .075) * last'], ['vec3(.050, .052, .165)', 'vec3(.022, .050, .115)'], ['vec3(.010, .020, .075)', 'vec3(.004, .014, .055)'],
  ['c * vec3(1.05, .62, .66)', 'c * vec3(1.08, .66, .46)'],
  ['(pow(s, 5.) * .22 + pow(s, 60.) * .5);', `(pow(s, 5.) * .22 * (1. - .75 * max(uEarly, uNoon)) + pow(s, 60.) * .5 * (1. - .5 * uEarly)) + vec3(1., .50, .16) * uEarly * (pow(s, 18.) * .10 + pow(s, 300.) * .9)
      + vec3(5., 4.2, 3.) * smoothstep(.9992, .9996, s) * (1. - uNight);`]);

export const SKY_SMALL = patch(lowSun(OUTSIDE), ['  vec3 lit = vec3(1.10, .95, .77) * (1.06 * c.g) + vec3(.21, .39, .72) * (.14 + .66 * c.b);',
  `  vec3 lit = mix(mix(mix(vec3(1.10, .95, .77), vec3(1.42, .74, .34), uEarly), vec3(.80, .77, .72), uNoon), vec3(1.50, .78, .30), uGold) * (1.06 * c.g)
      + mix(mix(mix(vec3(.21, .39, .72), vec3(.10, .23, .40), uEarly), vec3(.24, .42, .68), uNoon), vec3(.17, .22, .32), uGold) * (.14 + .66 * c.b);`],
  ['vec3(.115, .110, .215) * (.35 + .9 * c.g) + vec3(.030, .045, .115) * c.b', 'vec3(.070, .105, .200) * (.30 + .95 * c.g) + vec3(.012, .040, .105) * c.b']);
// The clouds are drawn small and have hard outlines. Where there is an outline, the
// picture is read along it, and not across it, so that it has no steps.
export const SKY_LARGE = patch(BACKDROP, ['void main() {', `
float tone(vec3 c) { return dot(c / (1. + c), vec3(.3, .6, .1)); }
vec3 along(vec3 soft) {
  vec2 t = 1. / vec2(textureSize(uBackdrop, 0));
  float a = tone(texture(uBackdrop, vAt - t).rgb), b = tone(texture(uBackdrop, vAt + vec2(t.x, -t.y)).rgb), c = tone(texture(uBackdrop, vAt + vec2(-t.x, t.y)).rgb), d = tone(texture(uBackdrop, vAt + t).rgb);
  float low = min(min(a, b), min(c, d)), high = max(max(a, b), max(c, d));
  vec2 way = vec2(c + d - a - b, a + c - b - d);
  way = clamp(way / (min(abs(way.x), abs(way.y)) + .004), -9., 9.) * t;
  vec3 near = .5 * (texture(uBackdrop, vAt - way / 6.).rgb + texture(uBackdrop, vAt + way / 6.).rgb);
  vec3 wide = .5 * near + .25 * (texture(uBackdrop, vAt - way * .5).rgb + texture(uBackdrop, vAt + way * .5).rgb);
  float w = tone(wide);
  return mix(soft, w < low || w > high ? near : wide, smoothstep(.012, .04, high - low));
}
void main() {`], ['  c *= .25;', '  c = along(c * .25);']);

export const HULL_SKIN = patch(HULL_CLOTH, ['stain * uDaylight * behind * .16;', 'stain * uDaylight * behind * .62;']);

// The top of the balloon from the outside. It closes after the eye came through.
export const CAP_VERTEX = `
layout(location = 0) in vec2 aCell;
${EYE}
uniform float uTwist;
uniform float uVent;
uniform vec3 uHull;
uniform vec3 uKnot;
uniform vec2 uLean;
out vec3 vPlace;
out vec3 vNormal;
out vec2 vCloth;
vec3 lean(vec3 p, vec2 by) { return vec3(p.x * by.x + p.z * by.y, p.y, p.z * by.x - p.x * by.y); }
void main() {
  float r = mix(min(uVent, .96), 1., aCell.y / 10.), g = aCell.x / 96.;
  float a = g * 6.2831853 + 1.374 + uTwist * ${1 - PIVOT} + 1.25 * (1. - r) * (1. - r);
  vec3 p = vec3(vec2(cos(a), sin(a)) * r * 1.34, 22.16 + .42 * (1. - r * r));
  vCloth = vec2(g * 16., 24.);
  vNormal = lean(normalize(vec3(vec2(cos(a), sin(a)) * r * .6, 1.)), uLean);
  vPlace = lean(p + uHull - uKnot, uLean) + uKnot;
  gl_Position = uView * vec4(vPlace, 1.);
}`;

// The third number of a lean is the burner of that balloon.
export const CREW_VERTEX = patch(FLEET_VERTEX.replaceAll('aCell.x', '(aCell.x * uStride)').replace('layout(location = 0) in vec2 aCell;', 'layout(location = 0) in vec2 aCell;\nuniform float uStride;    // a far one needs fewer points'), ['flat out vec3 vHue[3];', 'flat out vec3 vHue[3];\nflat out float vOwn;'], ['void main() {\n  for', 'void main() {\n  vOwn = uLeans[gl_InstanceID].z;\n  for']);
export const CREW_SKIN = patch(lowSun(FLEET_CLOTH), ['uniform float uTime;', `uniform float uTime;
uniform sampler2D uClouds;
uniform float uDrift;
uniform float uRise;
flat in float vOwn;`],
  ['  float far = length(ray), seam = 0.;', `  float far = length(ray), seam = 0.;
  // The clouds hide what is still in them.
  float cover = ${TOP - DEEP}. + ${DEEP}. * textureLod(uClouds, (vPlace.xy + vec2(uDrift, 0.)) / ${PERIOD}., 1.).r;
  float above = vPlace.z + uRise - cover, grain = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(.06711056, .00583715))));
  if (above < 5. * grain) discard;`],
  ['uDaylight * behind * .12);', 'uDaylight * behind * .42);'],
  // The haze in front of a balloon has the color of the sky, but not the disc of the sun.
  ['+ vec3(5., 4.2, 3.) * smoothstep(.9992, .9996, s) * (1. - uNight)', ''],
  // Each balloon has its own burner.
  ['    float fire = .85 + 1.3 * pow(max(0., sin(uTime * .8 + own * 6.)), 3.);', '    float fire = .55 + 1.9 * vOwn + 0. * own;']);

export const ROPE_VERTEX = LINE_VERTEX;
export const ROPE = LINE;

// The sail, rolled up below the line uRolled (1 is the top edge). The cloth lies
// on itself, so the roll is thick at first and gets thin while it falls.
export const sheetVertex = (surface: string) => patch(sailVertex(surface), ['uniform vec2 uCells;', 'uniform vec2 uCells;\nuniform float uRolled;\nuniform float uTallness;'],
  ['  gl_Position', `  if (vAt.y < uRolled) {
    vec3 edge;
    drape(vec2(cell.x, uRolled * ${SAIL_ROWS - 1}.), edge, a, b);
    const float THICK = .034;
    float core = .07, all = uRolled * uTallness, s = (uRolled - vAt.y) * uTallness;
    float outer = sqrt(core * core + all * THICK / 3.14159), r = sqrt(max(core * core, outer * outer - s * THICK / 3.14159));
    float turn = 6.2831853 / THICK * (outer - r);
    // Each turn lies a little further in, as cloth does when people roll it.
    float slip = .05 * sin(turn * .5 + 1.) * (vAt.x - .5);
    vPlace = edge + vec3(slip, outer - r * cos(turn), -r * sin(turn));
    vAcross = vec3(0., -cos(turn), -sin(turn));
  }
  gl_Position`]);

export const SHEET = patch(SAIL, ['uniform float uCalm;', `uniform float uCalm;
uniform vec4 uShade;      // middle and half size of what hangs in front, in metres
uniform vec2 uDeep;       // how dark its shadow is, and how soft
uniform float uDim;       // the page behind a Peek
uniform float uPageFrom;  // where the page starts, after the sidebar
uniform sampler2D uFine;  // the sidebar for a very near eye, now and next
uniform sampler2D uFineNext;
uniform float uNear;
uniform float uSunFront;  // where the sun stands behind the sail: it turns the page (-9: it does not)
uniform float uThrough;   // how much light comes through the cloth`],
  ['  vec4 page = texture(uPage, spot);', `  vec4 page = texture(uPage, spot), other = texture(uNextPage, spot);
  if (uNear > 0. && spot.x < uPageFrom) {
    page = texture(uFine, vec2(spot.x / uPageFrom, spot.y));
    other = texture(uFineNext, vec2(spot.x / uPageFrom, spot.y));
  }`], ['mix(page, texture(uNextPage, spot),', 'mix(page, other,'],
  ['* .12;\n    page =', `* .12;
    if (uSunFront > -8.) front = (uSunFront - vAt.x - (texture(uCreases, vAt * vec2(.9, .5)).z - .5) * .05) * .8;
    page =`],
  ['  // The light of the burner falls', `  // The sun behind the sail: a warm place that moves through the threads.
  float into = max(dot(-view, uSunward), 0.) * step(1e-4, behind);
  c += pow(ink, vec3(1.15)) * uDaylight * uThrough * (pow(into, 420.) * 2.6 + pow(into, 60.) * .75 + pow(into, 9.) * .28) * (1. + .10 * grain + 3. * (slope.x + slope.y));
  // The light of the burner falls`],
  ['  if (page.a < .5) discard;', `  if (page.a < .5) discard;
  vec2 flat_ = (vAt - .5) * uSpan, off = abs(flat_ - uShade.xy) - uShade.zw + uDeep.y * .5;
  float dark = uDeep.x * (1. - smoothstep(-uDeep.y, uDeep.y, length(max(off, 0.)) + min(max(off.x, off.y), 0.)));
  vec2 inset = min(spot - vec2(uPageFrom, .01), vec2(.994, .99) - spot) * uSpan;
  dark = max(dark, .42 * uDim * smoothstep(-.01, .01, min(inset.x, inset.y)));
  page.rgb *= 1. - dark * vec3(1., .97, .92);`]);

// A small cloth: a page that comes to the sail, a Peek, the one bar.
export const BANNER_VERTEX = `
layout(location = 0) in vec2 aCell;
${EYE}
uniform vec3 uAt;
uniform vec3 uAside;
uniform vec3 uAbove;
uniform vec2 uSpan;
uniform float uWave;
uniform float uTime;
out vec3 vPlace;
out vec3 vAcross;
out vec2 vAt;
vec3 place(vec2 at) {
  vec2 m = (at - .5) * uSpan;
  float loose = .25 + .75 * (1. - at.y);
  float w = sin(at.x * 5.2 - uTime * 4.3 + at.y * 2.1) + .5 * sin(at.x * 11. - uTime * 7.9 - at.y * 3.6) + .4 * sin(at.y * 6. + uTime * 3.1);
  return uAt + uAside * m.x + uAbove * m.y + cross(uAside, uAbove) * w * uWave * loose;
}
void main() {
  vAt = aCell / vec2(48., 32.);
  vPlace = place(vAt);
  vAcross = normalize(cross(place(vAt + vec2(.01, 0.)) - vPlace, place(vAt + vec2(0., .01)) - vPlace));
  gl_Position = uView * vec4(vPlace, 1.);
}`;
export const BANNER = FILM + EYE + DAY + `
in vec3 vPlace;
in vec3 vAcross;
in vec2 vAt;
uniform sampler2D uPage;
uniform sampler2D uCreases;
uniform vec2 uSpan;
uniform float uThere;
uniform float uGlow;
uniform float uSew;
out vec4 outColor;
vec3 linear(vec3 c) { return mix(c / 12.92, pow((c + .055) / 1.055, vec3(2.4)), step(.04045, c)); }
void main() {
  vec4 page = texture(uPage, vec2(vAt.x, 1. - vAt.y));
  if (page.a < .01) discard;
  vec3 ink = linear(page.rgb / max(page.a, .01)), view = normalize(uEye - vPlace), n = normalize(vAcross);
  if (dot(n, view) < 0.) n = -n;
  vec2 m = vAt * uSpan, w = fwidth(m), slope = (texture(uCreases, m * vec2(.21, .19)).xy - .5) * .07;
  n = normalize(n - vec3(slope.x, 0., slope.y));
  vec2 edge = min(m, uSpan - m);
  float stitch = (1. - smoothstep(.008, .008 + w.x * 1.5, abs(min(edge.x, edge.y) - .06))) * step(.35, fract((edge.x < edge.y ? m.y : m.x) * 9.));
  ink *= 1. - .22 * stitch * uSew;
  float lit = max(0., dot(n, uSunward)), behind = max(0., -dot(n, uSunward));
  vec3 c = ink * (uDaylight * (lit * .86 + behind * .5 + .14) + shell(n) * .70);
  c += ink * vec3(1.02, .84, .64) * uNight * uGlow * (.62 + .30 * vAt.y);
  outColor = vec4(film(c), 1.) * page.a * uThere;
}`;

// Words in the sky, 40 metres away: behind all that we show, in front of the far crew.
export const WORDS_VERTEX = `
out vec2 vAt;
void main() {
  vAt = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
  gl_Position = vec4(vAt * 2. - 1., .99708, 1.);
}`;
export const WORDS = `
in vec2 vAt;
uniform sampler2D uWords;
out vec4 outColor;
void main() { outColor = texture(uWords, vec2(vAt.x, 1. - vAt.y)); }`;

// The last pass: soft light around fire and sun, a little darker corners, fine
// grain, and at the end the picture that closes to the icon of Open.
export const BRIGHT = `
in vec2 vAt;
uniform sampler2D uPicture;
out vec4 outColor;
void main() {
  vec3 c = textureLod(uPicture, vAt, 1.).rgb;
  float peak = max(c.r, max(c.g, c.b)), warm = c.r - c.b;
  outColor = vec4(c * smoothstep(.80, 1., peak) * smoothstep(-.05, .5, warm), 1.);
}`;
export const FINISH = `
in vec2 vAt;
uniform sampler2D uPicture;
uniform sampler2D uBright;
uniform sampler2D uWords;
uniform float uBloom;
uniform float uAspect;
uniform float uFrame;
uniform float uIcon;
uniform float uWhite;    // the eye comes out of the dark and sees only light
uniform vec4 uPlace;     // of the icon: middle, half size, corner
uniform vec3 uPaper;
uniform float uQuiet;    // less light in the lower left corner, under words
out vec4 outColor;
float spin(vec2 p) {
  vec3 q = fract(p.xyx * .1031);
  q += dot(q, q.yzx + 33.33);
  return fract((q.x + q.y) * q.z);
}
void main() {
  vec2 at = vAt;
  float inside = 1., shade = 0.;
  if (uIcon > 0.) {
    vec2 p = (vAt - uPlace.xy) * vec2(uAspect, 1.), wide = vec2(mix(uAspect * .5, uPlace.z, smoothstep(0., .75, uIcon)), uPlace.z);
    vec2 q = abs(p) / wide;
    float n = 5., d = pow(pow(q.x, n) + pow(q.y, n), 1. / n), e = fwidth(d);
    inside = mix(1., 1. - smoothstep(1. - e, 1. + e, d), smoothstep(0., .02, uIcon));
    vec2 s = abs(p + vec2(0., .022)) / wide;
    shade = .30 * exp(-pow(max(0., pow(pow(s.x, n) + pow(s.y, n), 1. / n) - .94), 1.) * 9.) * smoothstep(.3, 1., uIcon);
    // A tall picture is narrower than the icon in the end: then it gets larger, so that it fills the icon.
    at = p * min(1., uPlace.z * uAspect / wide.x) / (2. * uPlace.z) / vec2(uAspect, 1.) + .5;
  }
  vec3 c = textureLod(uPicture, at, 0.).rgb;
  vec3 glow = vec3(0.);
  for (int i = 1; i < 6; i++) glow += textureLod(uBright, at, float(i)).rgb * .2;
  c = 1. - (1. - c) * (1. - clamp(glow * uBloom, 0., 1.));
  vec2 o = (vAt - .5) * vec2(1., .9);
  c *= 1. - .62 * uQuiet * (1. - smoothstep(.35, 1.15, length(vAt * vec2(1.25, 1.6))));
  c = mix(c, c * c * (3. - 2. * c), .22);
  c *= 1. - .20 * smoothstep(.14, .70, dot(o, o) * 1.6) * (1. - uIcon);
  c = 1. - (1. - c) * (1. - uWhite * vec3(1., .985, .94));
  c = mix(uPaper * (1. - shade * (1. - inside)), c, inside);
  vec4 words = texture(uWords, vec2(vAt.x, 1. - vAt.y));
  c = c * (1. - words.a) + words.rgb;
  c += (spin(gl_FragCoord.xy + uFrame * 7.13) - .5) * .018;
  outColor = vec4(c, 1.);
}`;
export {DAY, HULL_SHAPE, NYLON};
