# FMini — Minimoog-style engine

Port of the [fmini-1](https://github.com/ruppert/fmini-1) Minimoog emulation,
using the [Felucca-Engines](https://github.com/hugelton/Felucca-Engines) DSP
(Leo Kuroshita / Hügelton Instruments, **MIT**).

Polyphonic: one ANALOG voice per preenFM3 voice slot.

## Files

- `FminiDsp.h` / `FminiDsp.c` — the single translation unit that includes the
  vendored sources and exposes a small C API (params, note on/off, render).
- `FminiEngine.h/.cpp` — `SynthEngine` adapter: voice allocation, int32→float,
  persistence, MIDI CC.
- `EditorFmini.h/.cpp` — three pages: `OSC`, `FLT`, `ENV`.
- `FminiRegistration.cpp` — `EngineDescriptor`.
- `CMakeLists.txt` — excludes `engines/` from the glob, generates the tables.
- `engines/` — vendored `dsp.c`, `felucca_engine.h`, `eng_analog.c`, `LICENSE`.
- `tools/gen_engine_tables.py` — upstream table generator.

## Why the DSP is one C file

The Felucca engines are plain C99, all `static`, and must be `#include`d with a
host that defines `NVOICE`, `NPART`, the `P_*` indices and `track_t`
(`felucca_engine.h` documents the contract). They are also written with C99
designated initializers in an order C++ rejects, so `FminiDsp.c` is compiled as
C and `engines/` is excluded from the CMake source glob.

## Tables

`tools/gen_engine_tables.py --fs 47916` writes `fe_tables.h` at build time
(sine, pitch, filter, tanh). Supported range upstream is 32–96 kHz; 47916 is
preenFM3's rate.

## Parameters

| Page | Params |
|---|---|
| `OSC` | Wave (saw/squ/tri/sin/PWM/sync/sub), Detn, Mix, Nois, Type |
| `FLT` | Cut, Res, Drv, KTrk, EnvA (filter envelope amount) |
| `ENV` | Att, Dec, Sus, Rel |

## Host side (what we wrote)

The engine only reads `p[P_E0..P_E7]`, `p[P_FTYPE]`, `v->ph/s/pitch16/age` and
the `vmod_t` fields; Felucca's modulation matrix, LFO, glide and FX are not
used. `FminiDsp.c` supplies:

- a per-block ADSR (`stage` 1 attack, 2 decay/sustain, 3 release) in `voice_t`;
- the `vmod_t` fill (`inc` from `pitch_inc`, `amp0/amp1` from the envelope,
  `cutoff` from the filter envelope amount, neutral `shape`);
- the note-on/retrigger logic from the upstream reference host, including the
  `engine_t.keep` state slots.

## Output scale

Voice output is int32; `FMINI_OUTPUT_SCALE = 1/65536` keeps a loud single voice
around 0.45 before the timbre volume.

## Banks

`FMINI.BNK` holds the 12 ANALOG presets from upstream in slots 1-12 and the
FMini init patch in slots 13-128. Build it and copy it to the SD card:

```sh
cmake --build build --target fmini_bank     # writes /tmp/FMINI.BNK
cp /tmp/FMINI.BNK /media/<sd>/pfm3/
```

The upstream presets' DIST / CHORUS / DELAY / REVERB **sends are not ported**
(they belong to Felucca's per-track FX; preenFM3 has per-voice filter FX and a
global FxBus instead, with no per-timbre send level), so the bank carries the
sound parameters only.

## Licence

The engine files stay MIT with their upstream SPDX headers; the firmware is
GPL-3.0. See [third_party/NOTICE](../../../../third_party/NOTICE).
