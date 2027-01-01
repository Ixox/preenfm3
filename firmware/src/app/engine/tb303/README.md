# TB-303 — acid bass engine

The TB-303 engine is preenFM3's monophonic acid bass synth. It is a port of
[schwung-303](https://github.com/charlesvestal/schwung-303): the **Open303**
DSP core (Robin Schmidt, MIT) with the **JC-303** Devilfish extensions
(GPL-3.0) and a two-model drive stage (Soft tanh / ProCo RAT).

One carrier voice per timbre (`getMaxVoices() == 1`). Open303 is monophonic;
accent is `velocity >= 100` and slide is a note-on arriving before the previous
note-off, both handled inside `Open303::noteOn()`. No built-in sequencer: drive
it from MIDI notes.

## Upstream

- **schwung-303** — Charles Vestal: <https://github.com/charlesvestal/schwung-303>
- **Open303** — Robin Schmidt: <https://github.com/RobinSchmidt/Open303> (MIT)
- **JC-303** Devilfish extensions — midilab: <https://github.com/midilab/jc303> (GPL-3.0)
- **dm-Rat** drive model — Dave Mollen: <https://github.com/davemollen/dm-Rat> (GPL-3.0)

## Licence

GPL-3.0 (firmware is GPL-3.0). The Open303 core stays MIT; its `LICENSE` is
kept in `open303/`. The vendored files keep their upstream SPDX headers.

## Files

- `Tb303Engine.h/.cpp` — `SynthEngine` adapter: carrier voice, parameter mapping,
  drive, MIDI CC, persistence.
- `Tb303Params.h` — flat normalized parameter set and accessors.
- `EditorTb303.h/.cpp` — four-page editor (`303` / `DEVIL` / `DRIVE` / `GLOBAL`) + shared Arp/Fx.
- `Tb303Registration.cpp` — `EngineDescriptor` and the editor singleton.
- `CMakeLists.txt` — build, wavetable generation.
- `open303/` — vendored Open303 sources.
- `drive.h` — vendored drive stage (Soft/RAT).
- `tools/gen_wavetables.cpp` — host generator for the band-limited tables.

## Wavetables (flash, shared)

Open303's oscillator uses two band-limited wavetables (`SAW303`, `SQUARE303`),
one level per octave: each one has half the harmonics of the one before. They are
identical for every timbre, so they are generated once by `tools/gen_wavetables.cpp`
and stored as `const float` in flash (64 KB), read by all instances.

Open303 has 12 levels of 2048 samples. The flash has the levels 1 to 9: level 1 also
plays the notes of level 0, and the last two are empty. The levels 1 to 3 have 2048
samples, then each one has half the samples of the one before (32 for level 9).

`BlendOscillator::getSample()` chooses the level from the pitch and the oversampling:
the harmonics never go above half the internal sample rate, so the oscillator does not alias.

- The firmware is built with `-DTB303_STATIC_TABLES`: `MipMappedWaveTable` then
  points at the shared tables (`setTableSet`) and the FFT/mipmap code is
  compiled out.
- The generator runs the vendored FFT on the host at build time (see
  `CMakeLists.txt`); it needs a host C++ compiler.
- The square table is baked at the stock Devilfish shaper values; the
  **Shaper Drive** parameter is intentionally not exposed (it would require
  regenerating the table).

## Parameters

All normalized `0..1` unless noted.

| Page | Params |
|---|---|
| `303` | Cutoff, Reso, EnvMod, Decay, Accent, Volume |
| `DEVIL` | Devil (on/off), VolDec, AccDec, FbHpf, Attack, Slide |
| `DRIVE` | Model (Soft/RAT), Drive, Mix |
| `GLOBAL` | Wave, Tuning, Oversmp (Off/2x/4x) |

Mapping to Open303 ranges follows the upstream `apply_*()` helpers
(`linToExp`/`linToLin`).

## MIDI CC

| CC | Parameter |
|---|---|
| 74 | Cutoff |
| 71 | Resonance |
| 75 | Decay |
| 70 | Env Mod |
| 16 | Accent |
| 7 | Volume |
| 12 | Drive |
| 13 | Mix |

Received CCs go through `propagateNewEngineParamValueFromExternal()` (no echo);
editor changes emit feedback via `midiParamFeedback()`.

## Persistence

- Magic: `TB303_PRESET_MAGIC` = `0x54333033` (`"T303"`).
- Blob: `[Tb303Params][12-byte name + pad][TimbreSharedParams]`.

## CPU

The **Oversmp** parameter on the GLOBAL page selects `Off` (1x, default,
lightest), `2x` (good balance) or `4x` (cleanest highs). The hot path
(oscillator, ladder filter, envelopes, `Open303::getSample()`) runs in `float`;
the elliptic anti-alias filter stays `double` (unstable in `float`). At `Off`
the anti-alias filter is bypassed; at `2x` it uses a coefficient set with twice
the cutoff so 2x and 4x have the same ~21.8 kHz band limit.

## Memory

Two instruments at most can use the 303. The two synths (`Tb303Synth`) and the six
engine instances, with the settings, live in `.ram_d1`. The wavetables are in flash.
