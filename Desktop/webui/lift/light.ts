// GLSL shared by every surface that the sun reaches.

// Khronos PBR Neutral, then sRGB with a little noise against banding.
export const FILM = `
uniform float uExposure;
vec3 film(vec3 c) {
  c *= uExposure;
  float low = min(c.r, min(c.g, c.b));
  c -= low < .08 ? low - 6.25 * low * low : .04;
  float peak = max(c.r, max(c.g, c.b));
  if (peak > .76) {
    float d = .24, next = 1. - d * d / (peak + d - .76);
    c *= next / peak;
    c = mix(c, vec3(next), 1. - 1. / (.15 * (peak - next) + 1.));
  }
  c = mix(c * 12.92, 1.055 * pow(max(c, 1e-5), vec3(1. / 2.4)) - .055, step(.0031308, c));
  float n = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(.06711056, .00583715))));
  return c + (n - .5) / 255.;
}`;

// One nylon cloth: stripes in the person's colors, seams, tapes, a fine
// ripstop grid and the sewn letters. at is (stripe, metres along).
export const NYLON = `
uniform vec3 uDyes[8];
uniform vec3 uNext[8];
uniform float uTurn;
uniform sampler2D uLetters;
uniform float uSewn;
struct Nylon { vec3 dye; float dense; float letter; };
float line(float x, float half_, float w) {
  float d = min(x, 1. - x);
  return (1. - smoothstep(half_ - w, half_ + w, d)) * min(1., half_ * 2. / w);
}
Nylon nylon(vec2 at, vec2 w) {
  int i = int(mod(floor(at.x), 8.));
  Nylon o;
  float front = smoothstep(-1.4, 1.4, uTurn - at.y + .5 * sin(at.x * 2.1) + .3 * sin(at.x * 5.3));
  o.dye = mix(uDyes[i], uNext[i], front);
  float seam = line(fract(at.x), .026, w.x);
  float tape = line(fract(at.y * .72), .014, w.y * .72);
  float weft = line(fract(at.x * 34.), .06, w.x * 34.), warp = line(fract(at.y * 11.), .06, w.y * 11.);
  float fine = clamp(1.4 - max(w.x * 34., w.y * 11.) * 2.2, 0., 1.);
  o.dense = max(max(seam * .95, tape * .5), max(weft, warp) * .11 * fine);
  vec2 l = vec2((at.x - 6.) / 5., (at.y - 10.6) / 9.);
  o.letter = 0.;
  if (l.x > 0. && l.x < 1. && l.y > 0. && l.y < 1.) {
    // The picture is blurred on purpose: its slope finds a sharp edge.
    float s = textureLod(uLetters, l, 0.).r, e = max(w.x * 1.5, w.y * .5);
    o.letter = smoothstep(.5 - e, .5 + e, s) * uSewn;
  }
  o.dense = max(o.dense, o.letter * .93);
  o.dye = mix(o.dye, vec3(.024, .004, .0024), o.letter);
  return o;
}`;

// Other balloons rise outside. Inside, only their shadows show. at is in
// metres across the sun's direction.
export const PASSING = `
uniform vec4 uPassing[2];
float balloonAt(vec2 p) {
  float d = p.y > 0. ? length(p) - 1. : (abs(p.x) - mix(.17, 1., pow(clamp(1. + p.y / 1.62, 0., 1.), .72))) * .84;
  d = max(d, -p.y - 1.62);
  vec2 b = abs(p - vec2(0., -1.99)) - vec2(.15, .12);
  return min(d, max(b.x, b.y));
}
float passing(vec2 at) {
  float shade = 0.;
  for (int i = 0; i < 2; i++) {
    float d = balloonAt((at - uPassing[i].xy) / uPassing[i].z) * uPassing[i].z;
    shade = max(shade, smoothstep(uPassing[i].w, -uPassing[i].w, d));
  }
  return shade;
}`;

