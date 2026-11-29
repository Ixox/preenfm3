# preenfm3 USB console plus

Design plan for the extended console protocol: multi-target dumps, pushing
user tables, and persisting them to SD.

Status: design proposal. The current protocol is documented in
[preenfm3_usb_console.md](preenfm3_usb_console.md).

## Goals

- Keep the engine-parameter records and the `param set`/`param get` addressing
  (shortcuts `s`/`g`); extend the `dump 1..6` dump with the arp section.
- Let `dump` dump more than engine parameters:
  timbre names, mixer, global settings, user oscillators and user envelopes.
- Add a push command (`push`) for the user oscillators and envelopes
  (`21..34`).
- Add a write command (`write`) that persists the user oscillator and envelope
  tables to SD.
- Keep `ps`/`shot` (raw) and `pc` (compressed); remove the `p`/`c` one-letter
  shortcuts.
- Remove `param dump`.

## Command summary

| Command | Shortcut | Meaning |
|---|---|---|
| `help` | - | help |
| `status` | - | firmware, mode, timbre, preset, USB audio |
| `stats` | - | audio CPU, voices, TFT errors |
| `dump <target>` | - | dump, target required |
| `param set [timbre] <ord> <step>` | `s` | set one engine parameter |
| `param get [timbre] <ord>` | `g` | get one engine parameter |
| `push <target> <bytes>` | - | push a user table (21..34) |
| `write <target>` | - | write one user oscillator/envelope table to SD |
| `ps` / `shot` | - | pull raw screenshot |
| `pc` | - | pull compressed screenshot |

`param set`/`param get` are the canonical forms; `s`/`g` are shortcuts. The old
`param set <name|id> <float>` form is removed. `param dump` is removed and
answers `ERR param dump removed, use dump`.

The arp user patterns are no longer addressed by their own target numbers.
They are part of the per-timbre preset dump (`dump <timbre>`) only; they cannot
be pushed or written from the console.

## Target map

| Target | Content | Timbre scope | Access |
|---|---|---|---|
| `1..6` | PFM3 engine parameters + 4 arp user patterns | that timbre | `dump`, `param set`, `param get` |
| `7..9` | reserved | - | `ERR reserved` |
| `10` | 6 timbres: preset name + engine name | all 6 | `dump` |
| `11` | mixer values | global mixer | `dump` |
| `12` | global values (MIDI config and globals) | global | `dump` |
| `21..26` | user oscillator shape 1..6 | global | `dump`, `push`, `write` |
| `31..34` | user envelope shape 1..4 | global | `dump`, `push`, `write` |

`dump` requires a target. A missing target or an unknown target is rejected with
`ERR dump target`; there is no implicit "current timbre" target.

