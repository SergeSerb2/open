// The instruments. Every sound is made here from sines, saws and noise; there
// are no recordings. A voice adds itself to a stereo track at a time in seconds.

export const RATE = 48000, TAU = Math.PI * 2;
export const hz = note => 440 * 2 ** ((note - 69) / 12);

// Always the same noise.
export const random = seed => () => {
  seed = seed + 0x6D2B79F5 | 0;
  let t = Math.imul(seed ^ seed >>> 15, 1 | seed);
  t = t + Math.imul(t ^ t >>> 7, 61 | t) ^ t;
  return ((t ^ t >>> 14) >>> 0) / 2147483648 - 1;
};

export const track = seconds => [new Float32Array(Math.ceil(seconds * RATE)), new Float32Array(Math.ceil(seconds * RATE))];
const clamp = (v, a = 0, b = 1) => Math.min(b, Math.max(a, v));
export const soft = (a, b, v) => { const t = clamp((v - a) / (b - a)); return t * t * (3 - 2 * t); };

// Runs a voice: "make" gives one sample (or a left and right pair) for a time.
export function put(to, at, long, gain, pan, make) {
  const first = Math.max(0, Math.round(at * RATE)), last = Math.min(to[0].length, Math.round((at + long) * RATE));
  const l = gain * Math.cos((pan + 1) * Math.PI / 4) * 1.414, r = gain * Math.sin((pan + 1) * Math.PI / 4) * 1.414;
  for (let i = first; i < last; i++) {
    const v = make((i - first) / RATE);
    if (typeof v === 'number') {
      to[0][i] += v * l;
      to[1][i] += v * r;
    } else {
      to[0][i] += v[0] * l;
      to[1][i] += v[1] * r;
    }
  }
}

// A filter that can move: low, band and high at once.
export function filter() {
  let a = 0, b = 0;
  return (x, cut, q = .7) => {
    const g = Math.tan(Math.PI * Math.min(cut, RATE * .45) / RATE), k = 1 / q, d = 1 / (1 + g * (g + k));
    const v1 = d * (a + g * (x - b)), v2 = b + g * v1;
    a = 2 * v1 - a;
    b = 2 * v2 - b;
    return {low: v2, band: v1 * k, high: x - k * v1 - v2};
  };
}

const saw = (phase, step) => {
  let v = 2 * phase - 1;
  if (phase < step) {
    const t = phase / step;
    v -= t + t - t * t - 1;
  } else if (phase > 1 - step) {
    const t = (phase - 1) / step;
    v -= t * t + t + t + 1;
  }
  return v;
};

// Warm strings: five saws a note, a little out of tune, under a soft filter.
export function pad(to, at, long, notes, gain, {dark = 500, bright = 1400, attack = .6, release = 1.2} = {}) {
  const dice = random(Math.round(at * 100) + notes[0]);
  for (const note of notes) {
    const f = [-.09, -.04, 0, .05, .08].map(cents => hz(note + cents)), phase = f.map(() => dice() * .5 + .5), l = filter(), r = filter(), slow = dice() * 6;
    put(to, at, long + release, gain / notes.length, 0, t => {
      let a = 0, b = 0;
      for (let i = 0; i < 5; i++) {
        const step = f[i] * (1 + .0016 * Math.sin(t * 4.6 + i * 2 + slow)) / RATE;
        phase[i] = (phase[i] + step) % 1;
        const v = saw(phase[i], step);
        a += v * (1 - i * .2);
        b += v * (.2 + i * .2);
      }
      const e = soft(0, attack, t) * (1 - soft(long, long + release, t)), cut = dark + (bright - dark) * soft(0, long, t) + 90 * Math.sin(t * .8 + slow);
      return [l(a, cut).low * e * .5, r(b, cut).low * e * .5];
    });
  }
}

// A felt piano: soft hammer, partials that get a little sharp and die one by one.
export function piano(to, at, note, gain, pan = 0, long = 4) {
  const f = hz(note), dice = random(note * 7 + Math.round(at * 50)), hammer = filter(), partials = [];
  for (let n = 1; n <= 9 && f * n < 9000; n++) {
    partials.push([f * n * Math.sqrt(1 + .0004 * n * n) * TAU, Math.exp(-(n - 1) * (.62 + note * .004)) * (n === 7 ? .3 : 1), (.55 + .35 * n) * (f / 330) ** .6, dice() * 3]);
  }
  put(to, at, long, gain * .55, pan, t => {
    let v = 0;
    for (const [w, a, d, p] of partials) {
      v += a * (.7 * Math.exp(-t * d * 2.2) + .3 * Math.exp(-t * d * .55)) * Math.sin(w * t + p * .1);
    }
    return (v * soft(0, .006, t) + hammer(dice(), 420, .8).low * Math.exp(-t * 60) * .8) * (1 - soft(long - .5, long, t));
  });
}

