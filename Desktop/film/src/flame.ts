// The fire of the burner: a tongue of gas that a camera can come close to. The
// quad stands along the way of the fire and turns to the eye.

export const FLAME_VERTEX = `
layout(location = 0) in vec2 aCell;
uniform mat4 uView;
uniform vec3 uEye;
uniform vec3 uFrom;
uniform vec3 uWay;
uniform float uLong;
uniform float uBroad;
out vec2 vFire;
void main() {
  vec3 side = normalize(cross(uWay, uEye - uFrom));
  vFire = vec2(aCell.x * 2. - 1., aCell.y);
  gl_Position = uView * vec4(uFrom + side * vFire.x * uBroad + uWay * (vFire.y * 1.1 - .05) * uLong, 1.);
}`;

export const FLAME = `
in vec2 vFire;
uniform sampler2D uCreases;
uniform float uTime;
uniform float uPower;
uniform float uPilot;
out vec4 outColor;
float soft(vec2 p) { return textureLod(uCreases, p, 2.5).z - .5; }
void main() {
  float y = (vFire.y - .045) / .955, x = vFire.x;
  // The gas runs up. The further it is, the more the air tears at it.
  float rush = uTime * 2.1;
  float big = soft(vec2(x * .10 + .3, y * .22 - rush * .33)), fine = soft(vec2(x * .30 + .7, y * .50 - rush * .71));
  x += (big * 1.5 + fine * .8) * y * (.35 + y) + .05 * sin(uTime * 23. + y * 9.) * y;
  float reach = mix(.12, 1., uPower) * (1. + big * .5);
  float up = clamp(y / reach, 0., 1.5);
  float width = .50 * pow(max(up, 0.) * 2.2 + .02, .42) * pow(max(1. - up, 0.), .62) * mix(.55, 1., uPower);
  float d = abs(x) / max(width, 1e-3);
  float body = smoothstep(1.05, .35, d) * step(0., y) * smoothstep(1.05, .75, up) * smoothstep(0., .02, y);
  float core = smoothstep(.75, 0., d) * smoothstep(.95, .1, up);
  float torn = clamp(.75 + fine * 3.2 * smoothstep(.2, .8, up), 0., 1.3);
  vec3 blue = vec3(.03, .15, .80) * smoothstep(.17, .0, up) * (.35 + .5 * smoothstep(.2, 1., d));
  vec3 gold = mix(vec3(1., .33, .035), vec3(1., .72, .30), core) * smoothstep(.02, .17, up);
  vec3 c = (blue + gold * torn + vec3(1., .86, .62) * core * core * smoothstep(.03, .16, up) * .9) * body * min(1., uPower * 4.);
  // The pilot light: a small blue drop that never goes out.
  vec2 p = vec2(vFire.x * 2.4, (vFire.y - .075) * 13.);
  p.x *= 1. + max(p.y, 0.) * .5;
  float drop = exp(-dot(p, p) * 2.2) * uPilot;
  c += vec3(.08, .28, 1.) * drop * (.85 + .15 * sin(uTime * 31.)) + vec3(.7, .85, 1.) * drop * drop * .6;
  float glow = exp(-dot(vec2(vFire.x * 1.2, y - .35), vec2(vFire.x * 1.2, y - .35)) * 5.) * uPower * .10 * smoothstep(1., .6, abs(vFire.x)) * smoothstep(0., .1, vFire.y) * smoothstep(1., .8, vFire.y);
  outColor = vec4(c * 1.25 + vec3(1., .42, .10) * glow, body * .55 * min(1., uPower * 3.));
}`;
