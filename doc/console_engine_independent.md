# Engine-independent USB console

Status: **phases 0–1 implemented, PFM3 only.** The console no longer names an
engine and contains no per-engine conditional. PFM3 implements the console
parameter interface; every other engine keeps the inert defaults, so its timbre
exposes the shared Arp/Fx/name parameters and answers `ERR param` for engine
ordinals. `dump 20` (phase 2) and the other engine tables (phases 3–4) are still
to do.

Goal: the USB console exposes **every** engine's parameters the way it exposes
PFM3's today, and the console code no longer names PFM3. A host keeps the same
wire protocol; it discovers the engine per timbre (`dump 10`, `N engine`),
enumerates that engine's parameter map (`dump 20`) and addresses its ordinals.

Current protocol: [preenfm3_usb_console.md](preenfm3_usb_console.md).

## Resolved decisions

| # | Decision | Choice |
|---|---|---|
| 1 | Parameter metadata table | **`dump 20` now**, it is the discovery mechanism for every engine |
| 2 | Where the tables live | **`SynthEngine` virtuals** (not `EngineConsoleHooks`) |
| 3 | User tables (`wave`, `write`, `dump 21..46`) | Unchanged: global PFM3/user data, not engine parameters |
| 4 | `step` → `wireValue` rename ([clean_console_renaming.md](clean_console_renaming.md)) | **Folded into phase 1**, it rewrites the same helpers and help text |
| 5 | `dump 20` timbre argument | **Optional**: `dump 20 [timbre]`, defaults to the current timbre |
| 6 | Enum label tables in `dump 20` | **Deferred**: numeric metadata only in v1 |

## Why

The console is the only editor path that does not go through the engine
registry. Everything else already is engine-neutral:

