# preenfm3 USB console

## What it is

The USB console is a CDC-ACM serial port on the preenfm3's composite USB
device. It is independent of USB MIDI and USB audio: a host can open it as a
normal serial port (`/dev/ttyACM*`, COMx, `/dev/tty.usbmodem*`), send short
commands, receive parameter events, dump the engine state, and take a
screenshot.

It is used for:

- debugging and bench work without a screen;
- the browser page [scripts/preenfm3-console.html](../scripts/preenfm3-console.html);
- a dedicated editor or VST that wants a fast, separate control link without
  using the DAW's MIDI flow.

The protocol is line-oriented for commands and responses. Binary payloads are
used by the `d`/`dump` targets that carry records or user tables, by the
`wave` table command, by the `push` file upload, and by the screenshots
(`ps`, `pc`).

## USB layout

The device is a composite USB full-speed device:

| Function | Interfaces | Endpoints |
|---|---|---|
| USB MIDI | 0, 1 | `0x01`, `0x81` |
| UAC2 audio (modes 1/2) | 2, 3, 4 | `0x02`, `0x82` |
| CDC console | 5 (COMM), 6 (DATA) in audio modes; 2 (COMM), 3 (DATA) in mode 0 | `0x03` OUT, `0x83` notify, `0x84` IN |

- VID:PID is `0483:5723`.
- CDC bulk endpoints are 32 bytes.
- CDC TX buffer is 1024 bytes; RX buffer is 1024 bytes. These are the software
  `tu_fifo` buffers, not the DWC2 hardware DFIFO (which is sized from the
  32-byte endpoint, so the 320-word budget is unaffected). They live in
  `.ram_d2` via `CFG_TUD_CDC_FF_BUF_SECTION`, **not** DTCMRAM, which the audio
  engines need.
- The small endpoints were chosen to keep the DWC2 DFIFO budget inside 320
  words: 316/320 in 2/6 USB-audio mode, 292/320 in 2/2 mode.
- The console is present in all **USB Audio** modes (`0`, `1`, `2`). In mode 0
  (audio off) the CDC interfaces are 2/3; in the audio modes they are 5/6.
  Changing the USB Audio mode requires a reboot.

Relevant files
([firmware/src/platform/usb/](../firmware/src/platform/usb/)):

- `firmware/src/platform/usb/tusb_config.h`
- `firmware/src/platform/usb/usb_descriptors.c`
- `firmware/src/platform/usb/usb_glue.c`
- `firmware/src/platform/usb/usb_console.cpp`
- `firmware/src/platform/usb/usb_console.h`

## Firmware architecture

### Init and task

