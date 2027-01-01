# TB-303 engine — integration plan

Plan to add a monophonic TB-303 acid engine to preenFM3, ported from
[schwung-303](https://github.com/charlesvestal/schwung-303). The DSP is the
**Open303** engine (Robin Schmidt, MIT) plus the JC-303 Devilfish extensions
(GPL-3.0) and a two-model drive stage (dm-Rat port, GPL-3.0).

This started as a plan and is now implemented in
[`firmware/src/app/engine/tb303/`](../firmware/src/app/engine/tb303/); see
[Implementation notes](#implementation-notes) for what shipped and the
deviations from the plan.

## Summary

The engine fits the existing engine model well: it is monophonic, has a flat
parameter set, and needs no per-voice pool. The 9W9 engine already proves the
single-voice pattern (`getMaxVoices() == 1`) and a flat parameter blob, so the
work is mostly vendoring DSP plus a `SynthEngine`/`EditorEngine` adapter.

The one real blocker is **RAM**: Open303's band-limited wavetables are stored as
two `double[12][2052]` sets (~394 KB), far beyond the free RAM. The decision is
to store them as **shared `float` tables in flash** (64 KB), generated offline; see [Blockers](#blockers).

## What it is

- One oscillator blended between saw and square, oversampling Off / 2× / 4× (user-selectable).
- TeeBee-style resonant low-pass with envelope modulation.
- Accent (velocity ≥ 100) and slide (legato note overlap), both handled inside
  Open303 — no CC needed.
- Devilfish extras: split normal/accent decay, feedback HPF, soft attack,
  slide time. (Shaper Drive is **not** exposed — the square table is baked at
  its stock value, see [Phase 1](#phase-1--offline-wavetable-generator-shared-const-float-in-flash).)
- Post-synth drive: `Soft` (tanh) or `RAT`, with a dry/wet mix.

No built-in sequencer is required: we drive it from MIDI notes like 9W9.

## Licence

GPL-3.0 (firmware is already GPL-3.0, see [LICENSE](../LICENSE)). The Open303
core stays MIT; keep the upstream `LICENSE` and per-file SPDX headers in the
vendored folder, and record the port in
[third_party/NOTICE](../third_party/NOTICE). No licence conflict.

## Files to add

Layout mirrors [9W9](../firmware/src/app/engine/drum909/) and
[BYOS](../firmware/src/app/engine/byos/):

| File | Purpose |
|---|---|
| `tb303/Tb303Engine.h/.cpp` | `Tb303Engine : SynthEngine`, carrier voice, parameter application |
| `tb303/Tb303Params.h` | `Tb303Params` (flat, normalized) and parameter ids |
| `tb303/EditorTb303.h/.cpp` | `EditorTb303 : EditorEngine`, parameter pages |
| `tb303/Tb303Registration.cpp` | `EngineDescriptor` + editor singleton |
| `tb303/CMakeLists.txt` | Globs sources, adds the vendored include dir and runs the wavetable generator |
| `tb303/README.md` | Engine notes, upstream credits, licence |
| `tb303/open303/` | Vendored Open303 sources + `LICENSE` (keep upstream headers) |
| `tb303/drive.h` | Vendored drive stage (Soft/RAT) |
| `tb303/tools/gen_wavetables.cpp` | Host program: builds the two tables via the vendored FFT/mipmap, dumps a `const float` header |

`plugin.cpp` from upstream is **not** vendored: it is a Move/Schwung plugin
wrapper (`new`, `std::string`, JSON state, int16 stereo out). We write our own
adapter that renders float mono into the carrier block.

## The one line: `EngineList.def`

Add to [EngineList.def](../firmware/src/app/engine/EngineList.def):

```
X(TB303, tb303, Tb303Engine, 4, tb303)
```

`4` is the next free stable id (0–3 are PFM3/DX7/BYOS/909). See
[add_new_engine.md](add_new_engine.md) for the field meanings and the
`EngineDescriptor` contract.

## Sound engine

Follow the 9W9 carrier pattern:

- `getMaxVoices()` returns `1`, like
  [`Drum909Engine::getMaxVoices()`](../firmware/src/app/engine/drum909/Drum909Engine.h#L61).
- Claim one voice on `noteOn()` via `Timbre::allocateVoice()`; reuse it as the
  carrier; release on `noteOff()`.
- `voicesNextBlock()` calls `Open303::getSample()` for `BLOCK_SIZE` frames,
  writes the same value to L and R of the carrier block, then
  `carrier->fxAfterBlock(0, 0, 0)`.
- **No resampler needed**: Open303 takes a sample rate. Call
  `setSampleRate(PREENFM_FREQUENCY)` ([Common.h:45](../firmware/src/app/synth/Common.h#L45)),
  so the DSP runs natively at 47916 Hz instead of resampling like 9W9.
- `noteOn(note, velocity)`: velocity ≥ 100 → accent; a note-on arriving before
  the previous note-off is slide. Open303's `noteOn()` already implements both.
- `noteOff()` → `Open303::noteOn(note, 0, 0)` (velocity 0 is note-off upstream).

All parameter setters are cheap `setX()` calls; call them from
`engineParamChanged()` and `afterNewParamsLoad()`.

## Parameters

Flat, normalized `0..1` floats (except enums/ints), mapped to Open303 ranges as
in upstream `apply_*()`:

| Group | Params |
|---|---|
| 303 | Cutoff, Resonance, Env Mod, Decay, Accent, Volume, Waveform (Saw/Square), Tuning |
| Devilfish | On/Off, Normal Decay, Accent Decay, Feedback HPF, Soft Attack, Slide Time |
| Drive | Model (Soft/RAT), Drive, Mix |

Encode as a compact `Tb303Params` struct of `float`/`uint8_t`; clamp on load.
`engineParamChanged()` applies directly to the live Open303 instance.

## Editor

`EditorTb303 : EditorEngine` with three engine pages (menu buttons) plus the
shared `Arp/Fx` page:

- `303` — Cutoff, Reso, EnvMod, Decay, Accent, Vol.
- `DEVIL` — Devilfish on/off, then the five Devilfish params.
- `DRIVE` — Model, Drive, Mix.
- `GLOBAL` — Waveform, Tuning, Oversmp (Off/2x/4x).
- `Arp/Fx` — return `COMMON_PAGE_ARP_FX` from `getCommonPage()`.

Use the `EditorPageButton`/`EditorPageState` tables and the
`printParameterName()` / `displayParamValue()` / `encoderTurned()` hooks, like
[EditorByos](../firmware/src/app/engine/byos/EditorByos.cpp). Keep labels short
for the fixed-width big font (≤ ~7 chars). A small `drawAlgorithm()` placeholder
or a 303 waveform sketch is optional.

## Persistence

- Magic: `TB303_PRESET_MAGIC = 0x54333033` (`"T303"`).
- Blob: `[Tb303Params][12-byte name + pad][TimbreSharedParams]`, exactly the
  BYOS/9W9 layout, via `getStorageBlob()` / `loadStorageBlob()`.
- Keep the magic in the engine header and in the descriptor.

## MIDI

- Notes/velocity/accent/slide are generic; nothing to add.
- Parameter CCs: map upstream defaults where they matter —
  CC 74 Cutoff, 71 Resonance, 75 Decay, 70 Env Mod, 16 Accent, 7 Volume,
  12 Drive, 13 Mix. Implement `midiData()` and `midiParamFeedback()` with
  `propagateNewEngineParamValueFromExternal()` for received CCs.
- `123` All Notes Off is already handled by the generic MIDI layer.
- No NRPN/patch dump initially (optional later via `midiPatchParam()`).

## Blockers

1. **Wavetable RAM (the blocker) — resolved by shared float tables in flash.**
   `MipMappedWaveTable` holds `tableSet[12][2052]` per table and Open303 has two
   (`waveTable1`, `waveTable2`). The tables are **identical for every timbre**
   (they only depend on the waveform, not on the instance), so they must be a
   single shared copy, not one per engine instance.

   - **Type:** `double` → `float`, and shorter tables for the high notes: 64 KB for
     both, see [Phase 1](#phase-1--offline-wavetable-generator-shared-const-float-in-flash).
   - **Storage:** `const` in flash, generated offline by a host tool that runs the
     existing `renderWaveform()`/`generateMipMap()`/FFT once and emits a header
     (same pattern as the 9W9 sample generator). At runtime the tables are read
     directly from flash: **zero RAM cost**, no init FFT.
   - `MipMappedWaveTable` is patched to point at the shared `const float` table
     set instead of owning an in-RAM array. The generator must use the firmware
     sample rate (`PREENFM_FREQUENCY` = 47916 Hz) so the band limits match.

   Rejected alternatives: per-instance tables (×6 timbres, ~1.15 MB, far over
   budget); reduced `tableLength`/`numTables` in RAM (saves RAM but lowers
   quality). Flash keeps full quality with no RAM.
2. **CPU load.** Internal oversampling (oscillator + filter at 2× or 4× the
   sample rate). The Cortex-M7 double FPU is slow, so the hot path was converted
   to `float` (Phase 7); the elliptic anti-alias filter stays `double`. The
   **Oversmp** parameter (GLOBAL page) selects `Off` (1×, default,
   lightest), `2×` (good CPU/quality balance) or `4×`. At `Off` the anti-alias filter is
   bypassed; at `2×` it uses a doubled-cutoff coefficient set so 2× and 4× share
   the same ~21.8 kHz band limit.
3. **`std::list` in Open303.** `noteList` allocates on `noteOn` (control path,
   not the audio render). Acceptable per the no-allocation-in-audio-path rule,
   but replacing it with a small fixed array is cleaner for firmware.
4. **Dead sequencer code.** `AcidSequencer`/`AcidPattern` are embedded but
   unused when driven by notes. Strip the sequencer member and its
   `getSample()` branch to save RAM/flash and remove its dependencies.
5. **Drive stage** adds `drive.h` (Soft/RAT). Small; keep as vendored.

No API, build-system, licensing, or editor-model blocker: the descriptor,
factory, screens and persistence all come for free from `EngineList.def`.

## Build

`tb303/CMakeLists.txt` globs `*.c`/`*.cc`/`*.cpp` for the vendored Open303 and
drive sources, adds the `open303/` include dir, and runs the wavetable generator
to emit a `const float` header (two sets of tables) shared by every
instance, mirroring the 9W9 generator in
[drum909/CMakeLists.txt](../firmware/src/app/engine/drum909/CMakeLists.txt).

Two build details matter:

- **`fft4g.c` must be excluded from the glob.** `rosic_FourierTransformerRadix2.cpp`
  does `#include "fft4g.c"`; compiling it again as its own translation unit
  duplicates its symbols. Use `list(FILTER ... EXCLUDE REGEX "fft4g\\.c$")`.
- The generator is the only place the FFT/mipmap code runs. The firmware links
  the emitted tables as flash `const` data and never calls `generateMipMap()`
  at runtime.

## Implementation phases

The phases are ordered so the DSP can be validated standalone before it is
wired into the firmware. Each phase ends in something that builds and runs.

### Phase 0 — Vendor the DSP and make it portable

Copy into `tb303/` from schwung-303 `src/dsp/`:

```
open303/GlobalDefinitions.h
open303/GlobalFunctions.h        open303/GlobalFunctions.cpp
open303/fft4g.c                  (included by the FFT source, not compiled alone)
open303/rosic_*.h                open303/rosic_*.cpp
open303/LICENSE                  (MIT, Open303)
drive.h                          (Soft/RAT drive)
```

Do **not** copy `plugin.cpp` (Move/Schwung wrapper, uses `new`, `std::string`,
JSON, int16 stereo out). Keep every upstream SPDX header; add the port to
[third_party/NOTICE](../third_party/NOTICE).

Then make the code firmware-friendly:

- **Strip the sequencer.** Remove `rosic_AcidSequencer.*`, `rosic_AcidPattern.*`,
  `rosic_MidiNoteEvent.*`, the `AcidSequencer sequencer;` member and the
  `sequencer.getSequencerMode()` branch in `Open303::getSample()`. This removes
  a dependency and RAM/flash we never use.
- **Replace `std::list<MidiNoteEvent> noteList`** in `rosic_Open303.*` with a
  small fixed array (`MidiNoteEvent noteList[16]; int noteCount;`) so `noteOn`
  does not allocate. Preserve the push_front / front / remove / clear semantics
  used in `noteOn`/`releaseNote`.
- **`double` → `float` for the tables.** Change `MipMappedWaveTable`'s
  `prototypeTable` and `tableSet` to `float`, and `getValueLinear()` to return
  `float`. The rest of the hot path is converted in Phase 7.
- Keep `rosic_Open303.cpp`'s `setSampleRate`, `noteOn`, `setPitchBend`,
  `getSample` and all `setX()` setters; they are what the adapter calls.

Result: the vendored tree compiles on `arm-none-eabi-g++` with the tables still
generated at runtime. Validate it on the host first (a tiny `main` that renders
a note to a WAV) before touching the firmware.

### Phase 1 — Offline wavetable generator (shared `const float` in flash)

The two tables are `waveTable1` (`SAW303`, fixed) and `waveTable2`
(`SQUARE303`). Open303 makes 12 levels of 2048 samples, one per octave, for each.
The flash has the levels 1 to 9, one after the other: 2048 samples for the levels 1
to 3, then half as many for each next level, plus one sample for the interpolation.
One table set is 8,169 floats = 32 KB; both = 64 KB, read by all six timbres.

Generator (`tb303/tools/gen_wavetables.cpp`, run by CMake into
`build/.../generated/tb303/tb303_wavetables.h`):

- Reuse the vendored C++ by compiling a tiny host program that constructs
  `MipMappedWaveTable`, calls `setWaveform(SAW303)` / `setWaveform(SQUARE303)`
  at `sampleRate = PREENFM_FREQUENCY` (47916 Hz), and dumps `tableSet` as a
  `const float` array. Doing it in C++ guarantees the tables match the DSP
  exactly (same FFT, same band limits) — do not reimplement the FFT in Python.
- Emit:

  ```c
  static const float tb303SawTable[]    __attribute__((aligned(4)));
  static const float tb303SquareTable[] __attribute__((aligned(4)));
  ```

**Shaper Drive is dropped.** `fillWithSquare303()` uses `tanhShaperFactor`,
`tanhShaperOffset` and `squarePhaseShift`, so `waveTable2` depends on the
Devilfish **Shaper Drive** parameter. The decision is to **not expose Shaper
Drive**: generate the square table once at the stock values
(`tanhShaperDrive = 36.9 dB`, offset `4.37`, phase shift `180°`) and drop the
control from the params, editor and CC map. This is a fixed, baked-in table
shaper (the post-synth Drive stage stays fully live). Regenerating the table at
runtime is not viable (no RAM, FFT on every change), and a multi-table bank
costs ~96 KB flash per step, so it is not worth it.

Then patch `MipMappedWaveTable` so it does not own the arrays:

- Replace `float prototypeTable[tableLength]` / `float tableSet[numTables][tableLength+4]`
  with `const float* tableSet` plus a setter `setTableSet(const float* t)`.
  `getValueLinear()` finds the start and the length of the level.
- `Open303` points `waveTable1`/`waveTable2` at the two generated tables in its
  constructor (`setWaveTable1/2` + `setTableSet`), instead of calling
  `setWaveform(...)`. The `fillWith*()`/`generateMipMap()` path becomes
  host-only (compiled out with a `TB303_TABLE_GENERATOR` define), so no FFT
  code or prototype buffers link into the firmware.

CMake (the generator is a **host** program, so it cannot use the ARM
cross-compiler; find a host C++ compiler explicitly):

```cmake
find_program(HOST_CXX NAMES c++ g++ clang++)
add_custom_command(
    OUTPUT  ${TB303_GEN}/tb303_wavetables.h ${TB303_GEN}/gen_wavetables
    COMMAND ${CMAKE_COMMAND} -E make_directory ${TB303_GEN}
    COMMAND ${HOST_CXX} -std=c++11 -O2 -I${TB303_DIR}/open303
            ${TB303_DIR}/tools/gen_wavetables.cpp
            ${TB303_DIR}/open303/*.cpp -o ${TB303_GEN}/gen_wavetables
    COMMAND ${TB303_GEN}/gen_wavetables > ${TB303_GEN}/tb303_wavetables.h
    DEPENDS ${TB303_DIR}/tools/gen_wavetables.cpp
            ${TB303_DIR}/open303/rosic_MipMappedWaveTable.cpp
    VERBATIM)
```

If a host compiler is not available in a given CI, the fallback is to commit the
generated header (it only changes when the table code changes), exactly as the
9W9 generator output could be cached.

### Phase 2 — `Tb303Params` and `Tb303Engine`

`Tb303Params.h`:

- Flat struct of `float` (normalized `0..1`) plus `uint8_t` for enums
  (waveform, devil_mod_switch, drive_model).
- `enum Tb303ParamId` matching the editor slot ids; ranges mirrored from the
  plugin's `apply_*()` (`linToExp`/`linToLin`), applied in `engineParamChanged`.
- Magic `TB303_PRESET_MAGIC = 0x54333033` (`"T303"`).

`Tb303Engine.h/.cpp` — copy the 9W9 carrier pattern
([Drum909Engine](../firmware/src/app/engine/drum909/Drum909Engine.h)):

- One `rosic::Open303 engine_` and one `drive::Drive drive_` per timbre
  instance (the *tables* are shared; the small filter/envelope state is per
  instance, that is fine).
- `init()`: `engine_.setSampleRate(PREENFM_FREQUENCY)`; `drive_.prepare(...)`;
  apply defaults; `getMaxVoices()` returns `1`.
- `noteOn(note, velocity)`: claim the carrier via `Timbre::allocateVoice()`,
  store `carrier_`, then `engine_.noteOn(note, velocity, 0.0)`. Velocity ≥ 100
  is accent and an overlapping note-on is slide — both handled inside Open303.
- `noteOff(note)`: `engine_.noteOn(note, 0, 0.0)` (upstream note-off).
- `voicesNextBlock()`: for `BLOCK_SIZE` frames call `engine_.getSample()`, run
  `drive_.process(buf, n, drive, mix)` if `drive > 0`, copy mono to L and R of
  `carrier_->getSampleBlock()`, then `carrier_->fxAfterBlock(0, 0, 0)`; return
  `1` while the amp envelope is active. No resampler (native 47916 Hz).
- `engineParamChanged()` maps the param id to the matching `setX()` and
  `apply_*()` conversion.

### Phase 3 — Registration and sound check

- Add `X(TB303, tb303, Tb303Engine, 4, tb303)` to
  [EngineList.def](../firmware/src/app/engine/EngineList.def).
- `Tb303Registration.cpp`: `EngineDescriptor` (`SYNTH_ENGINE_TB303`, name
  `"303"`, magic table, `tb303EngineFor`, editor factory), same shape as
  [Drum909Registration.cpp](../firmware/src/app/engine/drum909/Drum909Registration.cpp).
- Provide a minimal `EditorTb303` stub that compiles (Phase 4 fills it in), or
  point `editor()` at a temporary single-page editor so the build links.
- Build, flash, select `303` in the mixer, play notes: confirm pitch, accent
  and slide before adding UI.

### Phase 4 — `EditorTb303`

Three engine pages plus the shared `Arp/Fx` page, using the
`EditorPageButton`/`EditorPageState` tables like
[EditorByos](../firmware/src/app/engine/byos/EditorByos.cpp):

- `303` — Cutoff, Reso, EnvMod, Decay, Accent, Vol.
- `DEVIL` — Devilfish on/off, Normal Decay, Accent Decay, Feedback HPF,
  Soft Attack, Slide Time. (No Shaper Drive; see Phase 1.)
- `DRIVE` — Model (Soft/RAT), Drive, Mix.
- `GLOBAL` — Waveform (Saw/Square), Tuning, Oversmp (Off/2x/4x).
- `Arp/Fx` — `getCommonPage()` returns `COMMON_PAGE_ARP_FX`.

Implement `printParameterName`, `displayParamValue`, `encoderTurned`,
`drawEditorButton`, `slowTick`, `refreshOscilloBG`; keep labels ≤ ~7 chars for
the fixed-width big font. `encoderTurned` clamps to each param's range/step.

### Phase 5 — Persistence

- `getStorageBlob()` / `loadStorageBlob()`:
  `[Tb303Params][12-byte name + pad][TimbreSharedParams]`, same as
  [Drum909Engine](../firmware/src/app/engine/drum909/Drum909Engine.cpp). Clamp
  enums/floats on load, call `afterNewParamsLoad()` to re-apply to the DSP.
- `getStorageNameOffset()` returns `sizeof(Tb303Params)`.
- Verify preset save/load and mixer save/load round-trip the params, and that
  switching PFM3 ↔ 303 restores the shared Arp/Fx.

### Phase 6 — MIDI CC map and feedback

- `midiData()`: CC 74 Cutoff, 71 Resonance, 75 Decay, 70 Env Mod, 16 Accent,
  7 Volume, 12 Drive, 13 Mix. Map with the same `apply_*()` ranges and call
  `propagateNewEngineParamValueFromExternal()` so the UI updates without echo.
- `midiParamFeedback()`: emit the same CCs on editor changes.
- `123` All Notes Off is already generic.

### Phase 7 — CPU and float hot path

Done. The oscillator, TeeBee ladder filter, biquad/one-pole filters, envelopes
and `Open303::getSample()` run in `float` (the wavetables were already float),
which roughly halves the per-sample cost on the M7 (the double FPU is slower and
doubles register pressure). `pow(2.0, x)` became `exp2f()`, `floorInt(float)` was
added, and the hot-path literals carry an `f` suffix to avoid implicit `double`.

The **anti-alias elliptic filter stays `double`**: converted to `float` it went
unstable (the 4th-order elliptic poles sit too close to the unit circle), so it
is kept in double — it is a small fraction of the cost. The FFT/wavetable
generator stays `double` (host only).

A host A/B render of a 5-note phrase before/after shows a max sample difference
of ~0.03 (RMS ~0.0013) and the same peak, i.e. audibly identical.

## Implementation notes

Phases 0–7 are done. What shipped:

- **Files** — everything lives in
  [`firmware/src/app/engine/tb303/`](../firmware/src/app/engine/tb303/)
  (`Tb303Engine`, `Tb303Params.h`, `EditorTb303`, `Tb303Registration`,
  `CMakeLists.txt`, `README.md`, `open303/`, `drive.h`,
  `tools/gen_wavetables.cpp`).
- **One line** — `X(TB303, tb303, Tb303Engine, 4, tb303)` in
  [`EngineList.def`](../firmware/src/app/engine/EngineList.def).
- **Manual friend lines** — `friend class Tb303Engine;` was added to
  [`Timbre.h`](../firmware/src/app/synth/Timbre.h) and
  [`Voice.h`](../firmware/src/app/synth/Voice.h). The core does **not** generate
  these (see [add_new_engine.md](add_new_engine.md)); the carrier engines edit
  them by hand.
- **Vendored DSP changes** — sequencer and `std::list` removed (fixed
  `noteList` array), `MipMappedWaveTable` gained the `TB303_STATIC_TABLES`
  mode, the hot path is `float` (elliptic anti-alias filter kept in `double`),
  and the `idle` short-circuit in `getSample()` is re-enabled so a released
  voice costs nothing.
- **Wavetables** — `tools/gen_wavetables.cpp` is a **host C++ program** (not
  Python) so it reuses the exact FFT/mipmap code; CMake compiles it with a host
  `c++`/`g++`/`clang++` and writes `tb303_wavetables.h`. `fft4g.c`,
  `rosic_FourierTransformerRadix2.cpp`, `rosic_MipMappedWaveTable.cpp` and
  `rosic_Complex.cpp` are excluded from the firmware build (the header's inline
  constructor covers static mode).
- **Shaper Drive dropped** — the square table is baked at stock values; the
  parameter is not in the editor, params or CC map.
- **Memory** — the six `Tb303Engine` instances are placed in `.ram_d1`
  (`__attribute__((section(".ram_d1")))`), like the 909 kits; the tables are
  64 KB of flash. Budget after adding the engine: DTCMRAM ~83%, RAM_D1 ~92%,
  FLASH ~57%.

## Displayed values

`readParamCell()` in [EditorTb303.cpp](../firmware/src/app/engine/tb303/EditorTb303.cpp)
shows the values the engine uses: Cutoff in kHz; Decay, VolDec, AccDec, Attack and
Slide in ms or s; FbHpf and Tuning (the pitch of A4) in Hz; Volume in dB. Reso,
EnvMd, Accent, Drive and Mix have no physical unit and go from 0 to 100. With Devil
off, the greyed knobs show the fixed values of the engine. Keep these ranges up to
date with `Tb303Engine`.

## Filter picture

On the parameter pages, the oscilloscope box shows a picture behind the live sound
(`showFilter()` in [EditorTb303.cpp](../firmware/src/app/engine/tb303/EditorTb303.cpp),
drawn by `paintTb303Filter()` in
[Tb303Picture.cpp](../firmware/src/app/engine/tb303/Tb303Picture.cpp)):

Cutoff, Reso, and FbHpf with Devil on, switch to the filter view. Decay, Devil, and
VolDec, AccDec or Attack with Devil on, switch to the envelope view. The other knobs
keep the current view. With Devil off, VolDec, AccDec, FbHpf, Attack and Slide are
greyed out and their encoders do nothing; MIDI still stores their values. A page or
instrument change brings back the filter.

- **Filter** (default): the response at rest (bright), at the envelope peak of a
  normal note (dim) and of an accented note (orange). Their three cutoff frequencies
  are written on the left, in the center and on the right, in the same colours, in kHz without the unit. They
  are limited to 200 Hz - 20 kHz, as in the filter of Open303.
- **Envelope**: the cutoff over 2 seconds,
  normal and accented, over the resting line. The white dotted line is the volume
  of a held note (VolDec with Devil on, else fixed).

The cutoff, envelope amount and times follow the formulas of Open303 and the
ranges of `Tb303Engine`: keep `setFilterPicture()` up to date with them. The
filter response itself is a simplified four pole low-pass, with a one pole highpass
in its resonance loop (FbHpf with Devil on, else 150 Hz).

## Smoke test

- Select `303` in the mixer; play notes, accents (velocity ≥ 100) and slides
  (overlapping notes).
- Verify `getMaxVoices()` caps the mixer at 1 voice.
- Walk every editor page/encoder; switch PFM3 ↔ 303 on one timbre.
- Save/reload a preset and a mixer; engine and params restore.
- Check CC 74/71/75/70/16/7/12/13 change the sound and echo feedback.
