// Inside the balloon: the cloth, the air, the crown and its line.

import {FILM, NYLON, PASSING, SUNLIGHT} from './light.js';

const EYE = `
uniform mat4 uView;
uniform vec3 uEye;`;

export const clothVertex = (surface: string) => `
layout(location = 0) in vec2 aCell;
${surface}
${EYE}
uniform vec2 uCells;
out vec3 vPlace;
out vec3 vAcross;
out vec3 vAlong;
out vec3 vUp;
out vec2 vCloth;
out float vLoose;
void main() {
  vec2 cell = aCell * uCells;
  vec3 a, b;
  drape(cell, vPlace, a, b);
  vec4 rest = rested(cell.y);
  vCloth = vec2(cell.x / 12. + .5, rest.z);
  vAcross = normalize(cross(b, a));
  vAlong = normalize(a);
  vUp = normalize(b);
  vLoose = clamp(1. - length(a) / rest.w, 0., 1.);
  gl_Position = uView * vec4(vPlace, 1.);
}`;

// Air: morning mist shows the colored beams. Drawn small, then read softly.
export const HAZE = EYE + SUNLIGHT + `
in vec3 vPlace;
uniform vec3 uCrown;
uniform vec3 uCrownLight;
uniform vec3 uFlame;
uniform float uMist;
out vec4 outHaze;
void main() {
  vec3 ray = vPlace - uEye;
  float far = length(ray);
  float jitter = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(.06711056, .00583715))));
  vec3 sum = vec3(0.);
  const float STEPS = 10.;
  for (float i = 0.; i < STEPS; i++) {
    vec3 p = uEye + ray * ((i + jitter) / STEPS);
    vec3 s = toSun(p);
    vec4 l = textureLod(uSunMap, s.xy / uHalf * .5 + .5, 2.5);
    sum += l.rgb * smoothstep(.0, .03, s.z - l.a);
    vec3 c = uCrown - p;
    sum += uCrownLight * .9 / (2.5 + dot(c, c));
  }
  float toward = dot(ray / far, uSun);
  float phase = .55 + .9 * pow(max(toward, 0.), 3.);
  outHaze = vec4((sum / STEPS) * (uSunLight * phase + uFlame * .10) * uMist * (1. - exp(-far * .09)), 1.);
}`;

