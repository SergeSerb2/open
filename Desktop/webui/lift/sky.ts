// Outside: the morning sky and a sea of cloud far below. The cloud is a height
// field that is made once, lit once, and then walked by every ray.

import {FILM} from './light.js';

export const PERIOD = 1840;  // metres until the clouds repeat
export const TOP = -40;
export const DEEP = 210;     // from the highest dome down to the lowest gap

const SPIN = `
vec3 spin(vec2 p) {
  vec3 q = fract(p.xyx * vec3(.1031, .1030, .0973));
  q += dot(q, q.yzx + 33.33);
  return fract((q.xxy + q.yxx) * q.zyx);
}`;

// Clouds from above are round puffs on round puffs. The sum of high powers
// joins two puffs in a soft fold.
export const CLOUD_HEIGHT = SPIN + `
in vec2 vAt;
out vec4 outHeight;
float domes(vec2 p, float cells, float seed) {
  p *= cells;
  vec2 i = floor(p), f = p - i;
  float sum = 0.;
  for (int y = -1; y <= 1; y++) {
    for (int x = -1; x <= 1; x++) {
      vec2 o = vec2(x, y);
      vec3 r = spin(mod(i + o, cells) + seed);
      vec2 d = o + .1 + r.xy * .8 - f;
      float size = .5 + .5 * r.z;
      sum += pow(size * sqrt(max(0., 1. - dot(d, d) / (size * size))), 5.);
    }
  }
  return pow(sum, .2);
}
void main() {
  float h = .31 * domes(vAt, 4., 3.) + .39 * domes(vAt, 10., 15.) + .21 * domes(vAt, 24., 27.) + .035 * domes(vAt, 58., 41.);
  outHeight = vec4(h, 0., 0., 1.);
}`;

// r height, g how much sun reaches it, b how open it is to the sky.
export const CLOUD_LIGHT = `
in vec2 vAt;
uniform sampler2D uHeights;
uniform vec3 uSun;
out vec4 outLight;
void main() {
  float h = texture(uHeights, vAt).r;
  vec2 way = normalize(uSun.xy);
  float slope = uSun.z / length(uSun.xy) * ${PERIOD}. / ${DEEP}.;
  float sun = 1., open = 0.;
  vec2 e = vec2(1.5 / 1024., 0.);
  vec2 rise = vec2(texture(uHeights, vAt + e.xy).r - texture(uHeights, vAt - e.xy).r, texture(uHeights, vAt + e.yx).r - texture(uHeights, vAt - e.yx).r);
  vec3 n = normalize(vec3(-rise * ${DEEP}. / (2. * e.x * ${PERIOD}.) * .62, 1.));
  float face = clamp(dot(n, uSun) * 1.02 + .24, 0., 1.);
  for (int i = 1; i <= 40; i++) {
    float d = float(i) * float(i) * .00016;
    float over = textureLod(uHeights, vAt + way * d, log2(1. + d * 120.)).r - (h + d * slope + .004);
    sun = min(sun, 1. - .9 * smoothstep(-.02, .14 + d * .9, over));
  }
  for (int i = 0; i < 3; i++) open += textureLod(uHeights, vAt, 3. + float(i) * 1.6).r / 3.;
  outLight = vec4(h, sun * face, clamp(.5 + (h - open) * 3.4, 0., 1.) * (.6 + .4 * n.z), 1.);
}`;

export const SKY = `
uniform vec3 uSunward;
uniform float uNight;
vec3 heaven(vec3 d) {
  float z = max(d.z, 0.);
  vec3 c = mix(vec3(1.02, .66, .33), vec3(1., .77, .50), smoothstep(0., .035, z));
  c = mix(c, vec3(.55, .75, .73), smoothstep(.03, .13, z));
  c = mix(c, vec3(.105, .385, .67), smoothstep(.10, .36, z));
  c = mix(c, vec3(.020, .155, .43), smoothstep(.30, .95, z));
  float s = max(dot(d, uSunward), 0.);
  c = c * .80 + vec3(1., .62, .30) * (pow(s, 5.) * .22 + pow(s, 60.) * .5);
  if (uNight <= 0.) return c;
  // The last light stays at the edge of the clouds, where the sun went down.
  float last = .35 + .65 * pow(.5 + .5 * dot(normalize(d.xy + 1e-5), normalize(uSunward.xy)), 2.);
  vec3 dark = mix(vec3(.62, .20, .10) * last, vec3(.30, .10, .17) * last, smoothstep(0., .07, z));
  dark = mix(dark, vec3(.050, .052, .165), smoothstep(.04, .22, z));
  dark = mix(dark, vec3(.010, .020, .075), smoothstep(.18, .70, z));
  // On the way to the night the whole sky is red for a moment.
  float dusk = 4. * uNight * (1. - uNight);
  c = mix(c, c * vec3(1.05, .62, .66), dusk);
  return mix(c, dark, smoothstep(0., 1., uNight));
}`;

