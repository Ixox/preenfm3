#!/usr/bin/env python3
"""Generate a preenFM3 preset bank (.bnk) with 37 PreenWave sounds.

They only use the tables of the firmware, no file of the SD card. With --lite, 32
sounds for the PreenWave with two tables (small and prod firmwares): those of the
normal bank that do not need the other tables, and LITE_SOUNDS.

A slot is ALIGNED_PATCH_SIZE (1024) bytes:

    0..631     PreenWaveParams: the first 158 values
    632..655   PreenWaveParams: file[2][12]
    656..671   preset name (13 bytes + 3 pad)
    672..811   TimbreSharedParams (140 bytes)
    812..823   mode, glide, glide on
    824..1018  unused, zero
    1019..1022 magic 0x50575631 ("PWV1"), written by the storage layer
    1023       zero

Copy the generated file to the card as 0:/pfm3/<name>.bnk: 8 letters at most.
"""

import argparse
import struct
from pathlib import Path

ALIGNED_PATCH_SIZE = 1024
MAGIC = 0x50575631
SLOTS_PER_BANK = 128
MAX_NAME = 12

TABLES = ["Analog", "Vowels", "Harmonics", "Glass", "Growl", "Sync saw", "Organ", "Bells"]
LITE_TABLES = TABLES[:2]
WARPS = ["Off", "Sync", "Bend", "PWM", "Mirror", "Quant", "FM"]
FILTERS = ["LP 12", "LP 24", "Band", "High", "Notch"]
SUBS = ["Sine", "Tri", "Square"]
SHAPES = ["Sine", "Triangle", "Ramp", "Steps", "Pluck", "Pulse"]
RATES = ["4 bars", "2 bars", "1 bar", "1/2", "1/4", "1/8", "1/16", "1/32"]
MODES = ["Free", "Retrig", "Once"]
SOURCES = ["None", "Env 1", "Env 2", "Env 3", "LFO 1", "LFO 2", "LFO 3"]
SOURCES += [f"Macro {i}" for i in range(1, 7)] + ["Velocity", "Note", "Wheel", "Pressure", "Bend", "Slide"]
OSC_TARGETS = ["Pos", "Level", "Amount", "Pan", "Detune", "Width", "Fine"]
TARGETS = ["None"] + [f"{o} {t}" for o in "AB" for t in OSC_TARGETS]
TARGETS += ["Cutoff", "Reso", "Drive", "Flt mix", "Sub", "Noise", "Volume"]

# The points and the curve of each shape: lfoShapes in PreenWaveEngine.cpp.
SHAPE_POINTS = [
    [0.0, 0.7, 1.0, 0.7, 0.0, -0.7, -1.0, -0.7, 0.0],
    [-1.0, -0.5, 0.0, 0.5, 1.0, 0.5, 0.0, -0.5, 0.0],
    [-1.0, -0.72, -0.42, -0.14, 0.14, 0.42, 0.72, 1.0, 0.0],
    [-0.6, 0.8, -0.2, 0.4, -0.8, 1.0, 0.0, -0.4, 1.0],
    [1.0, 0.2, -0.28, -0.56, -0.74, -0.86, -0.94, -1.0, 0.0],
    [1.0, 1.0, 1.0, 1.0, -1.0, -1.0, -1.0, -1.0, 1.0],
]

FX = {"None": 0, "Flange": 1, "Dimension": 2, "Chorus": 3, "Wide": 4, "Doubler": 5, "PingPong": 9, "Diffuser": 10}

# In the order of the parameters of the firmware: (name, min, max, names).
OSC = [
    ("table", 0, 8, TABLES),
    ("pos", 0, 1, None),
    ("level", 0, 1, None),
    ("warp", 0, 6, WARPS),
    ("amount", 0, 1, None),
    ("pan", -1, 1, None),
    ("unison", 1, 7, None),
    ("detune", 0, 1, None),
    ("width", 0, 1, None),
    ("octave", -4, 4, None),
    ("semi", -12, 12, None),
    ("fine", -100, 100, None),
]
FILTER = [
    ("type", 0, 4, FILTERS),
    ("cutoff", 0, 1, None),
    ("reso", 0, 1, None),
    ("drive", 0, 1, None),
    ("key", 0, 1, None),
    ("mix", 0, 1, None),
    ("sub", 0, 1, None),
    ("noise", 0, 1, None),
    ("subwave", 0, 2, SUBS),
    ("volume", 0, 1, None),
]

OSC_INIT = dict(table="Analog", pos=0.5, level=0.8, warp="Off", amount=0, pan=0, unison=1, detune=0.2, width=0.7, octave=0, semi=0, fine=0)
FILTER_INIT = dict(type="LP 24", cutoff=0.6, reso=0.15, drive=0.1, key=0.3, mix=1, sub=0, noise=0, subwave="Sine", volume=0.8)

