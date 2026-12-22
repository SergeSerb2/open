"""The melody. It drives the pins, the teeth and the sound. An original waltz in D, 22 teeth, 12 bars."""
import math, struct, wave, sys, random

EIGHTH = 0.215
BARS = 12
REV = BARS * 6 * EIGHTH           # seconds for one turn of the cylinder
TEETH = 22                        # tooth 0 is the lowest note, D3; the scale is D major
_deg = [0, 2, 4, 5, 7, 9, 11]
freq = lambda i: 146.83 * 2 ** ((_deg[i % 7] + 12 * (i // 7)) / 12)

# (eighth, tooth): a left hand in broken chords and a melody that climbs, waits and comes home
_bass = [(0, 4, 9), (5, 9, 14), (3, 7, 12), (4, 8, 11), (0, 4, 9), (2, 6, 11), (3, 7, 10), (4, 8, 13), (5, 9, 12), (3, 7, 12), (4, 8, 11), (0, 7, 9)]
_mel = [[(0, 16), (2, 18), (3, 17), (4, 16)], [(0, 19), (3, 18), (5, 16)], [(0, 17), (2, 19), (4, 21)], [(0, 20), (3, 18)],
        [(0, 16), (1, 17), (2, 18), (4, 21)], [(0, 20), (2, 19), (4, 18)], [(0, 19), (3, 17), (5, 16)], [(0, 15), (2, 18), (4, 17)],
        [(0, 19), (1, 18), (2, 19), (4, 21)], [(0, 17), (3, 19), (5, 18)], [(0, 18), (2, 15), (4, 17)], [(0, 14), (3, 16), (4, 18), (5, 21)]]
NOTES = []
for b in range(BARS):
    c = _bass[b]
    for e, k in ((0, c[0]), (2, c[1]), (3, c[2]), (4, c[1] if b % 2 else c[2] - 2)):
        NOTES.append((b * 6 + e, k, 0.55))
    for e, k in _mel[b]:
        NOTES.append((b * 6 + e, k, 1.0))
NOTES = sorted({(e * EIGHTH, k): v for e, k, v in NOTES}.items())
NOTES = [(t, k, v) for (t, k), v in NOTES]


def synth(path, start, seconds, rate=44100):
    """Struck steel: a pure tone, two inharmonic partials, a small tick, and a wooden room."""
    n = int(seconds * rate)
    L, R = [0.0] * n, [0.0] * n
    for t, k, v in NOTES + [(t + REV, k, v) for t, k, v in NOTES] + [(t - REV, k, v) for t, k, v in NOTES]:
        i0 = int((t - start) * rate)
        if i0 >= n or i0 < -3 * rate:
            continue
        f = freq(k) * 2
        pan = 0.32 + 0.36 * k / TEETH
        for q, (ratio, amp, dec) in enumerate(((1.0, 1.0, 1.5), (2.0, 0.16, 0.8), (6.27, 0.20, 0.16), (17.5, 0.05, 0.04))):
            if f * ratio > 18000:
                continue
            w = 2 * math.pi * f * ratio / rate
            tau = dec * (440 / f) ** 0.35 * rate
            for i in range(max(0, i0), min(n, i0 + int(tau * 4.5))):
                d = i - i0
                s = v * amp * math.exp(-d / tau) * math.sin(w * d) * min(1, d / 40)
                L[i] += s * (1 - pan)
                R[i] += s * pan
    rnd = random.Random(1)
    for d_, g in ((1031, .20), (1777, .16), (2713, .12), (4421, .10), (6007, .07)):       # room
        for ch, o in ((L, 0), (R, 137)):
            for i in range(d_ + o, n):
                ch[i] += ch[i - d_ - o] * g * 0.7
    m = max(max(map(abs, L)), max(map(abs, R)))
    fade = int(0.35 * rate)
    with wave.open(path, 'wb') as w:
        w.setnchannels(2); w.setsampwidth(2); w.setframerate(rate)
        out = bytearray()
        for i in range(n):
            g = 0.8 / m * min(1, (n - i) / fade) * min(1, i / 300)
            out += struct.pack('<hh', int(32767 * g * L[i]), int(32767 * g * R[i]))
        w.writeframes(bytes(out))


if __name__ == '__main__':
    synth(sys.argv[1], float(sys.argv[2]), float(sys.argv[3]))
