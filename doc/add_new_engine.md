# Adding a new engine

Adding an engine beside PFM3, DX7, BYOS and 909 is a folder plus **one line**.
A complete working example lives in
[`firmware/src/app/engine/byos/`](../firmware/src/app/engine/byos/): its
`README.md` is the template to copy.

An engine has two sides:

- a **sound engine** (`SynthEngine`) that renders voices and owns its params;
- an **editor** (`EditorEngine`) that draws and edits its pages.

The engine folder owns both, plus its registration, its `CMakeLists.txt` and any
vendored DSP. The build and the core screens are driven by one central list.

## What to add

| File | Purpose |
|------|---------|
| `firmware/src/app/engine/newengine/NewEngine.h/.cpp` | `NewEngine : public SynthEngine` |
| `firmware/src/app/engine/newengine/EditorNewEngine.h/.cpp` | `EditorNewEngine : public EditorEngine` (or `EditorParamPage`) |
| `firmware/src/app/engine/newengine/NewEngineRegistration.cpp` | `EngineDescriptor` and the editor singleton |
| `firmware/src/app/engine/newengine/CMakeLists.txt` | Sources, include dirs and optional deps |
| optional `NewEngineParams.h` / `NewEngineVoiceState.h` | Engine params and per-voice state |
| optional `newengine/third_party/` | Vendored DSP, assets or generators |

## The one line: `EngineList.def`

Add one line to
[`firmware/src/app/engine/EngineList.def`](../firmware/src/app/engine/EngineList.def):

```
X(NEWENGINE, newengine, NewEngine, 4, newengine)
```

The fields are:

- `ENUM` — suffix for `SYNTH_ENGINE_<ENUM>`.
- `prefix` — symbol prefix for the descriptor (`<prefix>EngineDescriptor`).
- `ClassName` — the `SynthEngine` subclass, used for `friend` declarations.
- `stableId` — the byte stored in `MixerInstrumentState::engine`. Choose a free
  value once and never change it.
- `folder` — directory under `firmware/src/app/engine/`, used by CMake.

The file has no include guard (it is included several times with a different
`X`) and each `X(...)` line starts at column 0. Adding an engine is one line;
removing it is deleting that line.

## `EngineDescriptor` and registration

[`EngineDescriptor.h`](../firmware/src/app/engine/EngineDescriptor.h) defines
what the firmware consumes:

```cpp
struct EngineDescriptor {
    SynthEngineType type;
    const char* displayName;
    const PresetMagicInfo* magics;
    uint8_t magicCount;
    uint8_t sharedVoicePool;
    uint8_t maxInstances;
    SynthEngine* (*engineFor)(int timbre);
    void (*initDsp)();
    void (*mainLoop)();
    EditorEngine* (*editor)();
};
```

The registration file provides it. Keep the magic constant in the engine header
so the engine and the descriptor share it:

```cpp
// NewEngine.h
constexpr uint32_t NEWENGINE_PRESET_MAGIC = 0x4E455731; // "NEW1"
```

```cpp
// NewEngineRegistration.cpp
#include "NewEngine.h"
#include "EditorNewEngine.h"
#include "engine/EngineDescriptor.h"

static SynthEngine* newEngineFor(int timbre) {
    static NewEngine engines[NUMBER_OF_TIMBRES];
    return &engines[timbre];
}

static EditorNewEngine editorNewEngineInstance;
static EditorEngine* newEngineEditorFactory() {
    return &editorNewEngineInstance;
}

static const PresetMagicInfo newEngineMagics[] = {
    {NEWENGINE_PRESET_MAGIC, SYNTH_ENGINE_NEWENGINE},
};

extern const EngineDescriptor newengineEngineDescriptor = {
    SYNTH_ENGINE_NEWENGINE, "NEW",
    newEngineMagics, 1, 0, 0,
    newEngineFor, nullptr, nullptr, newEngineEditorFactory,
    nullptr
};
```

Rules:

- The descriptor must be `extern const`. A namespace-scope `const` object has
  internal linkage in C++, so without `extern` the factory's own `extern`
  declaration would not resolve.
- Engine objects are function-local statics in the engine file. Do not put them
  in the factory.
- There is no init hook: `SynthEngine::init()` is virtual; the factory calls
  `engineFor(t)->init(t, synthState)`.
