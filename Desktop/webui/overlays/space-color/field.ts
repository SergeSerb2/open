// Space color field math: exact OKLCH field formula at(x, y), nearest field
// coordinate lookup for outside colors, and preview stop resolution.

export type Rgb = readonly [number, number, number];

const kGridW = 148;
const kGridH = 86;
const kHueSpanDeg = 345;
const kHueOffsetDeg = 2;
const kAddHueStepDeg = 40;

const kWhite: Rgb = [255, 255, 255];
const kDark: Rgb = [19, 19, 19];

function clamp(v: number, lo: number, hi: number): number {
  return Math.max(lo, Math.min(hi, v));
}

function okToSrgb(L: number, C: number, h: number): [number, number, number] {
  const a = C * Math.cos(h);
  const b = C * Math.sin(h);
  const l = (L + 0.3963377774 * a + 0.2158037573 * b) ** 3;
  const m = (L - 0.1055613458 * a - 0.0638541728 * b) ** 3;
  const s = (L - 0.0894841775 * a - 1.291485548 * b) ** 3;
  const encode = (v: number): number =>
    v <= 0.0031308 ? 12.92 * v : 1.055 * v ** (1 / 2.4) - 0.055;
  return [
    encode(4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s),
    encode(-1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s),
    encode(-0.0041960863 * l - 0.7034186147 * m + 1.707614701 * s),
  ];
}

// Field formula: hue across, light above and deep below, in OKLCH.
export function atFloat(x: number, y: number): [number, number, number] {
  const cx = clamp(x, 0, 1);
  const cy = clamp(y, 0, 1);
  const h = ((cx * kHueSpanDeg + kHueOffsetDeg) * Math.PI) / 180;
  const L = 0.955 - 0.31 * cy;
  let C = 0.018 + 0.175 * cy ** 0.8;
  let c = okToSrgb(L, C, h);
  while (c.some(v => v < -0.001 || v > 1.001) && C > 0) {
    C -= 0.002;
    c = okToSrgb(L, C, h);
  }
  return [
    clamp(c[0], 0, 1) * 255,
    clamp(c[1], 0, 1) * 255,
    clamp(c[2], 0, 1) * 255,
  ];
}

export function atRgb(x: number, y: number): Rgb {
  const [r, g, b] = atFloat(x, y);
  return [Math.round(r), Math.round(g), Math.round(b)];
}

function rgbToOklab(rgb: Rgb): [number, number, number] {
  const lin = (v: number): number => {
    const s = v / 255;
    return s <= 0.04045 ? s / 12.92 : ((s + 0.055) / 1.055) ** 2.4;
  };
  const r = lin(rgb[0]);
  const g = lin(rgb[1]);
  const b = lin(rgb[2]);
  const l = Math.cbrt(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b);
  const m = Math.cbrt(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b);
  const s = Math.cbrt(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b);
  return [
    0.2104542553 * l + 0.793617785 * m - 0.0040720468 * s,
    1.9779984951 * l - 2.428592205 * m + 0.4505937099 * s,
    0.0259040371 * l + 0.7827717662 * m - 0.808675766 * s,
  ];
}

let cachedFieldRgba: Uint8ClampedArray | null = null;
let cachedFieldLab: Float32Array | null = null;

function ensureFieldCache(): {rgba: Uint8ClampedArray, lab: Float32Array} {
  if (cachedFieldRgba && cachedFieldLab) {
    return {rgba: cachedFieldRgba, lab: cachedFieldLab};
  }
  const rgba = new Uint8ClampedArray(kGridW * kGridH * 4);
  const lab = new Float32Array(kGridW * kGridH * 3);
  for (let y = 0; y < kGridH; y++) {
    for (let x = 0; x < kGridW; x++) {
      const c = atFloat(x / (kGridW - 1), y / (kGridH - 1));
      const idx = y * kGridW + x;
      rgba[idx * 4] = c[0];
      rgba[idx * 4 + 1] = c[1];
      rgba[idx * 4 + 2] = c[2];
      rgba[idx * 4 + 3] = 255;
      const [L, a, b] = rgbToOklab([c[0], c[1], c[2]]);
      lab[idx * 3] = L;
      lab[idx * 3 + 1] = a;
      lab[idx * 3 + 2] = b;
    }
  }
  cachedFieldRgba = rgba;
  cachedFieldLab = lab;
  return {rgba, lab};
}