// A plucked string.
export function pluck(to, at, note, gain, pan = 0, bright = .5, long = 2.4) {
  const f = hz(note), keep = .5 + .22 * bright, size = RATE / f - (1 - keep), n = Math.ceil(size), part = n - size, line = new Float32Array(n + 2), dice = random(note * 31 + Math.round(at * 200));
  let last = 0;
  for (let i = 0; i < n + 2; i++) {
    last += (dice() - last) * (.18 + .7 * bright);
    line[i] = last;
  }
  let i = 0, old = 0, dc = 0;
  const lose = Math.exp(-6.9 / (f * (1.1 + 1.6 * (440 / f) ** .5)));
  put(to, at, long, gain * 1.7, pan, t => {
    const a = line[i], b = line[(i + 1) % n], v = a + (b - a) * part;
    line[i] = (v * keep + old * (1 - keep)) * lose;
    old = v;
    i = (i + 1) % n;
    dc += (v - dc) * .002;
    return (v - dc) * soft(0, .002, t) * (1 - soft(long - .3, long, t));
  });
}

// Glass: one sine that shakes another.
export function bell(to, at, note, gain, pan = 0, long = 3.2, hard = 1) {
  const w = hz(note) * TAU;
  put(to, at, long, gain * .5, pan, t => (Math.sin(w * t + hard * 1.4 * Math.exp(-t * 5) * Math.sin(w * 3.01 * t)) * Math.exp(-t * 1.6) + .3 * Math.sin(w * 2.003 * t) * Math.exp(-t * 3.2)) * soft(0, .004, t) * (1 - soft(long - .5, long, t)));
}

export function bass(to, at, long, note, gain, open = 1) {
  const f = hz(note), low = filter();
  let p = 0;
  put(to, at, long + .12, gain, 0, t => {
    p = (p + f / RATE) % 1;
    const body = Math.sin(p * TAU), edge = low(saw(p, f / RATE), 160 + 520 * open * Math.exp(-t * 6), 1).low;
    return Math.tanh((body * .9 + edge * .45) * 1.2) * soft(0, .008, t) * (1 - soft(long, long + .1, t)) * (.75 + .25 * Math.exp(-t * 4));
  });
}

export function kick(to, at, gain, deep = 46) {
  const dice = random(5);
  let p = 0;
  put(to, at, .5, gain, 0, t => {
    p += (deep + 110 * Math.exp(-t * 34)) / RATE;
    return Math.tanh(1.5 * Math.sin(p * TAU)) * Math.exp(-t * 8) * soft(0, .001, t) * (1 - soft(.4, .5, t)) + dice() * Math.exp(-t * 400) * .15;
  });
}

// Many hands, not a machine.
export function clap(to, at, gain, seed = 1) {
  for (let hand = 0; hand < 5; hand++) {
    const dice = random(seed * 17 + hand), f = filter(), tone = 1050 + 260 * dice();
    put(to, at + .006 + .011 * hand + .003 * dice(), .22, gain * .5, .6 * dice(), t => f(dice(), tone, 1.6).band * Math.exp(-t * (hand === 4 ? 24 : 70)));
  }
}

export function shaker(to, at, gain, seed) {
  const dice = random(seed), f = filter();
  put(to, at, .09, gain, .35, t => f(dice(), 6800, .9).high * soft(0, .018, t) * Math.exp(-t * 46));
}

// A drum of skin: for the way up.
export function tom(to, at, gain, note = 45, pan = 0) {
  const dice = random(note), f = filter();
  let p = 0;
  put(to, at, .8, gain, pan, t => {
    p += hz(note) * (1 + .5 * Math.exp(-t * 22)) / RATE;
    return Math.sin(p * TAU) * Math.exp(-t * 6) + f(dice(), 900).low * Math.exp(-t * 40) * .5;
  });
}