- `initDsp` is `nullptr` unless the engine has global DSP tables. Only DX7 has
  one today (`Dx7SynthEngine::initGlobal()`).
- `displayName` feeds the mixer selector; keep it short for the TFT big font.
- `maxInstances` is how many timbres may select the engine at once, `0` for
  no limit. Set it to `1` when the engine owns a unique runtime (one core, one
  shared FX bus): the mixer then skips it once a timbre uses it, a loaded mixer
  demotes the extra timbres, and loading a preset of that engine on another
  timbre is refused. Current values: JT8000 `1`, 909 `2`, TB303 `2`, PreenSamp
  `4` (its voice pool), everything else `0`. When each timbre needs a big memory,
  reserve only `maxInstances` of them and use `EnginePlaces` in
  [EnginePlaces.h](../firmware/src/app/engine/common/EnginePlaces.h), as
  `Drum909Engine::takeKit()` does in
  [Drum909Engine.cpp](../firmware/src/app/engine/drum909/Drum909Engine.cpp).
- Both fields also drive the default mixer (no `mix.dfl`, or a newly created
  bank): each timbre takes the first engine, in `EngineList.def` order, that
  still has an instance left and, for a shared-pool engine, voices left in the
  pool. A shared-pool engine is given its whole pool to the first timbre that
  takes it; every other engine gets `MAX_NUMBER_OF_VOICES`, so timbres share the
  global voice pool and the mixer shows the full polyphony.
- The editor singleton lives next to the descriptor. `ScreenEditor` walks the
  descriptor table and calls `editor()`; an engine without an editor sets it to
  `nullptr`.
- Each editor's `init()` inserts itself with `parent->insertEditor(this)`;
  `ScreenEditor` does **not** insert it again.

## The engine's `CMakeLists.txt`

The folder declares its own build. Globs keep the source list current; vendored
or generated inputs stay explicit:

```cmake
# firmware/src/app/engine/newengine/CMakeLists.txt
file(GLOB_RECURSE ENGINE_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/*.c
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)

target_sources(preenfm3_firmware PRIVATE ${ENGINE_SOURCES})
target_include_directories(preenfm3_firmware PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR})
```

For vendored code put it in a subdirectory (for example `third_party/`) and add
that include dir, link target or generation step here. `*.cc` must be in the
glob: some vendored engines use that extension. A generator (like the 909 WAV
tool) also lives in this file, so it only runs when the engine is enabled.

## What the core generates (no other edits)

`firmware/CMakeLists.txt` excludes `src/app/engine/`, reads `EngineList.def`,
and calls `add_subdirectory()` only for the listed folders. The same list
generates:

- the `SynthEngineType` enum, with explicit stable ids;
- the factory descriptor table and `count/at/get/isEnabled/indexOf/init/initDsp`;
- preset magic lookup (`PersistenceMagic.h` declares it, the factory implements
  it);
- the `ScreenEditor` editor registration loop;
- the `ScreenMixer` engine names and selector index↔type mapping.

So a new engine needs no edits to `Common.h`, `PersistenceMagic.h`,
`SynthEngineFactory`, `ScreenMixer` or `ScreenEditor`.

One manual edit remains: the `friend class <ClassName>;` lines in
[`Timbre.h`](../firmware/src/app/synth/Timbre.h) and
[`Voice.h`](../firmware/src/app/synth/Voice.h). They are **not** generated — add
the engine class to both lists when it touches `Timbre`/`Voice` internals
(voice allocation, `playing_`/`released_`, `note_`, ...), which the carrier
engines (BYOS, 909, TB303) do.

## Sound engine

Implement the core `SynthEngine` methods
([interface](../firmware/src/app/synth/SynthEngine.h)):

- `init(timbre, synthState)`
- `afterNewParamsLoad()`
- `bindVoice(voice)`
- `noteOn()` / `noteOff()`
- `voicesNextBlock()`
- `prepareBlock()`
- `glide()`
- `gateFx()`
- `setMatrixSource()` / `setMatrixSourceMPE()`
- `resetMatrixDestination()`
- `setMatrixPolyAfterTouch()`
- `noteOnMpe()` / `noteOffMpe()`
- `getStorageMagic()`, `getStorageNameOffset()`, `getStorageDefaultName()`
- `getStorageBlob()` / `loadStorageBlob()`

Most other `SynthEngine` methods have default no-op implementations and can be
ignored until needed (`setParamValue`, `serializePfm3Preset`, `loadDx7Patch`,
MIDI clock, LFO helpers, ...).