export function drawField(canvas: HTMLCanvasElement): void {
  const ctx = canvas.getContext('2d');
  if (!ctx) {
    return;
  }
  const {rgba} = ensureFieldCache();
  const image = new ImageData(new Uint8ClampedArray(rgba), kGridW, kGridH);
  const off = new OffscreenCanvas(kGridW, kGridH);
  off.getContext('2d')!.putImageData(image, 0, 0);
  ctx.imageSmoothingQuality = 'high';
  ctx.drawImage(off, 0, 0, canvas.width, canvas.height);
}

// Finds the closest (x, y) on the field in OKLab space for an outside color.
export function nearestFieldPos(rgb: Rgb): [number, number] {
  const {lab} = ensureFieldCache();
  const [tL, ta, tb] = rgbToOklab(rgb);
  let bestDist = Infinity;
  let bestX = 0;
  let bestY = 0;
  for (let y = 0; y < kGridH; y++) {
    for (let x = 0; x < kGridW; x++) {
      const idx = (y * kGridW + x) * 3;
      const dL = lab[idx]! - tL;
      const da = lab[idx + 1]! - ta;
      const db = lab[idx + 2]! - tb;
      const dist = dL * dL + da * da + db * db;
      if (dist < bestDist) {
        bestDist = dist;
        bestX = x;
        bestY = y;
      }
    }
  }
  return [bestX / (kGridW - 1), bestY / (kGridH - 1)];
}

// Places a new color 40 degrees of hue away from the last one, inside the field.
export function nextDotPos(lastX: number, lastY: number): [number, number] {
  const stepX = kAddHueStepDeg / kHueSpanDeg;
  const nx = lastX + stepX <= 0.94 ? lastX + stepX : Math.max(0.06, lastX - stepX);
  let ny = clamp(lastY, 0.14, 0.86);
  // Keep clear of the +/- control pill in the bottom-right corner.
  if (nx > 0.72 && ny > 0.72) {
    ny = 0.68;
  }
  return [nx, ny];
}

function mix(a: Rgb, b: Rgb, t: number): Rgb {
  return [
    a[0] + (b[0] - a[0]) * t,
    a[1] + (b[1] - a[1]) * t,
    a[2] + (b[2] - a[2]) * t,
  ];
}

function luma(c: Rgb): number {
  return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2];
}

function luminance(c: Rgb): number {
  const lin = (v: number): number => {
    const s = v / 255;
    return s <= 0.03928 ? s / 12.92 : ((s + 0.055) / 1.055) ** 2.4;
  };
  return luma([lin(c[0]), lin(c[1]), lin(c[2])]);
}

// Mirrors space_theme.h ResolveStop for the Strength slider track preview.
export function resolvePreview(color: Rgb, strength01: number, dark: boolean): string {
  const s = clamp(strength01, 0, 1);
  const alpha = 0.2 + 0.68 * s * s;
  let out: Rgb;
  if (!dark) {
    const light = mix(kWhite, color, alpha);
    const m = luma(light);
    out = m < 220 ? mix(light, kWhite, (220 - m) / (255 - m)) : light;
  } else {
    let d = mix(kDark, color, alpha);
    for (let t = alpha; luminance(d) > 0.0319; t *= 0.98) {
      d = mix(kDark, color, t);
    }
    out = d;
  }
  return `rgb(${Math.round(out[0])} ${Math.round(out[1])} ${Math.round(out[2])})`;
}

export function rgbCss(c: Rgb): string {
  return `rgb(${Math.round(c[0])} ${Math.round(c[1])} ${Math.round(c[2])})`;
}

export function hueName(x: number): string {
  const deg = clamp(x, 0, 1) * kHueSpanDeg + kHueOffsetDeg;
  if (deg < 22) {
    return 'Rose';
  }
  if (deg < 55) {
    return 'Orange';
  }
  if (deg < 98) {
    return 'Yellow';
  }
  if (deg < 155) {
    return 'Green';
  }
  if (deg < 205) {
    return 'Teal';
  }
  if (deg < 260) {
    return 'Blue';
  }
  if (deg < 310) {
    return 'Violet';
  }
  return 'Magenta';
}
