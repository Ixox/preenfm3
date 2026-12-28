# FMini-1 / Felucca engines — integration plan

Plan to add the [fmini-1](https://github.com/ruppert/fmini-1) Minimoog-emulation
engines to preenFM3. The DSP comes from
[Felucca-Engines](https://github.com/hugelton/Felucca-Engines) (Leo Kuroshita /
Hügelton Instruments, **MIT**), the engine set fmini-1 is built on.

Implemented in [`firmware/src/app/engine/fmini/`](../firmware/src/app/engine/fmini/)
(phases 1-4; the other five engines are not ported yet). See
[Implementation notes](#implementation-notes) for what differs from the plan.

## Summary

The engines fit preenFM3 well, and better than the TB-303 port did:

| | |
|---|---|
| DSP size | `eng_analog.c` 237 lines + `dsp.c` 209 lines |
| Language | plain C99, **fixed point only** — no float, no allocation, no libc |
| Block size | `CTL = 32` — **identical** to preenFM3's `BLOCK_SIZE` |
| Sample rate | tables generated at build time; `--fs 47916` verified working |
| Licence | engines **MIT**, compatible with the firmware's GPL-3.0 |
| Per-voice state | `sizeof(voice_t) = 84 B` → 20 voices × 6 timbres ≈ 10 KB |
| Tables | ~4 KB of flash |

The one thing the MIT repository does **not** ship is the host: envelopes, the
per-block modulation struct, glide and the mod matrix live in Felucca's
`voice.c` / `mod.c`, which are GPL and outside the submodule. The
`felucca_engine.h` contract makes that explicit, and the repository ships a
**120-line reference host** ([`tests/fe_host.c`](https://github.com/hugelton/Felucca-Engines/blob/main/tests/fe_host.c))
that shows exactly the minimum a host must provide. That is the model to copy.

## What the engines are

Six engines share one host:

| Engine | What it is |
|---|---|
| **ANALOG** | fmini-1 itself: two band-limited oscillators (saw/square/tri/sine/PWM/sync/sub), noise, drive, trapezoidal SVF (LP/BP/HP) |
| LOFI | chip voice: pulse/tri/saw, LFSR noise, 4-bit wave memory, sample hold, arpeggio |
| TRIO | three oscillators, ring mod, hard sync, 12 dB multimode filter |
| WHEEL | tonewheel organ: nine drawbars, percussion, key click, rotary |
| NOISE | white/pink/brown, impulses, drift, bit crusher |
| PHASE | phase distortion, eight waves, sub, folder |

The ANALOG engine is the interesting one (it is what fmini-1 *is*); the others
are close to free once the host exists.

## Licence

The engine files stay **MIT** with their upstream SPDX headers; fmini-1's own
firmware is GPL-3.0. preenFM3 is GPL-3.0, so the combination is fine. Record the
port in [third_party/NOTICE](../third_party/NOTICE).

## What the engine actually needs from a host

Verified by reading the sources, not guessed:

`eng_analog.c` reads **only** these fields:

| From `track_t` | From `voice_t` | From `vmod_t` |
|---|---|---|
| `p[P_E0..P_E7]`, `p[P_FTYPE]` | `ph[3]`, `s[8]`, `pitch16`, `age` | `inc`, `pitch16`, `cutoff`, `shape`, `fine`, `amp0`, `amp1`, `envq15` |

It does **not** read `vel`, `gate`, `active`, `env`, `stage` — those are the
host's business. So the whole Felucca modulation matrix (`mod.c`, 383 lines),
the LFO (`voice.c`), glide, bend, spread and the FX bus are **not needed**:

- `m.cutoff = 0` (no envelope/LFO filter modulation)
- `m.shape = 64 << 8` (neutral PWM width)
- `m.inc = pitch_inc(pitch16)` with `pitch16` in 1/16 semitone
- `m.fine = 0`
- `m.amp0`/`m.amp1` = the ADSR in Q15, linearly ramped across the block

What we must write (the `fe_host.c` reference, ~120 lines):

1. A per-voice ADSR producing `env` in Q24 and `stage` (0 off, 1 attack,
   2 decay/sustain, 3 release), ticked once per block. Can reuse PFM3's
   envelope tables or write the simple one from `fe_host.c`.
2. The `vmod_t` fill, per voice, per block.
3. Note start/retrigger: set `note`, `vel`, `gate`, `active`, `stage = 1`,
   `age` (a counter, it seeds the engine's noise), `pitch16 = note * 16`, then
   `e->note_on(t, v)`; on a retrigger of a sounding voice, restore `ph[0..2]`
   and each `s[k]` whose bit `k` of `engine_t.keep` is set (`keep = 0x03` for
   ANALOG: the filter state).

`track_t` is the documented minimal form:

```c
enum { P_ATK, P_REL, P_FTYPE, P_E0, P_E1, P_E2, P_E3, P_E4, P_E5, P_E6, P_E7, P_COUNT };
typedef struct track { int16_t p[P_COUNT]; voice_t v[NVOICE]; } track_t;
```

## Verified before writing this plan

All measured on the host with a throw-away harness:

- **Table generation at our rate works**: `python3 tools/gen_engine_tables.py --fs 47916 fe_tables.h`
  (supported range is 32–96 kHz; the header refuses anything else).
- **Pitch is correct**: a MIDI note 69 sine renders at **440.23 Hz** at 47916 Hz
  (the 0.05 % error is the 1/16-semitone quantisation, the same as upstream).
- **Upstream tests pass** on an untouched clone: 122 golden renders at 44.1, 48
  and 96 kHz, plus ASan/UBSan runs.
- **Sizes**: `sizeof(voice_t) = 84`, `sizeof(vmod_t) = 32`, tables ≈ 3 954 B.

## Files to add

Layout mirrors [tb303](../firmware/src/app/engine/tb303/):

| File | Purpose |
|---|---|
| `fmini/FminiEngine.h/.cpp` | `SynthEngine` adapter: per-voice state, ADSR, vmod fill, int32→float |
| `fmini/FminiParams.h` | flat parameter set (engine params + ADSR) |
| `fmini/EditorFmini.h/.cpp` | `EditorEngine`, pages generated from `engine_t.edit[]` |
| `fmini/FminiRegistration.cpp` | `EngineDescriptor` + editor singleton |
| `fmini/CMakeLists.txt` | globs sources, excludes the single-TU files, runs the table generator |
| `fmini/README.md` | credits, licence, port notes |
| `fmini/engines/` | vendored `dsp.c`, `felucca_engine.h`, `eng_*.c` (MIT) |
| `fmini/tools/gen_engine_tables.py` | vendored generator (runs at build time) |

## The one line: `EngineList.def`

```
X(FMINI,   fmini,   FminiEngine,    5, fmini)
```

`5` is the next free stable id. See [add_new_engine.md](add_new_engine.md).

## Sound engine

The adapter is close to `Tb303Engine` but **polyphonic** (this is a voice-per-note
engine, unlike the monophonic TB-303):

- `getMaxVoices()` returns the shared pool size; the engine renders every
  playing voice, like `Preenfm3Engine` does.
- Per-voice state: `voice_t state_[MAX_NUMBER_OF_VOICES]` plus the timbre's
  parameter mirror, indexed by `voice->slot()`.
- `noteOn(note, velocity)` → allocate a global voice, initialise `voice_t`,
  call `note_on()`.
- `noteOff(note)` → `stage = 3`.
- `voicesNextBlock()` → per playing voice: tick the ADSR, fill `vmod_t`, call
  `render()` into an `int32_t scratch[BLOCK_SIZE]`, convert to float into that
  voice's stereo block, count the playing voices.
- `BLOCK_SIZE == CTL == 32`, so `render()` is called once per block with `n = 32`.

**Output scale.** Voice output is int32, summed; upstream treats `VOICE_FS =
24000` as one voice at −6 dB. Dividing by ~48000 gives a per-voice float near
0.5 at full velocity, which leaves room for polyphony before the timbre's own
volume. Calibrate against the FM1 recordings rather than trusting the constant.

## Parameters

ANALOG's eight (`engine_t.edit[]`, copied verbatim):

| # | Label | Range | Default | Meaning |
|---|---|---|---|---|
| 0 | WAVE | enum | SAW | saw / square / tri / sine / PWM / SYNC / SUB |
| 1 | DTN | 0–127 | 10 | detune, cents (SYNC: semitones, SUB: cents) |
| 2 | MIX | 0–127 | 64 | osc1↔osc2 (SYNC/SUB: the sync/sub level) |
| 3 | NOIS | 0–127 | 0 | noise level |
| 4 | CUT | 0–127 | 90 | filter cutoff |
| 5 | RES | 0–127 | 30 | resonance |
| 6 | DRV | 0–127 | 0 | drive |
| 7 | KTR | 0–127 | 64 | key tracking |

Plus `P_FTYPE` (LP/BP/HP) and the amplitude envelope `P_ATK`, `P_REL` — and, if
we want a full ADSR, `P_DEC`, `P_SUS`.

## Editor

`engine_t` carries everything the UI needs: `edit[8]` with labels, ranges,
defaults, enum names and units, plus `page_title[2]` ("OSC", "FLT") and
`knob[4]` (the four "home" parameters). The editor can therefore be **generated
from the descriptor** instead of hand-written:

- page 1 `OSC`: WAVE, DTN, MIX, NOIS
- page 2 `FLT`: CUT, RES, DRV, KTR, TYPE
- page 3 `ENV`: ATK, DEC, SUS, REL
- shared `Arp/Fx` page via `getCommonPage()`

The 12 ANALOG presets come along too and could seed the default patch.

## Persistence

- Magic: pick a free one, e.g. `FMINI_PRESET_MAGIC = 0x464D4E31` (`"FMN1"`).
- Blob: `[FminiParams][12-byte name + pad][TimbreSharedParams]`, the BYOS/9W9
  layout.

## Blockers

1. **Single translation unit.** The engines are meant to be `#include`d
   (`#include "dsp.c"`, then `#include "eng_analog.c"`), because everything is
   `static`. They must be **excluded from the CMake glob** and pulled in by one
   `.cpp` that defines `NVOICE`, `NPART`, the `P_*` enum and `track_t` first.
   This is the same trick as `fft4g.c` in the TB-303 port, and the main thing
   that will break the first build.
2. **Fixed-point scale.** The int32 output has no documented absolute scale
   beyond `VOICE_FS = 24000`; calibrate the float conversion by ear/measurement.
3. **CPU.** Estimated ~0.6–1 % of the M7 per voice (≈80–100 integer ops/sample,
   47916 Hz), so 16 voices ≈ 10–16 %. For comparison, fmini-1 runs 12 voices on
   a JieLi AC79, far slower than an M7 at 480 MHz. **Measure on hardware**;
   this is an estimate, not a measurement.
4. **`NPART`/`NVOICE` macros.** The header requires both before inclusion. Use
   `NVOICE` = the engine's per-timbre voice cap and `NPART = 1` (preenFM3 has
   one part per timbre, not four).

No API, build-system or licensing blocker: the descriptor, factory, screens and
persistence all come from `EngineList.def`.

## Build

`fmini/CMakeLists.txt`:

- globs `fmini/*.cpp` for the adapter, **excluding** `fmini/engines/`;
- runs `python3 tools/gen_engine_tables.py --fs 47916 <build>/fmini/fe_tables.h`
  as a custom command (needs host Python; no Pillow, unlike fmini-1's own UI
  build);
- adds `fmini/engines` and the generated directory as include dirs.

## Suggested phases

1. **Vendor + verify** — copy `dsp.c`, `felucca_engine.h`, `eng_analog.c`, the
   generator; generate tables at 47916; build the standalone `fe_host`-style
   harness on the PC and confirm the pitch and the golden hashes still match at
   44100 (unchanged files) and that 47916 renders sanely.
2. **`FminiEngine`** — voice state, ADSR, vmod fill, int32→float; register in
   `EngineList.def`; get sound from MIDI notes.
3. **`EditorFmini`** — pages generated from `engine_t.edit[]`.
4. **Persistence + MIDI CC.**
5. **Optional: the other five engines** — one `model` parameter selecting
   `ENG_ANALOG` … `ENG_PHASE`, or separate descriptors if the parameter sets
   differ too much (they do: WHEEL has drawbars, LOFI has a wave memory).

## Smoke test

- Select `FMINI` in the mixer; play a chord (polyphony, unlike TB-303).
- Every ANALOG waveform: saw, square, tri, sine, PWM, SYNC, SUB.
- Filter LP/BP/HP; resonance up to self-oscillation; drive.
- Envelope attack/release, and a retrigger of a sounding voice (the filter
  state is kept, `keep = 0x03`).
- Save/reload a preset; switch PFM3 ↔ FMINI on one timbre.
- Check CPU with 16 voices.

## Implementation notes

Phases 1–4 are done: vendored ANALOG, the adapter, the editor and persistence.

**The one deviation from the plan:** `FminiDsp` is a **`.c` file, not `.cpp`**.
The vendored engines use C99 designated initializers in an order C++ rejects
(`eng_analog.c` sets `.keep` before `.note_on`), so compiling them as C++ fails.
Compiling the single translation unit as C99 — which is what the code is — keeps
the upstream sources unmodified, and the adapter calls an `extern "C"` API.

Other notes:

- **Voice cap**: `FMINI_MAX_VOICES` is 20, matching preenFM3's voice pool, so
  every voice slot maps 1:1 to a Felucca `voice_t` (`sizeof(voice_t) = 84 B`).
- **ADSR**: written in `FminiDsp.c` (attack linear, decay/release one-pole),
  driven by four 0..127 parameters mapped geometrically to time. Felucca's own
  envelope (`params.c`) is GPL and not used.
- **Filter envelope**: exposed as `EnvA` (−64..63), fed into `vmod_t.cutoff`
  with the same scaling upstream uses for its matrix ENV→FILTER amount.
- **Output scale**: `1/65536` per int32 sample, so a loud single voice peaks
  near 0.45 before the timbre volume.
- **Tables**: generated at build time with `--fs 47916`; `Python3` is required
  by CMake.
- **Verification before wiring**: the vendored engine's own test suite passes
  (122 golden renders at 44.1/48/96 kHz), pitch at 47916 Hz measures 440.23 Hz
  for MIDI note 69, and the wrapper renders a note and releases cleanly on the
  host.
- **Memory**: RAM_D1 +10.7 KB (6 × `track`), FLASH +16 KB, tables ~4 KB.