The arp user patterns live in the per-timbre shared parameters, not in a
global table ([TimbreSharedParams](../firmware/src/app/synth/TimbreParams.h#L29),
[Pfm3Params.h](../firmware/src/app/engine/pfm3/Pfm3Params.h#L73)). They are
included in the `dump <timbre>` preset dump for that timbre. The user oscillators
and envelopes are global arrays
([UserWaveform.cpp](../firmware/src/app/storage/UserWaveform.cpp#L24),
[UserEnvCurve.cpp](../firmware/src/app/storage/UserEnvCurve.cpp#L23)).

## Dump command

`dump` requires a target. A missing or unknown target returns
`ERR dump target`.

### Header convention

- Engine/preset parameters (`1..6`) use the extended header:
  `D <timbre> <paramCount> preset\n`, then `paramCount` 3-byte records, then
  the arp section, then `OK\n`.
- New targets use a kind token:
  `D <target> <count> <kind>\n`, then the body, then `OK\n`.

Kinds:

| Kind | Targets | `count` | Body |
|---|---|---|---|
| `preset` | 1..6 | engine param count (245) | param records + arp section |
| `text` | 10, 11, 12 | number of text lines | `count` lines |
| `wave` | 21..26 | sample count (32..1024) | 4 name bytes + `count * f32le` |
| `env` | 31..34 | 64 | 4 name bytes + `64 * f32le` |

All multi-byte values are little-endian. `f32le` is an IEEE-754 single stored
little-endian, matching the STM32.

The `preset` kind is a small compatibility break: clients that expect the old
`D <timbre> <count>` header must accept the extra `preset` token. The firmware
console version is bumped to 4 so hosts can detect the new format.

#### Arp section in the preset dump

After the `paramCount * 3` engine records, the preset dump appends:

```text
A <arpCount>\n
<arp record x arpCount>
```

- `arpCount = 4`.
- Each arp record is the 16-byte record described in
  [Arp record layout](#arp-record-layout-preset-dump).
- The shared seed/swing/groove/humanize values are repeated in all four
  records.
- The arp section belongs to the `dump <timbre>` timbre and requires that timbre
  to be PFM3.

### `dump 10`: timbre names

Header: `D 10 6 text\n`.

Six lines:

```text
T <timbre:1..6> <engine> <preset name>
```

- `<engine>` is
  [getEngineDisplayName()](../firmware/src/app/synth/SynthEngineFactory.cpp#L36):
  `PFM3`, `DX7`, `BYOS` or `909`.
- `<preset name>` is
  [getTimbreName()](../firmware/src/app/synth/SynthState.cpp#L493), trimmed of
  trailing spaces. It may contain spaces; the host takes everything after the
  second space as the name.
- The engine enum is
  `synthState.mixerState_.instrumentState_[t].engine`.

### `dump 11`: mixer values

Header: `D 11 <count> text\n`.

Lines: `M <key> <value>`.

Global mixer fields from [MixerState.h](../firmware/src/app/synth/MixerState.h#L61):

| Key | Type |
|---|---|
| `mix.name` | string |
| `mix.currentChannel` | int |
| `mix.globalChannel` | int |
| `mix.midiThru` | int |
| `mix.tuning` | float |
| `mix.levelMeterWhere` | int |
| `mix.reverbPreset` | int |
| `mix.reverbOutput` | int |
| `mix.reverbLevel` | float |
| `mix.userCC1`..`mix.userCC4` | int |
| `mix.mpeInst1` | int |

Reverb parameters: `mix.fx.<name>`, one per
[MASTERFXPARAMS](../firmware/src/app/synth/FxBus.h#L39), value `float` from
`mixerState_.fxBus_.masterfxConfig_[k]`.

Per instrument, for `N = 1..6`:

| Key | Type |
|---|---|
| `mix.inst<N>.out` | int |
| `mix.inst<N>.compressorType` | int |
| `mix.inst<N>.midiChannel` | int |
| `mix.inst<N>.firstNote` | int |
| `mix.inst<N>.lastNote` | int |
| `mix.inst<N>.shiftNote` | int |
| `mix.inst<N>.numberOfVoices` | int |
| `mix.inst<N>.scalaEnable` | int |
| `mix.inst<N>.scalaMapping` | int |
| `mix.inst<N>.scaleScaleNumber` | int |
| `mix.inst<N>.scalaScaleFileName` | string |
| `mix.inst<N>.volume` | float |
| `mix.inst<N>.pan` | int |
| `mix.inst<N>.send` | float |
| `mix.inst<N>.engine` | int (engine enum) |

### `dump 12`: global values

Header: `D 12 <count> text\n`.

Lines: `G <key> <value>`.

- One line per `fullState_.midiConfigValue[k]`, using
  `midiConfig[k].nameInFile` from [Menu.cpp](../firmware/src/app/ui/Menu.cpp#L362)
  (`usbmidi`, `usbaudio`, `midireceives`, ...).
- Extra globals: `preenFMBankNumber`, `preenFMPresetNumber`,
  `preenFMMixerNumber`, `preenFMMixerPresetNumber`, `preenFMSeqBankNumber`,
  `preenFMSeqSequencerNumber`, `dx7BankNumber`, `dx7PresetNumber`,
  `mixerCurrentEdit`, `menuCurrentEdit`, `synthMode`, `currentTimbre`.
- The count is computed at runtime and carried in the header.

### `dump 21..26`: user oscillator shapes

Target `21 + i`, `i = 0..5`.

```text
D <target> <sampleCount> wave\n
<name[4]><sample[0] f32le>...<sample[sampleCount-1] f32le>
OK\n
```

- `sampleCount = waveTables[i + 8].max + 1` (32..1024).
- `name` is the 4 bytes of `userWaveFormNames_[i]`.
- The dump is streamed in 512-byte Writer batches, like the engine dump; it is
  not copied into a second buffer.

### `dump 31..34`: user envelope shapes

Target `31 + i`, `i = 0..3`.

```text
D <target> 64 env\n
<name[4]><64 f32le>
OK\n
```

- Values are in `[0, 1]`.
- `name` is the 4 bytes of `userEnvCurveNames_[i]`.

### Arp record layout (preset dump)

The preset dump appends one record per user arp pattern, `i = 0..3`.

Record layout:

| Offset | Size | Field |
|---|---|---|
| 0 | 2 | `mask` u16 LE |
| 2 | 2 | `accent` u16 LE |
| 4 | 6 | `stepModes` (16 steps x 3 bits, LSB-first) |
| 10 | 1 | `length` (1..16) |
| 11 | 1 | `seed` (0..15) |
| 12 | 1 | `swing` (0..50) |
| 13 | 1 | `groove` (0..9) |
| 14 | 1 | `humanize` (0..100) |
| 15 | 1 | reserved (0) |

- `mask`/`accent` come from
  `sharedParams().engineArpUserPatterns.patterns[i]`
  ([Pfm3Params.h](../firmware/src/app/engine/pfm3/Pfm3Params.h#L53)).
- `stepModes` uses the same 3-bit packing as
  [arpAdvancedGetStepMode()](../firmware/src/app/engine/pfm3/Pfm3Params.h#L104),
  for the selected pattern only (6 bytes).
- `length`, `seed`, `swing`, `groove`, `humanize` come from
  `sharedParams().arpAdvanced` ([Pfm3Params.h](../firmware/src/app/engine/pfm3/Pfm3Params.h#L80)).
  They are shared by all 4 patterns; every record carries the same values.
- The arp advanced fields are already persisted in the preset
  ([Pfm3Preset.h](../firmware/src/app/engine/pfm3/Pfm3Preset.h#L41),
  [Pfm3PresetIO.cpp](../firmware/src/app/engine/pfm3/Pfm3PresetIO.cpp#L75)).

## Push command

### Handshake

```text
> push <target> <bytes>\n
< P <target> <bytes> <kind>\n
> <bytes raw bytes>
< OK\n
```

- `<kind>` is the payload format implied by the target: `wave` for `21..26`,
  `env` for `31..34`. It repeats the format so the host can validate the
  response before sending the body. This is the same `kind` token used by the
  dump header table (`wave`, `env`).
- Accepted targets: `21..26`, `31..34`.
  Other targets: `ERR push target`.
- `bytes`:
  - `21..26`: `4 + n * 4`, with `n = sampleCount` in `32..1024`.
  - `31..34`: `260` (`4 + 64 * 4`).
  Invalid size: `ERR push size`.
- The device must not parse the payload as lines: it may contain `\n`, `\r` and
  `0x00`. It enters a binary push state after queueing the `P` line.
- Timeout: if no payload byte arrives for 2 seconds, abort with
  `ERR push timeout` and return to the line parser.
- A disconnect aborts the push.
- `push` never writes to SD; use `write` afterwards.

Examples:

```text
> push 21 4100
< P 21 4100 wave
> <4100 raw bytes>
< OK
```

```text
> push 31 260
< P 31 260 env
> <260 raw bytes>
< OK
```

The push is deliberately separate from `param set`: `param set` addresses PFM3
parameter ordinals, while `push` carries raw user tables.

### Payload

The **payload** is the raw binary body the host sends to the device after the
device answers the `push` command with `P ...` and before the device replies
with `OK`. The `push ...` command itself is an ASCII line; the payload is not a
line,
has no terminator, and may contain `\n`, `\r` and `0x00`. Its length is the
`<bytes>` value from the handshake.

Notation:

- `<name[4]>` is exactly 4 bytes of ASCII. It is the short user-shape name, the
  same 4-character label stored in `userWaveFormNames_[i]` /
  `userEnvCurveNames_[i]` (the firmware appends a NUL internally). Pad shorter
  names with spaces; do not send a NUL.
- `f32le` is a 4-byte IEEE-754 single-precision float, little-endian
  (least-significant byte first). It is the same representation the STM32 uses
  and the same one used by the existing `usr*.bin` files.

#### Oscillator payload (`push 21..26`)

| Offset | Size | Content |
|---|---|---|
| 0 | 4 | `<name[4]>` |
| 4 | `n * 4` | `n` samples, each `f32le` |

Total: `4 + n * 4` bytes, matching `<bytes>`.

Example with `n = 4`, name `TEST`, samples `0.0, 0.5, -0.5, 1.0`
(`bytes = 20`):

```text
> push 21 20
< P 21 20 wave
> 54 45 53 54 00 00 00 00 00 00 00 3F 00 00 00 BF 00 00 80 3F
< OK
```

The bytes after `TEST` are the four `f32le` values: `0.0`, `0.5`, `-0.5`,
`1.0`.

#### Envelope payload (`push 31..34`)

| Offset | Size | Content |
|---|---|---|
| 0 | 4 | `<name[4]>` |
| 4 | 256 | 64 samples, each `f32le` |

Total: 260 bytes, matching `<bytes>`.

Example with name `ENV1`:

```text
> push 31 260
< P 31 260 env
> 45 4E 56 31 <256 bytes: 64 f32le values>
< OK
```

#### Arp

Arp patterns are not pushable in this version. They travel with the preset
dump (`dump <timbre>`) and are persisted only by saving the preset.

### Validation and finalize

- Name: 4 bytes, stored as-is; the firmware forces the 5th byte to `0`.
  Non-printable bytes are allowed but will display oddly in the UI.
- Waveform samples: reject `NaN`/`Inf` (write `0.0f`); clamp finite values to
  `[-1, 1]`. Do not normalize implicitly; the host owns the shape. (The existing
  TXT loader normalizes, but a binary push should be predictable.)
- Envelope samples: reject `NaN`/`Inf` (write `0.0f`); clamp finite values to
  `[0, 1]`.

Finalize after the payload is complete:

- Waveform: update the name and
  `waveTables[i + 8].max` / `precomputedValue` as
  [loadUserWaveformFromBin()](../firmware/src/app/storage/UserWaveform.cpp#L168)
  does, then refresh `oscShapeNames[8 + i]`. The samples were written in place
  during the push.
- Envelope: update the name and refresh `envCurveNames[3 + i]`. The samples were
  written in place during the push.

### Atomicity and audio safety

The audio ISR reads `userWaveform` and `userEnvCurves`. A push runs in the main
loop and writes directly into those live arrays. This is deliberate: the
console is a sound-design tool, not a live-performance path, so a brief artifact
during a push is acceptable.

The hard requirements are memory safety and keeping `NaN`/`Inf` out of the DSP:

- Validate the target and the byte count before entering the push state. Derive
  `n` only from `<bytes>`; for waveforms require `32 <= n <= 1024`. Never write
  past `userWaveform[i][1023]` or `userEnvCurves[i][63]`.
- Assemble each 4-byte `f32le` in a small `pushFloatBytes[4]` buffer and store
  it into the array as one 32-bit float. The ISR then never observes a
  half-assembled float.
- Sanitize every sample while writing: non-finite -> `0.0f`; finite values are
  clamped to `[-1, 1]` (wave) or `[0, 1]` (envelope).
- Update `waveTables[i + 8].max` / `precomputedValue` and the 4-byte name only
  after the payload is complete, inside a short critical section. The DSP uses
  the old length/name for the whole transfer.
- A timeout or disconnect leaves the array partially updated. This is accepted:
  it may sound wrong until the next push or preset load, but it cannot corrupt
  memory. There is no separate 4 KB scratch buffer and no extra RAM cost.

## Write command

### Syntax

```text
w <target>\n write one table (21..26, 31..34)
```

Response: `OK\n` on success, `ERR sd\n` on a write failure,
`ERR target\n` for a missing or unsupported target.

`write` blocks the console task while FatFs writes. The audio ISR keeps running;
the UI may freeze for a few tens of milliseconds.

### Files

- `write 21..26`: `0:/pfm3/waveform/usr<N>.bin`, existing format:
  `name[4]`, `numberOfSample` (int32 LE), samples (float32 LE)
  ([PreenFMFileType.h](../firmware/src/app/storage/PreenFMFileType.h#L35),
  [UserWaveform.cpp](../firmware/src/app/storage/UserWaveform.cpp#L189)).
- `write 31..34`: `0:/pfm3/envcurve/usr<N>.bin`, existing format:
  `name[4]`, `numberOfSample` (uint16 LE = 64), 64 floats
  ([PreenFMFileType.h](../firmware/src/app/storage/PreenFMFileType.h#L38),
  [UserEnvCurve.cpp](../firmware/src/app/storage/UserEnvCurve.cpp#L97)).

Arp patterns are outside `write`: they are persisted only through the existing
preset save path and read back through the `dump <timbre>` preset dump.

## Firmware implementation

### `usb_console.cpp`

Current entry points:
[executeLine()](../firmware/src/platform/usb/usb_console.cpp#L1136),
[cmdDump()](../firmware/src/platform/usb/usb_console.cpp#L720),
[buildDumpBatch()](../firmware/src/platform/usb/usb_console.cpp#L1583),
[startShot()](../firmware/src/platform/usb/usb_console.cpp#L1022),
[Writer](../firmware/src/platform/usb/usb_console.cpp#L68),
[usbConsoleTask()](../firmware/src/platform/usb/usb_console.cpp#L1797).

- Extend the dump state with `dumpTarget`, `dumpKind`, `dumpIndex`,
  `dumpCount`, `dumpCursor`.
- `cmdDump(const char* arg)` parses the target:
  - `1..6`: start the preset dump (engine params + arp section).
  - `10`, `11`, `12`: start a text dump.
  - `21..26`, `31..34`: start a binary user-table dump.
  - `7..9`: `ERR reserved`.
  - empty or any other value: `ERR dump target`.
- `buildDumpBatch()` dispatches on `dumpKind`:
  - `DUMP_PARAM`: existing engine records, then the arp section
    (`A <count>` + 4 records), then `OK`.
  - `DUMP_TEXT`: format up to 512 bytes of `T`/`M`/`G` lines per call, send
    with `sendWriter()`, then `OK`.
  - `DUMP_WAVE` / `DUMP_ENV`: send the header, then the 4 name bytes, then
    floats in Writer-sized batches, then `OK`.
- Add `Writer::f32le(float)` next to
  [u16le()](../firmware/src/platform/usb/usb_console.cpp#L90). Use `memcpy` to
  `uint32_t` and emit four bytes little-endian.
- Push state: `pushActive`, `pushTarget`, `pushKind`, `pushRemaining`,
  `pushStage`, `pushBuf[64]`, `pushName[4]`, `pushFloatBytes[4]`,
  `pushFloatFill`, `pushSampleIndex`, `pushSampleCount`, `pushLastMs`.
  - `processPush()` runs before the line reader in `usbConsoleTask()`, drains
    `tud_cdc_read()` in 64-byte chunks, assembles floats into
    `pushFloatBytes[4]`, and writes each one directly into the live array.
    On completion it updates the name/`waveTables` metadata and sends
    `OK`/`ERR`.
  - The line parser is not touched while `pushActive`.
- Dispatch:
  - `ps` / `shot` -> `startShot(now, false)`.
  - `pc` -> `startShot(now, true)`.
  - `push` -> `cmdPush(arg)`.
  - `write` -> `cmdWrite(arg)`.
  - `dump` -> `cmdDump(arg)`.
  - `param dump` -> `ERR param dump removed, use dump`.
- Help: bump to `preenfm3 console 4` and list the new commands.
- The 64-character line limit is enough for `push 21 4100`.

### `UserWaveform`

Add public methods (current class:
[UserWaveform.h](../firmware/src/app/storage/UserWaveform.h#L23)):

```cpp
void setUserWaveformSample(int index, int position, float value);
void finalizeUserWaveform(int index, const char name[4], int sampleCount);
bool saveUserWaveform(int index);
```

- `setUserWaveformSample()` bounds-checks `index` and `position`, sanitizes
  `NaN`/`Inf` to `0.0f`, clamps to `[-1, 1]`, and writes one float directly
  into `userWaveform[index][position]`.
- `finalizeUserWaveform()` updates `userWaveFormNames_[index]`,
  `oscShapeNames[8 + index]`, `waveTables[index + 8].max` and
  `precomputedValue` in a short critical section.
- `saveUserWaveform()` derives `numberOfSample_` from
  `waveTables[index + 8].max + 1` and calls the existing private
  `saveUserWaveformToBin()`.

### `UserEnvCurve`

Add public methods (current class:
[UserEnvCurve.h](../firmware/src/app/storage/UserEnvCurve.h#L24)):

```cpp
void setUserEnvCurveSample(int index, int position, float value);
void finalizeUserEnvCurve(int index, const char name[4]);
bool saveUserEnvCurve(int index);
```

- `setUserEnvCurveSample()` bounds-checks, sanitizes `NaN`/`Inf` to `0.0f`,
  clamps to `[0, 1]`, and writes directly into
  `userEnvCurves[index][position]`.
- `finalizeUserEnvCurve()` updates `userEnvCurveNames_[index]` and
  `envCurveNames[3 + index]`.
- `saveUserEnvCurve()` sets `numberOfSample_ = 64` and calls the existing
  private `saveUserEnvCurveToBin()`.

### `dump 10` / `dump 11` / `dump 12` sources

- `dump 10`: `synthState.getTimbreName(t)` and
  `SynthEngineFactory::getEngineDisplayName(engine)`.
- `dump 11`: `synthState.mixerState_` and `mixerState_.fxBus_.masterfxConfig_`.
- `dump 12`: `synthState.fullState_.midiConfigValue[]` plus the globals listed
  above; use `midiConfig[].nameInFile` for keys.

No changes are needed in `Pfm3ParamTable.cpp` for these three dumps.

## Web page

Update [scripts/preenfm3-console.html](../scripts/preenfm3-console.html):

- `rawShot(cmd)` / `takeScreenshot()`: raw is `ps`/`shot`, compressed is `pc`
  ([rawShot()](../scripts/preenfm3-console.html#L494),
  [takeScreenshot()](../scripts/preenfm3-console.html#L956)).
- `sendRaw()` recognizes `ps`, `shot`, `pc`, `dump`, `push`, `write`; `push`
  and `write` pass through unchanged unless a UI is added
  ([sendRaw()](../scripts/preenfm3-console.html#L979)).
- `dispatchLine()` must handle `D <target> <count> <kind>`:
  - target `1..6` / `preset`: read `count * 3` param bytes, then the `A 4` arp
    section (4 x 16 bytes);
  - `text`: read `count` lines;
  - `wave` / `env`: read the binary body.
  The page currently only dumps target 1..6, so this can be incremental.
- Update the help text and any button labels (`Screenshot` still uses `pc`).

## Documentation

After implementation:

- Update [preenfm3_usb_console.md](preenfm3_usb_console.md) with the new
  commands and formats, or keep this document as the extended reference and
  link it from the main doc.
- Update `doc/navigation_page_tree.md` only if UI commands change.

## Implementation plan

This is the execution order. The protocol details are above; the file-level
design notes are in [Firmware implementation](#firmware-implementation). Each
phase ends with a build and a focused console check.

### Order and checkpoints

| Phase | Scope | Checkpoint |
|---|---|---|
| 0 | constants, `f32le`, target parser, error strings | build |
| 1 | dump state machine + preset dump + arp section | `dump 1` |
| 2 | text dumps 10/11/12 | `dump 10`..`dump 12` |
| 3 | user dumps 21..34 | `dump 21`, `dump 31` |
| 4 | push 21..34 | `push 21`, `push 31` |
| 5 | write user oscillator and envelope files | `write`, reboot |
| 6 | dispatch, help, web page | page connect |
| 7 | verification | full test |

Phases 1-3 must precede 4 because the dumps are the read-back verification for
push. Phase 5 depends on 4 (setters).

### Phase 0 - Scaffolding

In `usb_console.cpp` (anonymous namespace):

- Add `enum DumpKind { DUMP_PARAM, DUMP_TEXT, DUMP_WAVE, DUMP_ENV };`.
- Add the target validation for `10`, `11`, `12`, `21..26`, `31..34`;
  `7..9` -> `ERR reserved`, empty or anything else -> `ERR dump target`.
- Add the error strings: `ERR dump target`, `ERR push target`,
  `ERR push size`, `ERR push timeout`, `ERR sd`.
- Add `Writer::f32le(float)` next to `u16le()`: `memcpy` to `uint32_t`, then
  four bytes little-endian.
- Add the push parse state: `pushName[4]`, `pushFloatBytes[4]`,
  `pushFloatFill`, `pushSampleIndex`, `pushSampleCount`. No large buffer.
- Add a target parser helper that rejects empty input.

Checkpoint: build passes.

### Phase 1 - Preset dump (`dump 1..6`)

Replace `cmdDumpStart()` with `cmdDump(const char* arg)`:

- Parse the target first. Empty or invalid -> `ERR dump target`.
- `1..6`: `dumpKind = DUMP_PARAM`, `dumpIndex = timbre - 1`,
  `dumpCount = pfm3EngineParamCount()`, `dumpCursor = 0`,
  `dumpStage = PARAMS`, `dumpArpIndex = 0`, `dumpActive = true`.
- Send `D <timbre> <count> preset\n`.

Extend `buildDumpBatch()` with stages:

- `PARAMS`: existing 3-byte record loop, using `dumpCursor`.
- `ARP_HEADER`: emit `A 4\n`.
- `ARP_BODY`: emit one 16-byte arp record per call, `dumpArpIndex = 0..3`.
- `DONE`: emit `OK\n`, clear `dumpActive`.

Add `writeArpRecord(Writer&, int timbre, int index)`. It packs mask/accent,
the 48-bit step-mode field, length and the shared seed/swing/groove/humanize.

Checkpoint: `dump 1` returns the header, 245 records, `A 4`, 4 records, `OK`.
`dump` alone and `dump 99` return `ERR dump target`.

### Phase 2 - Text dumps (`dump 10`, `dump 11`, `dump 12`)

- `cmdDump` sets `dumpKind = DUMP_TEXT`, `dumpCount`, `dumpCursor = 0`.
- Send `D <target> <count> text\n`.
- Add `buildTextDumpBatch()`:
  - 10: six `T <timbre> <engine> <preset>` lines.
  - 11: `M` lines for the mixer and the 6 instrument records.
  - 12: `G` lines for `midiConfigValue[]` and the listed globals.
- Format whole lines; flush with `sendWriter()` before the 512-byte Writer
  overflows. Never split a line across two batches.
- After `count` lines, send `OK`.

Checkpoint: each target returns the header, exactly `count` lines, then `OK`.

### Phase 3 - User table dumps (`dump 21..26`, `dump 31..34`)

- `cmdDump` maps the target to a user index and kind:
  - `21..26`: `waveTables[index + 8].max + 1` samples.
  - `31..34`: 64 samples.
- Send `D <target> <count> wave|env\n`.
- Stages:
  - `NAME`: send the 4 name bytes.
  - `BODY`: send samples with `Writer::f32le()` in batches.
  - `DONE`: send `OK`.
- Use `userWaveFormNames_` / `userEnvCurveNames_` or the
  `oscShapeNames[8 + i]` / `envCurveNames[3 + i]` pointers.

Checkpoint: `dump 21` and `dump 31` match the corresponding `usr*.bin` files.

### Phase 4 - Push (`push 21..26`, `push 31..34`)

Storage helpers first:

- `UserWaveform::setUserWaveformSample(index, position, value)`,
  `finalizeUserWaveform(index, name, sampleCount)`, `saveUserWaveform(index)`.
- `UserEnvCurve::setUserEnvCurveSample(index, position, value)`,
  `finalizeUserEnvCurve(index, name)`, `saveUserEnvCurve(index)`.

Console:

- `cmdPush(arg)`:
  - Parse target and `bytes`; validate target and size.
  - Send `P <target> <bytes> wave|env\n`.
  - Set `pushActive`, `pushTarget`, `pushKind`, `pushRemaining = bytes`,
    `pushNameFill = 0`, `pushFloatFill = 0`, `pushSampleIndex = 0`,
    `pushLastMs = now`.
- `processPush()` at the top of `usbConsoleTask()`:
  - While `tud_cdc_available()`, read up to 64 bytes into `pushBuf`.
  - First 4 bytes -> `pushName[4]`.
  - Subsequent bytes -> `pushFloatBytes[4]`; when the 4 bytes are complete,
    decode `f32le`, sanitize, and write directly into
    `userWaveform[index][pushSampleIndex]` or
    `userEnvCurves[index][pushSampleIndex]`; increment the sample index.
  - On `pushRemaining == 0`: call the finalize helper (name/metadata) in a short
    critical section, send `OK`, reset.
  - On 2 s timeout: send `ERR push timeout`, reset. The partially written array
    is left as-is; memory safety is preserved by the bounds checks.
  - On DTR loss: reset.
- The line parser does not run while `pushActive`.

Checkpoint: push a known ramp/envelope, read it back with `dump`, listen.

### Phase 5 - Write user tables to SD

Fix the storage wiring first:

- `Storage::init()` calls `userWaveForm_.setFileSystemUtils(&fsu_)` but not
  `userEnvCurve_.setFileSystemUtils(&fsu_)`; add the missing call so the
  envelope saves have a filesystem
  ([Storage.cpp](../firmware/src/app/storage/Storage.cpp#L32)).
- The `envcurve` directory is not guaranteed to exist (nothing creates it), and
  FatFs cannot create directories implicitly, so `write 31` returned `ERR sd` on
  hardware. Call `f_mkdir(USERWAVEFORM_DIR)` and `f_mkdir(USERCURVE_DIR)` in
  `Storage::init()` (ignore the result; `FR_EXIST` is fine).
- Make the phase-4 save wrappers return the real result: `saveUserWaveform()`
  and `saveUserEnvCurve()` must propagate the success/failure of
  `PreenFMFileType::save()` instead of returning a hardcoded `true`, otherwise
  `ERR sd` can never fire. There is no "save all" variant.

`cmdWrite(arg)`:

- `21..26`: save one waveform.
- `31..34`: save one env.
- missing (`write`): `ERR usage: write <target>`.
- anything else (`7..9`, `10..12`, `41..`): `ERR target`.

Checkpoint: `write 21` and `write 31` return `OK`; reboot and verify persistence.

### Phase 6 - Dispatch, help, web page

- Dispatch:
  - `ps` / `shot` -> raw screenshot.
  - `pc` -> compressed screenshot.
  - `push` -> `cmdPush`.
  - `write` -> `cmdWrite`.
  - `dump` -> `cmdDump`.
  - `param dump` -> `ERR param dump removed, use dump`.
- Help: `preenfm3 console 4`.
- Web page:
  - `ps` / `pc`; keep `shot` as the raw alias.
  - The timbre selector must always send a concrete `dump <timbre>` because `dump`
    no longer defaults to the current timbre. Remove the `current` option or
    resolve it from the `t` status before sending.
  - Parse `D <target> <count> preset`: read `count * 3` bytes, then the
    `A 4` line, then 4 * 16 bytes, then `OK`.
  - Parse `text`, `wave`, `env` kinds.
- Update `doc/preenfm3_usb_console.md`.

Checkpoint: page connect, dump target 1, screenshot.

### Phase 7 - Verification

- `cmake --build build -j"$(nproc)"`; RAM_D1 must stay below 95%.
- Run the Testing section.
- Check `dump` with no target -> `ERR dump target`.
- Check `push 41` / `write 41` -> rejected.
- Check `param dump` -> removed error.
- Check `ps` / `shot` / `pc`.
- Check no dynamic allocation and no ISR blocking.

### File checklist

| File | Work |
|---|---|
| `firmware/src/platform/usb/usb_console.cpp` | targets, dump state, text/wave/env builders, push state, write, dispatch, help |
| `firmware/src/platform/usb/usb_console.h` | only if a new C API is needed; likely none |
| `firmware/src/app/storage/UserWaveform.h/.cpp` | set/save APIs |
| `firmware/src/app/storage/UserEnvCurve.h/.cpp` | set/save APIs |
| `firmware/src/app/storage/Storage.cpp` | wire `userEnvCurve_`, create the waveform/env directories |
| `scripts/preenfm3-console.html` | commands and `preset`/`text`/`wave`/`env` parsing |
| `doc/preenfm3_usb_console.md` | new protocol |
| `doc/preenfm3_usb_console_plus.md` | this plan |

### Risks and rollback

- The `dump 1..6` header change (`D <timbre> <count> preset`) is the main
  compatibility break. The web page must be updated in the same change. If a
  legacy host must keep working, add a `dump <timbre> legacy` variant that omits
  the arp section.
- Push is the riskiest parser: implement target/size validation, the timeout,
  the per-float assembly, and the NaN/Inf sanitization before adding any UI.
  A partial table on timeout is accepted; a partial float or an out-of-bounds
  write is not.
- `ERR sd` only works once the phase-4 save wrappers propagate the real
  `PreenFMFileType::save()` result; fix that before wiring `write`.

## Testing

1. Build: `cmake --build build -j"$(nproc)"`; check the memory report.
2. Dumps:
   - `dump 10`, `dump 11`, `dump 12` parse and show the expected values.
   - `dump 21..26`, `dump 31..34` headers and byte counts.
   - `dump <timbre>` includes the `A 4` arp section with 4 records.
   - Compare `dump 21` with `0:/pfm3/waveform/usr1.bin`.
3. Push:
   - `push 21 <bytes>` a known ramp, then `dump 21` and listen to the oscillator.
   - `push 31 260` a known envelope.
   - Bad target, bad size, missing payload (timeout).
   - `push 41` is rejected (`ERR push target`).
4. Write:
   - `write 21`, reboot, verify the waveform.
   - `write 31`, reboot, verify the envelope.
   - `write` with no target returns `ERR usage: write <target>`.
   - Remove the SD card (or use a read-only card) and confirm `ERR sd`.
5. Screenshots: `ps`, `pc`, `shot`.
6. RAM: `.ram_d1` must stay below the 95% build threshold. Push adds no large
   buffer; only the small per-float parse state.
7. Audio: artifacts during a waveform push are acceptable. Verify the firmware
   stays responsive and does not fault; a timeout leaves a partial table but no
   memory corruption.

## Resolved decisions

- Arp patterns are part of the `dump <timbre>` preset dump; no 41..44 targets.
- Arp patterns cannot be pushed or written by the console; they persist only
  through the normal preset save/load. No arp snapshot file.
- `write` requires a target and writes exactly one file; there is no save-all form.
- Push clamps only (no implicit normalize).
- Push writes directly into the live arrays; audio artifacts are accepted, no
  extra 4 KB buffer.
- No `r`/load command.
- `shot` stays as the raw screenshot alias.

## Remaining question

The arp patterns are read through the preset dump but cannot be written through
`push` in this version. If arp editing from the console is needed, add a full
preset push (`push <timbre>`) that carries the engine records and the `A 4` arp
section. That is out of scope for this plan.