[usbConsoleInit()](../firmware/src/platform/usb/usb_console.cpp#L2418) is
called from [preenfm3Init()](../firmware/src/app/preenfm3.cpp#L103) before the
SAI DMA starts ([preenfm3.cpp](../firmware/src/app/preenfm3.cpp)). It:

1. calls [pfm3InitTables()](../firmware/src/app/engine/pfm3/Pfm3ParamTable.cpp#L889)
   so the ordinal tables are ready;
2. registers
   [ConsoleParamListener](../firmware/src/platform/usb/usb_console.cpp#L276)
   with
   [synthState.insertParamListener()](../firmware/src/app/synth/SynthState.h#L213).

[usbTask()](../firmware/src/platform/usb/usb_glue.c#L30)
([usb_glue.c](../firmware/src/platform/usb/usb_glue.c)) calls, in order:

```c
tud_task();
usbMidiTask();
usbAudioTask();
usbConsoleTask();
```

[usbConsoleTask()](../firmware/src/platform/usb/usb_console.cpp#L2423) is the
non-blocking state machine. It:

- detects CDC connect/disconnect edges via DTR;
- checks for a cancel byte (`0x18`/`0x03`) while a device-to-host transfer is
  active, and runs [cancelTransfer()](../firmware/src/platform/usb/usb_console.cpp#L369);
- discards leftover upload bytes after a cancelled `push`;
- drains pending output;
- streams the screenshot when active;
- streams a binary dump when active;
- streams parameter events when `paramsDirty`;
- reads at most 64 input characters and executes one complete line per call.

It never waits for USB and never blocks the audio path.

### Producer: parameter changes

[ConsoleParamListener](../firmware/src/platform/usb/usb_console.cpp#L276)
implements
[SynthParamListener](../firmware/src/app/synth/SynthParamListener.h#L23). The
two engine-param callbacks both call
[onEngineParamChange()](../firmware/src/platform/usb/usb_console.cpp#L325):

```text
newEngineParamValue()              // local UI / encoder edits
newEngineParamValueFromExternal()  // MIDI CC, NRPN, console set
        -> onEngineParamChange()
```

[onEngineParamChange()](../firmware/src/platform/usb/usb_console.cpp#L325)
filters:

- `context == 0` (engine parameters only);
- a valid timbre index whose engine is PFM3;
- a valid engine ordinal.

It then writes only fixed-size volatile data, indexed by timbre:

```c
paramValue[timbre][ordinal] = newValue;
++paramSeq[timbre][ordinal];
paramsDirty = true;
```

No formatting, allocation, or USB call is made. This is required because MIDI
bytes are decoded in the audio ISR
([preenfm3DecodeMidiIn()](../firmware/src/app/preenfm3.cpp#L375)), so the
listener can run in the interrupt context.

Local encoder/UI edits also call the same producer, but from the main loop.

### Consumer: output

[usbConsoleTask()](../firmware/src/platform/usb/usb_console.cpp#L2423) is the
only consumer. When the host is connected and
[paramsDirty](../firmware/src/platform/usb/usb_console.cpp#L218) is set,
[buildEventBatch()](../firmware/src/platform/usb/usb_console.cpp#L2265):

- scans every engine and common ordinal slot for every PFM3 timbre via the
  dirty bitmap;
- atomically drains each `paramMap` word (no per-value cache or seqlock);
- reads the live value from the engine/shared store when formatting the event;
- formats one compact event per changed `(timbre, ordinal)`;
- appends to the 512-byte `Writer`;
- calls [sendWriter()](../firmware/src/platform/usb/usb_console.cpp#L413).

Multiple events are packed into one
[Writer](../firmware/src/platform/usb/usb_console.cpp#L94);
[drainOutput()](../firmware/src/platform/usb/usb_console.cpp#L427) sends them
with
[tud_cdc_write()](../third_party/tinyusb/src/class/cdc/cdc_device.h#L249) and
[tud_cdc_write_flush()](../third_party/tinyusb/src/class/cdc/cdc_device.h#L257).
A stalled transfer is aborted after 1 second.

Events for every PFM3 timbre are broadcast, each carrying its timbre.

### Connection handling

Connection is the USB CDC DTR bit:

- [tud_cdc_connected()](../third_party/tinyusb/src/class/cdc/cdc_device.h#L209)
  returns true when the host sets DTR.
- The browser asserts it with
  `port.setSignals({ dataTerminalReady: true })`.

On the 0 -> 1 edge:

- any partial output is aborted;
- the line buffer is cleared;
- the event dirty bitmap is cleared, so changes made while nobody was reading
  are not replayed;
- [paramsDirty](../firmware/src/platform/usb/usb_console.cpp#L218) is cleared.

On the 1 -> 0 edge:

- [cancelTransfer()](../firmware/src/platform/usb/usb_console.cpp#L369) closes
  any open file or directory, deletes an in-progress upload's temporary file,
  and drops the pending transfer;
- output is aborted, the line buffer is cleared, and pending events are dropped.

Clearing DTR is therefore also the immediate way to cancel a transfer in either
direction; the host must re-send `d <timbre>` afterwards.

The firmware deliberately uses only this software cleanup. It does **not** call
[tud_cdc_write_clear()](../third_party/tinyusb/src/class/cdc/cdc_device.h#L265)
or
[tud_cdc_read_flush()](../third_party/tinyusb/src/class/cdc/cdc_device.h#L237):
those calls on this composite
device made the host serial port unresponsive after some sessions. A host-side
USB reset (`usbreset 0483:5723`) or a device reset recovers a wedged host tty.

The editor is expected to call `d` after connecting to get the current state;
the console does not replay changes made while disconnected.

### Screenshot and screen hold

`ps` (or `shot`) starts a raw screenshot, `pc` (or the legacy `c`) starts a
compressed one:

- [startShot(now, rle)](../firmware/src/platform/usb/usb_console.cpp#L1626)
  waits for DMA2D if necessary (up to 500 ms);
- raw mode sends `SHOT 240 320 rgb565be 153600\n` and
  [sendShotBody()](../firmware/src/platform/usb/usb_console.cpp#L1657)
  streams 153,600 raw bytes from
  [tftMemory](../preen_lib/src/display/TftDisplay.cpp#L46);
- compressed mode sends `SHOT 240 320 rgb565rle\n` and
  [sendShotRleBatch()](../firmware/src/platform/usb/usb_console.cpp#L1703)
  emits 3-byte run packets (`count`, colour low, colour high) into the existing
  [Writer](../firmware/src/platform/usb/usb_console.cpp#L94); the batches are
  sent through
  [OUT_RLE_TEXT](../firmware/src/platform/usb/usb_console.cpp#L54) until all
  76,800 pixels are encoded;
- the trailer is `OK\n`;
- while the body is being read,
  [usbConsoleHoldScreen()](../firmware/src/platform/usb/usb_console.cpp#L2592)
  returns true and
  [preenfm3Loop()](../firmware/src/app/preenfm3.cpp#L183) skips the UI drawing
  block, so the frame stays stable;
- [holdScreen](../firmware/src/platform/usb/usb_console.cpp#L203) is cleared
  once the final batch (including `OK`) is queued; all pixel data is already
  copied into the output buffer at that point;
- a cancel byte mid-body runs
  [cancelTransfer()](../firmware/src/platform/usb/usb_console.cpp#L369), which
  clears `holdScreen` so the UI resumes immediately.

The bytes are the panel wire order. The host interprets them as RGB565
big-endian.

## Firmware classes and APIs

### [Writer](../firmware/src/platform/usb/usb_console.cpp#L94) ([usb_console.cpp](../firmware/src/platform/usb/usb_console.cpp))

Fixed 512-byte formatter. No allocation.

- `reset()`, `ch()`, `str()`, `u32()`, `f1()`, `f2()`, `hex16()`;
- `u16le()` for binary fields;
- `raw()` for raw bytes;
- `remaining()`, `data()`, `size()`.

[sendWriter()](../firmware/src/platform/usb/usb_console.cpp#L413) and
[sendStr()](../firmware/src/platform/usb/usb_console.cpp#L420) point the output
state machine at a buffer; the actual transmission happens later in
[drainOutput()](../firmware/src/platform/usb/usb_console.cpp#L427).

### [ConsoleParamListener](../firmware/src/platform/usb/usb_console.cpp#L276) ([usb_console.cpp](../firmware/src/platform/usb/usb_console.cpp))

Subclass of
[SynthParamListener](../firmware/src/app/synth/SynthParamListener.h#L23).

- Implements the two engine-parameter callbacks.
- Implements all other pure virtuals as no-ops (mixer, timbre, load, note).
- Its private
  [onEngineParamChange()](../firmware/src/platform/usb/usb_console.cpp#L325)
  is ISR-safe.
- A single global instance,
  [paramListener](../firmware/src/platform/usb/usb_console.cpp#L355), is
  registered once.

### Parameter mailbox

File-scope state in
[usb_console.cpp](../firmware/src/platform/usb/usb_console.cpp):

| Symbol | Purpose |
|---|---|
| `paramMap[word]` | dirty bitmap (one bit per timbre/ordinal slot) |
| `paramsDirty` | producer-to-consumer wake-up flag |
| `dumpActive`, `dumpOrdinal`, `dumpTimbre` | dump iterator |

`paramMap` is a single `uint32_t` bitmap sized
`(NUMBER_OF_TIMBRES * kMaxParamSlots + 31) / 32`, about 316 bytes in
`.ram_d1`. The listener sets a bit with an atomic OR (it may run from the audio
ISR and the UI); `buildEventBatch()` drains each word with an atomic exchange
and reads the live value at send time, so no per-value cache or seqlock is
needed. `kMaxParamSlots = kMaxEngineParams + kMaxCommonParams` (256 + 164).

### Ordinal helpers ([Pfm3ParamTable.cpp](../firmware/src/app/engine/pfm3/Pfm3ParamTable.cpp))

```c
uint16_t pfm3EngineParamCount();
uint16_t pfm3ParamOrdinal(Pfm3Param id);
Pfm3Param pfm3ParamFromOrdinal(uint16_t ordinal);
```

The ordinal is a dense index over
[engineBlocks](../firmware/src/app/engine/pfm3/Pfm3ParamTable.cpp#L421):

- `ordinal = blockStart[block] + element * fieldCount + field`;
- independent of the flat preset index;
- therefore covers StepSeq, which has no flat index.

The current ordinals are:

| Block | Ordinals |
|---|---|
| Engine1 | 0..3 |
| Engine2 | 4..7 |
| Mod (IM/Velo) | 8..19 |
| OscMix | 20..31 |
| Osc | 32..55 |
| EnvTime | 56..79 |
| EnvLevel | 80..103 |
| EnvCurve | 104..127 |
| Matrix | 128..175 |
| Performance | 176..179 |
| LfoOsc | 180..191 |
| LfoPhase | 192..194 |
| LfoEnv1 | 195..198 |
| LfoEnv2 | 199..202 |
| LfoSeq | 203..206 |
| MidiCurve | 207..212 |
| StepSeq | 213..244 |

The six IM parameters used by the web page are the `Mod` block, field 0:

```text
IM1 = 8, IM2 = 10, IM3 = 12, IM4 = 14, IM5 = 16, IM6 = 18
```

### Common/shared parameter ordinals

The arp, effects and preset-name parameters live in `TimbreSharedParams`, not
in the engine blocks. They get their own contiguous ordinal range starting at
`PFM3_COMMON_BASE = 1000` ([Pfm3Param.h](../firmware/src/app/engine/pfm3/Pfm3Param.h)).
The mapping helpers are
[commonParamFromOrdinal()](../firmware/src/app/engine/pfm3/Pfm3ParamTable.cpp),
`commonParamOrdinal()`, `commonParamIndex()` and `commonParamByIndex()`.

| Block | Ordinals | Fields |
|---|---|---|
| Arp1 | 1000..1003 | Clock, BPM, Direction, Octave |
| Arp2 | 1004..1015 | Pattern, Division, Duration, Latch, Usr1..4, Seed, Swing, Groove, Humanize |
| ArpPattern | 1016..1143 | 4 patterns x 16 steps x {state, action} |
| Effect1 (FX1) | 1144..1147 | Type, P1, P2, Gain |
| Effect2 (FX2) | 1148..1151 | Type, P1, P2, Gain |
| PresetName | 1152..1163 | 12 chars |

The common ordinals are contiguous from 1000; `ord - 1000` is the compact
common index. Ordinals `245..999` are reserved for future engine parameters.
`param set`/`param get` and `dump <timbre>` cover engine and common ordinals;
`E` events are emitted for both.

`StepSeq` (`213..244`) is the LFO step sequencer, not the arpeggiator; the
arpeggiator is entirely in the common range.

### External setter ([Preenfm3EngineMidi.cpp](../firmware/src/app/engine/pfm3/Preenfm3EngineMidi.cpp))

[setPfm3ValueFromExternal(paramId, value)](../firmware/src/app/engine/pfm3/Preenfm3EngineMidi.cpp#L86)
is the console/UI write path:

- validates the block;
- requires a valid flat preset index;
- writes the preset and propagates
  [propagateNewEngineParamValueFromExternal()](../firmware/src/app/synth/SynthState.h#L271);
- therefore takes the same clamping/apply path as a MIDI CC.

Because it requires a flat index, it rejects StepSeq parameters (`0xFFFF`).
The `param set`/`s` path has the same limitation.

## Parameter addressing and values

### Ordinals vs parameter ids

- The **ordinal** is the compact protocol address: engine params `0..244`,
  common params `1000..1163` (see [Common/shared parameter ordinals](#commonshared-parameter-ordinals)).
- `245..999` are reserved for future engine parameters.
- The [Pfm3Param](../firmware/src/app/engine/pfm3/Pfm3Param.h#L45) id is the
  internal block/element/field encoding and is not used on the wire by the
  compact commands.
- There is no name/hex-id form on the wire; use the ordinal.

### Step indices

Every compact value is an unsigned 16-bit **step index**, not a float:

```text
if desc.step > 0:
    n = round((value - desc.min) / desc.step)
    n = clamp(n, 0, (desc.max - desc.min) / desc.step)
    value = desc.min + n * desc.step
else:
    n = round(value)
    value = n
```

Most PFM3 parameters have step 0.01, 0.1, 1.0 or 1/12. The step index is exact
on the descriptor grid and avoids decimal text parsing.

Examples:

- IM1 value 4.20 -> step 420;
- IM1 value 16.00 -> step 1600;
- OSC frequency step 1/12 -> value 1.0 is step 12.

## Protocol

### Framing

- Commands are ASCII lines terminated by `\n`; `\r` is ignored.
- The command word is case-insensitive; arguments keep their case.
- Maximum line length is 128 characters. Overflow returns
  `ERR line too long, 128 max`.
- Responses are lines. A command response ends with `OK` or an `ERR ...` line.
- Unsolicited events are lines starting with `E `.
- Only `d`/`dump` (targets that carry records), `wave`, `push`, `pull`, `rblock`,
  `ps` and `pc` switch to a binary body.
- There is no watch/subscription state: events are broadcast while the CDC port
  is open.

`OK` and `ERR` are the command terminators. `E` lines can interleave with
command responses; a host must dispatch them separately.

`N` lines announce a state change (preset loaded, engine changed, preset
renamed); a host must dispatch them separately too, before looking at a pending
command response. See [State notifications](#state-notifications).

A cancelled transfer is terminated by `ERR cancelled` instead of `OK`; see
[Cancelling a transfer](#cancelling-a-transfer).

### Command reference

| Command | Shortcut | Meaning |
|---|---|---|
| `help` | - | help |
| `status` | - | firmware, engines, mode, timbre, preset, USB audio |
| `stats` | - | audio CPU, voices |
| `ps` | `shot` | screenshot, raw RGB565 |
| `pc` | - | screenshot, compressed RLE |
| `wave <target> <bytes>` | - | push a user oscillator/envelope table |
| `write <target>` | - | write one user oscillator/envelope table to SD |
| `seq ...` | - | read and edit sequences, patterns and transport, see [Sequencer](#sequencer) |
| `dump <target>` | - | dump engine params, text blocks or user tables |
| `param set [timbre] <ord> <step>` | `s` | set one engine or common parameter |
| `param get [timbre] <ord>` | `g` | get one engine or common parameter |
| `ui button <1-12\|19>` | - | press a front-panel button (1..6 bottom row, 7 Menu, 8/9 previous/next instrument, 10 Mixer, 11 Edit, 12 Sequencer, 19 Back) |
| `ui encoder <1-6> <ticks>` | - | turn an encoder by a signed number of ticks |
| `ls [path]` | `sdls` | list a directory (default: cwd; `sdls` defaults to `0:/samples`) |
| `cd [path]` | - | change the working directory (`cd` alone: `0:/`) |
| `pwd` | - | print the working directory |
| `del <path>` | - | delete a file (use `rmdir` for directories) |
| `rename <from> <to>` | - | rename or move a file |
| `mkdir <path>` | - | create a directory |
| `rmdir <path>` | - | remove an empty directory |
| `push <remote> <bytes>` | - | upload a file to SD, then send `bytes` raw bytes |
| `pull <path>` | - | download a file from SD (`PULL <bytes>` then raw bytes) |
| `rblock <offset> <length> <target>` | - | read one block of a file, of the firmware, of the screen, of a `dump` or of a folder list, see [Block read](#block-read) |
| `sdprof [on\|off\|reset]` | - | worst FatFs call durations (latency, since reset) |
| `sdbench [mb] [chunk_kb] [keep]` | - | SD write+read throughput test |
| `sdsize` | - | card capacity, filesystem size, used and free space |
| `usbbench rx\|tx <kb>` | - | USB console throughput test, one direction |
| `usbdrops [reset]` | - | counters for the USB audio paths |
| `firmware dump` | - | send the running firmware as a flashable `.bin` |
| `firmware flash` | - | reboot into the bootloader and flash `0:/FIRMWARE.BIN` |

`firmware flash` writes a marker in an RTC backup register and resets; the
bootloader verifies `0:/FIRMWARE.BIN` against `0:/FIRMWARE.CRC` and flashes it.
See [firmware_update.md](firmware_update.md). The firmware itself does not read
or validate the image.

`firmware dump` streams the application image; see
[Firmware image dump](#firmware-image-dump).

`dump` always requires an explicit target. The targets are described in
[Binary dump](#binary-dump). `param set`/`param get` keep the optional 1-based
`[timbre]`; when omitted, the current timbre is used.

`param set` and `param get` are the canonical forms; `s` and `g` are shortcuts.
The old `param set <name|id> <float>` form (names, hex ids and float values) is
removed.

`param dump` was removed: it returns `ERR param dump removed, use dump`.
`param watch` and `param unwatch` also no longer exist:
`ERR watch removed, use dump`.

### Sequencer

[cmdSeq()](../firmware/src/platform/usb/usb_console.cpp#L2769) handles every
`seq` subcommand. `n` is a sequence (`1..32`), `t` an instrument (`1..6`), `p` a
pattern (`1..16`).

| Command | Effect |
|---|---|
| `seq dump song` | tempo, clock, swing, tracks and sequences |
| `seq dump pattern [p]` | one pattern, or all 16 |
| `seq dump steps <n>` | the steps of one sequence, binary |
| `seq push steps <n>` | replace the steps of one sequence, binary |
| `seq set tempo <10..255>` | tempo, refused with the external clock |
| `seq set clock int\|ext` | clock source |
| `seq set swing <0..66>` | swing |
| `seq set bars <n> <1\|2\|4>` | length of a sequence |
| `seq set res <n> <16\|32>` | steps per bar of a sequence |
| `seq set track <t> <n>` | sequence played by an instrument, also stored in the current pattern |
| `seq set mute <t> <0\|1>` | mute an instrument |
| `seq set pattern <p> <s1> .. <s6>` | the six sequences of a pattern, applied at once if it is current |
| `seq set next <p> <n>` | pattern played after pattern `p` (`p` itself = loop) |
| `seq set loop <p> <1..4>` | plays of pattern `p` before going to its next one |
| `seq set change now\|bar\|seq` | when a selected pattern takes over while playing |
| `seq select <p>` | make a pattern current, following `change` |
| `seq clear <n>` | empty a sequence |
| `seq play` / `seq stop` | start, or stop without rewinding |

Every command ends with `OK`, or `ERR seq, try help` for a bad subcommand or
value. Edits are made in RAM: save the sequence from the device menu to keep
them on the SD card.

`seq dump song` answers one line per item:

```text
tempo <bpm>
clock int|ext
swing <0..66>
running 0|1
pattern <p>
name <sequence file slot name>
change bar|now|seq
T <t> <n> <muted>              x 6
S <n> <bars> <res> <used>      x 32
OK
```

`seq dump pattern` answers `P <p> <s1> <s2> <s3> <s4> <s5> <s6> <name> <next> <loops>` lines.
`<name>` is the index of the name shown on the device: 0 Main, 1..3 Verse1..3,
4..5 Chorus1..2, 6 Bridge, 7 Break, 8 Fill, 9 Drop, 10 Alt, 11 Outro, 12 End,
13 Var, 14 Spare, 15 Empty.

Steps transfer, in both directions 128 steps of 8 bytes:

```text
> seq dump steps 1
< SEQ 1 <bars> <res> 1024
< <1024 bytes>
< OK

> seq push steps 1
< PUSH 1024
> <1024 bytes>
< OK
```

| Byte | Meaning |
|---|---|
| 0 | gate 1..100 % of a step (0 = full), bit 7 = tie with the previous step |
| 1 | probability 1..100 % (0 = always) |
| 2 | velocity 1..127 |
| 3..5 | up to 3 MIDI notes, 0 = none |
| 6 | micro-timing 0..99 % of a step |
| 7 | ratchet 1..4 (0 = 1), bit 7 = slide into the next step |

A sliding step is not released before the next step's note starts, so the
TB-303 (and a mono instrument with legato) does not retrigger. With an empty
next step it has no effect. In the Steps page, turn End past 100 % to set it.

The push goes through
[writeSequence()](../firmware/src/app/midi/Sequencer.cpp#L1009): notes are
packed to the front, out-of-range values are clamped, a step without notes is
cleared, and the instruments playing the sequence release their notes. It does
not change the length or resolution (`seq set bars` / `res`). A push that
stalls for 1 s returns `ERR cancelled`.

[seq.py](../scripts/seq.py) converts a sequence to and from readable text:

```sh
./scripts/seq.py song
./scripts/seq.py pull 1 bass.txt
./scripts/seq.py push 1 bass.txt
./scripts/seq.py cmd seq play
```

### SD navigation and file upload

The console keeps a working directory, starting at `0:/`. All relative paths
(`ls`, `cd`, `del`, `push`) are resolved against it; `.` and `..` are supported
and paths never escape the root.

Names are **8.3 only** (long file names are disabled): a base of at most 8
characters, an extension of at most 3, and **no spaces**. `ls` shows the short
(upper-case) name stored on the card.

`ls [path]` lists a directory (default: the cwd). Each entry is one line:
`d <name>/` for a directory or `f <name> <size>` for a file, followed by `OK`.
`sdls` is an alias and, with no argument, defaults to `0:/samples`. A large
directory is streamed in batches across several console task passes.

`cd [path]` changes the cwd (`cd` alone goes to `0:/`); `pwd` prints it.
`del <path>` removes a **file** (directories are rejected with
`ERR not a file, use rmdir`); on failure it returns `ERR unlink fr=<n>`.
`rename <from> <to>` renames or moves a **file** and returns `OK`. It never
overwrites: an existing target gives `ERR rename fr=8`, a missing source
`ERR rename fr=4`, a directory `ERR not a file`. Paths cannot contain spaces.
`mkdir <path>` creates a directory (single level: the parent must exist);
failure returns `ERR mkdir fr=<n>`. `rmdir <path>` removes an **empty**
directory; a file returns `ERR not a directory` and a non-empty directory
returns `ERR rmdir fr=<n>`.

`push <remote> <bytes>` uploads a file to the SD card:

```text
push 0:/samples/kick.wav 12345
PUSH 12345\n
<exactly 12345 raw bytes>
OK\n
```

The file is created or overwritten. The payload is written to `PFM3.TMP` in the
same directory as the target and only renamed onto the target once every byte
has arrived, so a cancelled or failed upload leaves the previous version of the
file untouched. On a write error, a 1 s idle timeout or an oversized request the
temporary file is removed and the response is `ERR ...`. An invalid 8.3 target
name is rejected up front (`ERR invalid name, 8.3 only`) rather than after the
whole upload. The maximum upload is 32 MB. After a successful upload or a `del`,
the engines are notified with `notifyFileChanged(type, path)` — where `type` is
Added, Deleted or Updated and `path` is relative to the volume root (e.g.
`samples/kick.wav`) — so e.g. the PreenSamp sample browser rescans its folder
and reloads the file it currently has open, without a reboot.

**Throughput.** `push` stages data in a 4 KB buffer in `.ram_d2c` and only
calls `f_write()` once the block is full, so FatFs takes its direct
multi-sector path and the SD layer issues one CMD25 burst instead of one
single-block CMD24 per 512-byte sector. Measured end to end with
[scripts/push_bench.py](../scripts/push_bench.py): **~486 KB/s**, up from
~250 KB/s before.

The win comes from the sector-aligned staging buffer, not from the CDC RX FIFO
size. Measured with the same 4 KB push, varying `CFG_TUD_CDC_RX_BUFSIZE`:

| RX FIFO | push rate |
|---|---|
| 8192 B | 486 KB/s |
| 4096 B | 490 KB/s |
| 2048 B | 486 KB/s |
| 1024 B | 488 KB/s |
| 512 B | 475 KB/s |
| 256 B | 470 KB/s |

So the FIFO size is almost irrelevant once writes are aligned; 1024 B was kept
as a cheap safety margin. The FIFO storage lives in `.ram_d2`, so none of it
costs DTCMRAM.

The rate is the sum of two serialised costs, not a link limit: the device
receives at ~703 KB/s (`usbbench rx`) and writes to the card at ~1200 KB/s
(`sdbench`), but it can only do one at a time in the main loop, so
`1/(1/703 + 1/1200)` ≈ 443 KB/s. Going faster needs the SD write to stop
blocking the loop, i.e. an asynchronous `disk_write`, which is a driver change.

`pull <path>` downloads a file from the SD card (the mirror of `push`):

```text
pull 0:/samples/kick.wav
PULL 12345\n
<exactly 12345 raw bytes>
OK\n
```

The host reads the `PULL <bytes>` header, then consumes exactly that many raw
bytes, then expects `OK`. On a missing file it returns `ERR open`; a read error
mid-stream returns `ERR read`. `push` and `pull` are mutually exclusive and
return `ERR busy` while the other is active.

### Block read

`rblock` (read block, console version 13) reads one small piece. The host asks for
each block, so there is never more than one reply on its way:

```text
rblock <offset> <length> <target>\n
```

| Field | Meaning |
|---|---|
| `offset` | first byte to read, decimal, from 0 |
| `length` | number of bytes, **1 to 960** |
| `target` | what to read, see below. It goes up to the end of the line |

| Target | Bytes |
|---|---|
| a path starting with `0:/` | the file, as `pull` sends it |
| `ls <path>`, with a path starting with `0:/` | the text that `ls <path>` sends, without the final `OK` line |
| `firmware` | the body of `firmware dump` |
| `shot` | the raw screenshot: the 153,600 bytes that `ps` sends after its `SHOT` line |
| `dump <n>`, with `n` from 1 to 6 | the parameters of an instrument: the 4-byte records that `dump <n>` sends after its `D` line. Ignore a record with the ordinal 65535 |
| `dump <n>`, with `n` from 21 to 26, 31 to 34 or 41 to 46 | what `dump <n>` sends after its `D` line: 4 characters for the name, then the samples as little-endian floats |

Reply:

```text
B <offset> <count> <total> <crc>\n
<count raw bytes>OK\n
```

- `count` is `min(length, total - offset)` and `total` the full size of the target.
- `crc` is the CRC-32 of the `count` bytes, in 8 uppercase hex digits. Same CRC as
  `firmware dump`.
- At the end of the target or after it, and for an empty file, `count` is 0 and `crc`
  is `00000000`. This is not an error.
- Nothing can be inserted between `B` and the end of `OK\n`: the reply, 1008 bytes at
  most, is written in one go in the TX FIFO (1024 bytes). This is why `length` stops
  at 960.

| Error | When |
|---|---|
| `ERR args` | bad number, `length` outside 1 to 960, unknown target |
| `ERR path too long` | 128 characters at most |
| `ERR open fr=<n>` | the file cannot be opened |
| `ERR read fr=<n>` | the card could not be read |
| `ERR opendir fr=<n>`, `ERR readdir fr=<n>` | `ls` only: the folder cannot be opened or read |
| `ERR dump target` | the table does not exist (firmware without PFM3) |
| `ERR busy` | `shot` only: the screen was being drawn for more than 500 ms |

Examples. `0:/hi.txt` has 6 bytes, `hello` and a newline:

```text
> rblock 0 448 0:/hi.txt
< B 0 6 6 363A3020
< hello
< OK
> rblock 6 448 0:/hi.txt
< B 6 0 6 00000000
< OK
```

There is no open, close or cancel: any offset can be asked, in any order, again if
needed, with other commands in between. To stop, stop asking.

`E` and `N` lines are held until no `rblock` has been received for 200 ms, then sent
with the latest values. One that was already on its way can still come before the first
`B`.

**Screenshot.** The screen of the synth stays still from the first `shot` block, so that
all the blocks show the same image. It moves again after the last block, after another
`rblock` target, or after 1 second without `rblock`: start again from 0 if a transfer
stopped longer than that.

**Parameters.** The values of `dump 1` to `dump 6` are read when each block is asked. A
value that changes meanwhile also comes as an `E` line, and a new preset or engine as an
`N` line. `total` can change with the engine.

**Folder list.** The synth keeps 4 KB of text, about 200 files. For more, it reads the
folder again: if a file is added or deleted meanwhile, the list can be wrong. Start again
if `total` changes.

`processBlock()` in [usb_console.cpp](../firmware/src/platform/usb/usb_console.cpp)
does not keep the file open: `loadFileBlock()` reads 4 KB in `sdIoBuf` and closes it. `loadListBlock()` does the same for a folder.
These 4 KB are used for 1 second at most, and forgotten when any other command arrives.

**For the host.** `pull`, `firmware dump` and `dump` are faster: prefer them where they
work. `rblock` is for the hosts that lose data when about 1 KB is waiting to be read,
such as Chrome on macOS. There:

- ask for 448 bytes: macOS stores each `0xFF` byte twice;
- wait for the whole reply, and check `offset`, `count` and `crc` before the next one;
- on a bad CRC or a timeout of 1 second, drop what was received and ask for the same
  block again;
- stop if `total` changes during the transfer.

### SD benchmark

`sdbench [mb] [chunk_kb] [keep]` measures **sustained** SD throughput, as opposed
to `sdprof`, which records the **worst latency** of individual FatFs calls.
Defaults are 3 MB and 4 KB chunks; `mb` is 1..64, `chunk_kb` is 1..4 (the
`.ram_d2c` chunk buffer is 4 KB), and `keep` leaves the file on the card.

```text
> sdbench
< SDBENCH start: 3072 KB, chunk 4.0 KB, file 0:/SB3F2A1C.BIN
< W 128 KB/3072 KB in 118 ms (1085 KB/s)
< W 256 KB/3072 KB in 231 ms (1108 KB/s)
...
< W 3072 KB/3072 KB in 2760 ms (1113 KB/s)
< R 128 KB/3072 KB in 108 ms (1185 KB/s, +72 vs write)
< R 256 KB/3072 KB in 209 ms (1226 KB/s, +113 vs write)
...
< R 3072 KB/3072 KB in 2540 ms (1209 KB/s, +96 vs write)
< SDBENCH write 3072 KB in 2760 ms (1113 KB/s)
< SDBENCH read 3072 KB in 2540 ms (1209 KB/s, +96 vs write)
< SDBENCH crc ok, chunk 4.0 KB
< SDBENCH worst chunk: write 9 ms, read 7 ms; slow chunks (>=40 ms): 0 write, 0 read
< OK
```

- The file is `SB` + 6 random hex digits + `.BIN` in the current directory,
  created with `FA_CREATE_ALWAYS`, so a name collision just overwrites it.
- The content is PRNG bytes (xorshift32, seeded from the hardware RNG), so the
  card cannot compress or de-duplicate it. CRC-32/ISO-HDLC is accumulated over
  the bytes written and over the bytes read back; the two must match.
- The volume comes first and the rate is the derived figure: `3072 KB in
  2760 ms (1113 KB/s)` is read as "moved 3072 KB, took 2760 ms, which is
  1113 KB/s". Every value carries its unit, so no field has to be counted by
  position.
- `W`/`R` are the write and read passes; `<done>/<total>` is cumulative and
  `<ms>` is the elapsed time since that pass started, so the rate in
  parentheses is the average over that whole window, not an instantaneous rate.
- `(+N vs write)` is the read rate minus the final write-pass average, so a
  positive number means reads are faster. It appears only on `R` lines, once
  the write pass is known.
- The four `SDBENCH` summary lines give the total moved and duration of each
  pass with its rate, the CRC verdict, the chunk size, and the worst
  single-chunk latency of each pass. Each pass ends when its last chunk
  completes, so the file close is not counted in either figure.
- `slow chunks` counts chunks that took 40 ms or more — the same threshold
  `sdprof` uses, i.e. long enough to starve the sample stream.
- Only one chunk is transferred per console pass, so the UI, MIDI and the audio
  path keep running: a 4 KB chunk costs a few ms of main-loop latency, not the
  whole benchmark.
- The file is deleted at the end unless `keep` is given. A cancelled benchmark
  (`0x18`) also deletes it, so it never leaves 3 MB behind.
- Errors: `ERR open fr=<n>`, `ERR write fr=<n>`, `ERR read fr=<n>`, or `ERR
  write` / `ERR read` for a short transfer. `ERR busy` while a `push`, `pull`,
  `ls` or `dump` is active.

The buffer lives in non-cacheable `.ram_d2c` next to the other FatFs buffers, so
no cache maintenance is needed. Writes go out as CMD25 multi-block bursts
regardless of the chunk size; the chunk mainly bounds how long one pass blocks.

### SD size

`sdsize` reports the card capacity, the filesystem size, and how much of it is
used and free. It takes no argument.

```text
> sdsize
< SDSIZE volume 29.7 GB used 1.2 GB free 28.5 GB (96.0% free)
< SDSIZE card 29.8 GB, fat32, cluster 32.0 KB, 933952 free clusters
< SDSIZE scan 12 ms
< OK
```

- `volume` is the FatFs data area: `(n_fatent - 2) * csize * 512` bytes. It is
  slightly smaller than the card because it excludes the reserved sectors, the
  FAT copies and the root directory area.
- `card` is the physical capacity from `disk_ioctl(GET_SECTOR_COUNT)`, i.e.
  `LogBlockNbr * 512`. It is a cached value, so it costs no SPI traffic.
- `used` is `volume - free`, and `free` comes from `f_getfree()`. Both are
  derived from the cluster count, so `free` moves in cluster-sized steps and
  `used` includes the allocation slack of every file.
- The `(nn.n% free)` figure is free over volume, rounded to one decimal.
- `scan` is how long `f_getfree()` took. On **FAT32** the mount reads FSInfo, so
  the count is already known and the call returns immediately. On **FAT16/12**
  there is no FSInfo, so the first call walks the whole FAT through the shared
  512-byte window, one sector at a time over SPI: expect a few hundred ms on a
  2 GB card, longer on a card with small clusters and many clusters. The result
  is then cached in `USERFatFS.free_clst` and later calls are instant.
- Because that scan is a single blocking FatFs call, `sdsize` is not a state
  machine like `sdbench`: the main loop is stalled for the duration of `scan`.
  Run it when nothing else is streaming from the card. It returns `ERR busy`
  while a `sdbench`, `push`, `pull`, `ls` or `dump` is active.
- A filesystem error returns `ERR getfree fr=<n>`.

### USB benchmark

`usbbench rx|tx <kb>` measures the CDC-ACM console link, one direction per run.
Both arguments are mandatory: `rx` is host-to-console, `tx` is console-to-host,
and `<kb>` is the payload size in KB (1..16384). There is no default and no
combined mode, so each direction gets an uncontaminated run.

```text
> usbbench rx 512
< USBBENCH rx 512 KB (host->console), send the bytes now
< RX 128 KB/512 KB in 187 ms (684 KB/s)
< RX 256 KB/512 KB in 372 ms (688 KB/s)
< RX 384 KB/512 KB in 557 ms (690 KB/s)
< RX 512 KB/512 KB in 728 ms (703 KB/s)
< USBBENCH host->console 512 KB in 728 ms (703 KB/s)
< USBBENCH ep 32 B bulk, full speed
< USBBENCH crc 1A2B3C4D (check what the host sent)
< USBBENCH worst gap 4 ms; stalls (>=10 ms): 0
< OK
```

```text
> usbbench tx 512
< USBBENCH tx 512 KB (console->host), read the stream now
< USBBENCH console->host 512 KB in 601 ms (851 KB/s)
< USBBENCH ep 32 B bulk, full speed
< USBBENCH crc 5E6F7A8B (check what the host received)
< USBBENCH worst gap 4 ms; stalls (>=10 ms): 0
< OK
```

- **The clock starts on the first byte actually moved**, not on the command, so
  the command round trip and the first USB frame are not charged to the result.
  The `rx` direction therefore starts by itself as soon as the host sends data.
- **`rx`** (host->console) counts bytes read from the CDC FIFO. Bulk is
  flow-controlled, so when the 256-byte RX FIFO fills the peripheral NAKs and
  the host retries; nothing is lost and the span includes every device-side
  stall.
- **`tx`** (console->host) ends when the TX FIFO is empty again. `tud_cdc_write()`
  only queues into the 1024-byte FIFO, so a full `tud_cdc_write_available()`
  proves the host has ACKed every packet. That is why the `tx` report has no
  progress lines: they would be interleaved into the payload stream and corrupt
  it. Only `rx` reports every 128 KB.
- **`worst gap` / `stalls`** are the longest interval with no byte moved and how
  many gaps reached 10 ms. For `rx` that is the device or bus stalling the
  host; for `tx` it is the FIFO full because the host is not draining it.
- **`USBBENCH ep`** reports the endpoint size the measurement ran on. There is
  deliberately no "% of theoretical maximum": a full-speed bulk channel is
  nominally capped at 19 packets per 1 ms frame (594 KB/s for 32-byte
  endpoints), but real hosts schedule more, and a measured 850-900 KB/s on a
  32-byte endpoint is normal. A percentage over 100% would be misleading.
- Durations below 10 ms print with one decimal (`1.7 ms`), so a small payload
  still gives a meaningful rate.
- **The CRC is reported, not judged.** The device cannot know what the host
  meant to send, so the host compares. `scripts/usb_bench.py` does that for you.
- The figure depends on the USB audio mode and on MIDI traffic, because they
  share the bus. Measure in the mode you actually use.
- `ERR busy` while a `sdbench`, `sdsize`, `push`, `pull`, `ls` or `dump` is
  active, and those refuse while a usbbench runs.
- Cancelling: `tx` honours the `0x18` cancel byte. `rx` does not, because a
  payload byte cannot be told apart from a cancel byte; an `rx` run is abandoned
  through the 1 s idle timeout, like `push`.

The host side is [scripts/usb_bench.py](../scripts/usb_bench.py) (pyserial):

```sh
./scripts/usb_bench.py rx 512
./scripts/usb_bench.py tx 512 --repeat 5
```

It sends or receives the payload, verifies the device CRC against what it
actually moved, prints the device report and exits non-zero on a mismatch.

### Cancelling a transfer

Every long transfer can be abandoned by the host without waiting for it to
finish. The console returns to the command parser and closes whatever file or
directory it had open.

**Device to host** (`pull`, `dump`, `ls`, `ps`, `pc`, `sdbench`, `usbbench tx`):
send a single `0x18` (CAN) or `0x03` (Ctrl-C) byte. It is not a line and takes
no `\n`. The console detects it with a non-destructive peek, so a command
pipelined right behind the cancel byte stays queued and runs afterwards. The
reply is:

```text
ERR cancelled\n
```

Any body bytes already queued in the device TX FIFO are delivered before that
line, so the host must keep reading and discard everything up to and including
the `ERR cancelled` line. The promised `PULL <bytes>` count is not reached and
no `OK` follows. Latency is one main-loop pass, well under 1 ms.

The cancel byte is ignored when no device-to-host transfer is active, so it is
always safe to send.

**Host to device** (`push`, `wave`): stop sending payload bytes. A payload byte
cannot be distinguished from a cancel byte, so there is no in-band marker. The
console times out after `kIdleMs` (1 s) of silence, deletes the temporary file
and replies `ERR cancelled`. Bytes already in flight are drained and discarded
for 100 ms, so the host must wait for `ERR cancelled` before sending another
command.

**Any direction, immediately**: clear DTR. The 1 -> 0 edge runs the same cleanup
and needs no timeout, but it also clears the line buffer and the parameter-event
state, so the host must re-send `d <timbre>` after reconnecting.

The same cleanup runs on a stalled `drainOutput()`; when the host has stopped
reading the error line cannot be delivered and the reset is silent.

### Firmware image dump

```text
firmware dump\n
```

Response:

```text
FW <bytes> <version>\n
<bytes raw bytes>
C <crc32>\n
OK\n
```

- The body is the application flash image starting at `0x08020000`, exactly
  what `objcopy -O binary` produces for the ELF, so the host can save it and
  flash it back with
  `st-flash --reset write p3_<version>.bin 0x08020000`.
- `<version>` is `PFM3_FIRMWARE_VERSION` (for example `v1.99`), so the host can
  name the file without asking `status`.
- The size is derived at runtime from the linker symbols `_sidata`, `_sdata`
  and `_edata`: `(_sidata - 0x08020000) + (_edata - _sdata)`. A device running a
  smaller image therefore never dumps stale bytes from the tail of the sector.
- `<crc32>` is CRC-32/ISO-HDLC over the body, the same value the bootloader
  expects in `0:/FIRMWARE.CRC` (see
  [pfm3Crc32Update()](../preen_lib/include/FirmwareUpdate.h#L68)). It is
  computed while streaming, not in a pre-pass, so it arrives as a trailer.
- The bytes are read straight from flash with no RAM buffer.
- A cancel byte (`0x18`) aborts the dump like any other device-to-host stream;
  see [Cancelling a transfer](#cancelling-a-transfer).

To install the image through the bootloader instead, write the body as
`0:/FIRMWARE.BIN` and the `C` value as text (`1A2B3C4D`) into
`0:/FIRMWARE.CRC`, then send `firmware flash`.

### State notifications

```text
N <kind> <timbre>\n
```

| Kind | Fires when |
|---|---|
| `load` | a preset was loaded into the timbre (preset load, new preset, DX7 patch, or a mixer load for every timbre) |
| `engine` | the engine of the timbre was changed from the Mixer |
| `name` | the preset name was committed |

`<timbre>` is 1-based. There is no payload: the host refetches what it needs.

```text
N load 1
N engine 2
N name 3
```

What the host should do:

- `load` — re-run `d <timbre>` (engine and common parameters all changed) and
  refresh the timbre name from `d 10`.
- `engine` — re-run `d <timbre>`. If the new engine is not PFM3, drop the
  cached parameters for that timbre: no `E` events will follow for it.
- `name` — re-run `d 10`.

**A preset load does not emit a burst of `E` events.** The engine blob is
copied straight into the engine, so none of the parameter-change callbacks run.
The `load` notification is the only signal; a host that ignores it keeps stale
values indefinitely. Pending `E` events for the loaded timbre are dropped at
the same time, so a host never sees a mix of old and new values.

`N` lines are unsolicited and can interleave with command responses, like `E`
lines. A host must dispatch them separately, and before checking whether a
pending command has completed.

### Events

```text
E <timbre> <ord> <step>\n
```

Example (timbre 1, IM1, step 420):

```text
E 1 8 420
```

`<timbre>` is 1-based. Events are broadcast for every PFM3 timbre, so an editor
can watch a timbre that is not the device's current one; it should ignore
events whose timbre it is not displaying. `<ord>` is an engine ordinal
(`0..244`) or a common ordinal (`1000..1163`).

Events are coalesced per `(timbre, ordinal)`: if a parameter changes several
times before the consumer runs, only the latest value is sent.

Events are only produced for PFM3 timbres, and only for changes made through a
parameter setter. A preset load replaces the whole engine blob without going
through those setters, so it produces no events at all — see
[State notifications](#state-notifications).

### Binary dump

```text
d <target>\n
dump <target>\n
```

`d` with no target returns `ERR dump target`. Target ranges:

| Target | Header | Body |
|---|---|---|
| `1..6` | `D <timbre> <count> preset` | `count` 4-byte records (engine + common) |
| `7..9` | - | `ERR reserved` |
| `10` | `D 10 6 text` | six `T <timbre> <engine> <preset>` lines |
| `11` | `D 11 117 text` | `M` mixer/instrument lines |
| `12` | `D 12 27 text` | `G` global lines |
| `13` | `D 13 <count> text` | `V <timbre> <level_dB> <gr_dB>` meter lines (silent instruments dropped) |
| `21..26` | `D <target> <count> wave` | `name[4]` + `count` float32 LE samples |
| `31..34` | `D <target> <count> env` | `name[4]` + 64 float32 LE samples |
| other | - | `ERR dump target` |

Preset dump (`d 1..6`):

```text
D <timbre> <count> preset\n
<ordinal:u16 little-endian><step:u16 little-endian>   x count
OK\n
```

- `<count>` is
  [pfm3EngineParamCount()](../firmware/src/app/engine/pfm3/Pfm3ParamTable.cpp)
  plus `commonParamCount()` (currently 245 + 164 = 409), so the body is 1636
  bytes.
- Records cover both engine ordinals (`0..244`) and common ordinals
  (`1000..1163`); the ordinal field is carried explicitly so hosts key by id.
- There is no separate arp section: the arp scalars and the 4 user patterns are
  ordinary common ordinals (`1000..1143`).
- A full preset dump is about 1660 bytes on the wire.
- Only PFM3 timbres can be dumped; a non-PFM3 timbre returns
  `ERR not pfm3` (`ERR timbre` for out-of-range).

Text dump (`d 10`, `d 11`, `d 12`):

- The body is `count` newline-terminated ASCII lines, then `OK`.
- `10`: `T <timbre> <engine> <preset>`.
- `11`: `M` lines for the mixer and the six instrument records.
- `12`: `G` lines for the MIDI/global settings.

User table dump (`d 21..26`, `d 31..34`):

- The body is the 4-byte name, then the samples as little-endian float32,
  then `OK`.
- Waveform indices `21..26` map to user oscillators 1..6; the sample count is
  the current table size.
- Envelope indices `31..34` map to user envelopes 1..4; the count is 64.

Errors:

- `ERR dump target` for a missing, reserved-range or unknown target;
- `ERR reserved` for `7..9`;
- `ERR not pfm3` / `ERR timbre` for preset dumps.

The firmware streams the body in batches using the 512-byte Writer; it does
not build a second copy of the dump.

### Get response

```text
g [timbre] <ord>\n
```

Response:

```text
V <timbre> <ord> <step>\n
OK\n
```

`<timbre>` is 1-based, including when it was omitted and resolved to the
current timbre. `g` reads all engine ordinals (including StepSeq) and all
common ordinals (`1000..1163`).

Errors: `ERR usage: g [timbre] <ord>`, `ERR timbre`, `ERR param`,
`ERR not pfm3`.

### Set response

```text
s [timbre] <ord> <step>\n
```

The response is `OK\n`. If the value actually changed, the normal broadcast
`E <timbre> <ord> <step>` follows. If the value is unchanged, no event is
emitted. Common ordinals (`1000..1163`) are settable: arp/FX via
`applyCommonParam()`, preset-name chars via `applyPresetNameChar()`.

Errors:

- `ERR usage: s [timbre] <ord> <step>` for bad syntax;
- `ERR timbre` when the timbre is outside `1..6`;
- `ERR param` for an unknown ordinal or a parameter that cannot be set through
  the external setter (currently StepSeq);
- `ERR not pfm3` when the selected timbre is not a PFM3 engine.

### Status

```text
t\n
```

Example:

```text
firmware v1.99
console version 13
engines PFM3 SAMP YDX7 R909 B303 JP8K
mode mixer
timbre 1
preset Lead Unison
usb_audio 2/6 16b
OK
```

`console version` is the console protocol version, the same number as the
header of `help`. A host can handshake on a single `status`.

`engines` lists the engines compiled in this firmware, separated by spaces, in the
order of `EngineList.def`. The first one is the default engine. The names are those of
`dump 10`:

| Name | Engine |
|---|---|
| `PFM3` | preenfm3 |
| `SAMP` | PreenSamp |
| `YDX7` | DX7 |
| `R909` | 909 |
| `B303` | 303 |
| `JP8K` | JT8000 |
| `WAVE` | PreenWave |
| `BYOS` | BYOS |
| `MINI` | FMini |

Before console version 13, there is no `engines` line.

### Stats

```text
u\n
```

Example:

```text
cpu_pct 5.6
voices 0
OK
```

`cpu_pct` is the audio CPU meter from `Synth::cpuUsage_`; it does not include
main-loop or USB console work.

### Screenshot

```text
ps\n      (alias: shot)
```

Response:

```text
SHOT 240 320 rgb565be 153600\n
<153600 raw bytes>
OK\n
```

If DMA2D is busy, the console waits up to 500 ms and then returns `ERR busy`.
A screenshot can be abandoned mid-body with the cancel byte (`0x18`); see
[Cancelling a transfer](#cancelling-a-transfer).

### Compressed screenshot

```text
pc\n      (legacy alias: c)
```

Response:

```text
SHOT 240 320 rgb565rle\n
<count:u8><colour byte 0><colour byte 1>   repeated
OK\n
```

- `count` is 1..255; longer runs are split into multiple packets.
- The two colour bytes are the same bytes the raw stream would send for the
  run's first pixel. The host reconstructs the colour with
  `(byte0 << 8) | byte1`, exactly like the raw decoder.
- The body has no length field. The host counts decoded pixels; when 240 x 320 =
  76,800 pixels have been decoded, it reads the `OK` trailer.
- A live UI frame measured 153,600 bytes raw -> about 13,200 bytes compressed
  (8.6%, about 4,400 packets). Noisy screens can compress less; raw `ps`
  remains available.
- The encoder runs in the main loop, not the audio ISR, and does not allocate.

### Help

```text
h\n
```

The output is:

```text
preenfm3 console 13
- help
- status
- stats
- dump <target>
- param set [timbre] <ord> <step>  (s)
- param get [timbre] <ord>  (g)
- wave <target> <bytes>  push a user table
- write <target>
- seq dump song|pattern [p]|steps <n>
- seq push steps <n>  then 1024 bytes
- seq set tempo|clock|swing <value>
- seq set bars|res <n> <value>
- seq set track <t> <n> / mute <t> 0|1
- seq set pattern <p> <s1..s6>
- seq set next <p> <n> / loop <p> <1..4>
- seq set change now|bar|seq
- seq select <p> / clear <n> / play / stop
- ls [path] / sdls [path]  list a directory
- cd [path]  change directory
- pwd  print working directory
- firmware dump  send the running firmware as a flashable bin
- firmware flash  reboot to the bootloader and flash 0:/FIRMWARE.BIN
- del <path>  delete a file
- rename <from> <to>  rename or move a file
- mkdir <path>  create a directory
- rmdir <path>  remove an empty directory
- push <remote> <bytes>  upload a file, then raw bytes
- pull <path>  send a file to the host
- rblock <offset> <length> <target>  read one block of a file, firmware, shot, dump <n> or ls <path>
- sdprof [on|off|reset]  worst FatFs call durations
- sdbench [mb] [chunk_kb] [keep]  write+read throughput test
- sdsize  card size, used and free space
- usbbench rx|tx <kb>  USB console throughput test
- usbdrops [reset]  frames lost in the USB audio paths
- ui button <1-12|19>  press a front-panel button
- ui encoder <1-6> <ticks>  turn an encoder
- ps / shot  raw screenshot
- pc  compressed screenshot
- send 0x18 (CAN) to cancel a pull/dump/ls/shot
E <timbre> <ord> <step>  event stream
N <kind> <timbre>  state change (load/engine/name)
OK
```

### Wire examples

Set IM1 to 4.20 on the current timbre (assumed timbre 1 here):

```text
> s 8 420
< OK
< E 1 8 420
```

Set IM1 on timbre 2 explicitly:

```text
> s 2 8 420
< OK
< E 2 8 420
```

Read a parameter:

```text
> g 8
< V 1 8 420
< OK
```

Read timbre 2:

```text
> g 2 8
< V 2 8 420
< OK
```

Dump timbre 1:

```text
> d 1
< D 1 409 preset
< 1636 binary bytes
< OK
```

Dump timbre 2:

```text
> d 2
< D 2 409 preset
< 1636 binary bytes
< OK
```

## Parameter coverage

Current coverage of the compact protocol:

| Scope | `dump` target | `E` events | `param set` | `param get` |
|---|---|---|---|---|
| PFM3 engine params, any PFM3 timbre | `1..6` (245/245) | yes | 213/245 | 245/245 |
| Common: Arp + ArpPattern + FX1 + FX2 | `1..6` (ordinals 1000..1151) | yes | yes | yes |
| Common: preset name | `1..6` (ordinals 1152..1163) | no | yes | yes |
| Timbre names and engines | `10` | - | - | - |
| Mixer and instrument records | `11` | no | no | no |
| MIDI/global settings | `12` | no | no | no |
| User oscillators | `21..26` | - | `wave`/`write` | - |
| User envelopes | `31..34` | - | `wave`/`write` | - |
| Non-PFM3 timbres (DX7, 909, BYOS) | no | no | no | no |

Notes:

- The 32 StepSeq parameters (ordinals 213..244) are included in `dump` and
  `param get` but cannot be written by `param set`;
  [setPfm3ValueFromExternal()](../firmware/src/app/engine/pfm3/Preenfm3EngineMidi.cpp#L86)
  requires a flat preset index, and StepSeq has `flatBase = 0xFFFF`.
- Common/shared parameters use `context != 0` and are filtered out by
  [onEngineParamChange()](../firmware/src/platform/usb/usb_console.cpp#L325).
- Mixer/global values use different listener callbacks, which are no-ops in the
  console listener.
- `E` carries a 1-based timbre and is broadcast for every PFM3 timbre.
- The web page only displays the six IM ordinals, but the dump and event stream
  contain all engine ordinals.

## Web page

The page is
[scripts/preenfm3-console.html](../scripts/preenfm3-console.html). It is a
single self-contained HTML file using Web Serial.

### Requirements

- Chromium or Edge desktop with Web Serial.
- A secure context: serve it from `http://localhost`, for example:

```sh
python3 -m http.server --directory scripts 8000
```

- The console is available in all USB Audio modes (`0`, `1`, `2`).
- Only one host program can open the serial port at a time. Close the page
  before using a VST or another terminal.

### Connect

[openPort()](../scripts/preenfm3-console.html#L679):

1. calls `port.open({ baudRate: 115200 })`;
2. asserts DTR and RTS (`setSignals`);
3. creates the
   [ByteQueue](../scripts/preenfm3-console.html#L203), reader and writer;
4. starts [readLoop()](../scripts/preenfm3-console.html#L797) and
   [pumpLoop()](../scripts/preenfm3-console.html#L644);
5. calls [dumpParams()](../scripts/preenfm3-console.html#L814).

The filtered Connect uses the `0483:5723` VID/PID. "Show all ports" opens the
picker without a filter.

### Receive pipeline

```text
reader.read()
    -> readLoop()
    -> ByteQueue.push()
    -> pumpLoop()
    -> dispatchLine()
         -> "E ..."        -> handleEvent()
         -> dump header/body/trailer -> rawDump promise
         -> shot header/body/trailer -> rawShot promise
         -> other lines    -> pending command
         -> otherwise      -> log
```

[ByteQueue](../scripts/preenfm3-console.html#L203) provides
[readLine()](../scripts/preenfm3-console.html#L278) and
[readExactly()](../scripts/preenfm3-console.html#L298) and is the only byte
buffer. [pumpLoop()](../scripts/preenfm3-console.html#L644) is the single
consumer; while a dump or shot body is active it reads an exact byte count
instead of lines.

The page's dump state machine:

1. `D <timbre> <count>` -> set `dumpRemaining = count * 3`, state `body`;
2. [readExactly(dumpRemaining)](../scripts/preenfm3-console.html#L298) ->
   [parseDumpBody()](../scripts/preenfm3-console.html#L542);
3. state `ok`; the next line must be `OK`.

### Sending and coalescing

- [rawCommand(cmd)](../scripts/preenfm3-console.html#L444) sends a line and
  waits for `OK`/`ERR` (3 s default).
- [withLock()](../scripts/preenfm3-console.html#L466) serialises all commands.
- `param set`/`s` sets are coalesced per ordinal in `pendingSets`; only the
  latest value is sent while a set is in flight. Each set names the loaded
  timbre, so `param set <timbre> <ord> <step>` is sent.
- [handleEvent()](../scripts/preenfm3-console.html#L557) updates `paramValues`
  for every ordinal of the loaded timbre and ignores events for other timbres;
  only the six IM sliders are displayed.
- A slider being dragged ignores incoming events for that IM until release.

### UI

- Six IM sliders, ordinals `8,10,12,14,16,18`, step 0.01.
- A **Dump** button re-runs `d <timbre>`; the **Timbre** selector always sends
  a concrete `d <timbre>` (default `1`, no "current" option).
- Slider edits send `s <timbre> <ord> <step>` for the loaded timbre.
- Help/Status/Stats buttons send `h`/`t`/`u`; Screenshot sends `pc`
  (compressed).
- Auto status sends `t` every 2 or 5 seconds.
- The raw command input passes commands through; `pc`/`c`/`compressed` request
  a compressed screenshot, `ps`/`shot` a raw one, `d`/`dump <target>` a dump,
  and `wave`/`write` the table commands.
- [updateUI()](../scripts/preenfm3-console.html#L403) enables controls only
  while connected and a dump has loaded the parameter state.

### Screenshot

The Screenshot button uses `pc`; typing `ps` or `shot` requests the raw
format.
[takeScreenshot(compressed)](../scripts/preenfm3-console.html#L956) calls
[rawShot(cmd)](../scripts/preenfm3-console.html#L494) and
[pumpLoop()](../scripts/preenfm3-console.html#L644) dispatches on the `SHOT`
header:

- raw (`rgb565be 153600`):
  [readExactly(153600)](../scripts/preenfm3-console.html#L298) then
  [renderShot()](../scripts/preenfm3-console.html#L905);
- compressed (`rgb565rle`):
  [decodeRleShot()](../scripts/preenfm3-console.html#L925) reads 3-byte packets
  until 76,800 pixels, fills the RGBA image, then reads the `OK` trailer.

Both paths convert RGB565BE to RGBA and draw the 240x320 canvas. The Download
button exports the canvas as PNG.

## Editor / VST usage

A VST or standalone editor can open the CDC ACM port as a normal serial port
(COMx on Windows, tty on macOS/Linux) and use the compact protocol:

1. open the port and assert DTR;
2. send `d <timbre>`, read the `D` header, exactly `count*3` bytes, the `A <n>`
   line, `n*16` arp bytes, then `OK`;
3. fill the editor from the records;
4. send `s [timbre] <ord> <step>` for edits;
5. apply `E <timbre> <ord> <step>` events, ignoring timbres not displayed;
6. dispatch `N <kind> <timbre>` lines and re-dump the affected timbre (see
   [State notifications](#state-notifications));
7. use `g [timbre] <ord>` for a single read;
8. to abort a long `pull`/`dump`/screenshot, write the single byte `0x18` and
   keep reading until `ERR cancelled` — do not reconnect.

This link is separate from USB MIDI, so it does not consume MIDI channels,
clock, or the DAW's MIDI routing. It is also separate from USB audio. The trade
off is that it is a custom protocol and only one program can hold the port.

The timbre is part of every command and event, so switching the device's
current timbre does not require a re-dump; re-dump only when the displayed
timbre changes.

## Troubleshooting

- **No `/dev/preenfm3` / no port:** check the udev rule / device node. The
  console is present in all USB Audio modes (`0`/`1`/`2`); if the port is
  missing, check the USB cable/enumeration and the host driver.
- **Chrome connects then reports "The device has been lost":** a previous
  external program (pyserial, miniterm) wedged the host CDC/tty state. Recover
  without resetting the synth:

  ```sh
  sudo usbreset 0483:5723
  ```

  Alternatively, add a udev rule for the USB device with
  `TAG+="uaccess"` and run `usbreset 0483:5723` as the user, or reset the
  preenfm3. Do not use pyserial on the port while Chrome is using it.
- **`ERR not pfm3`:** the current or requested timbre is not a PFM3 engine.
  Select or pass a PFM3 timbre.
- **`ERR timbre`:** the timbre argument is outside `1..6`.
- **`ERR param`:** the ordinal is out of range, or the parameter is StepSeq
  (readable but not settable through the console).
- **`ERR busy`:** the screenshot request waited for DMA2D and timed out.
- **`ERR cancelled`:** the transfer was abandoned by the host, either with a
  `0x18` byte (device-to-host streams) or by stopping the upload for 1 s. See
  [Cancelling a transfer](#cancelling-a-transfer). The console is still usable;
  no reconnect is needed.
- **`ERR line too long, 128 max`:** keep commands under 128 characters.
- **Page shows "Web Serial unavailable":** use Chromium/Edge desktop and serve
  from `localhost` (secure context).

## Project structure: USB and console files

The console is one function of the firmware's composite USB device. The
firmware and the bootloader share the vendored TinyUSB stack, but they are two
separate USB devices with different descriptors and classes.

### Firmware USB device layer ([firmware/src/platform/usb/](../firmware/src/platform/usb/))

| File | Purpose |
|---|---|
| `usb_glue.c` / `usb_glue.h` | Board bring-up for PA11/PA12, OTG FS clock and IRQ, descriptor-mode selection, `tusb_init()`, and the main-loop `usbTask()` pump. |
| `usb_descriptors.c` / `usb_descriptors.h` | Composite descriptors: USB-MIDI 0/1; CDC console 2/3 in mode 0 and 5/6 in audio modes; UAC2 2/3/4 in audio modes. Selects mode 0 (MIDI + CDC), 1 (2/2 24-bit + CDC), or 2 (6out/2in 16-bit + CDC). |
| `tusb_config.h` | TinyUSB configuration for the firmware: MIDI, CDC and UAC2 enabled; CDC TX/RX buffers; 32-byte CDC endpoints; DFIFO budget. `CFG_TUD_CDC_FF_BUF_SECTION` puts the CDC FIFO storage in `.ram_d2` instead of DTCMRAM. |
| `usb_console.cpp` | Console implementation: line parser, command dispatch, `Writer`, `ConsoleParamListener`, parameter mailbox, compact protocol, binary dump, raw and RLE screenshot. |
| `usb_console.h` | C API used by the rest of the firmware: `usbConsoleInit()`, `usbConsoleTask()`, `usbConsoleHoldScreen()`. |
| `usb_midi.c` / `usb_midi.h` | USB-MIDI class glue: 256-byte TX ring, `usbMidiQueue()`, TX flush, and RX packet read. RX packets are handed to `preenfm3_usbDataReceive()`. |
| `usb_audio_tx.c` / `usb_audio_tx.h` | UAC2 class glue: audio control state, capture stream packing, playback FIFO draining, `usbAudioInit()`, `usbAudioTask()`, `usbAudioPlaybackDrain()`. |

[usbTask()](../firmware/src/platform/usb/usb_glue.c#L30) runs, in order:

```text
tud_task()
usbMidiTask()
usbAudioTask()
usbConsoleTask()
```

### Console integration into the synth

Files under ([firmware/src/app/](../firmware/src/app/),
[preen_lib/](../preen_lib/)):

| File | Purpose |
|---|---|
| `firmware/src/app/engine/pfm3/Pfm3ParamTable.cpp` | Engine block table, dense ordinal helpers (`pfm3EngineParamCount`, `pfm3ParamOrdinal`, `pfm3ParamFromOrdinal`), parameter descriptors. |
| `firmware/src/app/engine/pfm3/Pfm3Param.h` | Ordinal API declarations and the `Pfm3Param`/`ParamDesc` types used by the console. |
| `firmware/src/app/engine/pfm3/Preenfm3EngineMidi.cpp` | `setPfm3ValueFromExternal()`, the clamp/write/propagate path used by `param set`/`s`. Also the MIDI/NRPN path. |
| `firmware/src/app/synth/SynthParamListener.h` | Listener interface implemented by `ConsoleParamListener`. |
| `firmware/src/app/synth/SynthState.h` | Listener registration and `propagateNewEngineParamValue[FromExternal]()` loops. |
| `preen_lib/include/TftDisplay.h` | `tftMemory`, `TFT_WIDTH`/`TFT_HEIGHT`, and `PFM_IS_DMA2D_READY()`. |
| `preen_lib/src/display/TftDisplay.cpp` | The 240x320 framebuffer (`tftMemory`) and DMA2D drawing; the screenshot reads this buffer. |

### MCU and main-loop integration

Files under ([firmware/src/app/](../firmware/src/app/),
[firmware/src/platform/cubemx/](../firmware/src/platform/cubemx/)):

| File | Purpose |
|---|---|
| `firmware/src/app/main.c` | Main loop: calls `usbTask()` then `preenfm3Loop()`. |
| `firmware/src/app/preenfm3.cpp` | Boot order: `usbConsoleInit()` before `usbInit()`; MIDI ring drain in the audio ISR; `usbAudioPush()` and `mixUsbPlayback()` in the SAI ISR; `usbAudioPlaybackDrain()` in the 1 kHz `preenfm3Tic()`; `usbConsoleHoldScreen()` around the UI drawing block. |
| `firmware/src/app/synth/usb_audio.c` / `usb_audio.h` | Application-side UAC2 ring buffers and 48 kHz <-> 47916 Hz resamplers, separate from the TinyUSB class glue. |
| `firmware/src/platform/cubemx/stm32h7xx_it.c` | `OTG_FS_IRQHandler()` calls `tusb_int_handler(0, true)`. |

### Build and third-party USB stack

Files under ([firmware/](../firmware/), [third_party/](../third_party/),
[bootloader/](../bootloader/)):

| File | Purpose |
|---|---|
| `firmware/CMakeLists.txt` | Uses `file(GLOB_RECURSE ...)` over `src/app` and `src/platform`, so `usb_console.cpp` and the other USB sources are picked up automatically. Adds `src/platform/usb` to the include path. |
| `third_party/CMakeLists.txt` | Builds the TinyUSB sources: `tusb.c`, `tusb_fifo.c`, `usbd.c`, audio/cdc/midi/msc device classes, and the Synopsys DWC2 port. |
| `third_party/tinyusb/` | Vendored upstream TinyUSB stack. The CDC class is `src/class/cdc/cdc_device.c`; the device core is `src/device/usbd.c`. |
| `bootloader/CMakeLists.txt` | Explicit source list for the bootloader; it links the same TinyUSB library but only builds MSC descriptors/glue. |

### Host tooling and documentation

Files under ([scripts/](../scripts/), [doc/](.)):

| File | Purpose |
|---|---|
| `scripts/preenfm3-console.html` | Web Serial page: connect, command input, parameter dump, IM sliders, status/stats, raw and RLE screenshot, PNG export. |
| `scripts/rblock_test.py` | Checks `rblock` against `pull`, `firmware dump` and `dump` on a real synth, and measures the time per block. |
| `scripts/read_state.sh` | ST-Link RAM state probe used for UI/debug checks; it does not use the USB console. |
| `doc/preenfm3_usb_console.md` | This document. |
| `doc/preenfm3_usb.md` | USB descriptors, settings, interfaces, endpoints and bootloader USB. |
| `doc/usb_audio.md` | UAC2 capture/playback design and wiring. |
| `doc/tiny_usb_port.md` | TinyUSB port record for firmware and bootloader. |
| `doc/hardware.md` | MCU, USB, audio, display, buttons and MIDI reference. |

### Bootloader USB (separate device, no console)

The bootloader is a different USB device: USB mass storage only, VID `0483`,
PID `572A`. It has no MIDI, audio or CDC console.

Files under ([bootloader/src/](../bootloader/src/),
[bootloader/](../bootloader/)):

| File | Purpose |
|---|---|
| `bootloader/src/platform/usb/usb_glue.c` / `usb_glue.h` | USB GPIO/clock/IRQ bring-up, `usbMscInit()`, `tusb_init()`, `usbTask()`, `usbDeinit()`. |
| `bootloader/src/platform/usb/usb_descriptors.c` | MSC-only descriptors and configuration. |
| `bootloader/src/platform/usb/usb_msc.c` | SCSI callbacks and SD-card block access, with a DMA-accessible bounce buffer. |
| `bootloader/src/platform/usb/tusb_config.h` | TinyUSB configuration for the bootloader: `CFG_TUD_MSC 1`; audio, MIDI, CDC, HID and vendor classes disabled. |
| `bootloader/src/main.c`, `bootloader/src/bootloader.cpp` | Bootloader main loop, firmware file handling and update. |
| `bootloader/src/stm32h7xx_it.c` | Bootloader USB OTG interrupt. |

### Data flow

```text
Host
 |
 +-- USB MIDI (interfaces 0/1)
 |     usb_midi.c -> preenfm3_usbDataReceive() -> usbMidi ring
 |       -> preenfm3DecodeMidiIn() (audio ISR) -> MidiDecoder -> engine
 |     MidiDecoder -> usbMidiQueue() -> usbMidiTask() -> host
 |
 +-- UAC2 audio (interfaces 2/3/4)
 |     SAI ISR -> usbAudioPush() -> app/synth/usb_audio.c ring
 |       -> usbAudioTask() -> usb_audio_tx.c -> host
 |     host -> usb_audio_tx.c -> usbAudioPlaybackPush() -> ring
 |       -> preenfm3Tic()/usbAudioPlaybackDrain() -> SAI
 |
 +-- CDC console (interfaces 5/6 in audio modes, 2/3 in mode 0)
       usb_console.cpp <-> host page / editor / VST
         producer: ConsoleParamListener <- SynthState <- engine/UI/MIDI
         consumer: usbConsoleTask() -> per-timbre events, dump, screenshot
         screenshot: tftMemory -> raw or RLE packets -> host
```

[usb_glue.c](../firmware/src/platform/usb/usb_glue.c) owns the class pump. The
console never calls TinyUSB from the producer side; it records state in the
ISR-safe mailbox and transmits from
[usbConsoleTask()](../firmware/src/platform/usb/usb_console.cpp#L2423) in the
main loop.