# BYOS — Bring Your Own Synth

BYOS is an **example engine**, not a production engine. It is registered in the
mixer so you can hear and edit it, but its purpose is to be copied and modified
into your own `SynthEngine`.

It is deliberately small: one PWM pulse oscillator, one linear AR envelope,
three parameters, a minimal editor and a simple MIDI CC map. It shows how
little an engine needs to provide, and which files outside the engine/editor
folder must be touched to register it.

## Files in this folder

| File | Content |
|---|---|
| `ByosParams.h` | Parameter ids, `ByosParams`, MIDI CC ids |
| `ByosEngine.h/.cpp` | `ByosEngine : SynthEngine`, one PWM oscillator, AR envelope, persistence, CC |
| `EditorByos.h/.cpp` | `EditorByos : EditorEngine`, `Engine` page (`OP`/`ENV`) and the shared `Arp/Fx` page |
| `README.md` | This file |

CMake adds this folder only when it is listed in `EngineList.def`; this folder's
`CMakeLists.txt` globs its sources.

## Signal flow

```
MIDI note → ByosEngine::noteOn
    allocate a global voice (Timbre::allocateVoice)
    start one PWM oscillator at the note frequency
    start a linear attack

ByosEngine::voicesNextBlock (per block)
    per voice:
        envelope attack / sustain / release
        phase += noteFrequency / sampleRate
        pulse = phase < width ? +1 : -1  (DC removed)
        out = pulse * env * velocity
        write the same value to L and R

Timbre::voicesToTimbre mixes the voice blocks
```

The oscillator is a phase accumulator and a comparator, so it needs no wave
tables and BYOS builds with PFM3 disabled. It is not band-limited: the pulse
edges alias, deliberately, to keep the example short.

## Parameters

| Id | Name | Range | Default | UI |
|---|---|---|---|---|
| `BYOS_PARAM_PWM` | pulse width | `0..1`, step `0.01` | `0.5` (square) | OP page, encoder 0 |
| `BYOS_PARAM_ATTACK` | attack time | `0..5 s` | `0.01 s` | ENV page, encoder 0 |
| `BYOS_PARAM_RELEASE` | release time | `0..5 s` | `0.3 s` | ENV page, encoder 1 |

The envelope is linear: 0→1 on attack, current→0 on release. Velocity scales
the amplitude linearly.

## MIDI CC

| CC | Parameter |
|---|---|
| 46 | pulse width |
| 48 | attack |
| 49 | release |

These are BYOS-specific CCs; they do not conflict at runtime because CC
dispatch is per active engine. CC values are mapped linearly to each range.
The same CCs are sent back when a parameter changes
in the editor (`midiParamFeedback`). Incoming CCs are applied with
`propagateNewEngineParamValueFromExternal`, so they update audio and UI but are
not echoed.

The **pitch wheel** is handled directly by `midiData()` like the DX7 engine: the
14-bit `MIDI_DATA_PITCHBEND` value is stored as -1..1 and turned into a
frequency factor (`2^(bend * 2 / 12)`), applied to the phase increment of every
voice. No matrix and no extra parameter; the range is the `kPitchBendRange`
constant (2 semitones up and down).

There is no NRPN map and no `midiPatchParam()` patch dump.

## Editor

`EditorByos` registers two main pages (menu buttons 1 and 2):

- `Engine` (button 1)
  - `OP` — encoder 0 is `PWM`; encoders 1–5 are empty.
  - `ENV` — `Attack`, `Release`.
- `Arp/Fx` (button 2) — the common page shared with PFM3 and DX7
  (`Arp`, `Fx1`, `Fx2`). It is not implemented by BYOS: `EditorByos` maps main
  page 1 to `COMMON_PAGE_ARP_FX` in `getCommonPage()`, and `ScreenEditor`
  routes it to the shared `EditorCommon`/`EditorParamPage` editor.

The engine page uses the shared `EditorPageButton`/`EditorMenu`/
`EditorPageState` structures and the `EditorEngine` helpers
(`currentEditMenu()`, `currentPage()`, `slotForEncoder()`), and fills the cells in `readParamCell()`.
The engine parameters are read through `Timbre::getPatchMemory()` cast to
`ByosParams*`.

Where PFM3/DX7 draw their algorithm, `EditorByos::drawAlgorithm()` fills the
80×100 box with a placeholder: `Your` / `Synth` / `Here` in three big-font
lines, centred in the box. Each word cycles through `COLOR_YELLOW`,
`COLOR_YELLOW_LIGHT` and `COLOR_YELLOW_DARK`, offset per word so the colours
roll. `slowTick()` advances the phase (stored in `algoColorPhase_`) and repaints.

Arp/Fx are not engine-specific: the arpeggiator lives in `Timbre`, FX1 is
applied by `Voice::fxAfterBlock()` (called from `ByosEngine::voicesNextBlock`)
and FX2 by `Timbre::fxAfterBlock()` (called from `Synth::buildNewSampleBlock`).
The global reverb/FX bus is applied by `Synth` as for the other engines.

## Persistence

- Magic: `PRESET_BYOS` = `0x42594F53` (`"BYOS"`).
- Name offset: `sizeof(ByosParams)` (12).
- Blob layout:

```
[0..12)   ByosParams
[12..28)  12-byte preset name + padding
[28..)    TimbreSharedParams (Arp, FX1, FX2, preset name)
```

`ByosEngine::getStorageBlob()` / `loadStorageBlob()` implement it.
`TimbreSharedParams` includes the Arp and FX1/FX2 settings, so they are saved
and restored with every BYOS preset (and with the mixer, which uses the same
blob).

## Registering this engine

Adding BYOS to a build is one line in
`firmware/src/app/engine/EngineList.def`:

```
X(BYOS, byos, ByosEngine, 2, byos)
```

The folder's `CMakeLists.txt` globs its sources. `Common.h`,
`PersistenceMagic.h`, `SynthEngineFactory`, `ScreenMixer`, `ScreenEditor`,
`Timbre.h` and `Voice.h` all derive from that list and need no edit.

## Using BYOS as a template

1. Copy this folder and rename `Byos*` to your engine name.
2. Implement the required `SynthEngine` methods (`init`, `afterNewParamsLoad`,
   `bindVoice`, `noteOn`, `noteOff`, `voicesNextBlock`, `prepareBlock`,
   `glide`, `gateFx`, `setMatrixSource*`, `resetMatrixDestination`,
   `setMatrixPolyAfterTouch`, `noteOnMpe`, `noteOffMpe`, persistence).
3. Implement `EditorEngine` pages, or derive from `EditorParamPage` if the
   engine reuses the flat `Pfm3Preset` layout.
4. Add one line to `EngineList.def` (see above).
5. Build, flash, and check the mixer, editor pages, CC and preset save/load.

## Deliberate limitations

These are intentional for a minimal example, not bugs:

- No NRPN/patch dump for a PC editor.
- No matrix, LFO, unison, mono, glide or per-operator output level.
- Arp/Fx are exposed through the shared `Arp/Fx` main page; BYOS does not
  implement its own Arp/Fx parameters. They run through `Timbre`/`Voice` as
  for the other engines.
- Uses the shared 16-voice pool; voice allocation is the generic `Timbre`
  allocator.
