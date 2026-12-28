# PFM3 parameter model

This describes the parameter and editor model as implemented. The legacy
`(row, encoder)` identity, the per-row display tables and the parallel MIDI
switches have been removed. A parameter is now a stable id plus a descriptor.

The model covers:

- the PFM3 engine parameters and the shared Arp/Fx/preset-name parameters;
- the PFM3, DX7 and BYOS editors (one page/slot model);
- incoming/outgoing CC and NRPN;
- the live `Pfm3TimbreParams` / `TimbreSharedParams` stores and the frozen flat
  `Pfm3Preset` storage layout.

## Identity

A PFM3 parameter is a 16-bit id: 5 bits block, 5 bits element, 5 bits
field. Bit 15 stays free, so `0xFFFF` means "no parameter".

```cpp
enum class Pfm3Block : uint8_t {
    Engine1, Engine2, Mod, OscMix, Osc,
    EnvTime, EnvLevel, EnvCurve, Matrix, Performance,
    LfoOsc, LfoPhase, LfoEnv1, LfoEnv2, LfoSeq, MidiCurve, StepSeq,
    Count
};

constexpr Pfm3Param pfm3Param(Pfm3Block block, uint8_t element, uint8_t field);
constexpr uint8_t pfm3ParamBlockOf(Pfm3Param id);
constexpr uint8_t pfm3ParamElementOf(Pfm3Param id);
constexpr uint8_t pfm3ParamFieldOf(Pfm3Param id);
```

The id is self-contained: operator, matrix row or step is part of it. The
`context` carried by the change notification is `0` for engine parameters and
`1` for shared parameters; it is not an operator/row number.

Shared Arp/Fx and preset-name parameters use a separate namespace:

```cpp
enum class CommonBlock : uint8_t {
    Arp1, Arp2, ArpPattern, Effect1, Effect2, PresetName, Count
};

constexpr CommonParamId commonParam(CommonBlock block, uint8_t element, uint8_t field);
constexpr uint8_t commonBlockOf(CommonParamId id);
constexpr uint8_t commonElementOf(CommonParamId id);
constexpr uint8_t commonFieldOf(CommonParamId id);
```

`CommonParamId` uses the same 5/5/5 encoding and its block numbers overlap the
`Pfm3Block` numbers. Always use the `common*` accessors and `commonFlatIndex`
for common ids; do not feed a `CommonParamId` to `pfm3*` accessors.

## Descriptor tables

There is one descriptor per field, shared by every element of a repeated block.
Per-element values (offset, flat index, NRPN) come from the block.

```cpp
struct ParamDesc {
    ParamAccess access;      // Float, U8, U16, Bitfield, Char, Custom
    uint16_t fieldOffset;    // within one element
    float min, max;
};

struct ParamUiDesc {
    const char* name;
    ParameterDisplayType displayType;
    float values;            // editor step count
    const char* const* valueNames;
    const unsigned char* valueOrder;
    const unsigned char* valueOrderReversed;
};

struct ParamMidiDesc {
    MidiTransform nrpn;
};

struct ParamFullDescription {
    ParamDesc desc;
    ParamUiDesc ui;
    ParamMidiDesc midi;
};

struct ParamBlock {
    uint16_t descBase;   // first descriptor (element 0, field 0)
    uint16_t liveBase;   // byte offset of element 0 in the live store
    uint16_t flatBase;   // flat Pfm3Preset index, 0xFFFF if not flat-mapped
    uint16_t nrpnBase;   // legacy NRPN of element 0, 0xFFFF if not addressable
    uint8_t count;       // elements
    uint8_t fieldCount;  // fields per element
    uint8_t liveStride;  // bytes per element in the live store
    uint8_t flatStride;  // flat indices per element
    uint8_t nrpnStride;  // NRPN indices per element
    uint8_t store;       // ParamStore::Engine or ParamStore::Shared
};
```

Resolution:

```text
descIndex = descBase + field
liveOffset = liveBase + element * liveStride + desc.fieldOffset
flatIndex  = flatBase + element * flatStride + field     (0xFFFF if N/A)
nrpn       = nrpnBase + element * nrpnStride + field     (0xFFFF if N/A)
```