# The same connections in every sound, after its own ones.
COMMON = [
    ("Macro 1", "Cutoff", 0.4),
    ("Macro 2", "A Pos", 0.5),
    ("Macro 3", "B Pos", 0.5),
    ("Macro 4", "Drive", 0.6),
]
# Then Velocity > Cutoff: 0.08, or velocity_cutoff in the sound.

# Attack, decay, sustain, release, curve, velocity. Times: 8 s x value^3.
PLUCK = (0, 0.42, 0, 0.36, 0, 0.8)
KEYS = (0, 0.62, 0.25, 0.36, 0, 0.8)
BASS = (0.02, 0.45, 0.75, 0.24, 0, 0.6)
LEAD = (0.06, 0.45, 0.85, 0.32, 0, 0.5)
PAD = (0.5, 0.6, 0.85, 0.62, 0, 0.4)

# Mode, glide (8 s x value^3), glide on.
PLAY_MODES = ["Poly", "Mono", "Legato"]
GLIDE_ON = ["Always", "Tied"]
VOICE_INIT = ("Poly", 0, "Always")

# name, then: a, b (oscillators), f (filter), env (3), lfo (3: shape, rate, mode),
# mod (source, target, amount, and smooth if wanted), voice, fx, reverb.
SOUNDS = [
    # Basses
    dict(name="Round Bass", a=dict(pos=0.5, octave=-1), f=dict(cutoff=0.36, sub=0.5, drive=0.25),
         env=[BASS, (0, 0.38, 0.1, 0.25, 0, 0)], mod=[("Env 2", "Cutoff", 0.22)]),
    dict(name="Growl Bass", a=dict(table="Vowels", pos=0.2, octave=-1, warp="Bend", amount=0.3),
         b=dict(table="Sync saw", pos=0.3, level=0.4, octave=-1), f=dict(cutoff=0.5, reso=0.3, drive=0.5, sub=0.4),
         env=[BASS], lfo=[("Sine", "1/4", "Retrig")], mod=[("LFO 1", "A Pos", 0.25), ("LFO 1", "Cutoff", 0.12)]),
    dict(name="Reese", a=dict(pos=0.5, octave=-1, unison=3, detune=0.35), b=dict(pos=0.5, octave=-1, fine=-9, unison=2, detune=0.4),
         f=dict(cutoff=0.48, sub=0.45, drive=0.3), env=[BASS], lfo=[("Sine", "2 bars", "Free")], mod=[("LFO 1", "Cutoff", 0.1)]),
    dict(name="Wobble", a=dict(table="Sync saw", pos=0.35, octave=-1, unison=2), f=dict(cutoff=0.42, reso=0.4, drive=0.45, sub=0.5),
         env=[BASS], lfo=[("Sine", "1/8", "Retrig")], mod=[("LFO 1", "Cutoff", 0.22), ("LFO 1", "A Pos", 0.15)]),
    dict(name="Acid", a=dict(pos=0.5, octave=-1), f=dict(cutoff=0.32, reso=0.72, drive=0.45, key=0.4),
         env=[(0, 0.42, 0.4, 0.2, 0, 0.5), (0, 0.36, 0, 0.25, 0, 0.6)], mod=[("Env 2", "Cutoff", 0.38)]),
    dict(name="Digi Bass", a=dict(pos=0.1, octave=-1, warp="Quant", amount=0.8), b=dict(pos=0.7, warp="PWM", amount=0.38, level=0.4, octave=-1),
         f=dict(cutoff=0.5, drive=0.3, sub=0.4), env=[BASS, (0, 0.34, 0, 0.2, 0, 0)],
         mod=[("Env 2", "Cutoff", 0.25), ("Env 2", "A Amount", -0.3)]),
    # Leads
    dict(name="Super Saw", a=dict(pos=0.5, unison=7, detune=0.35, width=1), b=dict(pos=0.5, octave=1, level=0.4, unison=3, detune=0.3, width=1),
         f=dict(cutoff=0.85, reso=0.05, key=0.4), env=[LEAD], reverb=0.1),
    dict(name="Sync Lead", a=dict(pos=0.5, warp="Sync", amount=0.2), b=dict(pos=0.75, warp="PWM", amount=0.24, level=0.35, octave=-1),
         f=dict(cutoff=0.8, drive=0.3), env=[LEAD, (0, 0.55, 0.2, 0.3, 0, 0)], mod=[("Env 2", "A Amount", 0.55)],
         voice=("Mono", 0.2, "Tied"), fx=("PingPong", 0.4, 0.35)),
    dict(name="Soft Lead", a=dict(pos=0.25), b=dict(pos=0.0, level=0.5, octave=1), f=dict(cutoff=0.65, sub=0.2),
         env=[(0.15, 0.5, 0.85, 0.36, 0, 0.5), (0.45, 0.5, 1, 0.4, 0, 0)], lfo=[("Sine", "1/16", "Free")],
         mod=[("LFO 1", "A Fine", 0.01), ("LFO 1", "B Fine", 0.01), ("Env 2", "A Pos", 0.12)],
         voice=("Legato", 0.22, "Tied"), fx=("PingPong", 0.45, 0.3), reverb=0.1),
    dict(name="PWM Lead", a=dict(pos=0.75, warp="PWM", amount=0.35, unison=2, detune=0.2), b=dict(pos=0.75, level=0.45, octave=-1),
         f=dict(cutoff=0.75, drive=0.2), env=[LEAD], lfo=[("Triangle", "1/2", "Free")], mod=[("LFO 1", "A Amount", 0.25)],
         voice=("Legato", 0.2, "Tied"), fx=("Chorus", 0.4, 0.3)),
    dict(name="Vocal Lead", a=dict(table="Vowels", pos=0.3, unison=2, detune=0.15), b=dict(pos=0.5, level=0.25),
         f=dict(cutoff=0.8, reso=0.1), env=[(0.13, *LEAD[1:])], lfo=[("Triangle", "1 bar", "Retrig")], mod=[("LFO 1", "A Pos", 0.3)],
         voice=("Legato", 0.19, "Tied"), reverb=0.12),
    dict(name="Bit Lead", a=dict(pos=0.1, unison=2, detune=0.15, warp="Quant", amount=0.9), b=dict(pos=0.7, warp="PWM", amount=0.62, level=0.4, octave=1),
         f=dict(cutoff=0.9, reso=0), env=[LEAD], lfo=[("Pulse", "1/8", "Retrig")], mod=[("LFO 1", "A Amount", 0.1)],
         voice=("Mono", 0, "Tied"), fx=("PingPong", 0.35, 0.4)),
    # Pads
    dict(name="Warm Pad", a=dict(pos=0.5, unison=4, detune=0.3, width=1), b=dict(pos=0.3, octave=-1, unison=2, detune=0.2, level=0.6),
         f=dict(cutoff=0.48, sub=0.15), env=[PAD], lfo=[("Sine", "2 bars", "Free")], mod=[("LFO 1", "Cutoff", 0.08)], fx=("Dimension", 0.4, 0.4), reverb=0.2),
    dict(name="Glass Pad", a=dict(table="Glass", pos=0.3, unison=3, detune=0.2, width=1), b=dict(table="Bells", pos=0.2, level=0.3, unison=2),
         f=dict(cutoff=0.7), env=[PAD], lfo=[("Sine", "4 bars", "Free"), ("Triangle", "1 bar", "Free")],
         mod=[("LFO 1", "A Pos", 0.25), ("LFO 2", "B Pos", 0.15)], reverb=0.25),
    dict(name="Choir Pad", a=dict(table="Vowels", pos=0.85, unison=4, detune=0.3, width=1), b=dict(table="Vowels", pos=0.1, level=0.6, octave=-1, unison=3, detune=0.25),
         f=dict(type="LP 12", cutoff=0.8, noise=0.04), env=[PAD], lfo=[("Sine", "2 bars", "Free"), ("Sine", "1 bar", "Free")],
         mod=[("LFO 1", "A Pos", 0.2), ("LFO 2", "B Pos", 0.12)], reverb=0.25),
    dict(name="Sweep Pad", a=dict(pos=0.5, unison=4, detune=0.35, width=1), b=dict(pos=0.7, warp="PWM", amount=0.38, level=0.5, octave=-1, unison=2),
         f=dict(cutoff=0.3, reso=0.4), env=[PAD, (0.75, 0.8, 0.4, 0.6, 0, 0)], mod=[("Env 2", "Cutoff", 0.45)], reverb=0.2),
    dict(name="Slow Morph", a=dict(table="Harmonics", pos=0.5, level=1, unison=2, detune=0.2, width=1), b=dict(table="Sync saw", pos=0.2, level=0.6, unison=3, detune=0.3, width=1),
         f=dict(cutoff=0.6), env=[PAD], lfo=[("Triangle", "4 bars", "Free"), ("Sine", "2 bars", "Free")],
         mod=[("LFO 1", "A Pos", 0.4), ("LFO 2", "B Pos", 0.2), ("LFO 2", "Cutoff", 0.08)], reverb=0.2),
    # Keys
    dict(name="E Piano", a=dict(table="Glass", pos=0.15), b=dict(table="Bells", pos=0.1, level=0.2, octave=1),
         f=dict(cutoff=0.75, key=0.5), env=[KEYS, (0, 0.45, 0, 0.3, 0, 1)], mod=[("Env 2", "A Pos", 0.3), ("Env 2", "B Level", 0.2)], fx=("Chorus", 0.35, 0.2), reverb=0.07),
    dict(name="Drawbars", a=dict(table="Organ", pos=0.45), b=dict(table="Organ", pos=0.8, level=0.3, octave=1), f=dict(type="LP 12", cutoff=0.85, drive=0.2),
         env=[(0, 0.3, 1, 0.15, 0, 0)], lfo=[("Sine", "1/16", "Free")], mod=[("LFO 1", "A Fine", 0.01), ("LFO 1", "B Fine", 0.01), ("Wheel", "A Pos", 0.5)], reverb=0.07),
    dict(name="Clavi", a=dict(pos=0.7, warp="PWM", amount=0.56, level=1), f=dict(type="Band", cutoff=0.66, reso=0.1, mix=0.35, drive=0.35, key=0.5),
         env=[(0, 0.5, 0.1, 0.2, 0, 0.8), (0, 0.35, 0, 0.2, 0, 1)], mod=[("Env 2", "Cutoff", 0.15)]),
    dict(name="Toy Bells", a=dict(pos=0.0, octave=1), b=dict(pos=0.2, level=0.08, octave=2, semi=5, fine=57), f=dict(cutoff=0.9, key=0.4),
         env=[(0, 0.55, 0, 0.5, 0, 0.8), (0, 0.36, 0, 0.34, 0, 0.5)], lfo=[("Sine", "1 bar", "Retrig")],
         mod=[("Env 2", "B Level", 0.35), ("LFO 1", "B Pos", -0.13)], velocity_cutoff=0, reverb=0.04),
    dict(name="FM Keys", a=dict(pos=0.0, warp="FM", amount=0.15), b=dict(pos=0.0, level=0.3, octave=1), f=dict(cutoff=0.85),
         env=[KEYS, (0, 0.42, 0.1, 0.3, 0, 1)], mod=[("Env 2", "A Amount", 0.3)], reverb=0.1),
    # Plucks
    dict(name="Pluck", a=dict(pos=0.5, unison=3, detune=0.2), f=dict(cutoff=0.42, reso=0.2, key=0.5),
         env=[PLUCK, (0, 0.34, 0, 0.3, 0, 0.6)], mod=[("Env 2", "Cutoff", 0.35)], fx=("PingPong", 0.4, 0.35), reverb=0.1),
    dict(name="Glass Pluck", a=dict(table="Glass", pos=0.4), b=dict(table="Bells", pos=0.6, level=0.35), f=dict(cutoff=0.75),
         env=[PLUCK, (0, 0.32, 0, 0.3, 0, 0.6)], mod=[("Env 2", "A Pos", 0.4), ("Env 2", "Cutoff", 0.15)], fx=("PingPong", 0.45, 0.4), reverb=0.15),
    dict(name="Kalimba", a=dict(table="Organ", pos=0.05), b=dict(table="Bells", pos=0.35, level=0.35), f=dict(cutoff=0.62, key=0.5),
         env=[PLUCK, (0, 0.22, 0, 0.2, 0, 0.5)], mod=[("Env 2", "B Level", 0.5)], reverb=0.1),
    dict(name="Trance Pluck", a=dict(pos=0.5, unison=7, detune=0.3, width=1), f=dict(cutoff=0.48, reso=0.15, key=0.4),
         env=[(0, 0.48, 0, 0.4, 0, 0.5), (0, 0.38, 0, 0.3, 0, 0.4)], mod=[("Env 2", "Cutoff", 0.4)], fx=("PingPong", 0.35, 0.45), reverb=0.12),
    dict(name="Marimba", a=dict(pos=0.0), b=dict(table="Bells", pos=0.0, level=0.3), f=dict(cutoff=0.6, key=0.6),
         env=[(0, 0.38, 0, 0.34, 0, 0.8), (0, 0.2, 0, 0.2, 0, 0.5)], mod=[("Env 2", "B Level", 0.4)], reverb=0.07),
    # Rhythms and effects
    dict(name="Step Seq", a=dict(pos=0.6, unison=2), f=dict(cutoff=0.5, reso=0.45, drive=0.3, sub=0.25),
         env=[LEAD], lfo=[("Steps", "1/2", "Retrig")], mod=[("LFO 1", "Cutoff", 0.25), ("LFO 1", "A Pos", 0.15)], fx=("PingPong", 0.35, 0.3)),
    dict(name="Gated", a=dict(pos=0.5, unison=5, detune=0.3, width=1), f=dict(cutoff=0.7), env=[LEAD],
         lfo=[("Pulse", "1/16", "Retrig")], mod=[("LFO 1", "Volume", 0.4)], reverb=0.12),
    dict(name="Robot", a=dict(table="Vowels", pos=0.5, warp="Quant", amount=0.45), b=dict(pos=0.1, level=0.4, octave=-1, warp="Quant", amount=0.87),
         f=dict(cutoff=0.8, drive=0.3), env=[LEAD], lfo=[("Steps", "1/4", "Free")], mod=[("LFO 1", "A Pos", 0.45)], fx=("Flange", 0.4, 0.4)),
    dict(name="Wind", a=dict(level=0.0), f=dict(type="LP 24", cutoff=0.55, reso=0.75, noise=1, key=1),
         env=[PAD], lfo=[("Sine", "1 bar", "Free"), ("Triangle", "1/2", "Free")], mod=[("LFO 1", "Cutoff", 0.06), ("LFO 2", "Volume", 0.1)], reverb=0.25),
    dict(name="Riser", a=dict(table="Sync saw", pos=0.1, unison=5, detune=0.4, width=1), f=dict(cutoff=0.3, reso=0.3, noise=0.15),
         env=[(0.3, 0.5, 1, 0.5, 0, 0.3), (0.85, 0.8, 1, 0.5, 0, 0)], mod=[("Env 2", "Cutoff", 0.6), ("Env 2", "A Pos", 0.8)], reverb=0.2),
    # Moving pads: LFOs of different lengths, and steps made soft by Smooth.
    dict(name="Tide Pad", a=dict(pos=0.45, unison=3, detune=0.25, width=1), b=dict(table="Harmonics", pos=0.3, level=0.55, octave=-1, unison=2, detune=0.2),
         f=dict(type="Band", cutoff=0.52, reso=0.35, mix=0.8, sub=0.2), env=[PAD], lfo=[("Sine", "2 bars", "Free"), ("Steps", "1 bar", "Free"), ("Triangle", "4 bars", "Free")],
         mod=[("LFO 1", "Cutoff", 0.16), ("LFO 2", "Cutoff", 0.07, 0.45), ("LFO 2", "B Pos", 0.25, 0.5), ("LFO 3", "Reso", 0.25), ("LFO 3", "Flt mix", 0.15), ("LFO 1", "A Pan", 0.35), ("LFO 1", "B Pan", -0.35)],
         fx=("Dimension", 0.4, 0.4), reverb=0.25),
    dict(name="Ghost Pad", a=dict(table="Vowels", pos=0.35, warp="FM", amount=0.05, unison=3, detune=0.2, width=1), b=dict(pos=0.05, level=0.35, octave=1, unison=2, detune=0.15),
         f=dict(type="Notch", cutoff=0.55, reso=0.1), env=[PAD, (0.6, 0.7, 0.3, 0.6, 0, 0), (0.8, 0.8, 0.6, 0.6, 0, 0)],
         lfo=[("Triangle", "4 bars", "Free"), ("Sine", "1 bar", "Free"), ("Steps", "2 bars", "Free")],
         mod=[("LFO 1", "Cutoff", 0.22), ("LFO 3", "A Pos", 0.3, 0.6), ("Env 3", "A Amount", 0.12), ("LFO 2", "A Fine", 0.006), ("LFO 2", "B Fine", -0.009), ("Env 2", "Reso", 0.2), ("LFO 1", "B Level", 0.2)],
         fx=("Chorus", 0.3, 0.3), reverb=0.35),
    dict(name="Liquid Pad", a=dict(table="Glass", pos=0.3, warp="Bend", amount=0.35, unison=3, detune=0.2, width=1), b=dict(pos=0.7, warp="PWM", amount=0.32, level=0.4, unison=2, detune=0.25),
         f=dict(cutoff=0.42, reso=0.45, sub=0.15), env=[PAD], lfo=[("Steps", "1 bar", "Retrig"), ("Sine", "2 bars", "Free"), ("Triangle", "1/2", "Free")],
         mod=[("LFO 1", "Cutoff", 0.13, 0.4), ("LFO 2", "Cutoff", 0.1), ("LFO 1", "A Pos", 0.25, 0.55), ("LFO 2", "A Amount", 0.3), ("LFO 3", "B Amount", 0.15), ("LFO 2", "Reso", -0.2), ("Note", "A Pan", 0.6)],
         fx=("PingPong", 0.5, 0.35), reverb=0.25),
    dict(name="Orbit Pad", a=dict(table="Organ", pos=0.4, unison=4, detune=0.2, width=0.6), b=dict(table="Bells", pos=0.25, level=0.3, octave=1, unison=2, detune=0.2),
         f=dict(cutoff=0.5, reso=0.25, drive=0.2, noise=0.02), env=[(0.55, 0.6, 0.85, 0.66, 0, 0.4), (0.9, 0.8, 0.5, 0.6, 0, 0)],
         lfo=[("Sine", "1 bar", "Retrig"), ("Triangle", "2 bars", "Retrig"), ("Sine", "4 bars", "Free")],
         mod=[("LFO 1", "Cutoff", 0.09), ("LFO 2", "Cutoff", -0.14), ("LFO 1", "A Pan", 0.5), ("LFO 1", "B Pan", -0.5), ("LFO 3", "A Detune", 0.2), ("LFO 2", "B Level", 0.25), ("LFO 3", "A Pos", 0.35), ("Env 2", "B Pos", 0.4)],
         fx=("Diffuser", 0.4, 0.4), reverb=0.3),
    # Poly with glide
    dict(name="Slide Poly", a=dict(pos=0.5, unison=2, detune=0.2, width=0.8), b=dict(pos=0.5, level=0.6, octave=-1, unison=2, detune=0.15),
         f=dict(cutoff=0.45, reso=0.2, drive=0.2, key=0.4), env=[(0.12, 0.5, 0.8, 0.42, 0, 0.5), (0.2, 0.55, 0.35, 0.4, 0, 0.4)],
         lfo=[("Sine", "1 bar", "Free")], mod=[("Env 2", "Cutoff", 0.25), ("LFO 1", "Cutoff", 0.04)],
         voice=("Poly", 0.23, "Tied"), fx=("Chorus", 0.35, 0.3), reverb=0.12),
]

