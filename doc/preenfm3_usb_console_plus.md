# preenfm3 USB console plus

Design plan for the extended console protocol: multi-target dumps, pushing
user tables, and persisting them to SD.

Status: design proposal. The current protocol is documented in
[preenfm3_usb_console.md](preenfm3_usb_console.md).

> Note: the wave-table command described here as `push` was later renamed to
> `wave`; `push` is now the SD file-upload command. The `pushActive` state
> names below still refer to the wave-table uploader.
>
> The console also gained `pull <path>`, the download counterpart of the
> `push` file upload.
>
> Console v7 unified the transfer timeouts at 1 s and made every transfer
> cancellable; the abort reply is now `ERR cancelled` instead of
> `ERR push timeout`. See
> [Cancelling a transfer](preenfm3_usb_console.md#cancelling-a-transfer).

## Console v6 in one page (for host/editor developers)

Bump `help` to `preenfm3 console 6`. The changes a host must handle:

1. **Common params are now addressable.** The arp, arp patterns, FX1, FX2 and
   preset name live in a new ordinal range from `1000`. Engine ordinals stay
   `0..244`; `245..999` are reserved.
   - `1000..1003` Arp1, `1004..1015` Arp2, `1016..1143` ArpPattern
     (4 patterns x 16 steps x {state, action}), `1144..1147` FX1,
     `1148..1151` FX2, `1152..1163` preset name (12 chars).
2. **`s` / `g` accept common ordinals** exactly like engine ordinals
   (`s [timbre] <ord> <step>`, `g [timbre] <ord>` → `V <timbre> <ord> <step>`).
3. **Preset dump format changed.** `dump <timbre>` (1..6) is now one flat list:
   ```text
   D <timbre> <count> preset
   <ordinal:u16 LE><step:u16 LE>   x count
   OK
   ```
   - Records are **4 bytes** (was 3: `<ordinal:u8><step:u16>`).
   - The separate `A 4` arp section and its 16-byte records are **removed**.
   - `count` is now `245 + 164 = 409` (was 245).
   - Records cover engine ordinals then common ordinals; the ordinal is carried
     explicitly, so key by ordinal, not by position.
4. **`E` events now include common params** too:
   `E <timbre> <ord> <step>`, where `<ord>` may be an engine or a common
   ordinal.
5. Nothing else on the wire changed: `d`/`dump` targets `10/11/12` (text) and
   `21..34` (wave/env), `push`, `write`, `ps`/`shot`/`pc` keep their formats.

If the host only reads engine params, it can ignore ordinals `>= 1000`; but it
must still consume the 4-byte records and must not expect the old `A` section.

## Goals

- Keep the engine-parameter records and the `param set`/`param get` addressing
  (shortcuts `s`/`g`); extend `dump 1..6` to a full preset snapshot including
  the common params (arp, arp patterns, FX, preset name).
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
| `param set [timbre] <ord> <step>` | `s` | set one engine or common parameter |
| `param get [timbre] <ord>` | `g` | get one engine or common parameter |
| `wave <target> <bytes>` | - | push a user table (21..34) |
| `write <target>` | - | write one user oscillator/envelope table to SD |
| `ps` / `shot` | - | pull raw screenshot |
| `pc` | - | pull compressed screenshot |

`param set`/`param get` are the canonical forms; `s`/`g` are shortcuts. The old
`param set <name|id> <float>` form is removed. `param dump` is removed and
answers `ERR param dump removed, use dump`.

The arp user patterns are no longer addressed by their own target numbers.
They are common ordinals (`1016..1143`) inside the per-timbre preset snapshot
(`dump <timbre>`) and are also settable with `param set`; they cannot be pushed
or written from the console.

## Target map

| Target | Content | Timbre scope | Access |
|---|---|---|---|
| `1..6` | PFM3 preset snapshot: engine params + all common params (arp, arp patterns, FX1, FX2, preset name) | that timbre | `dump`, `param set`, `param get` |
| `7..9` | reserved | - | `ERR reserved` |
| `10` | 6 timbres: preset name + engine name | all 6 | `dump` |
| `11` | mixer values | global mixer | `dump` |
| `12` | global values (MIDI config and globals) | global | `dump` |
| `13` | instrument level meters (level + gain reduction, silent instruments dropped) | all 6 | `dump` |
| `21..26` | user oscillator shape 1..6 | global | `dump`, `wave`, `write` |
| `31..34` | user envelope shape 1..4 | global | `dump`, `wave`, `write` |

`dump` requires a target. A missing target or an unknown target is rejected with
`ERR dump target`; there is no implicit "current timbre" target.

The arp scalars, the arp user patterns and the FX/preset-name values live in
the per-timbre shared parameters, not in a global table
([TimbreSharedParams](../firmware/src/app/synth/TimbreParams.h#L29),
[Pfm3Params.h](../firmware/src/app/engine/pfm3/Pfm3Params.h#L73)). They are part
of the `dump <timbre>` preset snapshot and are addressed by common ordinals
(`1000..1163`). The user oscillators and envelopes are global arrays
([UserWaveform.cpp](../firmware/src/app/engine/pfm3/Pfm3DspTables.cpp#L26),
[UserEnvCurve.cpp](../firmware/src/app/engine/pfm3/Pfm3DspTables.cpp#L162)).

## Dump command

`dump` requires a target. A missing or unknown target returns
`ERR dump target`.

### Header convention

- Preset snapshots (`1..6`) use the extended header:
  `D <timbre> <paramCount> preset\n`, then `paramCount` 4-byte records, then
  `OK\n`.
- New targets use a kind token:
  `D <target> <count> <kind>\n`, then the body, then `OK\n`.

Kinds:

| Kind | Targets | `count` | Body |
|---|---|---|---|
| `preset` | 1..6 | engine + common param count (409) | `<ordinal:u16><step:u16>` records |
| `text` | 10, 11, 12, 13 | number of text lines | `count` lines |
| `wave` | 21..26 | sample count (32..1024) | 4 name bytes + `count * f32le` |
| `env` | 31..34 | 64 | 4 name bytes + `64 * f32le` |

All multi-byte values are little-endian. `f32le` is an IEEE-754 single stored
little-endian, matching the STM32.

The `preset` kind is a compatibility break: clients that expect the old
`D <timbre> <count>` header and 3-byte records must accept the extra `preset`
token and the 4-byte `<ordinal:u16><step:u16>` records. The firmware console
version is bumped to 6 so hosts can detect the new format.

#### Preset snapshot records

The preset snapshot is one flat list of parameters, with no separate sections:

```text
D <timbre> <count> preset\n
<ordinal:u16 little-endian><step:u16 little-endian>   x count
OK\n
```

- Engine records use ordinals `0..244`; common records use `1000..1163`.
- `count = pfm3EngineParamCount() + commonParamCount()` (currently 409).
- The arp scalars and the 4 user patterns are ordinary common ordinals; there is
  no bespoke `A` section.
- The snapshot requires that timbre to be PFM3.

#### Common ordinals

| Block | Ordinals |
|---|---|
| Arp1 | 1000..1003 |
| Arp2 | 1004..1015 |
| ArpPattern (4 x 16 x {state, action}) | 1016..1143 |
| Effect1 (FX1) | 1144..1147 |
| Effect2 (FX2) | 1148..1151 |
| PresetName | 1152..1163 |

Common ordinals are contiguous from `PFM3_COMMON_BASE = 1000`; `ord - 1000` is
the compact common index. Ordinals `245..999` are reserved for future engine
parameters. `param set`/`param get` and `E` events cover both engine and common
ordinals. `StepSeq` (`213..244`) is the LFO step sequencer, not the arpeggiator.

#### Common ordinal detail

`<step>` is the value encoded by `encodeStep()`: for a `float` param it is
`(value - min) / step`; for enum/custom/int it is the raw value. Every ordinal
below is usable with `param set`/`param get` and can appear in an `E` event.

| Ordinal | Param / meaning | Format |
|--:|---|---|
| 1000 | Arp1 Clock | enum 0–2 |
| 1001 | Arp1 BPM | int 10–240, step 1 |
| 1002 | Arp1 Direction (`Dire`) | enum 0–21 (22 directions) |
| 1003 | Arp1 Octave | int 1–3 |
| 1004 | Arp2 Pattern (`Ptrn`) | enum 0–25 (22 factory + 4 user) |
| 1005 | Arp2 Division | enum 0–16 |
| 1006 | Arp2 Duration | enum 0–16 |
| 1007 | Arp2 Latch | enum 0–1 |
| 1008 | Arp2 Usr1 length | int 1–16 |
| 1009 | Arp2 Usr2 length | int 1–16 |
| 1010 | Arp2 Usr3 length | int 1–16 |
| 1011 | Arp2 Usr4 length | int 1–16 |
| 1012 | Arp2 Seed (Euclidean) | int 0–15 |
| 1013 | Arp2 Swing | int 0–50 (%) |
| 1014 | Arp2 Groove | int 0–9 |
| 1015 | Arp2 Humanize | int 0–100 |
| 1016–1143 | ArpPattern: 4 user patterns × 16 steps × {state, action} | see below |
| 1144 | FX1 Type | enum (filter types) |
| 1145 | FX1 param1 | float 0–1, step 0.01 |
| 1146 | FX1 param2 | float 0–1, step 0.01 |
| 1147 | FX1 Gain | float 0–2, step 0.01 |
| 1148 | FX2 Type | enum (filter2 types) |
| 1149 | FX2 param1 | float 0–1, step 0.01 |
| 1150 | FX2 param2 | float 0–1, step 0.01 |
| 1151 | FX2 Gain | float 0–2, step 0.01 |
| 1152–1163 | Preset name chars 0–11 | char 0–127 (ASCII) |

ArpPattern ordinals (`p` = user pattern 0–3 = `Usr1..Usr4`, `k` = step 0–15):

| Ordinal | Meaning | Format |
|--:|---|---|
| `1016 + p*32 + 2k` | Step `k` state | enum 0–2 (Off/On/Accent) |
| `1016 + p*32 + 2k + 1` | Step `k` action/mode | enum 0–7 (Norm, Tie, Oct+, Rt*2, Chord, Slap, Dyad, Oct-) |

| Pattern | Ordinal range |
|---|---|
| Usr1 (`p=0`) | 1016–1047 |
| Usr2 (`p=1`) | 1048–1079 |
| Usr3 (`p=2`) | 1080–1111 |
| Usr4 (`p=3`) | 1112–1143 |

The total is 164 common params (`1000..1163`).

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
| `mix.inst<N>.volumeDb` | float (dB, -30..+12) |
| `mix.inst<N>.pan` | int |
| `mix.inst<N>.send` | float |
| `mix.inst<N>.engine` | int (engine enum) |
| `mix.inst<N>.thresholdDb` | int (dBFS) |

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

### `dump 13`: instrument level meters

Header: `D 13 <count> text\n`.

Lines: `V <timbre:1..6> <level_dB> <gr_dB>`.

- `<level_dB>` is the meter level (`getCurrentVolume()`), `<gr_dB>` the
  compressor gain reduction (`getCurrentGainReduction()`, `<= 0`). Both are
  signed, one decimal.
- Instruments whose level is at or below the `-60 dB` floor
  (`-METER_DB_RANGE`) are dropped, so only active instruments appear. An
  instrument with no voice is treated as silent (`-60 dB`) before the check.
- `<count>` is the number of emitted lines, computed by scanning the six
  instruments when the dump starts. If nothing is playing the header is
  `D 13 0 text` followed by `OK`.
- This is a one-shot snapshot; poll `dump 13` for a live meter.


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

### Arp patterns in the snapshot

Arp patterns are ordinary common ordinals (`1016..1143`), one record per step
field: `ordinal = 1016 + pattern * 32 + step * 2 + kind`, where `kind` is `0`
for the step state (0..2: off/normal/accent) and `1` for the step action/mode
(0..7). There is no bespoke arp record any more; each field is a normal
`<ordinal:u16><step:u16>` record.

- State reads/writes `sharedParams().engineArpUserPatterns.patterns[i]`
  ([Pfm3Params.h](../firmware/src/app/engine/pfm3/Pfm3Params.h#L53)) via
  [commonGetParam()](../firmware/src/app/engine/pfm3/Pfm3ParamTable.cpp)/`commonSetParam()`.
- Action reads/writes the 3-bit step mode via
  [arpAdvancedGetStepMode()](../firmware/src/app/engine/pfm3/Pfm3Params.h#L104).
- The shared seed/swing/groove/humanize and per-pattern lengths are the Arp2
  ordinals `1008..1015`.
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
- Timeout: if no payload byte arrives for 1 second, abort with
  `ERR cancelled` and return to the line parser (see
  [preenfm3_usb_console.md](preenfm3_usb_console.md#cancelling-a-transfer)).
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
  [loadUserWaveformFromBin()](../firmware/src/app/engine/pfm3/UserWaveform.cpp#L217)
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
  [UserWaveform.cpp](../firmware/src/app/engine/pfm3/UserWaveform.cpp#L277)).
- `write 31..34`: `0:/pfm3/envcurve/usr<N>.bin`, existing format:
  `name[4]`, `numberOfSample` (uint16 LE = 64), 64 floats
  ([PreenFMFileType.h](../firmware/src/app/storage/PreenFMFileType.h#L38),
  [UserEnvCurve.cpp](../firmware/src/app/engine/pfm3/UserEnvCurve.cpp#L129)).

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
  - `1..6`: start the preset snapshot (engine + common records).
  - `10`, `11`, `12`: start a text dump.
  - `21..26`, `31..34`: start a binary user-table dump.
  - `7..9`: `ERR reserved`.
  - empty or any other value: `ERR dump target`.
- `buildDumpBatch()` dispatches on `dumpKind`:
  - `DUMP_PARAM`: `count` 4-byte `<ordinal:u16><step:u16>` records over the
    engine then common ordinals, then `OK`.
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
- Help: bump to `preenfm3 console 6` and list the new commands.
- The 64-character line limit is enough for `push 21 4100`.

### `UserWaveform`

Add public methods (current class:
[UserWaveform.h](../firmware/src/app/engine/pfm3/UserWaveform.h#L23)):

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
[UserEnvCurve.h](../firmware/src/app/engine/pfm3/UserEnvCurve.h#L24)):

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

### `dump 10` / `dump 11` / `dump 12` / `dump 13` sources

- `dump 10`: `synthState.getTimbreName(t)` and
  `SynthEngineFactory::getEngineDisplayName(engine)`.
- `dump 11`: `synthState.mixerState_` and `mixerState_.fxBus_.masterfxConfig_`.
- `dump 12`: `synthState.fullState_.midiConfigValue[]` plus the globals listed
  above; use `midiConfig[].nameInFile` for keys.
- `dump 13`: `synth.getCompInstrument(t).getCurrentVolume()` /
  `getCurrentGainReduction()` and
  `synthState.mixerState_.instrumentState_[t].numberOfVoices`.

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
  - target `1..6` / `preset`: read `count * 4` bytes of
    `<ordinal:u16><step:u16>` records;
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
| 1 | dump state machine + preset snapshot (engine + common) | `dump 1` |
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

### Phase 1 - Preset snapshot (`dump 1..6`)

Replace `cmdDumpStart()` with `cmdDump(const char* arg)`:

- Parse the target first. Empty or invalid -> `ERR dump target`.
- `1..6`: `dumpKind = DUMP_PARAM`, `dumpIndex = timbre - 1`,
  `dumpCount = pfm3EngineParamCount() + commonParamCount()`, `dumpCursor = 0`,
  `dumpStage = PARAMS`, `dumpActive = true`.
- Send `D <timbre> <count> preset\n`.

Extend `buildDumpBatch()`:

- `PARAMS`: write one `<ordinal:u16><step:u16>` record per call, walking engine
  ordinals (`0..count-1`) then common ordinals (via `commonParamByIndex()` /
  `commonParamOrdinal()`).
- `DONE`: emit `OK\n`, clear `dumpActive`.

Checkpoint: `dump 1` returns the header, 409 records, `OK`.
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
  - On 1 s timeout: send `ERR cancelled`, reset. The partially written array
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
- Help: `preenfm3 console 6`.
- Web page:
  - `ps` / `pc`; keep `shot` as the raw alias.
  - The timbre selector must always send a concrete `dump <timbre>` because `dump`
    no longer defaults to the current timbre. Remove the `current` option or
    resolve it from the `t` status before sending.
  - Parse `D <target> <count> preset`: read `count * 4` bytes of
    `<ordinal:u16><step:u16>` records, then `OK`.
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
| `firmware/src/app/engine/pfm3/UserWaveform.h/.cpp` | set/save APIs |
| `firmware/src/app/engine/pfm3/UserEnvCurve.h/.cpp` | set/save APIs |
| `firmware/src/platform/usb/usb_console_pfm3.cpp` | table access (`#if ENGINE_ENABLED_PFM3`) |
| `scripts/preenfm3-console.html` | commands and `preset`/`text`/`wave`/`env` parsing |
| `doc/preenfm3_usb_console.md` | new protocol |
| `doc/preenfm3_usb_console_plus.md` | this plan |

### Risks and rollback

- The `dump 1..6` change to `D <timbre> <count> preset` with 4-byte
  `<ordinal:u16><step:u16>` records is the main compatibility break. The web
  page must be updated in the same change.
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
   - `dump <timbre>` returns 409 records covering engine and common ordinals.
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

- The preset snapshot is one flat list of `<ordinal:u16><step:u16>` records; no
  separate `A`/`C` sections.
- Common params (arp, arp patterns, FX1, FX2, preset name) are addressable by
  contiguous ordinals from `PFM3_COMMON_BASE = 1000`; `245..999` stay reserved
  for future engine params.
- Arp patterns are ordinary common ordinals in the snapshot; no 41..44 targets.
- Arp patterns cannot be pushed or written by the console; they persist only
  through the normal preset save/load. No arp snapshot file.
- `write` requires a target and writes exactly one file; there is no save-all form.
- Push clamps only (no implicit normalize).
- Push writes directly into the live arrays; audio artifacts are accepted, no
  extra 4 KB buffer.
- `E` events use a single atomic dirty bitmap instead of per-value cache/seqlock
  arrays; the live value is read at send time.
- No `r`/load command.
- `shot` stays as the raw screenshot alias.

## Remaining question

The arp patterns are read through the preset snapshot but cannot be written
through `push` in this version. If arp editing from the console is needed, add a
full preset push (`push <timbre>`) that carries the snapshot records. That is
out of scope for this plan.