Tables and accessors:

- `pfm3EngineParams[72]` and `pfm3CommonParams[29]`, both `const` in `.rodata`.
- `pfm3Desc`, `pfm3FullDesc`, `pfm3DescIndex`, `pfm3Offset`,
  `pfm3FlatIndex`, `pfm3Nrpn`, `pfm3Block`.
- `commonDesc`, `commonFullDesc`, `commonDescIndex`, `commonOffset`,
  `commonFlatIndex`, `commonNrpn`, `commonBlock`.
- `pfm3GetParam` / `pfm3SetParam` and `commonGetParam` / `commonSetParam` read
  and write the live stores through the descriptor.
- `pfm3FlatToParam` / `commonFlatToParam` invert the flat mapping.
- `pfm3NrpnToParam`, `pfm3CcEntry`, `pfm3ApplyMidiTransform` drive MIDI.

`pfm3InitTables()` builds the inverse tables once; `pfm3ValidateTables()`
checks block descriptor ranges, live offsets, NRPN uniqueness (`< 240`, outside
the `220..227` gap) and `sizeof(Pfm3Preset) == 1048`.
`pfm3ValidateDefaults()` checks that the live stores match `defaultPreset` at
each mapped flat index. `Preenfm3Engine::validateParamTables()` runs both at
engine init and stores the result in `gPfm3ParamTablesValid`.

## Flat layout, CC and NRPN

The storage formats are frozen:

- `Pfm3Preset` (1048 B) is the in-memory flat mirror used by storage, patch
  dump and default reset.
- `FlashSynthParams` (976 B) is the persisted format (`StaticAsserts.cpp`).
- `Pfm3PresetLayout` exposes the relevant flat offsets:
  `sharedBlockStart`, `sharedBlockEnd`, `pfm3BlockBStart`, `effect2Start`,
  `presetNameStart`, `arpAdvancedStart`, `arpAdvancedEnd`, `sharedGap`.

The flat layout is still the identity for storage and for the legacy MIDI
numbering, but not for the editor or engine change path.

### NRPN

`pfm3Nrpn` / `commonNrpn` return the legacy wire number. A few blocks have
special numbering:

- `StepSeq` and `EnvCurve` have no NRPN (`0xFFFF`);
- `ArpPattern` uses `36 + element` (one NRPN per user pattern);
- `PresetName` uses `228 + field`;
- `Effect2` has no NRPN.

`Pfm3Midi::getMidiIndexFromMemory()` / `getMemoryIndexFromMidi()` convert
between the current flat index and the historical MIDI index. The reorderings
(LFO phase after the step sequencers, LFO env/seq before the phase row, and the
December 2022 env time/level grouping) are expressed with rows derived from
`pfm3FlatIndex(pfm3Param(...))`, not `ROW_*` constants.

Wire ranges:

| NRPN | Meaning |
|---|---|
| `0 .. 219` | main parameter range (55 rows, 4 each) |
| `220 .. 227` | unused, ignored |
| `228 .. 239` | preset-name chars |
| `240 .. 255` | unused, ignored |
| `256 .. 511` | step sequencer: `which = msb - 2`, `step = lsb` |
| `0x3FFF` | patch-dump request, handled before `midiNrpnData` |

### CC

`ccEntries[]` is the sparse CC table. `pfm3CcEntry(cc)` returns the entry or
`nullptr`; `pfm3ApplyMidiTransform(transform, value)` applies the per-parameter
scaling (`ImTimes10`, `OscFrequency`, `MatrixMul`, `LfoFrequency`,
`EnvAttack`, `EnvRelease`, `Bipolar`, ...). `CcKind` covers the 1:N
"all modulator/carrier attack/release" entries.

`midiPatchParam` enumerates the patch as NRPN: 12 name chars, then the flat
parameter range (`pfm3FlatIndex(Engine2, 0, 3) + 1` entries), then the two
16-step sequences.

## Change propagation

PFM3 editor changes use the generic engine path:

```text
EditorParamPage / EditorPfm3
  -> SynthState::propagateNewEngineParamValue
  -> Synth::newEngineParamValue
       -> Timbre::engineParamChanged
            -> Preenfm3Engine::engineParamChanged
                 (resolve flat index, Timbre::setParamValue)
  -> MidiDecoder::newEngineParamValue
       -> Preenfm3Engine::midiParamFeedback (CC/NRPN map)
  -> ScreenCoordinator::newEngineParamValue
        -> EditorParamPage::newEngineParamValue
             -> EditorPfm3::newEngineParamValue (UI feedback)
```

`Preenfm3Engine::engineParamChanged` resolves `paramId`/`context` to a flat
index and calls `Timbre::setParamValue(flat, old, new)`, which:

1. writes the live shared or engine store;
2. calls `engineImpl_->paramChanged(flat)` so the engine can react;
3. applies the shared Arp/Fx side effects (clock, BPM, direction, latch, effect
   type/params).

If the id has no flat index (step-sequencer bytes, arp user patterns), the
editor has already written the step/pattern data, so `engineParamChanged`
leaves the live store alone; the UI and MIDI listeners still receive the
notification.

External MIDI edits use the same generic path:
`propagateNewEngineParamValueFromExternal` → `Synth::newEngineParamValue` →
`Timbre::engineParamChanged`, and
`ScreenCoordinator::newEngineParamValueFromExternal` →
`EditorPfm3::newEngineParamValue` for UI feedback (filtered to the current
timbre and an open page). `EditorPfm3` / `EditorParamPage` no longer call
`propagateNewPfm3ParamValue` themselves.

`context` is `0` for `Pfm3Param`, `1` for `CommonParamId`.

`Preenfm3Engine::paramChanged(Pfm3Param id)` resolves `Pfm3Param` /
`CommonParamId`. It also refreshes the context for the shared Effect1 gain
(`CommonBlock::Effect1`, field 3). `paramChanged(Pfm3Param)` dispatches the
engine DSP reactions:

| Block | Reaction |
|---|---|
| `EnvTime` / `EnvLevel` | `env_[op].reloadADSR(field)` |
| `EnvCurve` | `env_[op].applyCurves()` |
| `Matrix` | `verifyLfoUsed(field, old, new)` / `resetMatrixDestination` |
| `OscMix` (pan) | `refreshContext()` |
| `Engine1` (algo) | `refreshContext()` |
| `LfoOsc` / `LfoEnv1` / `LfoEnv2` / `LfoSeq` | `lfoValueChange(id, field, value)` |
| `MidiCurve` | `updateMidiNoteScale(element)` |
| `Performance` | `setMatrixSource(...)` |

MIDI feedback goes through
`midiParamFeedback(paramId, context, newValue, out)`: the NRPN branch uses
`pfm3Nrpn` / `commonNrpn` and `Pfm3Midi::getMidiIndexFromMemory`, the CC branch
maps block/field to the same CC numbers as the input table.

## Audio path

The audio path is unchanged: `pfm3Params()` returns the live
`Pfm3TimbreParams`, and `Osc`, `Env`, `LfoOsc`, `LfoEnv`, `LfoEnv2` cache raw
pointers/fields at init. They never call `pfm3GetParam` / `pfm3SetParam`.

The descriptor lookup is control-rate only (editor, MIDI, preset load,
backup/restore). A `setParam` writes the same 32-bit-aligned float the audio
path reads; no struct copies or pointer re-derivation happen there.

## Editor model

The editor model is engine-neutral. Engine pages supply a menu of buttons; each
button has one or more states; each state has six slots (two screen rows of
three encoders).

```cpp
enum class EditorSlotKind : uint8_t { Param, Action, Custom, Region, Empty };

struct EditorSlot {
    EditorSlotKind kind;
    uint16_t id;        // paramId, actionId or regionId
    uint8_t context;    // 0 = Pfm3Param, 1 = CommonParamId
    uint8_t flags;
};

struct EditorPageState {
    const char* stateLabel;
    EditorSlot slots[NUMBER_OF_ENCODERS];
};

struct EditorPageButton {
    const char* buttonLabel;
    uint8_t buttonId;
    uint8_t stateCount;
    const EditorPageState* states[];
};

struct EditorMenu {
    const char* mainMenuName;
    uint8_t buttonCount;
    const EditorPageButton* buttons[];
};
```