# Only in the lite bank, after the sound of the normal bank given as key. The warps
# replace the tables that are missing.
LITE_SOUNDS = {
    "Digi Bass": [
        dict(name="Talk Bass", a=dict(table="Vowels", pos=0.1, octave=-1, warp="Bend", amount=0.25), b=dict(pos=0.5, level=0.35, octave=-1),
             f=dict(type="LP 12", cutoff=0.72, reso=0.15, drive=0.5, sub=0.45), env=[BASS], lfo=[("Triangle", "1/4", "Retrig")],
             mod=[("LFO 1", "A Pos", 0.3), ("Wheel", "A Amount", 0.5)]),
        dict(name="Sync Wobble", a=dict(pos=0.5, octave=-1, warp="Sync", amount=0.35, unison=2), f=dict(cutoff=0.45, reso=0.4, drive=0.45, sub=0.5),
             env=[BASS], lfo=[("Sine", "1/8", "Retrig")], mod=[("LFO 1", "Cutoff", 0.2), ("LFO 1", "A Amount", 0.25)]),
    ],
    "Sweep Pad": [
        dict(name="Crystal Pad", a=dict(pos=0.0, warp="FM", amount=0.1, unison=3, detune=0.15, width=1), b=dict(pos=0.1, level=0.25, octave=2, unison=2, detune=0.15),
             f=dict(cutoff=0.75), env=[PAD], lfo=[("Sine", "4 bars", "Free"), ("Triangle", "1 bar", "Free")],
             mod=[("LFO 1", "A Amount", 0.08), ("LFO 2", "B Level", 0.12), ("LFO 2", "A Pos", 0.08)], fx=("Chorus", 0.3, 0.3), reverb=0.25),
        dict(name="Drift Pad", a=dict(pos=0.4, unison=3, detune=0.25, width=1), b=dict(table="Vowels", pos=0.6, level=0.6, octave=-1, unison=2, detune=0.2),
             f=dict(cutoff=0.58, reso=0.25, sub=0.15), env=[PAD], lfo=[("Triangle", "4 bars", "Free"), ("Sine", "2 bars", "Free"), ("Steps", "1 bar", "Free")],
             mod=[("LFO 1", "B Pos", 0.35), ("LFO 2", "Cutoff", 0.1), ("LFO 2", "A Pan", 0.35), ("LFO 2", "B Pan", -0.35), ("LFO 1", "A Pos", 0.15), ("LFO 3", "Cutoff", 0.05, 0.5)],
             fx=("Dimension", 0.4, 0.4), reverb=0.25),
    ],
    "FM Keys": [
        dict(name="Tine Piano", a=dict(pos=0.0, warp="FM", amount=0.06), b=dict(pos=0.0, level=0.06, octave=3, semi=4),
             f=dict(cutoff=0.8, key=0.5), env=[KEYS, (0, 0.34, 0, 0.3, 0, 1)], lfo=[("Sine", "1/2", "Free")],
             mod=[("Env 2", "A Amount", 0.1), ("Env 2", "B Level", 0.14), ("LFO 1", "A Pan", 0.3)], fx=("Chorus", 0.35, 0.2), reverb=0.07),
        dict(name="Sine Organ", a=dict(pos=0.0), b=dict(pos=0.12, level=0.45, octave=1, semi=7), f=dict(type="LP 12", cutoff=0.85, drive=0.25, sub=0.55),
             env=[(0, 0.3, 1, 0.15, 0, 0)], lfo=[("Sine", "1/16", "Free")],
             mod=[("LFO 1", "A Fine", 0.01), ("LFO 1", "B Fine", 0.01), ("Wheel", "B Level", 0.4)], velocity_cutoff=0, reverb=0.07),
    ],
    "Trance Pluck": [
        dict(name="Wood Mallet", a=dict(pos=0.05), b=dict(pos=0.0, level=0.1, octave=2), f=dict(cutoff=0.62, key=0.6),
             env=[(0, 0.38, 0, 0.34, 0, 0.8), (0, 0.17, 0, 0.17, 0, 0.6)], mod=[("Env 2", "B Level", 0.55), ("Env 2", "Cutoff", 0.15)], reverb=0.07),
    ],
    "Wind": [
        dict(name="Sync Riser", a=dict(pos=0.5, warp="Sync", amount=0.0, unison=5, detune=0.4, width=1), f=dict(cutoff=0.3, reso=0.3, noise=0.15),
             env=[(0.3, 0.5, 1, 0.5, 0, 0.3), (0.85, 0.8, 1, 0.5, 0, 0)], mod=[("Env 2", "Cutoff", 0.6), ("Env 2", "A Amount", 0.9)], reverb=0.2),
    ],
}

