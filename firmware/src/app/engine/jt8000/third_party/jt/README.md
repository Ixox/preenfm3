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
| `core/dsp/FxChain.*` | drive, tone EQ, the multi-FX and the 650 ms int16 delay |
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
| `core/FilterSection.cpp` | out-of-line definition of `DiodeLadder4::a0` | an odr-used `constexpr` static array member needs one before C++17 |
| `gen/ParamTable.h` | `find()` / `findByCC()` are `inline` instead of `constexpr`, and the table self-check is a runtime `inline bool selfCheck()` | C++11 has no multi-statement `constexpr` |
| `gen/ParamTable.h` | `kParams` is `inline constexpr` | as `static constexpr` every unit that calls `find()` carried its own 21 KB copy (three in the image) |
| `core/SynthCore.h/.cpp` | `drainParams()` added to the public API, and `renderBlock()` calls it | `renderBlock()` drains notes BEFORE parameters, so a note queued in the same block as a poly-mode change played with the old mode and was then killed by the change. The engine calls `drainParams()` before pushing a note |
| `core/AudioConfig.h` | `isPrime` / `nearestPrime` / `primeAtRate` are `constexpr` again | `HallReverb` sizes its lines with them in a constant expression |
| `core/dsp/ReverbRack.*` | **hall is not built either**: `kTotalPoolFloats` is the plate only, `instance(kHall)` returns null, the `_hall` member and its fan-out are gone | measured on the host, the hall sat a few dB under the plate with a comparable tail — 56.8 KB of pool plus a 4.5 KB object for a second flavour of the same thing. Its option index is kept so an old patch that selected it stays readable; it now plays the plate |
| `core/dsp/ReverbRack.*` | shimmer is not built: `kTotalPoolFloats` is plate + hall, `instance(kShimmer)` returns null, `setAlgorithm()` ignores an algorithm whose instance is null | 123.5 KB of shimmer has nowhere to live in this firmware. The null-instance guard matters: without it, selecting shimmer faded the rack into a null instance and silenced the reverb |
| `core/dsp/HallReverb.cpp` | `setHiDamp`/`setLoDamp`/`setLowpass`/`setHipass` map the knob to a corner **frequency** (`onePoleCoeff(expSweep(...))`) instead of `n * 0.85f` / `n * 0.95f` | the raw-coefficient mapping put the **in-loop highpass** at ~10 kHz at damp 0.3, so every lap round the tank discarded everything below 10 kHz and the tail died in 300 ms at ~15 dB below the plate. It also made the four filter knobs mean something different on the hall than on the plate. `onePoleCoeff`/`expSweep` moved to `core/dsp/ReverbPrimitives.h` so both algorithms share one definition |
| `core/dsp/FxChain.*` | `kMaxDelayMs` 10 s → **650 ms**; the delay lines are **int16 (Q15)**, attached by `beginDelay()` from their own buffer, while `kPoolFloats` still counts only the modulation pair | a 10 s stereo float pool is 3.4 MB and does not exist on this board; 650 ms int16 is 121.7 KB. 650 ms because only one of the 63 factory programs exceeds it (the longest is 1056 ms). The Q15 write clamps, so a hot feedback loop saturates instead of wrapping |
| `core/JpMap.cpp` | `0x42` (JP DELAY LEVEL) maps through `Xform::DelayLevel`, `raw / 2`, instead of `Direct`; the export side doubles it back | the JP's DELAY LEVEL is a **send** (dry at unity, level adds wet); `fx.delay_mix` is a **crossfade** (`FxChain`: `dry = 1 - wet`), so a JP program at level 127 imported with **no dry signal at all** — the note disappeared. Halving keeps the dry at least as loud as the wet, which is the closest one crossfade can get |
| `core/SynthCore.*` | `attachDelayLines()` added to the public API | `begin()` runs in the constructor and cannot reach the delay buffer, which lives in a different RAM region |
| `gen/ParamTable.h`, `jt8000-params/params.yaml` | `fx.delay_time` range 10..10 000 ms → **10..650 ms**, default 750 → 600 | the buffer is 650 ms; a `static_assert` in `SynthCore.cpp` fails the build if the table and `kMaxDelayMs` disagree. The default had to move too: 750 ms is outside the new ceiling and normalised to the very top of the knob |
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