`EditorMainMenu` groups the six top-level menus. `EditorParamRef` is
`{paramId, context}` and is used by the generic parameter accessors.

`EditorEngine` provides:

- navigation: `getEngineMenu`, `getCommonPage`, `getMenu`;
- page/slot: `slotForEncoder`, `updatePage` (hook before slots are read);
- parameter access: `getParamInfo`, `getParamValue`, `setParamValue`,
  `adjustParam`;
- drawing: `printPageHeader`, `drawEditorButton`,
  `printParameterName(button, slot, ...)`, `displayParamValue`, `drawRegion`,
  `preparePage`, `refreshOscilloBG`;
- editing: `encoderTurned`, `encoderTurnedWhileButtonPressed`,
  `buttonPressed`, `buttonLongPressed`, `customEncoderTurned`;
- feedback: `newEngineParamValue`, `slowTick`, `paramChanged`;
- step/arp cursor: `getStepSelection`, `getPatternSelection`.

`ScreenEditor` resolves the menu/button/state and calls the active editor.
`slotForEncoder` calls the virtual `updatePage()` (no-op except PFM3), then
reads `currentPage()->states[buttonState]` — the same path for PFM3, common,
DX7 and BYOS.

### `EditorParamPage`

`EditorParamPage` implements the generic mechanics over `Pfm3Preset` flat
indices:

- `slotForEncoder(encoder)` / `paramInfoFor(encoder)` build an `EditorParamInfo`
  from `ParamDesc` + `ParamUiDesc` (the only display-range exception is LFO
  frequency: MIDI caps at 99.9, the editor reaches 100.8);
- `printParameterName` / `displayParamValue` / `encoderTurned` /
  `newEngineParamValue` handle `Param`, `Action` and `Custom` slots;
- `encoderTurnedFlat(flat, ticks)` resolves the `ParamFullDescription` from the
  flat index and steps with `desc.min/max` and `ui.values` / `ui.valueOrder` /
  `ui.valueOrderReversed` (`applyTicks` holds the shared tail);
- `updateEncoderValueWithoutCursor(encoderInRow, element, info, old, new)`
  formats and draws a value; `encoderInRow` is the column inside the preset row
  and `element` is the operator/step index for the oscillator-frequency and
  step-grid cases;
- `encoderTurnedForStepSequencer(whichStepSeq, encoder, ticks)` and
  `encoderTurnedForArpPattern(num, ticks)` handle the custom grids;
- `encoderTurnedSync(actionId, ticks)` handles the sync-LFO (`actionId == 0`)
  and sync-steps `Action` slots.

### PFM3 and shared pages

`EditorPfm3::updatePage()` runs before every `slotForEncoder()` and rewrites the
current page's slots from `currentElement()` (mainPage 1/2/3 only):

- operator Osc / Env Time / Env Curve / Env Level: `Param` element = operator;
- Matrix 1..12: `Param` element = row;
- LFO 1..3: LfoOsc element = LFO, LfoPhase field = LFO, `Sync` Action context = LFO;
- Free Env 1/2: block selected from the state, element 0;
- Steps 1/2: LfoSeq element = step, `Action`/`Custom` context = step;
- MIDI note 1/2: MidiCurve element = note.

`EditorCommon` pages are static (`arp1/arp2/fx1/fx2GenericState`) and are
referenced directly from the button `states[]`; `updatePage()` stays the base
no-op.

The `pfm3Button*` / `pfm3ArpFilter*` menu tables point directly at the real
`EditorPageState` objects, so `stateLabel` and the slots come from the same
object. There are no label-only tables left.

Copy/paste, default reset and MENU+encoder multi-edit use `slotForEncoder()` and
the flat index of the slot's parameter id. There is no row/encoder arithmetic in
the editor.