# Measured, so that a chord has about the same level with every sound. Acid,
# PWM Lead, Glass Pluck, Kalimba and Marimba are lower: their peaks are high.
VOLUMES = {
    "Round Bass": 0.61,
    "Growl Bass": 0.74,
    "Reese": 0.54,
    "Wobble": 0.76,
    "Acid": 0.65,
    "Digi Bass": 0.49,
    "Super Saw": 0.76,
    "Sync Lead": 0.47,
    "Soft Lead": 0.48,
    "PWM Lead": 0.65,
    "Vocal Lead": 1,
    "Bit Lead": 0.67,
    "Warm Pad": 0.51,
    "Glass Pad": 0.4,
    "Choir Pad": 0.7,
    "Sweep Pad": 0.54,
    "Slow Morph": 0.5,
    "E Piano": 1,
    "Drawbars": 0.38,
    "Clavi": 1,
    "Toy Bells": 0.75,
    "FM Keys": 0.61,
    "Pluck": 1,
    "Glass Pluck": 0.65,
    "Kalimba": 0.65,
    "Trance Pluck": 1,
    "Marimba": 0.65,
    "Step Seq": 0.52,
    "Gated": 0.71,
    "Robot": 0.75,
    "Wind": 1,
    "Riser": 1,
    "Tide Pad": 1,
    "Ghost Pad": 1,
    "Liquid Pad": 0.33,
    "Orbit Pad": 0.45,
    "Slide Poly": 1,
    # Lite bank
    "Talk Bass": 0.6,
    "Sync Wobble": 0.6,
    "Crystal Pad": 0.75,
    "Drift Pad": 0.45,
    "Tine Piano": 1,
    "Sine Organ": 0.33,
    "Wood Mallet": 0.9,
    "Sync Riser": 0.55,
}


