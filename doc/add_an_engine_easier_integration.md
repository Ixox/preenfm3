# Adding a synth engine: one folder and one line

This document describes a central engine registry whose purpose is to make
engine integration small: an author creates a self-contained folder, implements
the engine and its editor, and adds **one line** to a central list. Everything
else — the enum, the factory, preset magic, editor registration, mixer names,
friend access and the build — is derived from that list.

An engine folder owns *all* of its code, including vendored DSP libraries, sample
assets and generators. Turning an engine off therefore removes its sources, its
vendored data and its build steps, not just its wrapper files.

## The one reference: `EngineList.def`

`firmware/src/app/engine/EngineList.def` is a plain list of `X(...)` lines:

```
X(PFM3,    pfm3,    Preenfm3Engine, 0, pfm3)
X(DX7,     dx7,     Dx7SynthEngine, 1, msfa)
X(BYOS,    byos,    ByosEngine,     2, byos)
X(DRUM909, drum909, Drum909Engine,  3, drum909)
```

The fields are:

- `ENUM` — suffix for `SYNTH_ENGINE_<ENUM>`.
- `prefix` — symbol prefix for the descriptor (`<prefix>EngineDescriptor`).
- `ClassName` — the `SynthEngine` subclass, used for `friend` declarations.
- `stableId` — the byte stored in `MixerInstrumentState::engine`. Choose one
  when the engine is created and never change it.
- `folder` — directory under `firmware/src/app/engine/`. CMake uses it to decide
  which subdirectories to add.

The file has no include guard on purpose: it is included several times with a
different `X` macro. Each `X(...)` line starts at column 0 so the CMake
`file(STRINGS)` filter can read it. Adding an engine is one line; removing it is
deleting that line.

No engine is mandatory. The **first** listed engine is the default: it is what
`SynthEngineFactory::defaultType()` returns, so a mixer slot that references an
engine this build does not contain falls back to it. Listing an engine does
nothing else to the framework: there is no per-engine compile-time conditional
anywhere outside the engine's own folder, so removing a line only removes that
folder from the build and its descriptor from the registry.

### `engine/common/`: what is not an engine

`firmware/src/app/engine/common/` is always compiled, whatever the list says.
It owns the engine-neutral parameter model:

- `CommonParam.h` — the 16-bit id helpers, the descriptor types (`ParamDesc`,
  `ParamUiDesc`, `ParamFullDescription`, `ParamBlock`, `ParamRef`) and the
  common blocks (Arp/Fx/preset name) addressed by `CommonParamId`.
- `CommonParamTable.cpp` — the common tables, `commonGetParam()`/
  `commonSetParam()`, the protocol ordinals and the shared NRPN table.
- `ParamTableMacros.h` — the `PARAM_*` descriptor macros used by both the
  common and the engine tables.

`Pfm3Param.h` keeps only `Pfm3Block`/`Pfm3Param` and includes `CommonParam.h`.
The preset/patch format side lives in `src/app/storage/`
(`Pfm3FlashFormat.cpp`, `Pfm3Presets.cpp`) because the mixer and patch banks
write PFM3-shaped slots regardless of which engines are built.

A source-tree `.def` is used rather than a generated header because the host
tests are configured separately and include `Common.h` through
`Pfm3StorageBlob.cpp` → `Pfm3Preset.h` → `Pfm3Params.h`. Both builds see the same
source tree file, so no generated include directory has to be passed around.

### What is not in this list

The editor is deliberately absent. `EngineList.def` only carries what must be
known before the descriptor exists: the enum value, the factory `extern`, the
`friend` class names and the CMake folder. The editor is runtime metadata and
lives in the engine's `EngineDescriptor` (`editor()`), so `ScreenEditor` can
register it by walking the descriptor table, and an engine can omit its editor by
setting that slot to `nullptr`. Listing the editor class here would add a naming
convention and an "optional" marker without removing any lookup: the factory
already pulls the descriptor from the engine folder.

## The central registry: `EngineDescriptor`

