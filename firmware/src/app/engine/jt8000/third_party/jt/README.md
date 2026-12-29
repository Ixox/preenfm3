# Vendored: JT-8000 engine core

Source: [`bk40-home/Jteensy8000`](https://github.com/bk40-home/Jteensy8000),
the JP-8000-style float engine for the Teensy 4.1.
**© 2026 Kris Bishop — MIT licensed.** Every file keeps its upstream header.

## What is here

| Path | Content |
|---|---|
| `core/AudioConfig.h` | rate, block size, sizing helpers |
| `core/OscSection.*` | both oscillators, SuperSaw, feedback osc, sync, X-mod, ring, noise |
| `core/FilterSection.*` | filter dispatch, all engines and modes |
| `core/Voice.*` | one voice: envelopes, glide, bend, render |
| `core/SynthCore.*` | **the engine**: both layers, voices, arp, sequencers, clock, FX, render one bus |
| `core/ParameterStore.*` | the parameter state and its control-plane/audio-plane hand-off |
| `core/Performance.*`, `core/PerfRouter.*` | the UPPER/LOWER performance and its note routing |
| `core/Patch.*`, `core/JpMap.*` | patch codec and the JP patch importer (host tools) |
| `core/VoiceAllocator.*` | mono note stack, unison spread, poly-mode enum (the policies the engine reuses) |
| `core/WavetableLib.*` | arb wavetable access (stub, see below) |
| `core/dsp/` | the individual DSP units and the JP law tables |
| `core/dsp/Arpeggiator.*`, `StepSequencer.*`, `BassSequencer.*`, `BassPattern.*`, `TempoClock.*` | the arpeggiator, both sequencers and the clock |
| `core/dsp/ReverbRack.*`, `PlateReverb.*`, `HallReverb.*`, `RoomReverb.*` | the reverbs (inert until a pool is attached, see below) |
| `core/dsp/FxChain.*` | drive, tone EQ, the multi-FX and the int16 JP delay |
| `gen/ParamTable.h` | generated parameter table, used by the engine's parameter layer |
| `jt8000-params/params.yaml` | the source of that table (kept so the table can be regenerated) |

Not vendored: the platform layer, the UI and the shimmer reverb. Everything else
**is** vendored — `SynthCore` with its arpeggiator, both sequencers, the clock,
the performance/router, the delay/tape echo and the plate and hall reverbs — so
the engine is a thin adapter over `SynthCore`.

## Local changes to upstream files

| File | Change | Why |
|---|---|---|
| `core/AudioConfig.h` | `kSampleRate` 48000 → **47916**, `kBlockSize` 128 → **32** | preenFM3's `PREENFM_FREQUENCY` and `BLOCK_SIZE` |
| `core/AudioConfig.h` | `ceilU32` rewritten as a single-return `constexpr` | C++11-compatible form; the rest of the firmware builds at `-std=gnu++11` |
| `core/FilterSection.*`, `core/dsp/OBXaCore.*`, `core/SynthCore.cpp` | the OBXa filter is behind `#ifdef JT_USE_OBXA`, off by default (switch in `OBXaCore.h`) | the JP-8000 has only the VA filters; saves RAM_D1 |
| `core/FilterSection.cpp` | out-of-line definition of `DiodeLadder4::a0` | an odr-used `constexpr` static array member needs one before C++17 |
| `gen/ParamTable.h` | `find()` / `findByCC()` are `inline` instead of `constexpr`, and the table self-check is a runtime `inline bool selfCheck()` | C++11 has no multi-statement `constexpr` |
| `gen/ParamTable.h` | `kParams` is `inline constexpr` | as `static constexpr` every unit that calls `find()` carried its own 21 KB copy (three in the image) |
| `core/SynthCore.h/.cpp` | `drainParams()` added to the public API, and `renderBlock()` calls it | `renderBlock()` drains notes BEFORE parameters, so a note queued in the same block as a poly-mode change played with the old mode and was then killed by the change. The engine calls `drainParams()` before pushing a note |
| `core/AudioConfig.h` | `isPrime` / `nearestPrime` / `primeAtRate` are `constexpr` again | `HallReverb` sizes its lines with them in a constant expression |
| `core/dsp/ReverbRack.*` | **hall is not built either**: `kTotalPoolFloats` is the plate only, `instance(kHall)` returns null, the `_hall` member and its fan-out are gone | measured on the host, the hall sat a few dB under the plate with a comparable tail — 56.8 KB of pool plus a 4.5 KB object for a second flavour of the same thing. Its option index is kept so an old patch that selected it stays readable; it now plays the plate |
| `core/dsp/ReverbRack.*` | shimmer is not built: `kTotalPoolFloats` is plate + hall, `instance(kShimmer)` returns null, `setAlgorithm()` ignores an algorithm whose instance is null | 123.5 KB of shimmer has nowhere to live in this firmware. The null-instance guard matters: without it, selecting shimmer faded the rack into a null instance and silenced the reverb |
| `core/dsp/HallReverb.cpp` | `setHiDamp`/`setLoDamp`/`setLowpass`/`setHipass` map the knob to a corner **frequency** (`onePoleCoeff(expSweep(...))`) instead of `n * 0.85f` / `n * 0.95f` | the raw-coefficient mapping put the **in-loop highpass** at ~10 kHz at damp 0.3, so every lap round the tank discarded everything below 10 kHz and the tail died in 300 ms at ~15 dB below the plate. It also made the four filter knobs mean something different on the hall than on the plate. `onePoleCoeff`/`expSweep` moved to `core/dsp/ReverbPrimitives.h` so both algorithms share one definition |
| `core/dsp/FxChain.*` | `kMaxDelayMs` 10 s → **1250 ms**; the delay line is **int16 (Q14)**, attached by `beginDelay()` from its own buffer, while `kPoolFloats` still counts only the modulation pair | a 10 s stereo float pool is 3.4 MB and does not exist on this board; one int16 line of 1300 ms is 121.7 KB. The Q14 write clamps at ±2.0, so a hot feedback loop saturates instead of wrapping |
| `core/SynthCore.*` | `attachDelayLines()` added to the public API | `begin()` runs in the constructor and cannot reach the delay buffer, which lives in a different RAM region |
| `core/dsp/FxChain.*` | the five delay types as on the JP-8000: one line (1300 ms, int16 Q14), echo = 0.81 × mix², feedback = 0.97 × fb², dry at unity; pan types tap the near side half way (R>L and Pan Stereo: right first; Pan L>R: left first) | measured on JE-8086. Upstream ran two lines with preset ratios, a linear feedback and a dry/wet crossfade |
| `core/JpMap.cpp` | `0x40` follows the measured JP time curve (0..1250 ms; a quarter for Panning Short, an eighth for Mono Short) and `0x42` is imported as it is; the export side does the inverse | matches the `FxChain` law above |
| `core/JpMap.cpp` | `0x47` mono imports as option index 1 (Mono), not 64 | upstream sends 64 to a three-option Select, which clamps to **Unison** |
| `core/dsp/FxChain.*`, `core/SynthCore.*` | `clearDelayLine()`, called on every preset load; it also ends the parameter ramps (`_snapSlews`) so the delay does not glide to its new time | upstream clears the delay line only when the delay type changes, so the previous preset kept echoing |
| `core/dsp/FxChain.*` | the delay line keeps one sample out of two and holds 1200 ms | PreenSamp needs the RAM |
| `core/dsp/FxChain.*` | one-pole low-pass (about 4 kHz) on the delay line input | the JP-8000 echoes lose highs at every repeat (measured on JE-8086) |
| `core/SynthCore.cpp` | OSC2 fine tune spans ±50 cents (upstream ±100) | JE-8086 measured: fine 0 / 50 / 100 = -50 / 0 / +50 cents |
| `core/JpMap.cpp` | JP OSC1 Feedback imports as JFBK (upstream: saw) | the saw got X-MOD, which turned into noise (Fire Guitar, compared with JE-8086) |
| `core/dsp/JpFeedbackOsc.*` | JFBK is a plain saw: Harmonics only changes its level, Feedback does nothing | the JP adds an echo tuned to the note; its 32 KB of delay lines overflowed RAM_D1 in the JT-8000 firmware |
| `core/JpMap.cpp`, `core/SynthCore.cpp` | OSC2 RANGE imports to the semitone, WIDE included (upstream: rounded to octaves); half semitones are snapped | JE-8086 measured: 1..49 = -24..+24 st; +WIDE fine 0/25/50/75/100 = 0/11.5/24/36.5/48 st; -WIDE assumed to mirror it |
| `gen/ParamTable.h`, `jt8000-params/params.yaml` | `fx.delay_time` range 10..10 000 ms → **10..1250 ms**, default 750 → 600 | the JP-8000 maximum; a `static_assert` in `SynthCore.cpp` fails the build if the table and `kMaxDelayMs` disagree |
| `core/WavetableLib.cpp` | **stub**: the AKWF catalogue (~2.1 MB) and the JP TRI morph table (~304 KB) are not shipped; the API and the bucketing laws are kept | flash budget; OscCore falls back to its naive saw / closed form, exactly as upstream does for a missing table |

Everything else is byte-identical to upstream.

## Build

`CMakeLists.txt` builds these sources as a static library with
`CXX_STANDARD 17` (upstream uses `inline constexpr` variables and generic
lambdas), while the firmware itself stays at C++11.

It is built at **`-O3`**, and *not* at the firmware's `-Ofast`: `-ffast-math`
changes float semantics in the filter and oscillator feedback paths. `-O3` keeps
the semantics identical and still inlines the per-sample helpers that `-O2`
leaves as calls. `-funroll-loops` is off by default (`-DJT8000_UNROLL=ON` turns
it on): it doubles the hot code for no measured win on this target. It also applies `${PRE_ENFM3_OPT_FLAGS}` explicitly —
a static library declared in a subdirectory does not inherit the firmware
target's flags, and building this DSP at `-O0` cost 3.5x.