def number(owner, name, value, low, high, names):
    if isinstance(value, str):
        if names is None or value not in names:
            raise SystemExit(f"{owner}: unknown {name} {value!r}")
        value = names.index(value)
    if not low <= value <= high:
        raise SystemExit(f"{owner}: {name} {value} outside {low}..{high}")
    return float(value)


def rows(owner, layout, init, changes):
    unknown = set(changes) - {row[0] for row in layout}
    if unknown:
        raise SystemExit(f"{owner}: unknown {unknown}")
    values = {**init, **changes}
    return [number(owner, name, values[name], low, high, names) for name, low, high, names in layout]


def build_values(sound):
    name = sound["name"]
    unknown = set(sound) - {"name", "a", "b", "f", "env", "lfo", "mod", "voice", "fx", "reverb", "velocity_cutoff"}
    if unknown:
        raise SystemExit(f"{name}: unknown {unknown}")
    values = rows(name, OSC, OSC_INIT, sound["a"])
    values += rows(name, OSC, OSC_INIT, sound.get("b", dict(level=0)))
    values += rows(name, FILTER, FILTER_INIT, {"volume": VOLUMES.get(name, 0.8), **sound["f"]})

    envs = sound["env"] + [(0, 0.4, 0.2, 0.37, 0, 0), (0.3, 0.5, 0.5, 0.5, 0, 0)]
    for env in (envs[0], envs[1], (0.3, 0.5, 0.5, 0.5, 0, 0)):
        assert len(env) == 6
        values += [number(name, "envelope", v, 0, 1, None) for v in env]

    lfos = sound.get("lfo", [])
    lfos = lfos + [("Sine", "1 bar", "Free"), ("Triangle", "1/2", "Free"), ("Steps", "1/8", "Free")][len(lfos) :]
    for shape, rate, mode in lfos:
        shape = SHAPES.index(shape)
        points = SHAPE_POINTS[shape]
        values += [float(shape), float(RATES.index(rate)), float(MODES.index(mode)), points[8]] + points[:8]

    values += [0.0] * 6  # macros
    connections = sound.get("mod", []) + COMMON + [("Velocity", "Cutoff", sound.get("velocity_cutoff", 0.08))]
    assert len(connections) <= 16
    for source, target, amount, *smooth in connections:
        values += [float(SOURCES.index(source)), float(TARGETS.index(target)), number(name, "connection", amount, -1, 1, None)]
        values += [number(name, "smooth", smooth[0] if smooth else 0, 0, 1, None)]
    values += [0.0] * 4 * (16 - len(connections))
    assert len(values) == 158, len(values)
    return values