`firmware/src/app/engine/EngineDescriptor.h` defines the metadata the rest of
the firmware consumes:

```cpp
struct EngineDescriptor {
    SynthEngineType type;              // stableId
    const char* displayName;           // TFT big font, keep <= 4 chars
    const PresetMagicInfo* magics;     // PRESET_* entries owned by this engine
    uint8_t magicCount;
    uint8_t sharedVoicePool;           // 0 when the engine has no shared pool
    uint8_t maxInstances;              // 0 = no limit, 1 = unique runtime
    SynthEngine* (*engineFor)(int timbre);
    void (*initDsp)();                 // nullptr when the engine has none
    void (*mainLoop)();                // once per main loop pass, engine-wide
    EditorEngine* (*editor)();         // nullptr when the engine has no editor
};
```

`mainLoop` is the engine-wide counterpart of `SynthEngine::mainLoopTask()`:
[`SynthEngineFactory::mainLoop()`](../firmware/src/app/synth/SynthEngineFactory.cpp)
calls every non-null slot once per `preenfm3Loop()` pass, whatever the timbres
have selected. `mainLoopTask()` stays per timbre. PreenSamp is the only engine
using the global hook today (sample streaming plus the USB recorder).

The header forward-declares `SynthEngine` and `EditorEngine` and includes
`Common.h` and `PersistenceMagic.h`. There is no per-engine UI/storage/console
hook struct: the console parameter interface lives on `SynthEngine` itself
(`consoleParamCount()`, `consoleParamDesc()`, …), with inert defaults, so an
engine that implements none works unchanged and exposes only the shared
Arp/Fx/name parameters. See
[console_engine_independent.md](console_engine_independent.md).

## What an engine folder owns

An engine directory contains:

1. The engine class, deriving from
   [SynthEngine](../firmware/src/app/synth/SynthEngine.h).
2. Optionally an editor class deriving from `EditorEngine`. An engine without an
   editor leaves the descriptor's `editor` slot `nullptr`.
3. A registration file defining `<prefix>EngineDescriptor`.
4. Its own `CMakeLists.txt`.
5. Any vendored code and assets it needs.