// Small folds for the cloth, tileable: slope in x and y, height, sheen.
export const CREASE_BAKE = `
in vec2 vAt;
out vec4 outCrease;
vec2 spin(vec2 p) {
  p = fract(p * vec2(.1031, .1030));
  p += dot(p, p.yx + 33.33);
  return fract((p.xx + p.yx) * p.xy) * 2. - 1.;
}
float waves(vec2 p, vec2 period) {
  vec2 i = floor(p), f = p - i, u = f * f * f * (f * (f * 6. - 15.) + 10.);
  #define CORNER(o) dot(spin(mod(i + o, period) + period * .37), f - o)
  return mix(mix(CORNER(vec2(0, 0)), CORNER(vec2(1, 0)), u.x), mix(CORNER(vec2(0, 1)), CORNER(vec2(1, 1)), u.x), u.y);
}
float cloud(vec2 p, vec2 period, int octaves) {
  float sum = 0., k = .5;
  for (int i = 0; i < octaves; i++) {
    sum += waves(p, period) * k;
    p = p * 2. + 7.;
    p = mod(p, period * 2.);
    period *= 2.;
    k *= .55;
  }
  return sum;
}
// Distance to the nearest crease of a crumpled sheet.
float crumple(vec2 p, vec2 period) {
  vec2 i = floor(p), f = p - i;
  float near = 8., next = 8.;
  for (int y = -1; y <= 1; y++) {
    for (int x = -1; x <= 1; x++) {
      vec2 o = vec2(x, y);
      vec2 d = o + spin(mod(i + o, period) + 5.3) * .42 + .5 - f;
      float l = length(d);
      if (l < near) { next = near; near = l; } else next = min(next, l);
    }
  }
  return next - near;
}
float height(vec2 at) {
  vec2 bend = vec2(cloud(at * vec2(8., 6.) + 3., vec2(8., 6.), 3), cloud(at * vec2(8., 6.) + 11., vec2(8., 6.), 3));
  float pull = cloud(at * vec2(16., 6.) + bend * 1.5, vec2(16., 6.), 3);
  float soft = cloud(at * vec2(9., 9.) + bend, vec2(9., 9.), 4);
  float wide = crumple(at * vec2(11., 9.) + bend * 1.2, vec2(11., 9.));
  float small = crumple(at * vec2(29., 23.) + bend * 2.2, vec2(29., 23.));
  return pull * .75 + soft * .55 + smoothstep(0., .5, wide) * .34 + smoothstep(0., .45, small) * .11;
}
void main() {
  vec2 e = vec2(1. / 1024., 0.);
  float h = height(vAt);
  vec2 slope = vec2(height(vAt + e.xy) - height(vAt - e.xy), height(vAt + e.yx) - height(vAt - e.yx));
  outCrease = vec4(slope * 14. + .5, h * .6 + .3, 1.);
}`;

// The sun's view of the balloon: what each point of the outer cloth lets
// through, and how far it is. Everything behind it stands in that color.
export const sunVertex = (surface: string) => `
layout(location = 0) in vec2 aCell;
${surface}
uniform vec2 uCells;
uniform mat4 uSunView;
uniform vec2 uSunRange;
uniform float uHalf;
out vec2 vCloth;
out vec3 vSun;
void main() {
  vec2 cell = aCell * uCells;
  vec3 p, a, b;
  drape(cell, p, a, b);
  vCloth = vec2(cell.x / 12. + .5, rested(cell.y).z);
  vec4 s = uSunView * vec4(p, 1.);
  vSun = vec3(s.xy, (-s.z - uSunRange.x) / (uSunRange.y - uSunRange.x));
  gl_Position = vec4(s.xy / uHalf, vSun.z * 2. - 1., 1.);
}`;

export const SUN_FRAGMENT = NYLON + PASSING + `
in vec2 vCloth;
in vec3 vSun;
out vec4 outLight;
void main() {
  Nylon n = nylon(vCloth, fwidth(vCloth));
  outLight = vec4(pow(n.dye, vec3(1.25)) * (1. - .85 * n.dense) * (1. - passing(vSun.xy)), vSun.z);
}`;

export const SUNLIGHT = `
uniform sampler2D uSunMap;
uniform mat4 uSunView;
uniform vec2 uSunRange;
uniform float uHalf;
uniform vec3 uSun;
uniform vec3 uSunLight;
vec3 toSun(vec3 p) {
  vec4 s = uSunView * vec4(p, 1.);
  return vec3(s.xy, (-s.z - uSunRange.x) / (uSunRange.y - uSunRange.x));
}`;