def is_lite(sound):
    return all(sound.get(o, {}).get("table", "Analog") in LITE_TABLES for o in "ab")


def lite_bank():
    sounds = []
    for sound in SOUNDS:
        if is_lite(sound):
            sounds.append(sound)
        for extra in LITE_SOUNDS.get(sound["name"], []):
            if not is_lite(extra):
                raise SystemExit(f"{extra['name']}: its table is not in the lite version")
            sounds.append(extra)
    return sounds


def build_slot(sound):
    name = sound["name"].encode("ascii")
    if len(name) > MAX_NAME:
        raise SystemExit(f"{sound['name']}: name too long")
    fx, param1, param2 = sound.get("fx", ("None", 0.5, 0.5))
    shared = (
        struct.pack("<4f", 0.0, 90.0, 0.0, 1.0)  # engineArp1
        + struct.pack("<4f", 1.0, 12.0, 14.0, 0.0)  # engineArp2
        + struct.pack("<4I", 0, 0, 0, 0)  # engineArpUserPatterns
        + struct.pack("<4f", 0.0, 0.5, 0.5, 1.0)  # effect1: none
        + struct.pack("<4f", FX[fx], param1, param2, 1.0)  # effect2
        + name.ljust(16, b"\x00")  # presetName[13] + padding
        + struct.pack("<II6III", 0x41525041, 1, 0, 0, 0, 0, 0, 0, 0, 0)  # arpAdvanced
        + struct.pack("<f", sound.get("reverb", 0.0))  # reverbSend
    )
    assert len(shared) == 140, len(shared)
    mode, glide, glide_on = sound.get("voice", VOICE_INIT)
    voice = struct.pack("<3f", PLAY_MODES.index(mode), number(sound["name"], "glide", glide, 0, 1, None), GLIDE_ON.index(glide_on))
    slot = struct.pack("<158f", *build_values(sound)) + bytes(24) + name.ljust(16, b"\x00") + shared + voice
    slot = slot.ljust(ALIGNED_PATCH_SIZE - 5, b"\x00") + struct.pack("<I", MAGIC) + b"\x00"
    assert len(slot) == ALIGNED_PATCH_SIZE
    return slot


def main():
    root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--lite", action="store_true", help="bank for the PreenWave with two tables, build/PW_LITE.BNK")
    parser.add_argument("--out", help="output .bnk file, build/PreenWav.bnk by default")
    args = parser.parse_args()
    sounds = lite_bank() if args.lite else SOUNDS

    filler = build_slot(dict(name="Init", a={}, f={}, env=[LEAD]))
    slots = [build_slot(sound) for sound in sounds]
    slots += [filler] * (SLOTS_PER_BANK - len(slots))

    out = Path(args.out or root / "build" / ("PW_LITE.BNK" if args.lite else "PreenWav.bnk"))
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(b"".join(slots))
    print(f"wrote {out} ({SLOTS_PER_BANK} slots)")
    for i, sound in enumerate(sounds):
        print(f"  {i:3d}  {sound['name']}")
    print(f"  {len(sounds)}..{SLOTS_PER_BANK - 1} Init")


if __name__ == "__main__":
    main()