Per-voice state: the engines share one memory slot per voice, in
[VoiceMemory.h](../firmware/src/app/engine/common/VoiceMemory.h). Do not add a static
array.

- `bindVoice()` calls `takeVoiceMemory(voice->slot(), SYNTH_ENGINE_...)` first. It returns
  true when another engine had the voice: the slot is then filled with 0. If the state
  has a constructor or virtual methods, build it there with a placement `new`, as
  `dx7VoiceBind()` does in
  [Dx7Engine.cpp](../firmware/src/app/engine/msfa/Dx7Engine.cpp).
- `voiceMemory<MyVoiceState>(voice->slot())` gives the state.
- The slot has the size of the largest engine of the build. If yours is larger, a
  `static_assert` stops the build: change `VOICE_MEMORY_SIZE`.
- Only use the slots of the voices of the timbre. After `killVoice()` the voice can go to
  another engine. Do not clear all the slots in `init()`.
- Notes are played in the audio interrupt, which can give a voice to another engine at any
  time. Code of the main loop that changes voices (a parameter, a loaded preset) needs an
  `AudioLock` ([AudioLock.h](../firmware/src/app/engine/common/AudioLock.h)),
  taken again for each voice when the work is long, as
  `Dx7SynthEngine::afterNewParamsLoad()` does in
  [Dx7SynthEngine.cpp](../firmware/src/app/engine/msfa/Dx7SynthEngine.cpp).

The engine owns its own parameter state. `Timbre` only owns
`TimbreSharedParams` (arp, FX1/FX2, preset name); it never touches
engine-specific parameters.

`getStorageMagic()` must return the same value as the descriptor's magic.

## Random sounds

Optional. The page `Menu > Preset > Random > Preset` opens for the engines that
implement these two methods of `SynthEngine`:

- `getRandomizerNames()`: the names of the four fields, 8 letters at most. The
  default `nullptr` closes the page.
- `randomizePreset()`: receives the four values, 0 to 3. With 0, do not touch this
  part of the preset. The second field is the type of envelope (1 short, 2 long, 3
  anything), the others go from soft to strong.

The random functions are in
[RandomTools.h](../firmware/src/app/synth/RandomTools.h). Do not change the volume,
and keep the sound audible. The fifth field, Effects, is common to all the engines:
`randomizeEffects()` in [Timbre.cpp](../firmware/src/app/synth/Timbre.cpp). Soft
turns FX1 off.

## Arp/Fx (shared)

Arp, FX1 and FX2 are timbre-wide, not engine features. They live in
`TimbreSharedParams` and are edited by the shared `EditorCommon` page.

If the engine should expose them:

- In the editor, return `COMMON_PAGE_ARP_FX` from `getCommonPage(page)` for the
  main page that should host the shared page.
- In `voicesNextBlock()`, after rendering each voice, call
  `voice->fxAfterBlock(matrixFilterFrequency, matrixFilterParam2,
  matrixFilterAmp)`. Use `0.0f, 0.0f, 0.0f` when the engine has no per-voice
  matrix filter modulation (like DX7/BYOS). FX1 keeps per-voice state and must
  run before `Timbre::voicesToTimbre()` sums the voices.
- FX2 and the global reverb/FX bus need nothing: `Synth::buildNewSampleBlock()`
  calls `Timbre::applyTimbreFx()` and `FxBus` for every engine.
- In `getStorageBlob()` / `loadStorageBlob()`, include the `TimbreSharedParams`
  argument (`shared`) in the blob and restore it with
  `Timbre::setSharedParams()`. This keeps Arp/Fx when a preset/mixer is saved
  and loaded, or when the timbre switches engine.

Only call `voice->fxAfterBlock()` if you implement the Arp/Fx page. Without
that page the shared FX type stays `None` for the engine, so the call is
useless work. The `TimbreSharedParams` block should still be stored/restored:
it is shared timbre state and can also come from MIDI or from another engine.

## MIDI

`MidiDecoder` stays the generic MIDI device layer: byte parsing, channel/timbre
routing, notes, MPE, clock, bank/program change, mixer/sequencer, shared
Arp/FX CCs and the DIN5/USB transport. The engine only maps its own parameters.
Everything below is optional; leave the defaults and the engine works with
notes and clock but has no parameter CC/NRPN.

