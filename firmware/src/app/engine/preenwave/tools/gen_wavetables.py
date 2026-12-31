#!/usr/bin/env python3
"""Generate the factory wavetables of PreenWave (standard library only).

Each frame is a list of harmonics, or one cycle of a function, written at 8 levels with fewer and fewer of
them, so that high notes do not alias. The first level, for the low notes, is only kept for the bright tables,
in an array of its own. The layout must match PreenWaveDsp.h.

    gen_wavetables.py output.h [count]    only the first tables, all of them by default
"""

import cmath
import math
import sys

FRAMES = 24
LEVELS = [(1024, 256), (512, 128), (256, 64), (128, 32), (64, 16), (64, 8), (64, 4), (64, 2)]  # size, harmonics
HARMONICS = 256
SINE = [math.sin(2 * math.pi * i / 1024) for i in range(1024)]


def analog(m):
    """Sine, triangle, saw, square, thin pulse."""

    def pulse(h, width):
        return math.sin(math.pi * h * width) / h * 4 / math.pi

    shapes = [
        lambda h: 1.0 if h == 1 else 0.0,
        lambda h: (8 / math.pi ** 2) * (-1) ** ((h - 1) // 2) / (h * h) if h % 2 else 0.0,
        lambda h: (2 / math.pi) / h,
        lambda h: (4 / math.pi) / h if h % 2 else 0.0,
        lambda h: pulse(h, 0.1),
    ]
    x = m * (len(shapes) - 1)
    i = min(int(x), len(shapes) - 2)
    return [shapes[i](h) * (1 - x + i) + shapes[i + 1](h) * (x - i) for h in range(1, HARMONICS + 1)]


# The resonances of a voice, in Hz and dB: A, E, I, O, U.
VOWELS = [
    [(730, 0), (1090, -5), (2440, -12), (3500, -18)],
    [(430, 0), (1950, -9), (2550, -11), (3500, -17)],
    [(270, 0), (2290, -10), (3010, -12), (3500, -17)],
    [(520, 0), (830, -7), (2410, -20), (3500, -26)],
    [(300, 0), (720, -10), (2240, -26), (3500, -32)],
]
VOWEL_NOTE = 130.8  # they are at their place on C3


def vowels(m):
    """A, E, I, O, U."""
    x = m * (len(VOWELS) - 1)
    i = min(int(x), len(VOWELS) - 2)
    # Stays a little on each vowel.
    t = min(1, max(0, (x - i - 0.2) / 0.6))
    t = t * t * (3 - 2 * t)
    peaks = [(f0 * (f1 / f0) ** t, 10 ** ((l0 + (l1 - l0) * t) / 20)) for (f0, l0), (f1, l1) in zip(VOWELS[i], VOWELS[i + 1])]
    out = []
    for h in range(1, HARMONICS + 1):
        f = h * VOWEL_NOTE
        a = 0.22 / h ** 1.3
        for centre, level in peaks:
            fall = 1 if f < centre else (centre / f) ** 1.5
            a += level * fall / (1 + ((f - centre) / (55 + centre * 0.05)) ** 2)
        out.append(a if f < 5000 else a * (5000 / f) ** 2)
    return out


def fft(x):
    if len(x) == 1:
        return x
    even, odd = fft(x[::2]), fft(x[1::2])
    half = len(x) // 2
    turned = [cmath.exp(-2j * math.pi * k / len(x)) * odd[k] for k in range(half)]
    return [even[k] + turned[k] for k in range(half)] + [even[k] - turned[k] for k in range(half)]


def cycle(function):
    """The harmonics of one cycle: function(p) for p from 0 to 1. Sines, then cosines."""
    spectrum = fft([complex(function((i + 0.5) / 4096)) for i in range(4096)])
    sines, cosines = [], []
    for h in range(1, HARMONICS + 1):
        c = spectrum[h] * cmath.exp(-1j * math.pi * h / 4096) / 2048
        sines.append(-c.imag)
        cosines.append(c.real)
    return sines, cosines


def harmonics(m):
    """A few harmonics that climb over a quiet fundamental."""
    centre = 5 * m
    return [(0.35 if h == 1 else 0.0) + math.exp(-(((math.log2(h) - centre) / 0.35) ** 2)) for h in range(1, HARMONICS + 1)]


def glass(m):
    """A sine that modulates its own phase."""
    turn = 2 * math.pi
    return cycle(lambda p: math.sin(turn * (p + 0.35 * m * math.sin(turn * 3 * p) + 0.12 * m * math.sin(turn * 7 * p))))


GROWL_NOTE = 65.4  # its resonances are at their place on C2


def growl(m):
    """A mouth that opens and closes, distorted."""

    def move(points):
        x = m * (len(points) - 1)
        i = min(int(x), len(points) - 2)
        t = (x - i) ** 2 * (3 - 2 * (x - i))
        return points[i] * (points[i + 1] / points[i]) ** t

    def peak(h, centre, width):
        return math.exp(-((math.log2(h * GROWL_NOTE / centre) / width) ** 2))

    low, high = move([240, 420, 800, 520]), move([800, 2000, 1300, 3000])
    levels = [(h, (0.45 + 2.6 * peak(h, low, 0.5) + 5 * peak(h, high, 0.36)) / h) for h in range(1, 129)]
    levels = [(h, a) for h, a in levels if a > 1e-4]

    def wave(p):
        return sum(a * math.sin(2 * math.pi * h * p) for h, a in levels)

    top = max(abs(wave(i / 512)) for i in range(512))
    return cycle(lambda p: math.tanh(1.7 * wave(p) / top))


def sync_saw(m):
    """A saw started again by each cycle, 1 to 5 times faster."""
    return cycle(lambda p: (1 - 2 * ((p * (1 + 4 * m)) % 1)) * (1 - 0.4 * p))


def organ(m):
    """Drawbars, from hollow to full."""
    bars = {1: 1.0, 2: 0.2 + 0.8 * m, 3: 0.9 * (1 - m) + 0.3, 4: 0.7 * m, 6: 0.5 * (1 - m), 8: 0.6 * m * m, 10: 0.3 * m, 12: 0.35 * m * m, 16: 0.45 * m ** 3}
    return [bars.get(h, 0.0) for h in range(1, HARMONICS + 1)]


def bells(m):
    """Partials far from each other. The high ones appear one after the other."""
    partials = [(1, 1.0), (4, 0.5), (7, 0.7), (11, 0.6), (18, 0.55), (29, 0.45), (47, 0.35)]
    out = [0.0] * HARMONICS
    for i, (h, level) in enumerate(partials):
        out[h - 1] = level * min(1.0, max(0.0, m * len(partials) - i + 1.2))
    return out


def frame(amplitudes):
    cosines = [0.0] * HARMONICS
    if isinstance(amplitudes, tuple):
        amplitudes, cosines = amplitudes
    samples = []
    scale = None
    for size, count in LEVELS:
        step = 1024 // size
        active = [(h, a) for h, a in enumerate(amplitudes[:count], 1) if abs(a) > 1e-6]
        shifted = [(h, a) for h, a in enumerate(cosines[:count], 1) if abs(a) > 1e-6]
        level = [
            sum(a * SINE[(h * i * step) & 1023] for h, a in active) + sum(a * SINE[(h * i * step + 256) & 1023] for h, a in shifted)
            for i in range(size)
        ]
        if scale is None:
            scale = 32000 / max(abs(v) for v in level)
        level = [max(-32767, min(32767, round(v * scale))) for v in level]
        samples += level + level[:1]
    return samples


# The others have next to nothing above 128 harmonics.
BRIGHT = (analog, growl, sync_saw)


def write_array(out, name, tables, size):
    out.write(f"static const int16_t {name}[{len(tables)}][{size}] = {{\n")
    for frames in tables:
        out.write("{\n")
        for samples in frames:
            out.write(",".join(map(str, samples)) + ",\n")
        out.write("},\n")
    out.write("};\n")


def main():
    tables = [analog, vowels, harmonics, glass, growl, sync_saw, organ, bells]
    if len(sys.argv) > 2:
        tables = tables[:int(sys.argv[2])]
    with open(sys.argv[1], "w") as out:
        low = LEVELS[0][0] + 1
        size = sum(s + 1 for s, _ in LEVELS[1:])
        data = [[frame(table(f / (FRAMES - 1))) for f in range(FRAMES)] for table in tables]
        bright = [i for i, table in enumerate(tables) if table in BRIGHT]
        out.write("// Generated by gen_wavetables.py\n#include <stdint.h>\n\n")
        write_array(out, "preenWaveFactoryTables", [[f[low:] for f in frames] for frames in data], FRAMES * size)
        write_array(out, "preenWaveLowTables", [[f[:low] for f in data[i]] for i in bright], FRAMES * low)
        index = ",".join(str(bright.index(i)) if i in bright else "-1" for i in range(len(tables)))
        out.write(f"// The one of each table in preenWaveLowTables, or -1.\nstatic const int8_t preenWaveLowIndex[{len(tables)}] = {{{index}}};\n")


main()