`firmware/src/app/engine/byos/` is the reference template. Its registration file
would look like this (statics stay in the engine's translation unit):

```cpp
// firmware/src/app/engine/byos/ByosRegistration.cpp
#include "ByosEngine.h"
#include "EditorByos.h"
#include "EngineDescriptor.h"

static SynthEngine* byosEngineFor(int timbre) {
    static ByosEngine engines[NUMBER_OF_TIMBRES];
    return &engines[timbre];
}

static EditorEngine* byosEditor() {
    return &editorByosInstance;   // moved here from ScreenEditor.cpp
}

static const PresetMagicInfo byosMagics[] = {
    {BYOS_PRESET_MAGIC, SYNTH_ENGINE_BYOS},
};

extern const EngineDescriptor byosEngineDescriptor = {
    SYNTH_ENGINE_BYOS, "BYOS",
    byosMagics, 1,
    byosEngineFor, nullptr, byosEditor,
    nullptr, nullptr, nullptr
};
```

The descriptor must be `extern const`: a namespace-scope `const` object has
internal linkage in C++, so without `extern` the factory's own `extern`
declaration would not resolve.

Rules:

- Engine objects are function-local statics in the engine file, never in
  `SynthEngineFactory`. This avoids global constructor order issues.
- There is no init hook: [SynthEngine::init()](../firmware/src/app/synth/SynthEngine.h#L58)
  is virtual, and the factory calls `engineFor(t)->init(t, synthState)`.
- `initDsp` is `nullptr` unless the engine has global DSP tables. Only DX7 has
  one today (`Dx7SynthEngine::initGlobal()`).
- `displayName` feeds the mixer selector and must fit the TFT big font.
- Each engine defines its magic constant(s) next to its descriptor; `ByosEngine.h`
  and `Drum909Engine.h` own their 4CC so the engine and the descriptor share it.
- The BYOS `README.md` lists what currently has to be changed outside the
  folder; that table is what the registry removes.

### The engine's `CMakeLists.txt`

Each engine declares its own build. A local recursive glob keeps the list
current; third-party and generated inputs stay explicit:

```cmake
# firmware/src/app/engine/drum909/CMakeLists.txt
find_package(Python3 COMPONENTS Interpreter REQUIRED)

set(DRUM909_DIR     ${CMAKE_CURRENT_SOURCE_DIR}/9W9)
set(DRUM909_GEN_DIR ${CMAKE_CURRENT_BINARY_DIR}/generated/drum909)
# ... add_custom_command / add_custom_target( drum909_generated ) ...

file(GLOB_RECURSE ENGINE_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/*.c
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)

target_sources(preenfm3_firmware PRIVATE ${ENGINE_SOURCES})
target_include_directories(preenfm3_firmware PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${DRUM909_DIR}
    ${DRUM909_GEN_DIR})
add_dependencies(preenfm3_firmware drum909_generated)
```

`*.cc` must be in the glob: the MSFA sources use that extension. The glob is
recursive, so vendored subdirectories are picked up automatically.

### Vendored code lives inside the engine

The engine-specific third-party code moves into the engine that uses it:

```
firmware/src/app/engine/pfm3/hexter/    (DX7 sysex -> PFM3 conversion)
firmware/src/app/engine/msfa/msfa/      (MSFA/Dexed DSP, LICENSE, README.md)
firmware/src/app/engine/drum909/9W9/    (9W9 DSP, assets/909/, tools/)
```

These directories keep their upstream headers and licences. `third_party/NOTICE`
records the licence terms and `third_party/README.md` points to the new
locations. `third_party/` itself keeps only generic infrastructure (HAL, CMSIS,
TinyUSB, FatFs, SD, ILI9341, fonts, mutable, doctest).

## What CMake derives from the list

[firmware/CMakeLists.txt](../firmware/CMakeLists.txt) no longer globs the engine
directory. It:

1. Globs `src/app` and excludes `/src/app/engine/`.
2. Reads `EngineList.def` with `file(STRINGS)` and extracts the folder field.
3. Creates `preenfm3_firmware`.
4. Calls `add_subdirectory()` for each listed engine, and only those, plus
   `engine/common/` which is always built.

```cmake
set(ENGINE_DEF ${FIRMWARE_DIR}/src/app/engine/EngineList.def)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${ENGINE_DEF})

file(STRINGS ${ENGINE_DEF} ENGINE_LINES REGEX "^X\\(")
set(ENGINE_FOLDERS "")
foreach(line IN LISTS ENGINE_LINES)
    string(REGEX REPLACE "^[^(]*\\(([^)]*)\\).*$" "\\1" fields "${line}")
    string(REPLACE "," ";" fields "${fields}")
    list(GET fields 4 folder)
    string(STRIP "${folder}" folder)
    list(APPEND ENGINE_FOLDERS "${folder}")
endforeach()

# ... add_executable(preenfm3_firmware ...) ...

foreach(folder IN LISTS ENGINE_FOLDERS)
    add_subdirectory("${FIRMWARE_DIR}/src/app/engine/${folder}")
endforeach()

# Engine-neutral parameter model: always built.
add_subdirectory("${FIRMWARE_DIR}/src/app/engine/common")
```

Consequences:

- The `hexter`, `msfa` and `drum909` targets are removed from
  [third_party/CMakeLists.txt](../third_party/CMakeLists.txt).
- `hexter`, `msfa` and `drum909` are removed from the firmware link list; each
  engine adds the include dirs and build steps it needs from its own
  `CMakeLists.txt` (PFM3 includes `hexter/`; DX7 includes `msfa/`; 909 includes
  `9W9/` and generates its samples).
- The 9W9 WAV generation moves from `firmware/CMakeLists.txt` into
  `engine/drum909/CMakeLists.txt`, so `Python3` is only required when 909 is
  enabled.
- A disabled engine is never added: none of its sources compile, none of its
  vendored data links, and no generation runs. No `--gc-sections` reliance.

## What C++ derives from the list

### Engine type enum

[Common.h:303](../firmware/src/app/synth/Common.h#L303) currently hardcodes the
enum. It becomes:

```cpp
enum SynthEngineType : uint8_t {
#define X(ENUM, prefix, ClassName, id, folder) SYNTH_ENGINE_##ENUM = id,
#include "engine/EngineList.def"
#undef X
    SYNTH_ENGINE_INVALID = 0xFF
};
```

`SYNTH_ENGINE_COUNT` is removed. Code that used it as a sentinel uses
`SYNTH_ENGINE_INVALID`, and code that used it as a range iterates the registry.

### Factory

The hand-written arrays, `switch` statements and header includes in
[SynthEngineFactory.h:15-18](../firmware/src/app/synth/SynthEngineFactory.h#L15-L18),
[SynthEngineFactory.h:40-43](../firmware/src/app/synth/SynthEngineFactory.h#L40-L43),
[SynthEngineFactory.cpp:14-17](../firmware/src/app/synth/SynthEngineFactory.cpp#L14-L17),
[SynthEngineFactory.cpp:51-56](../firmware/src/app/synth/SynthEngineFactory.cpp#L51-L56),
[SynthEngineFactory.cpp:59-70](../firmware/src/app/synth/SynthEngineFactory.cpp#L59-L70)
and [SynthEngineFactory.cpp:36-49](../firmware/src/app/synth/SynthEngineFactory.cpp#L36-L49)
are replaced by declarations and a table generated from the `.def`. These changes
are made once when the registry is introduced; a new engine does not touch the
factory.

```cpp
#define X(ENUM, prefix, ClassName, id, folder) \
    extern const EngineDescriptor prefix##EngineDescriptor;
#include "engine/EngineList.def"
#undef X

static const EngineDescriptor* const descriptors[] = {
#define X(ENUM, prefix, ClassName, id, folder) &prefix##EngineDescriptor,
#include "engine/EngineList.def"
#undef X
};
```

The factory API keeps the names callers already use — `get`, `getPfm3`,
`getEngineDisplayName`, `engineTypeForStorageMagic`, `getForStorageMagic`,
`init`, `initDsp` — and adds `count()`, `at(i)`, `isEnabled(type)` and
`indexOf(type)`. `getPfm3` remains a special case implemented in the `.cpp`
because PFM3 is mandatory; the factory header still includes
`engine/pfm3/Preenfm3Engine.h` for that one type.

### Preset magic

The hardcoded table in
[PersistenceMagic.h:39-66](../firmware/src/app/synth/PersistenceMagic.h#L39-L66)
is replaced by an iteration over `descriptors[i]->magics`. The `PresetMagicInfo`
type and `presetMagicInfo()` stay in `PersistenceMagic.h`. PFM3 keeps its
`PRESET_VERSION1`/`PRESET_VERSION2` entries there, DX7 keeps `PRESET_DX7` there
for the import fallback, and BYOS/909 define their 4CC in their engine header.
A magic belonging to a disabled engine returns `nullptr`, which the existing
callers already handle.

### Editors

Because the editor is a descriptor field, `EngineList.def` does not mention it;
this loop is the only registration point.

[ScreenEditor.cpp:34-38](../firmware/src/app/ui/ScreenEditor.cpp#L34-L38)
currently holds one static editor per engine, and
[:55-60](../firmware/src/app/ui/ScreenEditor.cpp#L55-L60) initializes all of
them. Each singleton moves into its engine registration file (for example
`ByosRegistration.cpp`); `ScreenEditor::init()` then loops the registry and
calls the existing
[insertEditor()](../firmware/src/app/ui/ScreenEditor.cpp#L63):

```cpp
for (int i = 0; i < SynthEngineFactory::count(); ++i) {
    const EngineDescriptor* d = SynthEngineFactory::at(i);
    EditorEngine* editor = d->editor != nullptr ? d->editor() : nullptr;
    if (editor != nullptr) {
        editor->init(this, synthState, tft);
        insertEditor(editor);
    }
}
```

`EditorCommon` stays in `ScreenEditor.cpp`; it is shared, not an engine.

### Mixer selector

The `engineDisplay[]` array and the enum range at
[ScreenMixer.cpp:62-64](../firmware/src/app/ui/ScreenMixer.cpp#L62-L64) and
[ScreenMixer.cpp:125-126](../firmware/src/app/ui/ScreenMixer.cpp#L125-L126)
are replaced by the registry:

- names come from `at(i)->displayName`;
- the selector index maps to `at(i)->type`;
- [ScreenMixer.cpp:317](../firmware/src/app/ui/ScreenMixer.cpp#L317) no longer
  points `valueP` directly at `instrumentState_[].engine`; the encoder index is
  translated to the stable id, and back with `indexOf(type)`.

`MixerState` keeps storing the raw engine byte, so the on-disk format does not
change. The range check at
[MixerState.cpp:593](../firmware/src/app/synth/MixerState.cpp#L593) becomes
`SynthEngineFactory::isEnabled((SynthEngineType)engine)`, and an unknown or
disabled stored id is displayed and treated as PFM3.

### Friend access

Engines call private `Timbre`/`Voice` members (voice allocation, per-voice
state), so the friend lists at
[Timbre.h:38-41](../firmware/src/app/synth/Timbre.h#L38-L41) and
[Voice.h:27-30](../firmware/src/app/synth/Voice.h#L27-L30) are generated from
the same list:

```cpp
class Timbre {
#define X(ENUM, prefix, ClassName, id, folder) friend class ClassName;
#include "engine/EngineList.def"
#undef X
    ...
};
```

A new engine therefore gets friend access without touching `Timbre.h` or
`Voice.h`; those two files include `EngineList.def` once, as framework code.

## Adding an engine, step by step

1. Copy `firmware/src/app/engine/byos/` to
   `firmware/src/app/engine/mysynth/` and rename the classes.
2. Give the new folder a `CMakeLists.txt` (the BYOS one is a one-line glob).
   Put any vendored code in a subdirectory such as `mysynth/vendor/` and add its
   include dir and link/generation steps there.
3. Implement the required `SynthEngine` methods and the `EditorEngine` pages,
   and define `mysynthEngineDescriptor`.
4. Add one line to `EngineList.def`:
   `X(MYSYNTH, mysynth, MySynthEngine, 4, mysynth)`.
5. Build. Verify in the Mixer that the engine appears, the editor opens, a preset
   saves and loads, and the console can read the engine.

Once the registry exists, no changes to `Common.h`, `PersistenceMagic.h`,
`SynthEngineFactory`, `ScreenEditor.cpp`, `ScreenMixer.cpp`, `Timbre.h` or
`Voice.h` are required to add an engine.

## Special cases

### PFM3

PFM3 remains the preset and parameter base: `Pfm3Preset` is the on-flash layout
([PreenFMFileType.h:80](../firmware/src/app/storage/PreenFMFileType.h#L80)), the
flat parameter table, `EditorParamPage` and the console `dump`/`param` commands
all address it. It is listed like any engine but is always present, and
`SynthEngineFactory::getPfm3()` stays available. Its engine folder also owns
`hexter/`, because the DX7→PFM3 conversion belongs to PFM3.

### DX7 and the hexter fallback

The DX7 audio engine and editor live in `engine/msfa/`, together with the
vendored `msfa/` DSP (including its `LICENSE` and `README.md`). The DX7 bank
import machinery is separate and stays in the base firmware: `DX7SysexFile`
([DX7SysexFile.cpp:36](../firmware/src/app/storage/DX7SysexFile.cpp#L36)) reads
the bank, and the `hexter` converter now lives in `engine/pfm3/hexter/`.

The conversion already exists:

- [Timbre::loadDx7Patch()](../firmware/src/app/synth/Timbre.cpp#L423-L437)
  resets the shared arp/FX parameters, calls the selected engine's
  `loadDx7Patch()`, then always calls
  `SynthEngineFactory::getPfm3(...)->loadHexterPatch()`.
- [Preenfm3Engine::loadHexterPatch()](../firmware/src/app/engine/pfm3/Preenfm3Engine.cpp#L4776-L4779)
  runs hexter into the PFM3 preset and reloads it.

So when DX7 is absent, [SynthState::loadDx7Patch()](../firmware/src/app/synth/SynthState.cpp#L285-L299)
only has to select PFM3 instead of DX7. It can do that without a compile-time
guard:

```cpp
uint8_t* packed = storage_->getDX7SysexFile()->dx7LoadPatch(bank, patchNumber);
if (packed != nullptr) {
    SynthEngineType type = SynthEngineFactory::engineTypeForStorageMagic(PRESET_DX7);
    if (type == SYNTH_ENGINE_INVALID) {
        type = SYNTH_ENGINE_PFM3;
    }
    mixerState_.instrumentState_[timbre].engine = (uint8_t)type;
    timbres_[timbre].setEngine(type);
    timbres_[timbre].loadDx7Patch(packed);
}
```

`engineTypeForStorageMagic(PRESET_DX7)` returns the DX7 engine when it is
compiled and `SYNTH_ENGINE_INVALID` when it is not. The `loadHexterPatch` call
in `Timbre::loadDx7Patch` then fills the PFM3 parameters either way. A DX7 bank
can therefore still be browsed and imported, and a DX7 patch becomes a PFM3
patch when the DX7 engine is absent — not a silent reset.

DX7-specific menus and console lines are the case for the optional descriptor
hooks (`ui`, `storage`, `console`). The minimal path, matching the current tree,
is to keep the bank-load menu and the two `G` diagnostics in the core and treat
DX7 as the one documented exception. Moving them into `engine/msfa/` behind the
hooks is optional; either way the engine registry itself stays generic.

### Engine-specific UI and storage

An engine that needs its own menu, sysex file or console fields fills the
optional hook slots in its descriptor. The core screens iterate the registry and
call those hooks; they do not know the engine by name. An engine with no extra UI
leaves the slots `nullptr` and needs no core edit.

## Appendix A: removing or excluding an engine

Deleting the `X(...)` line is the whole operation: CMake no longer adds the
folder, so the engine's sources, vendored code, generated data and dependencies
disappear from the build. There is no second list and no `--gc-sections`
reliance.

You can delete the folder, or leave it in the tree as dormant code; either way it
is not compiled or linked.

Keep these when removing an engine:

- **DX7**: `DX7SysexFile` (in `src/app/storage/`) and `PRESET_DX7` (in
  `PersistenceMagic.h`) stay, so DX7 banks still import as PFM3. `hexter` stays
  with PFM3.
- **909**: nothing outside `engine/drum909/` is needed, so deleting the line
  removes the WAV generation and the sample tables with it.
- **PFM3**: cannot be excluded; it is the preset and parameter base.

Verification for an excluded engine:

```sh
arm-none-eabi-nm build/firmware/preenfm3_firmware.elf | \
    grep -E 'Dx7SynthEngine|EditorDx7|Drum909Engine|EditorDrum909|drum909_'
arm-none-eabi-size -A build/firmware/preenfm3_firmware.elf
```

`nm` must print nothing for the removed engine. `size -A` (or the map file) must
show no `x0x_*`, `sintab`, `exp2tab` or `standardTuning` when DX7/909 are
excluded, and `RAM_D1`/ITCM must drop accordingly. The host tests under
[tests/](../tests/CMakeLists.txt) are unaffected and must still pass.

## Non-goals

- Changing the on-disk preset or mixer format. The engine byte keeps its stable
  id.
- Excluding PFM3, which is the preset and parameter base.
- Per-engine voice pools; the 16 global voices stay shared.
- Keeping vendored engine code under `third_party/`; it now lives in the engine
  folders, with `third_party/NOTICE` and `third_party/README.md` pointing to it.
