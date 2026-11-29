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

The protocol is line-oriented for commands and responses. Only two operations
carry binary payloads: the parameter dump and the screenshot.

## USB layout

The device is a composite USB full-speed device:

| Function | Interfaces | Endpoints |
|---|---|---|
| USB MIDI | 0, 1 | `0x01`, `0x81` |
| UAC2 audio (modes 1/2) | 2, 3, 4 | `0x02`, `0x82` |
| CDC console | 5 (COMM), 6 (DATA) in audio modes; 2 (COMM), 3 (DATA) in mode 0 | `0x03` OUT, `0x83` notify, `0x84` IN |

- VID:PID is `0483:5723`.
- CDC bulk endpoints are 32 bytes.
- CDC TX buffer is 1024 bytes; RX buffer is 256 bytes.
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

[usbConsoleInit()](../firmware/src/platform/usb/usb_console.cpp#L1030) is
called from [preenfm3Init()](../firmware/src/app/preenfm3.cpp#L103) before the
SAI DMA starts ([preenfm3.cpp](../firmware/src/app/preenfm3.cpp)). It:

1. calls [pfm3InitTables()](../firmware/src/app/engine/pfm3/Pfm3ParamTable.cpp#L889)
   so the ordinal tables are ready;
2. registers
   [ConsoleParamListener](../firmware/src/platform/usb/usb_console.cpp#L145)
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

[usbConsoleTask()](../firmware/src/platform/usb/usb_console.cpp#L1035) is the
non-blocking state machine. It:

- detects CDC connect/disconnect edges via DTR;
- drains pending output;
- streams the screenshot when active;
- streams a binary dump when active;
- streams parameter events when `paramsDirty`;
- reads at most 64 input characters and executes one complete line per call.

It never waits for USB and never blocks the audio path.

### Producer: parameter changes

[ConsoleParamListener](../firmware/src/platform/usb/usb_console.cpp#L145)
implements
[SynthParamListener](../firmware/src/app/synth/SynthParamListener.h#L23). The
two engine-param callbacks both call
[onEngineParamChange()](../firmware/src/platform/usb/usb_console.cpp#L194):

```text
newEngineParamValue()              // local UI / encoder edits
newEngineParamValueFromExternal()  // MIDI CC, NRPN, console set
        -> onEngineParamChange()
```

[onEngineParamChange()](../firmware/src/platform/usb/usb_console.cpp#L194)
filters:

- `context == 0` (engine parameters only);
- `timbre == synthState.getCurrentTimbre()`;
- a valid engine ordinal.

It then writes only fixed-size volatile data:

```c
paramValue[ordinal]  = newValue;
paramTimbre[ordinal] = timbre;
++paramSeq[ordinal];
paramsDirty = true;
```

No formatting, allocation, or USB call is made. This is required because MIDI
bytes are decoded in the audio ISR
([preenfm3DecodeMidiIn()](../firmware/src/app/preenfm3.cpp#L375)), so the
listener can run in the interrupt context.

Local encoder/UI edits also call the same producer, but from the main loop.

### Consumer: output

[usbConsoleTask()](../firmware/src/platform/usb/usb_console.cpp#L1035) is the
only consumer. When the host is connected and
[paramsDirty](../firmware/src/platform/usb/usb_console.cpp#L139) is set,
[buildEventBatch()](../firmware/src/platform/usb/usb_console.cpp#L972):

- scans up to 245 engine ordinals;
- reads `paramSeq`, `paramValue`, `paramTimbre` with a seqlock
  (`seq1`, value, `seq2`);
- formats one compact event per changed parameter;
- marks `paramSentSeq[i]` as sent;
- appends to the 512-byte `Writer`;
- calls [sendWriter()](../firmware/src/platform/usb/usb_console.cpp#L226).

Multiple events are packed into one
[Writer](../firmware/src/platform/usb/usb_console.cpp#L37);
[drainOutput()](../firmware/src/platform/usb/usb_console.cpp#L240) sends them
with
[tud_cdc_write()](../third_party/tinyusb/src/class/cdc/cdc_device.h#L249) and
[tud_cdc_write_flush()](../third_party/tinyusb/src/class/cdc/cdc_device.h#L257).
A stalled transfer is aborted after 1 second.

`paramTimbre[]` is kept for diagnostics but is not transmitted: events are
current-timbre only.

### Connection handling

Connection is the USB CDC DTR bit:

- [tud_cdc_connected()](../third_party/tinyusb/src/class/cdc/cdc_device.h#L209)
  returns true when the host sets DTR.
- The browser asserts it with
  `port.setSignals({ dataTerminalReady: true })`.

On the 0 -> 1 edge:

- any partial output is aborted;
- the line buffer is cleared;
- `paramSentSeq[i] = paramSeq[i]` for every engine ordinal, so changes made
  while nobody was reading are not replayed;
- [paramsDirty](../firmware/src/platform/usb/usb_console.cpp#L139) is cleared.

On the 1 -> 0 edge:

- output is aborted, the line buffer is cleared, and pending events are dropped.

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

`p` (or `shot`) starts a raw screenshot, `c` starts a compressed one:

- [startShot(now, rle)](../firmware/src/platform/usb/usb_console.cpp#L726)
  waits for DMA2D if necessary (up to 500 ms);
- raw mode sends `SHOT 240 320 rgb565be 153600\n` and
  [sendShotBody()](../firmware/src/platform/usb/usb_console.cpp#L757)
  streams 153,600 raw bytes from
  [tftMemory](../preen_lib/src/display/TftDisplay.cpp#L46);
- compressed mode sends `SHOT 240 320 rgb565rle\n` and
  [sendShotRleBatch()](../firmware/src/platform/usb/usb_console.cpp#L803)
  emits 3-byte run packets (`count`, colour low, colour high) into the existing
  [Writer](../firmware/src/platform/usb/usb_console.cpp#L37); the batches are
  sent through
  [OUT_RLE_TEXT](../firmware/src/platform/usb/usb_console.cpp#L35) until all
  76,800 pixels are encoded;
- the trailer is `OK\n`;
- while the body is being read,
  [usbConsoleHoldScreen()](../firmware/src/platform/usb/usb_console.cpp#L1152)
  returns true and
  [preenfm3Loop()](../firmware/src/app/preenfm3.cpp#L183) skips the UI drawing
  block, so the frame stays stable;
- [holdScreen](../firmware/src/platform/usb/usb_console.cpp#L121) is cleared
  once the final batch (including `OK`) is queued; all pixel data is already
  copied into the output buffer at that point.

The bytes are the panel wire order. The host interprets them as RGB565
big-endian.

## Firmware classes and APIs

### [Writer](../firmware/src/platform/usb/usb_console.cpp#L37) ([usb_console.cpp](../firmware/src/platform/usb/usb_console.cpp))

Fixed 512-byte formatter. No allocation.

- `reset()`, `ch()`, `str()`, `u32()`, `f1()`, `f2()`, `hex16()`;
- `u16le()` for binary fields;
- `raw()` for raw bytes;
- `remaining()`, `data()`, `size()`.

[sendWriter()](../firmware/src/platform/usb/usb_console.cpp#L226) and
[sendStr()](../firmware/src/platform/usb/usb_console.cpp#L233) point the output
state machine at a buffer; the actual transmission happens later in
[drainOutput()](../firmware/src/platform/usb/usb_console.cpp#L240).

### [ConsoleParamListener](../firmware/src/platform/usb/usb_console.cpp#L145) ([usb_console.cpp](../firmware/src/platform/usb/usb_console.cpp))

Subclass of
[SynthParamListener](../firmware/src/app/synth/SynthParamListener.h#L23).

- Implements the two engine-parameter callbacks.
- Implements all other pure virtuals as no-ops (mixer, timbre, load, note).
- Its private
  [onEngineParamChange()](../firmware/src/platform/usb/usb_console.cpp#L194)
  is ISR-safe.
- A single global instance,
  [paramListener](../firmware/src/platform/usb/usb_console.cpp#L212), is
  registered once.

### Parameter mailbox

File-scope state in
[usb_console.cpp](../firmware/src/platform/usb/usb_console.cpp):

| Symbol | Purpose |
|---|---|
| `paramValue[]` | latest value, indexed by engine ordinal |
| `paramSeq[]` | producer generation counter |
| `paramTimbre[]` | timbre that produced the value |
| `paramSentSeq[]` | consumer-side last sent generation |
| `paramsDirty` | producer-to-consumer wake-up flag |
| `dumpActive`, `dumpOrdinal`, `dumpTimbre` | dump iterator |

[kMaxEngineParams](../firmware/src/platform/usb/usb_console.cpp#L30) is 256;
the current engine table has 245 entries.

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

### External setter ([Preenfm3EngineMidi.cpp](../firmware/src/app/engine/pfm3/Preenfm3EngineMidi.cpp))

[setPfm3ValueFromExternal(paramId, value)](../firmware/src/app/engine/pfm3/Preenfm3EngineMidi.cpp#L86)
is the console/UI write path:

- validates the block;
- requires a valid flat preset index;
- writes the preset and propagates
  [propagateNewEngineParamValueFromExternal()](../firmware/src/app/synth/SynthState.h#L271);
- therefore takes the same clamping/apply path as a MIDI CC.

Because it requires a flat index, it rejects StepSeq parameters (`0xFFFF`).
The long `param set` alias has the same limitation.

## Parameter addressing and values

### Ordinals vs parameter ids

- The **ordinal** is the compact protocol address: 0..244.
- The [Pfm3Param](../firmware/src/app/engine/pfm3/Pfm3Param.h#L45) id is the
  internal block/element/field encoding and is not used on the wire by the
  compact commands.
- The long `param set` alias still accepts the old names/hex ids.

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
- Maximum line length is 64 characters. Overflow returns
  `ERR line too long, 64 max`.
- Responses are lines. A command response ends with `OK` or an `ERR ...` line.
- Unsolicited events are lines starting with `E `.
- Only `d`, `p` and `c` switch to a binary body.
- There is no watch/subscription state: events are broadcast while the CDC port
  is open.

`OK` and `ERR` are the command terminators. `E` lines can interleave with
command responses; a host must dispatch them separately.

### Command reference

| Command | Long alias | Meaning |
|---|---|---|
| `h` | `help` | help |
| `t` | `status` | firmware, mode, timbre, preset, USB audio |
| `u` | `stats` | audio CPU, voices, TFT errors |
| `p` | `shot` | screenshot, raw RGB565 |
| `c` | - | screenshot, compressed RLE |
| `d` | `param dump` | binary dump of engine parameters |
| `s <ord> <step>` | - | set one engine parameter |
| `g <ord>` | - | get one engine parameter |

`param set <name|id> <float>` remains as a long alias. It accepts `IM1`..`IM6`
or a hex `Pfm3Param` id, takes a decimal float, and replies with
`PARAM 0x<id> <value>` + `OK`. The compact `s` command is preferred.

`param watch` and `param unwatch` no longer exist:
`ERR watch removed, use param dump`.

### Events

```text
E <ord> <step>\n
```

Example:

```text
E 8 420
```

There is no timbre field. The producer filters to the current timbre. The
editor must re-dump after switching timbre.

Events are coalesced per parameter: if a parameter changes several times before
the consumer runs, only the latest value is sent.

### Binary dump

Request:

```text
d\n
```

Response:

```text
D <timbre> <count>\n
<ordinal:u8><step:u16 little-endian>   x count
OK\n
```

- `<timbre>` is 1-based.
- `<count>` is
  [pfm3EngineParamCount()](../firmware/src/app/engine/pfm3/Pfm3ParamTable.cpp#L565)
  (currently 245).
- Each record is 3 bytes.
- The dump covers all engine parameters, including StepSeq.
- The binary body is not line-framed; the host must read exactly
  `count * 3` bytes, then read the `OK` line.
- A full dump is about 745 bytes on the wire.

The firmware streams the records in batches using the 512-byte Writer; it does
not build a second copy of the dump.

### Get response

```text
g <ord>\n
```

Response:

```text
V <ord> <step>\n
OK\n
```

`g` reads all engine ordinals, including StepSeq.

### Set response

```text
s <ord> <step>\n
```

The response is `OK\n`. If the value actually changed, the normal broadcast
`E <ord> <step>` follows. If the value is unchanged, no event is emitted.

Errors:

- `ERR usage: s <ord> <step>` for bad syntax;
- `ERR param` for an unknown ordinal or a parameter that cannot be set through
  the external setter (currently StepSeq);
- `ERR not pfm3` when the current timbre is not a PFM3 engine.

### Status

```text
t\n
```

Example:

```text
firmware v1.99
mode mixer
timbre 1
preset Lead Unison
usb_audio 2/6 16b
OK
```

### Stats

```text
u\n
```

Example:

```text
cpu_pct 5.6
voices 0
tft_errors 0
OK
```

`cpu_pct` is the audio CPU meter from `Synth::cpuUsage_`; it does not include
main-loop or USB console work.

### Screenshot

```text
p\n
```

Response:

```text
SHOT 240 320 rgb565be 153600\n
<153600 raw bytes>
OK\n
```

If DMA2D is busy, the console waits up to 500 ms and then returns `ERR busy`.

### Compressed screenshot

```text
c\n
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
  (8.6%, about 4,400 packets). Noisy screens can compress less; raw `p`
  remains available.
- The encoder runs in the main loop, not the audio ISR, and does not allocate.

### Help

```text
h\n
```

The output is:

```text
preenfm3 console 2
h help  t status  u stats  p shot raw  c shot rle
d dump  s <ord> <step>  g <ord>
long: help status stats shot param set|dump
OK
```

### Wire examples

Set IM1 to 4.20:

```text
> s 8 420
< OK
< E 8 420
```

Read a parameter:

```text
> g 8
< V 8 420
< OK
```

Dump:

```text
> d
< D 1 245
< 735 binary bytes
< OK
```

## Parameter coverage

Current coverage of the compact protocol:

| Scope | `d` dump | `E` events | `s` set | `g` get |
|---|---|---|---|---|
| PFM3 engine params, current timbre | 245/245 | yes | 213/245 | 245/245 |
| Common/shared params (Arp, Effect, preset name, user patterns) | no | no | no | no |
| Mixer values | no | no | no | no |
| Global values | no | no | no | no |
| Other timbres | no | no | no | no |

Notes:

- The 32 StepSeq parameters (ordinals 213..244) are included in `d` and `g`
  but cannot be written by `s`;
  [setPfm3ValueFromExternal()](../firmware/src/app/engine/pfm3/Preenfm3EngineMidi.cpp#L86)
  requires a flat preset index, and StepSeq has `flatBase = 0xFFFF`.
- Common/shared parameters use `context != 0` and are filtered out by
  [onEngineParamChange()](../firmware/src/platform/usb/usb_console.cpp#L194).
- Mixer/global values use different listener callbacks, which are no-ops in the
  console listener.
- `E` is current-timbre only and carries no timbre field.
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

[openPort()](../scripts/preenfm3-console.html#L655):

1. calls `port.open({ baudRate: 115200 })`;
2. asserts DTR and RTS (`setSignals`);
3. creates the
   [ByteQueue](../scripts/preenfm3-console.html#L192), reader and writer;
4. starts [readLoop()](../scripts/preenfm3-console.html#L773) and
   [pumpLoop()](../scripts/preenfm3-console.html#L620);
5. calls [dumpParams()](../scripts/preenfm3-console.html#L790).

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

[ByteQueue](../scripts/preenfm3-console.html#L192) provides
[readLine()](../scripts/preenfm3-console.html#L267) and
[readExactly()](../scripts/preenfm3-console.html#L287) and is the only byte
buffer. [pumpLoop()](../scripts/preenfm3-console.html#L620) is the single
consumer; while a dump or shot body is active it reads an exact byte count
instead of lines.

The page's dump state machine:

1. `D <timbre> <count>` -> set `dumpRemaining = count * 3`, state `body`;
2. [readExactly(dumpRemaining)](../scripts/preenfm3-console.html#L287) ->
   [parseDumpBody()](../scripts/preenfm3-console.html#L529);
3. state `ok`; the next line must be `OK`.

### Sending and coalescing

- [rawCommand(cmd)](../scripts/preenfm3-console.html#L432) sends a line and
  waits for `OK`/`ERR` (3 s default).
- [withLock()](../scripts/preenfm3-console.html#L454) serialises all commands.
- `s` sets are coalesced per ordinal in `pendingSets`; only the latest value is
  sent while a set is in flight.
- [handleEvent()](../scripts/preenfm3-console.html#L544) updates `paramValues`
  for every ordinal, but only the six IM sliders are displayed.
- A slider being dragged ignores incoming events for that IM until release.

### UI

- Six IM sliders, ordinals `8,10,12,14,16,18`, step 0.01.
- A **Dump** button re-runs `d`.
- Help/Status/Stats buttons send `h`/`t`/`u`; Screenshot sends `c`
  (compressed).
- Auto status sends `t` every 2 or 5 seconds.
- The raw command input passes commands through; `c`/`compressed` request a
  compressed screenshot, `p`/`shot` a raw one, and `d`/`dump`/`param dump` the
  parameter dump.
- [updateUI()](../scripts/preenfm3-console.html#L392) enables controls only
  while connected and a dump has loaded the parameter state.

### Screenshot

The Screenshot button uses `c`; typing `p` or `shot` requests the raw format.
[takeScreenshot(compressed)](../scripts/preenfm3-console.html#L929) calls
[rawShot(cmd)](../scripts/preenfm3-console.html#L482) and
[pumpLoop()](../scripts/preenfm3-console.html#L620) dispatches on the `SHOT`
header:

- raw (`rgb565be 153600`):
  [readExactly(153600)](../scripts/preenfm3-console.html#L287) then
  [renderShot()](../scripts/preenfm3-console.html#L878);
- compressed (`rgb565rle`):
  [decodeRleShot()](../scripts/preenfm3-console.html#L898) reads 3-byte packets
  until 76,800 pixels, fills the RGBA image, then reads the `OK` trailer.

Both paths convert RGB565BE to RGBA and draw the 240x320 canvas. The Download
button exports the canvas as PNG.

## Editor / VST usage

A VST or standalone editor can open the CDC ACM port as a normal serial port
(COMx on Windows, tty on macOS/Linux) and use the compact protocol:

1. open the port and assert DTR;
2. send `d`, read the `D` header, exactly `count*3` bytes, then `OK`;
3. fill the editor from the records;
4. send `s <ord> <step>` for edits;
5. apply `E <ord> <step>` events from the device;
6. use `g <ord>` for a single read.

This link is separate from USB MIDI, so it does not consume MIDI channels,
clock, or the DAW's MIDI routing. It is also separate from USB audio. The trade
off is that it is a custom protocol and only one program can hold the port.

After a timbre change, the editor should send `d` again: events are
current-timbre only and carry no timbre field.

## Future self discovery editor

### Goal

An external editor should not hardcode the PFM3 parameter list. On connect it
asks the firmware for the layout, builds its UI from that answer, then keeps
using the existing `d`/`E`/`s`/`g` commands for values.

### What the firmware already provides

The parameter model is already a discovery schema. It is `const` rodata, so a
manifest can be generated with no allocation and no second copy of the table.

- [engineBlocks](../firmware/src/app/engine/pfm3/Pfm3ParamTable.cpp#L421): one
  [ParamBlock](../firmware/src/app/engine/pfm3/Pfm3Param.h#L173) per block, with
  `count` (number of elements), `fieldCount` (fields per element), `descBase`,
  `liveBase`, `flatBase`, strides and store.
- [pfm3EngineParams](../firmware/src/app/engine/pfm3/Pfm3ParamTable.cpp#L248):
  one [ParamFullDescription](../firmware/src/app/engine/pfm3/Pfm3Param.h#L168)
  per field. It carries a
  [ParamDesc](../firmware/src/app/engine/pfm3/Pfm3Param.h#L151) (`access`,
  `min`, `max`, `step`) and a
  [ParamUiDesc](../firmware/src/app/engine/pfm3/Pfm3Param.h#L159) (`name`,
  display type, enum count, enum labels, order).
- [commonBlocks](../firmware/src/app/engine/pfm3/Pfm3ParamTable.cpp#L441) and
  [pfm3CommonParams](../firmware/src/app/engine/pfm3/Pfm3ParamTable.cpp#L344):
  the same model for shared Arp/Fx and preset-name parameters.
- The dense ordinal is
  `ordinal = blockBase + element * fieldCount + field`, decoded by
  [pfm3ParamFromOrdinal()](../firmware/src/app/engine/pfm3/Pfm3ParamTable.cpp#L583).
- [pfm3FlatIndex()](../firmware/src/app/engine/pfm3/Pfm3ParamTable.cpp#L557)
  returns `0xFFFF` for a parameter the external setter cannot write; currently
  that is StepSeq. This is the natural `rw` flag.

Discovery is therefore mostly exposing tables that already exist, not adding a
parallel parameter model.

### Phase 1: text manifest, PFM3 engine only

Keep the existing commands unchanged and add two additive commands:

- `i` / `info`: protocol version, firmware version, current engine and timbre,
  plus `CAP <id> <version>` records for opaque subsystems.
- `m` / `manifest`: streamed text manifest for the PFM3 engine.

Sketch:

```text
MANIFEST <proto> <engine> <paramCount> <blockCount> <layout>
B <blockId> <name> <elements> <fields> <ordinalBase>
F <blockId> <field> <name> <access> <min> <max> <step> <rw> <display> <enumCount>
V <blockId> <field> <value> <label>
OK
```

- `B` records give the number of elements and fields per block.
- `F` records give the per-field name, range, step, access, read/write flag and
  display hint.
- `V` records carry enum labels. In phase 1 they follow their `F` record, one
  line per value; `enumCount` says how many to read.
- `min`/`max`/`step` are exact IEEE-754 float32 values in hex, for example
  `0x3DAAAAAB` for `1/12`.
- `rw` is `ro` when the flat index is `0xFFFF`; this matches
  [cmdShortSet()](../firmware/src/platform/usb/usb_console.cpp#L538), which
  rejects StepSeq.
- `layout` is a constant bumped when the table changes; the counts also let the
  editor detect a mismatch.

DX7 is not covered in phase 1: when the current timbre is not PFM3, `m`
returns `ERR not pfm3`, consistent with `d` and `s`.

### Editor discovery sequence

The editor runs this sequence once per connection, then keeps the manifest
cached. `i` and `m` are the new discovery commands; `d`, `E`, `g` and `s` keep
their current behaviour. These discovery commands are planned, not implemented
yet.

1. **Open and identify.** Open the CDC port and assert DTR, then send `i`
   (`info`). Read lines until `OK` or `ERR`.

   ```text
   > i
   < PROTO 1
   < firmware v1.99
   < engine pfm3
   < timbre 1
   < params 245
   < CAP STEPSEQ 1
   < CAP ARP_PATTERN 1
   < CAP MIXER 1
   < CAP GLOBAL 1
   < OK
   ```

   - `PROTO` is the discovery protocol version; it is unrelated to the firmware
     version.
   - `engine` is `pfm3` or `dx7`. If it is not `pfm3`, the editor can stop here
     or show an unsupported view; `m` and `d` return `ERR not pfm3`.
   - `params` is the engine parameter count
     ([pfm3EngineParamCount()](../firmware/src/app/engine/pfm3/Pfm3ParamTable.cpp#L565)).
   - `CAP` records are optional. Unknown IDs are ignored; known ones enable
     editor features.

2. **Fetch the layout.** Send `m` (`manifest`). Read lines until `OK` or `ERR`.

   ```text
   > m
   < MANIFEST 1 pfm3 245 17 3
   < B 0 Engine1 1 4 0
   < B 1 Engine2 1 4 4
   ...
   < F 0 0 Algo float 0x00000000 0x41F80000 0x3F800000 rw strings 32
   < V 0 0 0 alg1
   < V 0 0 1 alg2
   ...
   < F 0 1 Velo float 0x00000000 0x41800000 0x3F800000 rw int 0
   ...
   < OK
   ```

   - Header: `MANIFEST <proto> <engine> <paramCount> <blockCount> <layout>`.
   - Block: `B <blockId> <name> <elements> <fields> <ordinalBase>`.
   - Field: `F <blockId> <field> <name> <access> <min> <max> <step> <rw> <display> <enumCount>`.
   - Enum label: `V <blockId> <field> <value> <label>`. In phase 1 these follow
     the `F` line, one line per value; read exactly `enumCount` of them. Labels
     are trimmed of trailing spaces.
   - `min`/`max`/`step` are exact IEEE-754 float32 in hex.
   - `access` is one of `float`, `u8`, `u16`, `bitfield`, `char`, `custom`.
   - `display` is one of `none`, `float`, `osc_freq`, `lfo_freq`, `int`,
     `strings`, `step_seq1`, `step_seq2`, `step_bpm`, `lfo_ksyn`,
     `arp_pattern`, `scala_scale`.
   - `enumCount` is non-zero only when `display` is `strings`; otherwise it is
     `0`.
   - `rw` is `rw` or `ro`.
   - If `PROTO` or `layout` is unknown, or the records do not cover
     `paramCount`, discard the manifest and rebuild on the next connection.

3. **Build the model.** For each `B` record, for
   `element = 0 .. elements-1` and `field = 0 .. fields-1`:

   ```text
   ordinal = ordinalBase + element * fields + field
   ```

   Use the `F` record for that field for name, range, step, access and display.
   Element labels are not transmitted; the editor generates them (`Op 1`,
   `Row 1`, `LFO 1`, ...) or uses the element index. `rw == ro` means the
   control is read-only; StepSeq is the current example.

4. **Load the current values.** Send `d`. Read the `D <timbre> <count>` header,
   exactly `count * 3` binary bytes, then `OK`. Apply each `(ordinal, step)` to
   the model. The dump includes read-only parameters; keep them for display.

5. **Run the event loop.**
   - `E <ord> <step>` updates one control.
   - `s <ord> <step>` writes; wait for `OK`, then expect an `E` only if the
     value actually changed.
   - `g <ord>` reads one value and returns `V <ord> <step>` followed by `OK`.
   - On a timbre change, send `d` again. The manifest stays valid while the
     engine remains PFM3; the `D` header gives the new timbre.
   - If `d` returns `ERR not pfm3`, show the unsupported view until the user
     selects a PFM3 timbre.

#### Ordering and error rules

- `E` lines can interleave with any command response. Dispatch them separately
  and keep reading until the command's `OK`/`ERR`.
- A discovery failure should not block basic use: if `m` fails, the editor can
  still show a generic error or fall back to a hardcoded profile keyed by
  firmware version.
- Cache the manifest per `(engine, layout)` and reuse it across connections.
  Rebuild when `layout`, `paramCount` or `blockCount` changes.
- The manifest is per engine, not per timbre. Only `d`/`E` are current-timbre
  specific.

### Discoverable vs opaque

- **Discoverable:** every PFM3 engine block, including its element/field counts,
  names, `min`/`max`/`step`, enum labels, display type, read/write flag and
  ordinal. StepSeq is described structurally but marked read-only.
- **Table-driven, separate namespace later:** shared Arp/Fx and preset-name
  parameters
  ([commonBlocks](../firmware/src/app/engine/pfm3/Pfm3ParamTable.cpp#L441) /
  [pfm3CommonParams](../firmware/src/app/engine/pfm3/Pfm3ParamTable.cpp#L344)).
- **Opaque capability IDs:** step-sequencer and arp pattern semantics, user
  patterns, mixer, global settings, preset-name string, DX7. These are announced
  as `CAP <id> <version>` and the editor decides whether it supports them.

### Design constraints

- **Exact numbers:** do not use the existing
  [f2()](../firmware/src/platform/usb/usb_console.cpp#L72) for `min`/`max`/`step`;
  `1/12` would truncate to `0.08`. Emit exact values, for example as hex floats
  or integer/rational units, so the step grid is reconstructible.
- [ParamUiDesc::values](../firmware/src/app/engine/pfm3/Pfm3Param.h#L162) is an
  enum count only for
  [DISPLAY_TYPE_STRINGS](../firmware/src/app/engine/pfm3/Pfm3Param.h#L109); for
  floats it is a display scale. Emit the display type and interpret `values`
  accordingly.
- Names are not unique (`Attk` appears in several blocks) and some are empty.
  The editor must key controls by ordinal or block/element/field, not by name.
- The manifest is per engine; values stay per timbre, so the editor re-reads `d`
  after a timbre change.
- Stream records in batches through the existing
  [Writer](../firmware/src/platform/usb/usb_console.cpp#L37), following the
  pattern of [cmdDumpStart()](../firmware/src/platform/usb/usb_console.cpp#L520).
  No blocking, no allocation.
- The input command is short; output lines must fit the 512-byte `Writer`.
- Add the commands to [executeLine()](../firmware/src/platform/usb/usb_console.cpp#L840)
  and the help text in [cmdHelp()](../firmware/src/platform/usb/usb_console.cpp#L433).

### Phasing

1. `info` and the PFM3 engine manifest; no new setters. The editor can build the
   whole PFM3 UI with the existing `d`/`E`/`g`/`s`.
2. Shared Arp/Fx namespace, set/get commands and common events.
3. Opaque capability IDs, optional binary manifest and a DX7 manifest.

### Implementation plan

This plan covers phase 1 only: text discovery for the current PFM3 engine, with
the existing value commands unchanged. Phases 2 and 3 above stay separate.

#### 1. Parameter metadata ([Pfm3ParamTable.cpp](../firmware/src/app/engine/pfm3/Pfm3ParamTable.cpp), [Pfm3Param.h](../firmware/src/app/engine/pfm3/Pfm3Param.h))

- Add a `const char* const pfm3BlockNames[(int)Pfm3Block::Count]` table next to
  [engineBlocks](../firmware/src/app/engine/pfm3/Pfm3ParamTable.cpp#L421) with
  the 17 short block names.
- Add `const char* pfm3BlockName(Pfm3Block block)` and
  `uint16_t pfm3BlockOrdinalBase(Pfm3Block block)` to
  [Pfm3Param.h](../firmware/src/app/engine/pfm3/Pfm3Param.h#L185). The ordinal
  base is currently the private `blockOrdinalBase`; expose it or compute the
  cumulative sum in the console. Return `nullptr` / `0xFFFF` for an invalid
  block.
- Add `constexpr uint16_t PFM3_PARAM_LAYOUT_VERSION = 1;` in
  [Pfm3Param.h](../firmware/src/app/engine/pfm3/Pfm3Param.h); bump it whenever
  the block layout, descriptors, names or enum tables change.
- Keep [pfm3FlatIndex()](../firmware/src/app/engine/pfm3/Pfm3ParamTable.cpp#L557)
  as the phase 1 `rw` source. Do not add a new flag yet; note that `Engine2`
  version is a known internal field with a valid flat index.
- Use `(uint8_t)Pfm3Block::Count` as the block count; no new counter is needed.
- Add a doctest under [tests/](../tests/) for 17 blocks, 245 parameters,
  cumulative ordinal bases, non-null block names and
  `pfm3FlatIndex(StepSeq) == 0xFFFF`. The existing host-test target is
  [tests/CMakeLists.txt](../tests/CMakeLists.txt).

#### 2. Console formatting ([usb_console.cpp](../firmware/src/platform/usb/usb_console.cpp))

- Add `Writer::hex32(uint32_t)` next to
  [hex16()](../firmware/src/platform/usb/usb_console.cpp#L84) and use `memcpy`
  to read the bits of `float` `min`/`max`/`step` values. Do not use
  [f2()](../firmware/src/platform/usb/usb_console.cpp#L72) for the manifest.
- Add `accessName(ParamAccess)` and
  `displayName(ParameterDisplayType)` helpers near
  [cmdHelp()](../firmware/src/platform/usb/usb_console.cpp#L433), mapping to the
  tokens listed in the sequence above.
- Add file-scope constants for `kProtoVersion` and the phase 1 capability IDs
  (`STEPSEQ`, `ARP_PATTERN`, `MIXER`, `GLOBAL`). Use
  `PFM3_PARAM_LAYOUT_VERSION` from
  [Pfm3Param.h](../firmware/src/app/engine/pfm3/Pfm3Param.h).
- Add `cmdInfo()` near [cmdStatus()](../firmware/src/platform/usb/usb_console.cpp#L460).
  Read the current timbre, the engine byte from
  `synthState.mixerState_.instrumentState_[timbre].engine`, and
  [pfm3EngineParamCount()](../firmware/src/app/engine/pfm3/Pfm3ParamTable.cpp#L565).
  Map the engine through
  [SynthEngineFactory::getEngineDisplayName()](../firmware/src/app/synth/SynthEngineFactory.h#L34)
  and emit `PROTO`, `firmware`, `engine`, `timbre`, `params`, `CAP`, `OK`.
- Add manifest state next to
  [dumpActive](../firmware/src/platform/usb/usb_console.cpp#L140):
  `manifestActive`, `manifestBlock`, `manifestField`, `manifestEnum` and a
  small phase enum if the generator needs one.
- Add `cmdManifestStart()` near
  [cmdDumpStart()](../firmware/src/platform/usb/usb_console.cpp#L520). Reject
  non-PFM3 timbres with `ERR not pfm3`, reset the cursor, emit the `MANIFEST`
  header and set `manifestActive`.
- Add `buildManifestBatch()` near
  [buildDumpBatch()](../firmware/src/platform/usb/usb_console.cpp#L944). Stream
  `B`, `F` and `V` records until the `Writer` is nearly full, then append `OK`
  and clear `manifestActive` on the final batch. Follow the existing
  `sendWriter()` / `drainOutput()` pattern: build the next batch only after
  `outState` returns to `OUT_IDLE`.
- Add `i` / `info` and `m` / `manifest` cases to
  [executeLine()](../firmware/src/platform/usb/usb_console.cpp#L840), and a line
  to [cmdHelp()](../firmware/src/platform/usb/usb_console.cpp#L433).
- Add the manifest branch in
  [usbConsoleTask()](../firmware/src/platform/usb/usb_console.cpp#L1035) before
  `paramsDirty`, exactly like the dump branch. Clear manifest state in
  [abortOutput()](../firmware/src/platform/usb/usb_console.cpp#L214) and on both
  connect/disconnect edges.
- Guard the loops: `block < (uint8_t)Pfm3Block::Count`,
  `field < block.fieldCount`; [pfm3Block()](../firmware/src/app/engine/pfm3/Pfm3Param.h#L185)
  and [pfm3FullDesc()](../firmware/src/app/engine/pfm3/Pfm3Param.h#L187) do no
  bounds checks.

#### 3. Freeze the wire details

- `F` field order and token spelling exactly as in the discovery sequence.
- `V` lines immediately follow their `F` line; the host reads exactly
  `enumCount` lines.
- `min`/`max`/`step` are `0x` plus eight hex digits, exact float32.
- `rw` is `rw` when `pfm3FlatIndex(id) != 0xFFFF`, otherwise `ro`.
- `enumCount` is `ui.values` only when
  `ui.displayType == DISPLAY_TYPE_STRINGS`
  ([DISPLAY_TYPE_STRINGS](../firmware/src/app/engine/pfm3/Pfm3Param.h#L109));
  otherwise it is `0`.
- An empty `name` is emitted as `-`.
- `layout` is `PFM3_PARAM_LAYOUT_VERSION`.

#### 4. Documentation

- When the commands exist, move `i`/`m` from this future section into the
  command reference, the help output, the framing note and the parameter
  coverage table in this document.
- Add wire examples and troubleshooting entries for `ERR not pfm3` and an
  unknown `layout`.
- Rename this section from "Future self discovery editor" to "Self discovery
  editor" and keep the editor sequence as the host contract.

#### 5. Host page

- No change is required for phase 1.
  [scripts/preenfm3-console.html](../scripts/preenfm3-console.html) keeps using
  `d`/`E`.
- Optional later: a **Manifest** button that logs the `i`/`m` output.

#### 6. Verification

- Build with `cmake --build build -j"$(nproc)"` and check the memory report;
  the change should add rodata and code only, with no audio-path work.
- Run the host tests (`ctest --test-dir build` or the existing host-test target)
  including the new parameter-table test.
- On the device, send `i` and `m`, parse the response and assert
  `MANIFEST ... 245 17`, 17 `B` lines, 245 ordinal slots, `Algo` with
  `enumCount 32`, `Freq` with step `0x3DAAAAAB`, and StepSeq `ro`.
- Regression: `d` still returns 245 records, `s`/`g` are unchanged, and events
  are still `E <ord> <step>`.

#### 7. Order of work

1. Block names, ordinal-base accessor, layout constant and the host test.
2. `Writer::hex32` and the access/display token helpers.
3. `info`.
4. Manifest state machine and the `manifest` command.
5. Help text and documentation.
6. Build, host tests and device check.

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
- **`ERR not pfm3`:** the current timbre is not a PFM3 engine. Select a PFM3
  timbre.
- **`ERR param`:** the ordinal is out of range, or the parameter is StepSeq
  (readable but not settable through the console).
- **`ERR busy`:** the screenshot request waited for DMA2D and timed out.
- **`ERR line too long, 64 max`:** keep commands under 64 characters.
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
| `tusb_config.h` | TinyUSB configuration for the firmware: MIDI, CDC and UAC2 enabled; CDC TX/RX buffers; 32-byte CDC endpoints; DFIFO budget. |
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
| `firmware/src/app/engine/pfm3/Preenfm3EngineMidi.cpp` | `setPfm3ValueFromExternal()`, the clamp/write/propagate path used by `s` and the long `param set` alias. Also the MIDI/NRPN path. |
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
         consumer: usbConsoleTask() -> events, dump, screenshot
         screenshot: tftMemory -> raw or RLE packets -> host
```

[usb_glue.c](../firmware/src/platform/usb/usb_glue.c) owns the class pump. The
console never calls TinyUSB from the producer side; it records state in the
ISR-safe mailbox and transmits from
[usbConsoleTask()](../firmware/src/platform/usb/usb_console.cpp#L1035) in the
main loop.