## Removed legacy model

The following are gone and must not be reintroduced:

- `Pfm3ParameterRows.h/.cpp`, `allParameterRows`, `ParameterRowDisplay`,
  `ParameterDisplay`, `AllParameterRowsDisplay`, `RowEncoder`;
- the `ROW_*` and `ENCODER_*` enums and `NUMBER_OF_ROWS*`;
- `paramChanged(int row, int encoder, ...)`, `paramRowChanged`,
  `handleNullParamRow`;
- `midiPfm3ParamFeedback`, `setPfm3ValueFromMidi(int row, int encoder, ...)`,
  `lfoValueChange(int row, int encoder, ...)`;
- `ScreenEditor::updateStepSequencer` / `updateArpPattern`.

`Hexter::voiceSetData` now skips the engine and Arp rows with flat ranges
(`k < 4` or `sharedBlockStart .. sharedBlockStart + 8`).

## Adding a parameter

1. Add a `PARAM_*` entry to `pfm3EngineParams[]` or `pfm3CommonParams[]` in
   `Pfm3ParamTable.cpp` (name, max, field offset, editor values/names).
2. Keep the block's `fieldCount` / `descBase` consistent; `pfm3ValidateTables`
   checks the descriptor ranges.
3. Fill the UI name/order data in `Pfm3ParamUiData.h` / `Pfm3ParamTable.cpp`.
4. If the parameter is addressable by MIDI, add its NRPN/CC entry (or make sure
   the block's `nrpnBase` covers it).
5. Add it to the relevant generic page (`pfm3Param(...)` / `commonParam(...)`).
6. Run the host table tests and flash; the boot validator flag must read
   `01 01 00 00`.

## Adding or changing a page

- Prefer `Param` slots in the page states. Use `Action` for non-parameter
  controls and `Custom` for the step/arp grids; use `Region` for engine-drawn
  areas.
- `EditorParamPage` already handles names, values, stepping and change
  feedback. Override only the dynamic cases (algorithm drawing, hidden
  parameters, effect names, operator selection).
- Keep big-font names short (about 7 characters).

## Gotchas

- **LFO frequency** is the only display range that differs from MIDI:
  `ParamDesc.max` is 99.9, the editor accepts up to `LFO_FREQ_MAX + 0.9`
  (100.8). This is applied in `paramInfoFor()` and `applyTicks()`.
- **`commonParam` block numbers overlap `Pfm3Block`.** Use `commonFlatIndex` /
  `commonDesc` / `commonFullDesc` for common ids.
- **ArpPattern has `flatBase = 0xFFFF`.** Its four user patterns live at
  `Pfm3PresetLayout::sharedBlockStart + 8 + field`; `commonNrpn` uses
  `36 + element`. The pattern is a bitfield, not a normal float parameter.
- **StepSeq has `flatBase = 0xFFFF`.** Step bytes are handled by
  `setStepValueFromMidi` / `getSeqStepValue`, not by the flat descriptor path.
- **EnvTime / EnvLevel are separate blocks.** The legacy NRPN map interleaves
  them; `Pfm3Midi` performs the remap.
- **CC feedback for modulation index** uses `CC_IM1 + element`, matching the
  input CC table. The old row-based code produced wrong/overlapping CCs for
  IM4..IM6.
- **Audio path** must stay on direct field/pointer access; descriptor lookups
  are control-rate only.

## Verification

Build and flash:

```sh
cmake --build build -j"$(nproc)"
st-flash --reset write build/firmware/p3_1_99.bin 0x08020000
```

If `st-flash` reports `Failed to enter SWD mode`, retry; on this setup
`st-flash --hot-plug --reset` also works.

Checks:

- host table/default/CC/NRPN tests compile `Pfm3ParamTable.cpp` +
  `Pfm3Midi.cpp` and must print `tables=1 defaults=1` and `bad=0`;
- the firmware builds and the boot validator flag
  (`gPfm3ParamTablesValid`) reads `01 01 00 00`;
- current sizes: DTCMRAM ~94.9 KB (72%), FLASH ~573.6 KB (29%).