### Receiving

Override `midiData(int timbre, const MidiData& data)` when the engine has its
own MIDI parameter map. `MidiData` carries the event type (CC, user CC, NRPN,
aftertouch, pitch bend, MPE aftertouch/pitch bend/slide), the channel and the
relevant values. Return `true` when the event was consumed.

The default returns `false`, so a new engine ignores parameter MIDI until it
opts in. Shared controls (Arp, FX1/FX2, mixer, sequencer) are handled by
`MidiDecoder` and `Timbre::midiData()`: `Timbre::midiData()` intercepts
`MIDI_DATA_CC` events with `decodeSharedControlChange()` +
`getSharedParamId()` using the ids in `SharedParams.h` and applies them
through `setSharedParamFromMidi(CommonParamId, value)`. Only unhandled CCs are
forwarded to the engine. `MIDI_DATA_USER_CC` bypasses the shared decode so user
CCs keep priority.

Notes and clock are generic. Pitch bend, aftertouch, NRPN and MPE are forwarded
to the engine through `midiData()`.

When applying a received CC/NRPN, propagate it with
`SynthState::propagateNewEngineParamValueFromExternal()`. That applies the
change and refreshes the UI, but `MidiDecoder` ignores the external variant, so
the incoming message is not echoed back to the controller. Editor changes use
`propagateNewEngineParamValue()` and do emit feedback through
`midiParamFeedback()`.

There is no shared parameter table to plug into: the PFM3 CC/NRPN map lives
entirely in `Preenfm3Engine`. Define your own CC/NRPN numbers and scaling in the
new engine, and keep them stable once published so external controllers and
editors keep working.

### Emitting

When a parameter changes from the editor, `MidiDecoder` can echo it to the
external controller/DAW. Implement:

- `midiParamFeedback(int paramId, int context, float newValue,
  MidiParamMessage &out) const` — generic engine parameter change. Use the same
  `paramId`/`context` that you pass to
  `SynthState::propagateNewEngineParamValue()`; fill `out` and return `true`.
  Return `false` when the parameter has no CC/NRPN representation.

`MidiParamMessage` carries `isNrpn`, `cc`/`ccValue` (7-bit) or
`nrpn`/`nrpnValue` (14-bit). `MidiDecoder` adds the channel, the
`MIDICONFIG_SENDS` CC/NRPN mode, the `lastSentCC` dedupe and the DIN5/USB
transport, so the engine must not send MIDI itself.

PFM3 uses the same `midiParamFeedback(paramId, context, value, out)` hook as
other engines; there is no PFM3-only feedback variant. A new engine only needs
to implement the generic hook.

### Patch dump for a PC editor

`midiPatchParam(int timbre, int index, MidiParamMessage &out) const` enumerates
the whole patch as NRPN messages. `MidiDecoder` calls it when a PC editor sends
NRPN MSB=127 / LSB=127 (`SEND_PATCH_AS_NRPN`), starting at `index = 0` and
stopping at the first `false`:

```cpp
Timbre *t = synth->getTimbre(timbre);
int index = 0;
struct MidiParamMessage message;
while (t->midiPatchParam(timbre, index++, message)) {
    sendNrpn(message.nrpn, message.nrpnValue);
}
```

Implement it if the engine should be editable from a PC editor that requests
the whole patch. The enumerator may return as many entries as needed; the
decoder has no fixed patch size. Return the preset name and any extra state
(step sequencer, ...) as additional stable NRPN indexes, like PFM3 does. Keep
those indexes unchanged once published: they are the external protocol. If the
engine has no live NRPN protocol, leave the default (nothing is sent).

This is separate from `getStorageBlob()` / `loadStorageBlob()`, which handle
files and preset slots. `midiPatchParam()` is only for a live NRPN dump to an
editor.

## Editor

Add `EditorNewEngine` and implement the required `EditorEngine` methods
([interface](../firmware/src/app/ui/EditorEngine.h)):