- `SynthEngine::engineParamChanged(paramId, context, old, new)` is the write
  path used by the UI and by MIDI, and every engine implements it
  ([SynthEngine.h:132](../firmware/src/app/synth/SynthEngine.h#L132),
  [Timbre.cpp:1113](../firmware/src/app/synth/Timbre.cpp#L1113)).
- `EditorSlot` already addresses a parameter as `(id, context)` and each
  editor already has the metadata the console needs
  ([ScreenTypes.h:42](../firmware/src/app/ui/ScreenTypes.h#L42)).
- The shared Arp/Fx/preset-name parameters live in `TimbreSharedParams`, not in
  an engine, and `Timbre::setParamValue()` applies them for any engine
  ([Timbre.cpp:1066](../firmware/src/app/synth/Timbre.cpp#L1066)).

Only *reading and enumerating* an engine's parameters is missing. That is the
one abstraction this plan adds.

## Inventory: where the console was PFM3-bound

Historical (phases 0–1 removed every one of these; kept for context).

All in [usb_console.cpp](../firmware/src/platform/usb/usb_console.cpp).

| Area | Symbols | Lines |
|---|---|---|
| Includes | `Pfm3Param.h`, `Pfm3ParamUiData.h`, `Preenfm3Engine.h`, `Osc.h`, `Env.h` | 7-11 |
| Timbre gate | `isPfm3Timbre()`, `resolvePfm3Timbre()` → `ERR not pfm3` | 483-502 |
| Wire encoding | `encodeStep(ParamDesc)`, `decodeStep(ParamDesc)` | 523-551 |
| Producer (ISR) | `ConsoleParamListener::onEngineParamChange()`: `isPfm3Timbre()`, `pfm3ParamOrdinal()`, `pfm3EngineParamCount()` | 292-380 |
| Set | `cmdShortSet()`: `pfm3ParamFromOrdinal()`, `pfm3Desc()`, `setPfm3ValueFromExternal()`, `applyCommonParam()`, `applyPresetNameChar()` | 1470-1558 |
| Get | `cmdShortGet()`: `pfm3ParamFromOrdinal()`, `pfm3GetParam(engine->pfm3Params(), id)` | 1560-1632 |
| Dump | `startPresetDump()`, `buildDumpBatch()` PFM3 branch | 1217-1236, 2284-2355 |
| Events | `buildEventBatch()` PFM3 branch, `isPfm3Timbre()` | 2426-2496 |
| Init | `usbConsoleInit()` calls `pfm3InitTables()` | 2579-2582 |
| Help | `preenfm3 console 7` | 621-645 |
| User tables | `startUserDump()`, `cmdWave()`, `cmdWrite()`, `processPush()` (`waveTables`, `userWaveform`, `userEnvCurves`) | 1278-1305, 1375-1468, 2498-2575 |

User tables (oscillator/envelope shapes, targets `21..34` and `41..46`) are
genuinely PFM3/user data, not engine parameters. They stay exactly as they are.

Already engine-neutral and unchanged: `status`, `stats`, `dump 10` (names and
engines), `dump 11` (mixer), `dump 12` (globals), `dump 13` (meters), all SD and
firmware commands, screenshots.

## Design

### One new interface on `SynthEngine`

`firmware/src/app/synth/SynthEngine.h`, next to `engineParamChanged()`:

```cpp
// Wire encoding of a console parameter.
enum class ConsoleParamAccess : uint8_t { FloatGrid = 0, Raw = 1 };
enum : uint8_t { CONSOLE_PARAM_READ_ONLY = 0x01 };

struct ConsoleParamDesc {
    uint16_t id;        // engine param id, as used by engineParamChanged()
    uint8_t context;    // engine-defined: operator, drum group, 0
    uint8_t access;     // ConsoleParamAccess
    uint8_t flags;      // CONSOLE_PARAM_READ_ONLY, ...
    float min;
    float max;
    float increment;    // 0 => the wire value is the raw integer value
};

/*
 * Console parameter enumeration.
 *
 * `index` is the protocol ordinal in 0..consoleParamCount()-1. It is the
 * engine's own dense table index; it is not the flat preset index. Shared
 * Arp/Fx/name parameters are NOT part of this table: they live in
 * TimbreSharedParams and the console addresses them from PFM3_COMMON_BASE.
 *
 * consoleParamIndex() may run in the audio ISR (a MIDI or UI parameter change),
 * so it must be a pure table lookup: no I/O, no allocation, no float work.
 */
virtual uint16_t consoleParamCount() const { return 0; }
virtual bool consoleParamDesc(uint16_t index, ConsoleParamDesc& out) const { return false; }
virtual float consoleParamValue(uint16_t index) const { return 0.0f; }
virtual const char* consoleParamName(uint16_t index) const { return nullptr; }
virtual uint16_t consoleParamIndex(uint16_t id, uint8_t context) const { return 0xFFFF; }

/*
 * Write one ordinal. Return true when the engine handled it; false lets the
 * console fall back to the generic path (propagateNewEngineParamValueFromExternal
 * with desc.id/desc.context). Read-only parameters return false and are
 * flagged CONSOLE_PARAM_READ_ONLY so the console answers ERR param.
 */
virtual bool consoleParamSet(uint16_t index, float value) { return false; }

/*
 * Write one shared (Arp/Fx/name) parameter. `id` is a CommonParamId. Return
 * false to let the console write the live TimbreSharedParams field itself.
 * Only an engine that keeps a mirror of the shared params (PFM3) needs this.
 */
virtual bool consoleCommonParamSet(uint16_t id, float value) { return false; }
```

Defaults are "no console parameters", so an engine that does not implement the
interface behaves as today: `s`/`g`/`E` report `ERR param` for it and its
`dump <timbre>` contains only common parameters.

No engine class needs editing to keep compiling: every override is additive and
the defaults are inert.

### Addressing rules

- Engine ordinals: `0 .. consoleParamCount()-1`, dense, engine-owned.
- Common ordinals: unchanged, `PFM3_COMMON_BASE (1000) + commonParamIndex()`,
  i.e. `1000..1163`, for **every** engine.
- `245..999` is no longer a PFM3 reservation: an engine may use any ordinal
  below 1000. PFM3 keeps `0..244` so the existing PFM3 map is byte-identical.
- Producer bitmap slot layout becomes **fixed** and engine-independent:
  slot `0..255` = engine ordinal, slot `256..419` = common index. That is
  `kMaxEngineParams = 256` and `kMaxCommonParams = 164`
  ([usb_console.cpp:55-57](../firmware/src/platform/usb/usb_console.cpp#L55-L57)).
  `kMaxParamSlots` is already `256 + 164 = 420`, so `paramMap`
  (`NUMBER_OF_TIMBRES * 420` bits = 79 words = 316 bytes) keeps its size.
- An engine with more than 256 parameters is not supported. None is close:
  PFM3 245, DX7 150, 909 97, TB303 18, FMINI 14, PSAM 7, BYOS 4.

The slot base changes from today's `pfm3EngineParamCount() + index` to the
constant `kMaxEngineParams + index`. The producer **and** the consumer must use
the same expression; see [Known traps](#known-traps).

### Engine lookup

`Timbre::getEngine()` returns the `SynthEngineType`, not the instance
([Timbre.h:100](../firmware/src/app/synth/Timbre.h#L100)), so the console adds a
small helper in place of `isPfm3Timbre()`:

```cpp
SynthEngine* engineForTimbre(int timbre) {
    if (timbre < 0 || timbre >= NUMBER_OF_TIMBRES) return nullptr;
    SynthEngineType type = (SynthEngineType)synthState.getTimbre(timbre)->getEngine();
    return SynthEngineFactory::get(type, timbre);
}
```

`SynthEngineFactory::get()` is `indexOf()` (linear over the descriptor table,
2 entries today) plus `descriptors[i]->engineFor(timbre)`
([SynthEngineFactory.cpp:133](../firmware/src/app/synth/SynthEngineFactory.cpp#L133)).
It is cheap enough for the ISR and performs no allocation.

No `getPfm3()` and no `ERR not pfm3` remain in the parameter path.

### Reading

```cpp
// cmdShortGet / dump / events
SynthEngine* engine = engineForTimbre(t);
ConsoleParamDesc d;
if (engine == nullptr || !engine->consoleParamDesc(ord, d))  -> ERR param
uint16_t wireValue = encodeWire(d, engine->consoleParamValue(ord));
```

`encodeWire()`/`decodeWire()` replace `encodeStep()`/`decodeStep()` and take
`ConsoleParamDesc` instead of PFM3's `ParamDesc`:

```text
if (access == Raw || increment == 0):   wireValue = clamp(round(value), 0, 65535)
else:                                   wireValue = clamp(round((value - min) / increment), 0, maxN)
```

The common path keeps `commonDesc()`/`commonGetParam()` and converts the
returned `ParamDesc` into a `ConsoleParamDesc` on the fly through a small
`commonAsConsoleDesc(CommonParamId)` helper (`access = FloatGrid` when
`desc.step > 0` else `Raw`, `id` unused). This is the only remaining
PFM3-header dependency and it is for the **shared** table, not for an engine.

### Writing

```cpp
// cmdShortSet
if (ord >= PFM3_COMMON_BASE) {                       // shared, any engine
    CommonParamId cid = commonParamFromOrdinal(ord);
    if (cid == COMMON_PARAM_NONE)                    -> ERR param
    ConsoleParamDesc d = commonAsConsoleDesc(cid);
    float value = decodeWire(d, wireValue);
    clamp value to [d.min, d.max]
    if (commonBlockOf(cid) == (uint8_t)CommonBlock::PresetName) {
        synthState.getTimbre(t)->setPresetNameChar(commonFieldOf(cid), (char)value);
    } else if (engine == nullptr || !engine->consoleCommonParamSet((uint16_t)cid, value)) {
        // Generic fallback, works for every engine.
        Timbre* timbre = synthState.getTimbre(t);
        float oldValue = commonGetParam(timbre->sharedParams(), cid);
        commonSetParam(timbre->sharedParams(), cid, value);
        if (oldValue != value)
            synthState.propagateNewEngineParamValueFromExternal(t, (int)cid, CONTEXT_COMMON, oldValue, value);
    }
} else {
    if (engine == nullptr || !engine->consoleParamDesc(ord, d))  -> ERR param
    if (d.flags & CONSOLE_PARAM_READ_ONLY)                       -> ERR param
    float value = decodeWire(d, wireValue);
    if (!engine->consoleParamSet(ord, value))
        synthState.propagateNewEngineParamValueFromExternal(t, d.id, d.context, oldValue, value);
}
```

`propagateNewEngineParamValueFromExternal` reaches
`Synth::newEngineParamValueFromExternal` →
`Timbre::engineParamChanged` → `engineImpl_->engineParamChanged`
([Synth.h:84](../firmware/src/app/synth/Synth.h#L84),
[Timbre.cpp:1113](../firmware/src/app/synth/Timbre.cpp#L1113)), which is exactly
the UI/MIDI path. For `CONTEXT_COMMON` it also routes through
`Timbre::setParamValue()`, which writes the shared field and applies the
arp/effect side effects ([Timbre.cpp:1066](../firmware/src/app/synth/Timbre.cpp#L1066)).

**Why both `commonSetParam()` and the propagate call.** The Arp user patterns
(`CommonBlock::ArpPattern`, ordinals `1016..1143`) have no flat preset index
(`commonFlatIndex() == 0xFFFF`), so `Timbre::setParamValue()` ignores them.
PFM3 handles that today in
[applyCommonParam()](../firmware/src/app/engine/pfm3/Preenfm3EngineMidi.cpp#L233-L249)
by writing the live shared field directly and calling `syncSharedParams()`.
The generic fallback above does the write itself (covers ArpPattern) and then
propagates (covers the UI refresh and the flat-backed side effects). For
flat-backed params the value is written twice with the same result; that is
harmless.

PFM3 overrides both hooks to keep today's behaviour bit-for-bit:

```cpp
bool Preenfm3Engine::consoleParamSet(uint16_t index, float value) {
    Pfm3Param id = pfm3ParamFromOrdinal(index);
    return setPfm3ValueFromExternal((uint16_t)id, value);
}

bool Preenfm3Engine::consoleCommonParamSet(uint16_t id, float value) {
    CommonParamId cid = (CommonParamId)id;
    if (commonBlockOf(cid) == (uint8_t)CommonBlock::PresetName)
        return applyPresetNameChar(commonFieldOf(cid), value);
    return applyCommonParam(cid, value);
}
```

That preserves the LFO-frequency exception and the `valueOrder` leniency in
[setPfm3ValueFromMidi()](../firmware/src/app/engine/pfm3/Preenfm3EngineMidi.cpp#L45-L70),
and it keeps StepSeq (`flatBase = 0xFFFF`) unsettable with `ERR param`, as
documented today.

### Producer (ISR)

`ConsoleParamListener::onEngineParamChange()` becomes:

```cpp
if (timbre < 0 || timbre >= NUMBER_OF_TIMBRES) return;
uint16_t slot;
if (context == CONTEXT_COMMON) {
    uint16_t index = commonParamIndex((CommonParamId)paramId);
    if (index == 0xFFFF || index >= kMaxCommonParams) return;
    slot = (uint16_t)(kMaxEngineParams + index);
} else {
    SynthEngine* engine = engineForTimbre(timbre);
    if (engine == nullptr) return;
    uint16_t ordinal = engine->consoleParamIndex((uint16_t)paramId, (uint8_t)context);
    if (ordinal >= kMaxEngineParams) return;
    slot = ordinal;
}
uint32_t bit = (uint32_t)timbre * kMaxParamSlots + slot;
__atomic_fetch_or(&paramMap[bit >> 5], (uint32_t)(1u << (bit & 31)), __ATOMIC_RELAXED);
paramsDirty = true;
```

`isPfm3Timbre()` disappears from the producer: any engine emits events.
`consoleParamIndex()` must stay a table lookup; that requirement is stated on
the interface.

### Consumer

- `buildDumpBatch()` `DUMP_PARAM`: `count = engine->consoleParamCount() +
  commonParamCount()`; engine records read `consoleParamDesc` +
  `consoleParamValue`, common records read `commonParamByIndex` +
  `commonGetParam`. Same `<ordinal:u16><wireValue:u16>` records, same `preset`
  token.
- `buildEventBatch()`: `slot < kMaxEngineParams` → engine ordinal, else common
  index `slot - kMaxEngineParams`; no `isPfm3Timbre()` check.
- `startPresetDump()` drops `isPfm3Timbre()`; a non-PFM3 timbre now dumps
  instead of returning `ERR not pfm3`.

### `dump 20`: engine parameter table

Without it a generic editor must hard-code every engine's ordinal map. With it
the console is self-describing.

```text
> dump 20 [timbre]
< D 20 <count> params
< P <ordinal> <id> <context> <access> <min_u> <max_u> <inc_u> <flags> <name>
< ...
< OK
```

- One line per engine ordinal of the selected timbre's engine, then one per
  common ordinal. `count = consoleParamCount() + commonParamCount()`.
- `<ordinal>` is the wire ordinal (`0..999` for engine, `1000..1163` common).
- `<id>`/`<context>` are the engine's ids, i.e. exactly what an `E` line or a
  future write carries. Common lines use `<id>` = the `CommonParamId` value and
  `<context>` = `255` (`CONTEXT_COMMON`), so one line format covers both ranges.
- `<access>` is `0` = float grid, `1` = raw integer.
- `<min_u> <max_u> <inc_u>` are **signed integers scaled by 1e6**
  (`round(value * 1e6)`), not decimal text. Two reasons:
  1. `Writer::f2()` clamps negative values to 0
     ([usb_console.cpp:150](../firmware/src/platform/usb/usb_console.cpp#L150))
     and PFM3 has negative ranges (matrix `-1..1`, TB303 `fenv -64..63`);
  2. PFM3 oscillator frequency increments are `1/12`; printing `0.08` would
     make a host compute `min + wire * 0.08 = 0.96` for a true `1.0`.
  A host displays `min + wire * inc` from the scaled integers; it never needs
  more precision because it *sets* a wire value, not a float.
- `<flags>` is two hex digits, bit 0 = read-only (PFM3 StepSeq).
- `<name>` is the **last** field and may contain spaces (`Lvl 1`, `Out Lvl`);
  the host takes everything after the eighth token, trimmed, and `-` means no
  name.
- `dump 20` with an explicit timbre describes that timbre's engine without
  selecting it, so an editor can prefetch a non-current engine.
- Enum label tables (e.g. DX7 LFO waveforms) are **not** in v1; a later target
  can carry them if an editor needs them.

The `params` kind is new; `dump 10..13` keep the `text` kind.

## Per-engine tables

The console parameter interface is implemented on PFM3 only. Every other engine
keeps the inert defaults, so its timbre exposes just the shared parameters.

### PFM3 — no new data

- `consoleParamCount()` = `pfm3EngineParamCount()` (245).
- `consoleParamDesc(i)` = `pfm3Desc(pfm3ParamFromOrdinal(i))` converted;
  `increment = desc.step`,
  `access = FloatGrid` when `step > 0` else `Raw`,
  `flags = CONSOLE_PARAM_READ_ONLY` when `pfm3FlatIndex(id) == 0xFFFF`
  (StepSeq).
- `consoleParamValue(i)` = `pfm3GetParam(pfm3Params(), pfm3ParamFromOrdinal(i))`.
- `consoleParamIndex(id, ctx)` = `pfm3ParamOrdinal((Pfm3Param)id)` when
  `ctx == 0`, else `0xFFFF`.
- `consoleParamName(i)` = `pfm3FullDesc(id).ui.name`.
- `consoleParamSet()` / `consoleCommonParamSet()` as above.

**Every one of these must call `pfm3InitTables()` first.** Unlike
`pfm3FlatToParam()` and `commonParamCount()`, the functions used here
(`pfm3EngineParamCount`, `pfm3ParamOrdinal`, `pfm3Desc`, `pfm3GetParam`) do
**not** lazy-init ([Pfm3ParamTable.cpp:589-624](../firmware/src/app/engine/pfm3/Pfm3ParamTable.cpp#L589-L624)).
`pfm3InitTables()` is idempotent (one `if (tablesReady) return;`), so this is a
single predictable branch and is ISR-safe after boot. This is what lets the
console drop its own `pfm3InitTables()` call.

Ordinals `0..244` and the whole wire output stay identical to today.

### PSAM — 7 parameters

Ids `0..6` in `PreenSampParams` order
([PreenSampParams.h:22](../firmware/src/app/engine/preensamp/PreenSampParams.h#L22)):
`rootNote, level, attack, release, loopMode, start, end`. All `Raw`,
`increment = 0`, `min 0`, `max 127` (`loopMode` effectively `0..1`, clamped by
the engine). Names already exist as `sampParamName()`
([EditorPreenSamp.cpp:128](../firmware/src/app/engine/preensamp/EditorPreenSamp.cpp#L128))
— move or mirror that switch into `consoleParamName()`, do not duplicate the
strings. `consoleParamValue()` reads `params_`; the generic write path is
`PreenSampEngine::engineParamChanged`
([PreenSampEngine.cpp:478](../firmware/src/app/engine/preensamp/PreenSampEngine.cpp#L478)).

### DX7 — 150 parameters

| Ordinals | Content | `id` | `context` |
|---|---|---|---|
| 0..9 | `DX7_ALGORITHM`..`DX7_LFO_PITCH_MOD_SENSITIVITY` | 1..10 | 0 |
| 10..141 | `DX7_EG_RATE_1`..`DX7_OPERATOR_ENABLED` (22 × 6 operators) | 11..32 | 0..5 |
| 142..149 | `DX7_PITCH_EG_RATE_1`..`DX7_PITCH_EG_LEVEL_4` | 33..40 | 0 |

All `Raw`, `increment = 0`, `min/max` from `dx7Params[].minValue/maxValue`
([Dx7Params.cpp:21](../firmware/src/app/engine/msfa/Dx7Params.cpp#L21)), value
from `getDx7ParamValue(program_[timbreNumber_], id, context)`. Generic write
path (`Dx7SynthEngine::engineParamChanged`,
[Dx7SynthEngine.cpp:83](../firmware/src/app/engine/msfa/Dx7SynthEngine.cpp#L83)).

The ordinal math is a pure function, so no table is needed:

```text
id 1..10  (global)      -> ordinal = id - 1
id 11..32 (operator)    -> ordinal = 10 + context * 22 + (id - 11)
id 33..40 (pitch EG)    -> ordinal = 142 + (id - 33)
```

`context` is 0..5, the value the DX7 editor propagates
([EditorDx7.cpp:70](../firmware/src/app/engine/msfa/EditorDx7.cpp#L70): operator
1 is `operatorNumber 0`, operator 6 is `5`). `DX7_NONE` (0) has no ordinal.

### 909 — 97 parameters, variable per voice

Parameter counts differ per drum voice: 11/10/9/9/9/7/8/8/8/8/8/2 for
`DR_BD..DR_KIT` ([drum909.c:95-107](../firmware/src/app/engine/drum909/9W9/drum909.c#L95-L107)),
**97 in total**, so the ordinal is not a simple multiply. Build a 12-entry
`base[]` at first use from `drum909_nparams(v)` and use
`ordinal = base[group] + id` with `group = 0..11` (`DR_NUM` voices plus the
kit) and `id < drum909_nparams(group)`.

- `Raw`, `min 0`, `max = drum909_param(group, id)->max`.
- Value from `Drum909Params::pots[group][id]`.
- Name from `x0x_param_t::name`
  ([x0x_param.h:42](../firmware/src/app/engine/drum909/9W9/x0x_param.h#L42)).
- Generic write path (`Drum909Engine::engineParamChanged`).

### BYOS / TB303 / FMINI — small tables

- BYOS: 4 params (`ByosParams.h`), float grid: wave `0..OSC_SHAPE_LAST-1`
  increment 1, multiplier `0.25..4` increment `0.25`, attack/release `0..5`
  increment `0.01`.
- TB303: 18 params (`Tb303Params.h`), normalized `0..1` except the enums;
  continuous ones increment `0.01`, enums `Raw`.
- FMINI: 14 params (`FminiDsp.h` `FMINI_P_*`), `Raw`, ranges per DSP.

These are disabled in the build today; add their tables when the engine is
enabled, or in the same change if the author prefers.

## Rename: `step` → `wireValue`

Folded into phase 1 because it touches the same lines
([clean_console_renaming.md](clean_console_renaming.md)):

- `ParamDesc::step` → `ParamDesc::increment` (one aggregate initializer:
  [Pfm3ParamTable.cpp](../firmware/src/app/engine/pfm3/Pfm3ParamTable.cpp)).
- `encodeStep`/`decodeStep` → `encodeWire`/`decodeWire`.
- local `step` variables → `wireValue` in `cmdShortSet`, `cmdShortGet`,
  `buildDumpBatch`, `buildEventBatch`.
- help text and `ERR usage` strings: `param set [timbre] <ord> <wireValue>`.
- `scripts/preenfm3-console.html`: local `step` variables → `wireValue`.
- `EditorParamPage.cpp` reads `desc.step` at two places
  ([EditorParamPage.cpp:769](../firmware/src/app/ui/EditorParamPage.cpp#L769),
  `:1082-1083`) → `desc.increment`.

The wire grammar and byte layout do not change: it is a naming cleanup.

## Implementation phases

| Phase | Scope | Checkpoint |
|---|---|---|
| 0 | `SynthEngine` interface + PFM3 implementation, no output change | build, `d 1` byte-identical |
| 1 | generic `s`/`g`/`d`/`E`/listener | `s 8 420`, `g 8`, `d 1` unchanged |
| 2 | `dump 20` parameter table | `dump 20` on PFM3 matches the known map |
| 3 | PSAM table | `dump 20`/`d`/`s`/`E` on a PSAM timbre |
| 4 | remaining engines when enabled (DX7, 909, TB303, FMINI) | per engine |
| 5 | help v8, docs, web page | page connect |

Phases 0 and 1 are implemented. The `step`→`wireValue` rename was **not** done:
the wire format is unchanged and `ParamDesc::step` keeps its name.

### Phase 0 — interface and PFM3

1. Add `ConsoleParamDesc`, `ConsoleParamAccess`, the read-only flag and the
   seven virtuals to [SynthEngine.h](../firmware/src/app/synth/SynthEngine.h).
2. Implement them on `Preenfm3Engine`
   ([Preenfm3Engine.h](../firmware/src/app/engine/pfm3/Preenfm3Engine.h)),
   each starting with `pfm3InitTables()`.
3. Add `encodeWire`/`decodeWire` next to `encodeStep`/`decodeStep`; keep the old
   helpers until phase 1 deletes their last caller.
4. Change nothing in the output path.

Checkpoint: build; `dump 1` still returns 409 records, `g 8` still returns
`V 1 8 420`.

### Phase 1 — make the console generic

1. `ConsoleParamListener::onEngineParamChange()`: fixed slot layout
   (`kMaxEngineParams + index`), `engineForTimbre()` + `consoleParamIndex()`,
   no `isPfm3Timbre()`.
2. `cmdShortSet()` / `cmdShortGet()`: `engineForTimbre()` +
   `consoleParamDesc/Value/Set`; common branch via `consoleCommonParamSet()`
   with the generic fallback.
3. `startPresetDump()` / `buildDumpBatch()` / `buildEventBatch()`: engine count
   and values from the interface; consumer uses the same slot base.
4. Replace `resolvePfm3Timbre()` with `resolveTimbre()` (range check only) and
   remove `ERR not pfm3` from the parameter path; delete the constant if unused.
5. Delete `encodeStep`/`decodeStep`; apply the `wireValue` rename (above).
6. Remove `pfm3InitTables()` from `usbConsoleInit()` (the PFM3 overrides now do
   it lazily).
7. Drop the includes the console no longer needs: `Osc.h`, `Env.h`,
   `Preenfm3Engine.h`, `Pfm3ParamUiData.h`. `Pfm3Param.h` stays for the common
   table types.
8. Bump `kHelp` to `preenfm3 console 8` and reword the parameter lines.

Checkpoint: PFM3 behaviour identical; a PSAM timbre answers `g 0` with a
value instead of `ERR not pfm3`, and `d <sampler>` returns 7 + 164 records.

### Phase 2 — `dump 20`

- Add target `20` to `parseDumpTarget()` with an optional timbre argument
  (`dump 20` and `dump 20 <timbre>`), and `DUMP_TEXT` with a new `params` kind
  token. Store the resolved timbre in `dumpTimbre` (text dumps do not use it
  today).
- `startTextDump()`: `count = consoleParamCount() + commonParamCount()`,
  header `D 20 <count> params`.
- `formatTextLine()`: add the `P` line for target 20. Use `Writer::i32()` on the
  1e6-scaled values (no `f1`/`f2`, which clamp negatives).
- Keep the `text` kind for `10..13`.

Checkpoint: `dump 20` lists 409 lines on PFM3 (245 + 164), `dump 20 2` describes
timbre 2, cancel byte works mid-stream.

### Phase 3 — PSAM table

Static table + the overrides in `PreenSampEngine.cpp`, reusing
`sampParamName()`. Verify `dump 20`, `d`, `g`, `s`, and an `E` line when
turning an encoder.

### Phase 4 — remaining engines

DX7 first (richest table, main motivation), then 909, then BYOS/TB303/FMINI when
enabled. Each is one folder, no core change.

### Phase 5 — help, docs, web page

- [preenfm3_usb_console.md](preenfm3_usb_console.md): engine-scoped ordinals,
  `dump 20`, `E` for all engines, engine-dependent `count`, drop the
  "Non-PFM3 timbres: no" row and `ERR not pfm3` from the parameter paths.
- [add_an_engine_easier_integration.md](add_an_engine_easier_integration.md):
  a new engine provides a console parameter table; add it to the checklist.
- [clean_console_renaming.md](clean_console_renaming.md): mark done.
- [scripts/preenfm3-console.html](../scripts/preenfm3-console.html): add
  `'params'` to the accepted kind whitelist (it currently rejects unknown kinds
  and reads `text` bodies line by line, which `params` can reuse), then show a
  generic panel for non-PFM3 engines driven by `dump 20`.

## Files

| File | Work |
|---|---|
| `synth/SynthEngine.h` | `ConsoleParamDesc`, access enum, flag, seven virtuals |
| `platform/usb/usb_console.cpp` | generic producer/consumer, `encodeWire`, `resolveTimbre`, `dump 20`, help |
| `engine/pfm3/Preenfm3Engine.h/.cpp` | table over the existing descriptors, both write hooks |
| `engine/preensamp/PreenSampEngine.h/.cpp` | 7-entry table |
| `engine/msfa/Dx7SynthEngine.h/.cpp` | ordinal mapping (phase 4) |
| `engine/drum909/Drum909Engine.h/.cpp` | ordinal mapping with a `base[]` (phase 4) |
| `engine/byos/ByosEngine.*`, `engine/tb303/Tb303Engine.*`, `engine/fmini/FminiEngine.*` | small tables (when enabled) |
| `engine/pfm3/Pfm3Param.h`, `engine/pfm3/Pfm3ParamTable.cpp`, `ui/EditorParamPage.cpp` | `step` → `increment` rename |
| `scripts/preenfm3-console.html` | `params` kind, generic panel, `wireValue` rename |
| `doc/*.md` | protocol, engine checklist, rename doc marked done |

No CMake change: `usb_console.cpp` and the engine folders are already globbed.
`usb_console.h` does not change.

## Known traps

1. **Producer/consumer slot base must match.** Changing the common base from
   `pfm3EngineParamCount()` to `kMaxEngineParams` in only one of
   `onEngineParamChange()`, `buildEventBatch()` (or `clearTimbreParams()`) makes
   every common `E` line silently map to the wrong ordinal. Grep for
   `kMaxParamSlots` and fix all uses together.
2. **PFM3 table functions do not lazy-init.** `pfm3EngineParamCount()`,
   `pfm3ParamOrdinal()`, `pfm3Desc()`, `pfm3GetParam()` read precomputed arrays
   ([Pfm3ParamTable.cpp:589-624](../firmware/src/app/engine/pfm3/Pfm3ParamTable.cpp#L589-L624)).
   Call `pfm3InitTables()` inside the PFM3 overrides before dropping the call
   from `usbConsoleInit()`.
3. **`Writer::f2()` clamps negatives to 0** and has 2 decimals only
   ([usb_console.cpp:150](../firmware/src/platform/usb/usb_console.cpp#L150)).
   Never use it for `dump 20` ranges; that is why they are 1e6-scaled integers.
4. **`dump 20` names contain spaces.** The name must stay the last field and be
   parsed as "rest of the line".
5. **The web page whitelists dump kinds**
   ([preenfm3-console.html:603](../scripts/preenfm3-console.html#L603)):
   `'params'` must be added or every `dump 20` is treated as an error.
6. **Arp patterns have no flat index.** The generic common write must call
   `commonSetParam()` itself, not only propagate; otherwise
   `s <t> 1016 <n>` silently does nothing on a non-PFM3 timbre.
7. **StepSeq is read-only.** Flag it so `dump 20` and `s` agree; `g` must still
   work for ordinals `213..244`.
8. **909 ordinals are not `group * 11 + id`.** Counts vary per voice; build the
   `base[]` from `drum909_nparams()`.
9. **`getPatchMemory()` is per timbre.** DX7 `consoleParamValue()` must use
   `program_[timbreNumber_]` of that engine instance, never a global.
10. **`E` for non-PFM3 is new traffic.** A host that treats `E` as PFM3-only
    must filter on the engine from `dump 10`; document it.

## Risks

- **Wire compatibility.** PFM3 ordinals and record layout do not change, so the
  existing host keeps working. Visible changes: engine-dependent `count` for
  non-PFM3 timbres, new `E`/`V` traffic for them, and the new `dump 20` kind.
- **ISR cost.** `consoleParamIndex()` runs in the audio ISR. PFM3 is O(1); DX7
  is arithmetic; 909 is a 12-iteration scan; PSAM is a compare. No float
  work, no allocation, no I/O.
- **Flash / RAM.** No new buffers; `paramMap` keeps its size. Cost is one vtable
  slot set per engine, the small tables and the PFM3 name pointers (already in
  flash). Check the memory report after each phase and ask before accepting a
  visible `.text`/`RAM_D1` jump.
- **Engines without a table** keep today's behaviour for common params only and
  answer `ERR param` for engine ordinals. Safe default.

## Testing

1. Build: `cmake --build build -j"$(nproc)"` (or `./rebuild.sh`); `.ram_d1` and
   DTCMRAM unchanged (no new buffers).
2. PFM3 regression: `d 1` returns 409 records and is byte-identical to the
   pre-change dump; `s 8 420` / `g 8` / `E 1 8 420` unchanged; StepSeq `s`
   still returns `ERR param`, `g 213` still works.
3. `dump 20` on PFM3: 409 lines, first line `P 0 0 0 ...`, IM1 at ordinal 8,
   common starts at `P 1000 ...`.
4. PSAM: `d <timbre>` returns 7 + 164 records; `dump 20 <timbre>` lists
   `Root..End`; `g`/`s` move a value; an encoder turn emits
   `E <timbre> <ord> <wireValue>`.
5. Common on a non-PFM3 timbre: `s <t> 1000 1` changes the arp clock and emits
   an `E` line; `s <t> 1016 1` changes an Arp user pattern step; preset name
   `1152..1163` works.
6. `N engine`: switching a timbre's engine then `d <timbre>` returns the new
   engine's ordinals and `dump 10` shows the new engine name.
7. Cancel byte and transfer timeout still behave during a non-PFM3 dump and a
   `dump 20`.
8. Web page: connect, dump a PFM3 timbre, move an IM slider; a PSAM timbre
   shows the generic panel from `dump 20`.
9. `./scripts/read_state.sh` still decodes the UI state (no `SynthState` layout
   change).

## Out of scope

- Enum label tables in `dump 20` (decision 6).
- Writing Arp patterns by a bulk preset push; they remain settable one ordinal at
  a time.
- Moving the shared/common table out of `engine/pfm3/` so the console stops
  including a PFM3 header at all. It is a rename-and-move of
  `Pfm3ParamTable.cpp`'s common half; no behaviour change, but it touches many
  includes. Do it as a separate change.