// The burner: gas that rushes out, and the air in the balloon that answers.
export function roar(to, at, long, gain, seed = 3, high = 1) {
  const dice = random(seed), a = filter(), b = filter(), c = filter(), d = filter();
  let brown = 0, p = 0, shake = 0;
  put(to, at - .03, long + 1.1, gain, 0, t => {
    const x = dice(), y = dice(), e = soft(0, .07, t) * (1 - soft(long * .75, long + .75, t)), e2 = soft(0, .02, t) * Math.exp(-t * 5);
    brown = brown * .985 + x * .12;
    shake += (y - shake) * .0016;
    const loud = e * (1 + 9 * shake);
    p += (38 + 26 * Math.exp(-t * 7)) * high / RATE;
    const mid = a(x, (240 + 260 * e) * high, .9).band, hiss = b(y, 1500 * high * (.6 + .6 * e), .6).band;
    return [(brown * .9 + mid * .8 + hiss * .26 + c(x, 4600).high * .05) * loud + Math.sin(p * TAU) * (e * .55 + e2 * .7),
      (brown * .9 + mid * .8 + d(x, 1300 * high * (.6 + .6 * e), .6).band * .26 + c(y, 4600).high * .05) * loud + Math.sin(p * TAU) * (e * .55 + e2 * .7)];
  });
}

// Wind whose tone goes with "tone(t)" and whose force goes with "force(t)".
export function wind(to, at, long, gain, tone, force, seed = 8) {
  const a = random(seed), b = random(seed + 1), l = filter(), r = filter();
  put(to, at, long, gain, 0, t => {
    const f = tone(t), e = force(t);
    return [l(a(), f * (1 + .1 * Math.sin(t * 1.3)), 1.1).band * e, r(b(), f * (1 + .1 * Math.sin(t * 1.1 + 2)), 1.1).band * e];
  });
}

// Cloth that falls open and pulls its ropes tight.
export function cloth(to, at, gain, long = .7, seed = 21) {
  const dice = random(seed), f = filter(), g = filter();
  put(to, at, long, gain, 0, t => {
    const x = dice(), flap = .55 + .45 * Math.sin(TAU * (17 * t - 7 * t * t)), snap = Math.exp(-t * 55) * 2.2;
    const v = f(x, 500 + 1900 * Math.exp(-t * 7), .8).band * (snap + flap * Math.exp(-t * 6));
    return [v, v * .7 + .3 * g(x, 700).low * Math.exp(-t * 9)];
  });
}

// ---------------------------------------------------------------- rooms

// A large soft room: eight long loops that feed each other.
export function room(input, {decay = 3.2, damp = 4200, before = .025} = {}) {
  const n = input[0].length, out = [new Float32Array(n), new Float32Array(n)], wait = Math.round(before * RATE);
  const sizes = [1559, 1931, 2203, 2593, 2957, 3323, 3767, 4211].map(v => Math.round(v * 1.25)), lines = sizes.map(v => new Float32Array(v)), at = sizes.map(() => 0), low = sizes.map(() => 0);
  const keep = sizes.map(v => 10 ** (-3 * v / RATE / decay)), g = 1 - Math.exp(-TAU * damp / RATE), v = new Float32Array(8);
  const smear = [[241, 0], [347, 1], [557, 0], [701, 1]].map(([size, side]) => ({line: new Float32Array(size), side, at: 0}));
  for (let i = wait; i < n; i++) {
    const x = [input[0][i - wait], input[1][i - wait]];
    for (const s of smear) {
      const old = s.line[s.at], y = old - .62 * x[s.side];
      s.line[s.at] = x[s.side] + .62 * y;
      s.at = (s.at + 1) % s.line.length;
      x[s.side] = y;
    }
    let sum = 0;
    for (let k = 0; k < 8; k++) {
      low[k] += (lines[k][at[k]] - low[k]) * g;
      v[k] = low[k] * keep[k];
      sum += v[k];
    }
    sum *= .25;
    for (let k = 0; k < 8; k++) {
      lines[k][at[k]] = x[k & 1] + v[k] - sum;
      at[k] = at[k] + 1 === sizes[k] ? 0 : at[k] + 1;
    }
    out[0][i] = (v[0] - v[2] + v[4] - v[6]) * .5;
    out[1][i] = (v[1] - v[3] + v[5] - v[7]) * .5;
  }
  return out;
}

// An echo that walks from side to side.
export function echo(input, seconds, back = .42, cut = 2600) {
  const n = input[0].length, out = [new Float32Array(n), new Float32Array(n)], d = Math.round(seconds * RATE), a = filter(), b = filter();
  for (let i = d; i < n; i++) {
    out[0][i] = a((input[0][i - d] + input[1][i - d]) * .5 + out[1][i - d] * back, cut).low;
    out[1][i] = b(out[0][i - d] * back * 1.4, cut).low;
  }
  return out;
}