- `getEngineType()` → `SYNTH_ENGINE_NEWENGINE` (generated by the `.def`)
- `getEngineName()` → display name
- `theme_` → engine UI colours (`EditorTheme`: page label, buttons). The
  parameters have the same colours in all the engines, and their bars use the colour of
  the buttons. The buttons have only one colour, `buttonColor`: choose a bright one,
  [setButtonColor()](../preen_lib/src/display/TftDisplay.cpp#L1199) makes the darker shades
  of the backgrounds, lines and dots from it. The header of the editor uses them too.
  `algoColor` is the colour of the operators, for an engine that draws an algorithm.
  `oscilloColors` (`OscilloColors`) gives the colours of the oscilloscope box, the same
  for all engines by default: `panel` for the inside of the box, 5% of `buttonColor` by
  default, `panelBorder` for its border with 4x4 round corners, then the picture, the envelope points and the live sound behind a picture, each
  a palette colour and a brightness in percent. `oscilloTraceColor` is the live sound when
  it is shown alone, filled down to the middle line.
- `getEngineMenu(page)` → menu for each engine page, or `nullptr`
- `init(parent, synthState, tft)` → must call `parent->insertEditor(this)`
- `drawEditorButton()`
- `readParamCell()` → what is shown for one encoder, see below
- `slowTick()`
- `encoderTurned()`
- `buttonPressed()`
- `refreshOscilloBG()`

Optional hooks:

- `drawAlgorithm()`, `printPageHeader()`, `preparePage()`. If the engine draws
  its algorithm diagram, put the command-stream tables in an
  `Editor<Engine>Algo` helper class (see `EditorPfm3Algo`, `EditorDx7Algo`) and
  call `tft_->drawAlgoTable(Editor<Engine>Algo::table(algo))`.
- `newEngineParamValue()` for engine-specific param feedback
- `getCommonPage(page)` to expose the shared Arp/Fx page as a main-menu
  button. Return `COMMON_PAGE_ARP_FX` for the page index that should host it
  (for example `1` for the second main button); `ScreenEditor` then uses the
  shared `EditorCommon` editor (`Arp`, `Fx1`, `Fx2`). Only add this if the
  engine also calls `voice->fxAfterBlock()` (see "Arp/Fx (shared)").
- `buttonLongPressed()`, `newTimbre()`

Pages are `EditorPageButton`/`EditorMenu` tables. Each button's `states[]`
points at an `EditorPageState`; its `slots[]` are `BUTTON_SIMPLE_PARAM(id)`,
`BUTTON_EMPTY()`, or `{EditorSlotKind::Action/Custom, ...}`. `EditorEngine`
resolves the current page through `currentPage()` / `slotForEncoder()`, and
`readParamCell()` and `encoderTurned()` call `slotForEncoder()` to know their
parameter.

`readParamCell(encoder, cell)` fills a `ParamCell`
([ParamCell.h](../firmware/src/app/ui/ParamCell.h)) and draws nothing:

- `setName()`: 9 characters at most. Without a name, nothing is drawn.
- `setText()`, `setInt()`, `setFloat()` or `setPercent()`: the value. Up to 7 characters
  it is in the large font, then in the small one, 9 at most.
- `setRange()` or `setChoice()`: the bar under the value.
- `setUnavailable()`, `setReadOnly()`, `setWrong()`: special cases.

`displayParamValue(encoder)` asks for the name, the value and the bar again.
`ScreenEditor` already does it for the parameter that has just changed, so
`newEngineParamValue()` only asks for the other ones that depend on it.

Derive from `EditorEngine` and define the page tables. An engine that reuses
the flat `Pfm3Preset` layout can derive from `EditorParamPage` and reuse its
common-page behavior.

`ScreenEditor` routing is automatic: `activeEditor()` uses
`getEngineMenu()` / `getCommonPage()`, and `editorForEngine()` uses
`getEngineType()`. The editor is discovered through the descriptor, so
`ScreenEditor.cpp` needs no edit.

### Editor that draws the whole screen

An editor can replace the standard layout with its own, under the header:

- Return true from [drawsWholeScreen()](../firmware/src/app/ui/EditorEngine.h#L280). It can depend on
  the page: return false on the page given to
  [getCommonPage()](../firmware/src/app/ui/EditorEngine.h#L154), which keeps the standard layout.
- [ScreenEditor](../firmware/src/app/ui/ScreenEditor.cpp) then sends every button to
  `buttonPressed()` and every encoder to `encoderTurned()`, also on the main page
  (`mainPage` is -1). After a button it calls
  [drawWholeScreen()](../firmware/src/app/ui/EditorEngine.h#L284).
- To open a common page only after some presses, change what `getCommonPage()`
  returns in `buttonPressed()`: it is read just after.
- Draw with [drawCanvas()](../firmware/src/app/ui/FirmwareTftDisplay.cpp#L56): it asks a
  [CanvasPainter](../firmware/src/app/ui/Canvas.h#L69) for some rows, 21 to 319 at most, with a
  [Canvas](../firmware/src/app/ui/Canvas.h#L31) (smooth curves, rings, discs, fills and text).
- `paintCanvas()` is called later, once for each zone asked. The CPU draws directly in the
  memory of the screen (`tftMemory`), so what is not drawn stays as it is. 128 rows or
  less are sent in one transfer, without tearing.
- Fill the background of the zone with a plain color first. The smooth edges read the
  pixels under them, and the CPU does not see in its cache those drawn by the DMA2D.
- Draw only what changes: a zone can be one knob or one box, with
  [setClip()](../firmware/src/app/ui/Canvas.h#L40). The rows are sent on the whole width, but the rest of
  them is not drawn again. In PreenWave,
  [mainLoopTask()](../firmware/src/app/engine/preenwave/EditorPreenWave.cpp#L541) compares what each zone shows.
- Animate from [mainLoopTask()](../firmware/src/app/ui/EditorEngine.h#L233), only when
  `getNumberOfPendingActions()` is 0.
- Return false from [wantsLiveOscillo()](../firmware/src/app/ui/EditorEngine.h#L288) while the
  canvas is shown, or the oscilloscope is drawn over it.

See [EditorPreenWave.cpp](../firmware/src/app/engine/preenwave/EditorPreenWave.cpp).

### A button held with an encoder

A button can do something else while it is held and an encoder is turned. It works the same
way on every page:

- Held for 200 ms ([BUTTON_HELD_MS](../preen_lib/include/Encoders.h#L33)): the page shows what the encoders do with it.
- An encoder turned before: it works and is shown at once.
- Released: the usual page comes back. After the 200 ms, this is not a click.

In an editor:

- [buttonHeld()](../firmware/src/app/ui/EditorEngine.h#L265): show it and return true, or return false if this button has
  nothing to show. False leaves the click as usual.
- [encoderTurnedWhileButtonPressed()](../firmware/src/app/ui/EditorEngine.h#L259): do the action, and show it.
- [buttonReleased()](../firmware/src/app/ui/EditorEngine.h#L270): hide it. It is also called after a short press, and
  the page can have changed since the button is down.

They are called from the main loop, by
[Encoders::processActions()](../preen_lib/src/input/Encoders.cpp#L272). A long press still comes after 0.7 s if no
encoder was turned. Example:
[EditorPreenWave::buttonHeld()](../firmware/src/app/engine/preenwave/EditorPreenWave.cpp#L729).

## Removing or disabling an engine

Delete its `X(...)` line. CMake no longer adds the folder, so the engine's
sources, vendored DSP, generated tables and build steps disappear from the
build; no `--gc-sections` reliance. Delete the folder or keep it dormant.

Keep these when removing an engine:

- **DX7**: `PRESET_DX7` (in `PersistenceMagic.h`), `DX7SysexFile` (in
  `src/app/storage/`) and `hexter` (in `engine/pfm3/`) stay, so DX7 banks still
  import as PFM3 patches.
- **909**: everything is inside `engine/drum909/`; deleting the line also
  removes the WAV generation and sample tables.
- **PFM3**: cannot be excluded; it is the preset and parameter base.

For a real exclusion check:

```sh
arm-none-eabi-nm build/firmware/preenfm3_firmware.elf | \
    grep -E 'Dx7SynthEngine|EditorDx7|Drum909Engine|EditorDrum909|drum909_'
arm-none-eabi-size -A build/firmware/preenfm3_firmware.elf
```

`nm` must print nothing for the removed engine, and `size -A` must show no
`x0x_*`, `sintab`, `exp2tab` or `standardTuning`.

## Minimal smoke test

- Select NewEngine in the mixer; the selector lists only built engines.
- Play notes, check voice allocation and note off.
- Open the editor, check every page and encoder.
- Switch PFM3 ↔ NewEngine on the same timbre.
- Save a preset, reload it, check the engine is restored.
- Check MIDI note/CC/matrix sources.
- If you implemented the MIDI hooks: verify a parameter CC/NRPN changes the
  engine and the matching feedback CC/NRPN is sent. If `midiPatchParam()` is
  implemented, request a patch dump with NRPN 16383 and reload it in the PC
  editor.