export const CLOTH = FILM + EYE + SUNLIGHT + NYLON + PASSING + `
in vec3 vPlace;
in vec3 vAcross;
in vec3 vAlong;
in vec3 vUp;
in vec2 vCloth;
in float vLoose;
uniform sampler2D uCreases;
uniform sampler2D uHaze;
uniform vec2 uSize;
uniform vec3 uRoom[4];
uniform vec3 uSky;
uniform vec3 uGlow;
uniform vec3 uMouth;
uniform vec3 uCrown;
uniform vec3 uCrownLight;
uniform vec3 uFlame;
uniform float uCreased;
out vec4 outColor;
void main() {
  vec2 w = fwidth(vCloth);
  Nylon c = nylon(vCloth, w);
  vec3 view = normalize(uEye - vPlace);
  vec3 across = normalize(vAcross);
  if (dot(across, view) < 0.) across = -across;
  // Creases: broad folds and crisp ones, stronger where the cloth is loose.
  vec4 broad = texture(uCreases, vCloth * vec2(.5, .125));
  vec4 crisp = texture(uCreases, vCloth.yx * vec2(.37, 1.13) + .37);
  float k = uCreased * (.5 + 1. * smoothstep(.02, .3, vLoose)) * (1. - .3 * c.letter);
  // Where the cloth is pressed together the pattern would turn into lines.
  float press = smoothstep(.022, .085, w.y);
  vec2 slope = (broad.xy - .5) * .85 * k * (1. - .75 * press) + (crisp.yx - .5) * .45 * k * (1. - press);
  slope.x += (c.dense - c.letter * .6) * .05;
  vec3 n = normalize(across - vAlong * slope.x - vUp * slope.y);
  float hollow = mix(1., .55 + .9 * broad.z, .5 * min(k, 1.));

  // Through the cloth: the sun and the sky on the outside.
  vec3 s = toSun(vPlace);
  vec2 at = s.xy / uHalf * .5 + .5;
  float first = textureLod(uSunMap, at, 0.).a;
  float gap = s.z - first;
  float outer = 1. - smoothstep(.008, .02, gap);
  float back = dot(-n, uSun);
  float through = max(0., back * .92 + .08) * outer * (1. - passing(s.xy));
  vec3 stain = pow(c.dye, vec3(1.12));
  float thin = 1. - .82 * c.dense;
  float up = .5 - .5 * n.z;
  vec3 light = stain * thin * (uSunLight * through + mix(uGlow, uSky, smoothstep(.1, .9, up)) * (.35 + .65 * hollow));

  // Inside: beams from the far wall, light from all stripes, the open mouth.
  float soft = clamp(1.2 + gap * 5., 1.2, 4.);
  vec3 beam = textureLod(uSunMap, at, soft).rgb * (1. - outer) * uSunLight;
  vec3 dye = c.dye * (1. - .35 * c.dense);
  float facing = max(0., dot(n, uSun));
  vec3 around = uRoom[0] + max(vec3(-1.), uRoom[1] * n.x + uRoom[2] * n.y + uRoom[3] * n.z) * .66;
  vec3 inside = beam * facing * .62 + max(around, uRoom[0] * .15) * hollow;
  vec3 m = vec3(0., -3., 3.) - vPlace;
  float md = dot(m, m);
  inside += uMouth * max(0., dot(n, m) / sqrt(md)) * 26. / (18. + md) * hollow;
  vec3 g = uCrown - vPlace;
  float gd = dot(g, g);
  // The crown is a wide light: close to it, small creases have no dark side.
  float close = 14. / (14. + gd), turned = dot(n, g) / sqrt(gd);
  inside += uCrownLight * mix(max(0., turned * .92 + .08), .30 + .22 * turned, close) * 17. / (9. + gd) * hollow;
  inside += uFlame * max(0., dot(n, m) / sqrt(md) * .85 + .15) * 90. / (40. + md);
  light += dye * inside;

  // Nylon shines a little where it bends away.
  vec3 h = normalize(view + uSun);
  float rim = .01 + .16 * pow(1. - max(dot(n, view), 0.), 4.);
  float shine = pow(max(dot(n, h), 0.), 26.);
  light += beam * shine * .16 + (uRoom[0] * .7 + uMouth * .10 + uCrownLight * 3.2 / (12. + gd)) * rim * hollow;

  vec3 haze = texture(uHaze, gl_FragCoord.xy / uSize).rgb;
  outColor = vec4(film(light + haze), 1.);
}`;

export const CROWN_VERTEX = `
layout(location = 0) in vec2 aCell;
${EYE}
uniform vec3 uCrown;
uniform float uTime;
uniform float uAway;
out vec2 vDisc;
void main() {
  float a = aCell.x / 48. * 6.2831853, r = aCell.y / 6.;
  vDisc = vec2(cos(a), sin(a)) * r;
  float dome = .36 * (1. - r * r) + .03 * sin(uTime * 1.7 + r * 4.) * (1. - r);
  // The valve slides off the opening, like one disc before another.
  vec3 p = uCrown + vec3(vDisc.x * 1.36 - uAway * 1.6, -.16 + dome + uAway * .5, vDisc.y * 1.36 + uAway * 3.1);
  gl_Position = uView * vec4(p, 1.);
}`;

export const CROWN = FILM + `
in vec2 vDisc;
uniform sampler2D uHaze;
uniform vec2 uSize;
uniform vec3 uCrownColor;
uniform float uTime;
out vec4 outColor;
void main() {
  float r = length(vDisc), a = atan(vDisc.y, vDisc.x);
  float w = fwidth(a * 2.5465);
  float seam = 1. - smoothstep(.02, .02 + w * 1.5, abs(fract(a * 2.5465 + .5) - .5));
  vec3 c = uCrownColor * (1. + .16 * (1. - r) - .10 * seam * smoothstep(.12, .4, r));
  c *= 1. - .18 * smoothstep(.93, 1., r);
  outColor = vec4(film(c + texture(uHaze, gl_FragCoord.xy / uSize).rgb * .3), 1.);
}`;