// Drawn small: sky and cloud have no hard edges.
export const OUTSIDE = SKY + `
in vec2 vAt;
uniform sampler2D uClouds;
uniform vec3 uEye;
uniform mat4 uRays;
uniform float uDrift;
out vec4 outColor;
void main() {
  vec3 ray = normalize((uRays * vec4(vAt * 2. - 1., 1., 0.)).xyz);
  vec3 sky = heaven(ray);
  // Thin ice clouds, high above.
  if (ray.z > .05) {
    vec2 q = ray.xy / (ray.z + .25);
    q = mat2(.86, .51, -.51, .86) * q;
    vec2 bend = .05 * textureLod(uClouds, q * .16, 5.).rg;
    float veil = textureLod(uClouds, q * vec2(.07, .20) + bend + uDrift * .00006, 4.).r * .7 + textureLod(uClouds, q * vec2(.16, .62) + bend, 3.).r * .3;
    sky = mix(sky, mix(vec3(.80, .84, .86), vec3(.07, .08, .17), uNight), smoothstep(.40, .80, veil) * .24 * smoothstep(.05, .5, ray.z));
  }
  if (ray.z > -.004) {
    outColor = vec4(sky, 1.);
    return;
  }
  vec3 rim = heaven(vec3(ray.xy, 0.));
  float t = (${TOP}. - uEye.z) / ray.z, to = min((${TOP - DEEP}. - uEye.z) / ray.z, 9000.);
  // A ray goes in short steps near the cloud and in long ones above it. Far
  // steps are long, so they read a smoother cloud.
  const int STEPS = 64;
  float grow = pow(max(to / t, 1.), 1. / float(STEPS)) - 1., was = 0., before = t, gap = 0.;
  for (int i = 0; i < STEPS && t < to; i++) {
    vec3 p = uEye + ray * t;
    float lod = max(0., log2(t * grow * .12));
    gap = p.z - ${TOP - DEEP}. - ${DEEP}. * textureLod(uClouds, (p.xy + vec2(uDrift, 0.)) / ${PERIOD}., lod).r;
    if (gap < 0.) {
      t = mix(before, t, was / (was - gap));
      break;
    }
    was = gap;
    before = t;
    t += max(t * grow * .45, gap * .8);
  }
  vec3 c = textureLod(uClouds, ((uEye + ray * t).xy + vec2(uDrift, 0.)) / ${PERIOD}., max(0., log2(t * .0012))).rgb;
  vec3 lit = vec3(1.10, .95, .77) * (1.06 * c.g) + vec3(.21, .39, .72) * (.14 + .66 * c.b);
  lit = mix(lit, vec3(.115, .110, .215) * (.35 + .9 * c.g) + vec3(.030, .045, .115) * c.b, smoothstep(0., 1., uNight));
  outColor = vec4(mix(lit, rim, 1. - exp(-t * .00026)), 1.);
}`;

// The stars are points, so they are drawn here at the full size.
export const BACKDROP = FILM + SPIN + `
in vec2 vAt;
uniform sampler2D uBackdrop;
uniform float uBlind;
uniform float uNight;
uniform float uTime;
uniform mat4 uRays;
out vec4 outColor;
vec3 stars(vec3 d) {
  vec3 sum = vec3(0.);
  for (int k = 0; k < 2; k++) {
    float cells = k == 0 ? 26. : 61.;
    vec2 p = vec2(atan(d.x, d.y) * .95, asin(d.z)) * cells, i = floor(p);
    vec3 r = spin(i + float(k) * 71.);
    float size = r.z * r.z, wide = max(length(fwidth(d)) * cells * .62, .012);
    float off = length((p - i - .15 - .7 * r.xy) * vec2(cos(asin(d.z)), 1.));
    float blink = .72 + .28 * sin(uTime * (1.2 + 3. * r.x) + r.y * 40.);
    sum += mix(vec3(1., .82, .62), vec3(.70, .84, 1.), r.x) * smoothstep(wide * 1.9, 0., off) * step(k == 0 ? .35 : .55, r.z) * size * blink * (k == 0 ? 1.7 : .8);
  }
  return sum * smoothstep(.05, .34, d.z);
}
void main() {
  // Four soft reads take the steps out of the small picture.
  vec2 e = .6 / vec2(textureSize(uBackdrop, 0));
  vec3 c = texture(uBackdrop, vAt + e).rgb + texture(uBackdrop, vAt - e).rgb + texture(uBackdrop, vAt + vec2(e.x, -e.y)).rgb + texture(uBackdrop, vAt + vec2(-e.x, e.y)).rgb;
  c *= .25;
  if (uNight > .5) {
    vec3 ray = normalize((uRays * vec4(vAt * 2. - 1., 1., 0.)).xyz);
    if (ray.z > .04) c += stars(ray) * smoothstep(.5, 1., uNight);
  }
  outColor = vec4(film(c * uBlind), 1.);
}`;