// A rope is a ribbon that faces the eye and is shaded as a round cord.
export const ROPE_VERTEX = `
layout(location = 0) in vec2 aCell;
${EYE}
uniform vec4 uKnots[32];
out vec2 vRope;
out vec3 vPlace;
out vec3 vSide;
out vec3 vAxis;
vec3 knot(int i) { return uKnots[clamp(i, 0, 31)].xyz; }
vec3 curve(float t) {
  int i = int(t);
  float f = t - float(i);
  vec3 a = knot(i - 1), b = knot(i), c = knot(i + 1), d = knot(i + 2);
  return .5 * (2. * b + (c - a) * f + (2. * a - 5. * b + 4. * c - d) * f * f + (3. * b - a - 3. * c + d) * f * f * f);
}
void main() {
  float t = min(aCell.x / 128. * 31., 30.999);
  vPlace = curve(t);
  vec3 axis = normalize(curve(min(t + .05, 30.999)) - curve(max(t - .05, 0.)));
  vec3 side = normalize(cross(axis, uEye - vPlace));
  float s = aCell.y * 2. - 1.;
  vSide = side;
  vAxis = axis;
  vRope = vec2(s, t);
  gl_Position = uView * vec4(vPlace + side * s * uKnots[0].w, 1.);
}`;

export const ROPE = FILM + EYE + SUNLIGHT + `
in vec2 vRope;
in vec3 vPlace;
in vec3 vSide;
in vec3 vAxis;
uniform vec3 uRoom[4];
uniform vec3 uMouth;
uniform vec3 uCrown;
uniform vec3 uCrownLight;
uniform vec3 uFlame;
uniform vec3 uCord;
out vec4 outColor;
void main() {
  vec3 view = normalize(uEye - vPlace);
  float s = vRope.x;
  vec3 n = normalize(vSide * s + view * sqrt(max(0., 1. - s * s)));
  float twist = vRope.y * 15. + s * .8;
  float ply = abs(fract(twist) - .5) * 2.;
  float fade = clamp(1.5 - fwidth(twist) * 1.5, 0., 1.);
  n = normalize(n + vAxis * (ply - .5) * .8 * fade);
  vec3 l = toSun(vPlace);
  vec4 m = textureLod(uSunMap, l.xy / uHalf * .5 + .5, 1.5);
  vec3 light = m.rgb * smoothstep(.0, .03, l.z - m.a) * uSunLight * (.25 + .75 * max(0., dot(n, uSun)));
  light += max(vec3(0.), uRoom[0] + (uRoom[1] * n.x + uRoom[3] * n.z) * .66);
  vec3 c = uCrown - vPlace;
  float cd = dot(c, c);
  light += uCrownLight * max(0., dot(n, c) / sqrt(cd) * .7 + .3) * 14. / (3. + cd) + (uMouth * .5 + uFlame * .8) * max(0., -n.y * .6 + .5);
  outColor = vec4(film(uCord * light * mix(1., .55 + .5 * ply, fade)), 1.);
}`;

// Words that stand in the room. The beams of the stripes and the shadows of the
// other balloons move over them.
export const WORDS_VERTEX = `
layout(location = 0) in vec2 aCell;
${EYE}
uniform vec4 uBox;
uniform vec3 uRight;
uniform vec3 uTop;
uniform vec3 uAhead;
out vec2 vWord;
out vec3 vPlace;
void main() {
  vWord = aCell;
  vec2 p = uBox.xy + aCell * uBox.zw;
  vPlace = uEye + (uAhead + uRight * p.x + uTop * p.y) * 3.4;
  gl_Position = vec4(p, 0., 1.);
}`;

export const WORDS = FILM + SUNLIGHT + PASSING + `
in vec2 vWord;
in vec3 vPlace;
uniform sampler2D uWords;
uniform vec3 uRoom[4];
uniform vec3 uInk;
uniform float uShown;
out vec4 outColor;
void main() {
  vec2 at = vec2(vWord.x, 1. - vWord.y);
  float ink = textureLod(uWords, at, 0.).a;
  // The words keep some light off the cloth behind them.
  float shade = textureLod(uWords, at, 3.2).a * .62 + textureLod(uWords, at, 5.).a * .55 + textureLod(uWords, at, 6.2).a * .7;
  vec3 s = toSun(vPlace);
  vec4 m = textureLod(uSunMap, s.xy / uHalf * .5 + .5, 2.2);
  vec3 beam = m.rgb * smoothstep(0., .02, s.z - m.a) * uSunLight;
  // Never darker than a reader needs.
  vec3 light = max(vec3(.80), .34 + beam * .62 + uRoom[0] * .55);
  float a = ink * uShown;
  outColor = vec4(film(uInk * light) * a, a + (1. - a) * min(shade, .74) * uShown);
}`;
