# JT-8000 engine (JP-8000 virtual analog)

Design and development record for the sound engine ported from
[`bk40-home/Jteensy8000`](https://github.com/bk40-home/Jteensy8000) (MIT, float
C++), the JP-8000-style engine originally written for the Teensy 4.1.

The engine is registered like any other: a folder under
`firmware/src/app/engine/jt8000/` plus one line in
[EngineList.def](../firmware/src/app/engine/EngineList.def). See
[add_new_engine.md](add_new_engine.md) for the general contract.

**Status: phases 0-16 done.** 187 parameters: the voice, EQ/drive/chorus, the
650 ms tape delay, the arpeggiator, and JP-8000/JP-8080 SysEx import. Reverb
comes from the **host's global reverb**, fed by a per-preset send, so the
engine carries no reverb of its own. Measured on the device: **71.9 % CPU with
8 voices** (74.6 % with the delay engaged). RAM_D1 79 %, RAM_D2 96 %,
RAM_D2B 97 %.

## 1. Why this source

Two float-compatible candidates exist:

| Source | Form | Fit |
|---|---|---|
| `bk40-home/Jteensy8000` | float C++, MIT, per-voice sections | **chosen** |
| `bk40-home/M-vance` | the same engine rewritten in fixed point for the M-VAVE FM-1 | rejected |

M-vance is a *port* of Jteensy8000 to a chip with no usable FPU: integer by
construction (`Q15` audio, `Q20` buses, error-feedback one-poles), and it
renders one timbre-wide bus instead of per-voice blocks. The float original
gives the same numeric domain as preenFM3, per-voice sections that map onto
`Voice`, and the parameter table, patch format and JP CC map as generated data.

## 2. Scope

Upstream is much larger than a JP-8000: 312 parameters in 19 sections. This port
carries **187** — the whole voice, the FX chain, the delay and the arpeggiator.
The reverb is the host's, not the engine's (§7).

| Carried | Params |
|---|---|
| Oscillators 1 and 2, mixer, filter | 52 |
| Three envelopes, two LFOs | 52 |
| Effects: EQ/drive, modulation, delay, tape echo, output | 20 |
| Velocity | 3 |
| Performance (voice, glide, bend, level) | 10 |
| Arpeggiator | 61 |
| BPM clock (`clock.tempo` only) | 1 |
| Master volume | 1 |

| Dropped | Params | Why |
|---|---|---|
| Step sequencer | 50 | preenFM3 has one in Sequencer mode |
| Bass sequencer | 50 | a third pattern generator, no preset uses it |
| Voice mode / layers | 7 | the host renders one bus per timbre |
| Clock source | 1 | the engine's clock is always internal |
| Stored but never read | 7 | `filter.obxa_res_mod_depth`, `lfo1/2.depth`, `lfo1/2.destination`, `glide.mode`, `master.usb_return_level` |

The defaults follow the factory bank rather than upstream's: the JP-8000 laws
(`mix.xmod_type`, `mix.pwm_law`, `filter.engine`, `lfo1/2.rate_law`,
`voice.env_law` all at the JP option), `filter.octave_control` full range,
`lfo2.waveform` triangle, `voice.unison_detune` mid, `env_pitch.release` 1 ms.
Every one of those is what all 63 factory programs use — see §13. The envelope
slopes were already right: their declared default maps to norm 128, which is
where every program sits.

## 3. Architecture

### 3.1 One shared core, one running timbre

There are 6 timbres and 20 shared voices. A full core per timbre would cost
~155 KB of FX buffers alone, so the engine runs **one core at a time**:

```
Jp8000Engine (one per timbre)      JpCore (one instance)
  saved patch, 187 B       ──────▶  SynthCore: 8 voices, 2 layers,
  bound/unbound flag                arp, clock, FX chain
```

`noteOn()` on a timbre that is not bound rebinds the core: all notes off, the
timbre's patch applied. `voicesNextBlock()` returns 0 for unbound timbres, so
only the bound one renders.

Because the runtime is unique, the descriptor caps the engine at one timbre
(`EngineDescriptor::maxInstances = 1`). The mixer's engine selector skips JP8K
once a timbre uses it, a loaded mixer demotes the extra JP8K timbres to another
engine, and loading a JP8K preset on a timbre while another one holds it is
refused (`Already used` on the load page, `Engine already in use` on **Load**).
In a build where JP8K is the only engine there is nothing to demote to, so the
limit cannot be applied and several timbres can still select it; the last one to
play takes the core.

The per-timbre serialized patch is unchanged by this: every timbre still stores
its own JP patch.

### 3.2 Audio path and the bus FX

preenFM3 renders one block per timbre: engine voices → `Timbre::voicesToTimbre()`
(sum) → `applyTimbreFx()` → mixer, pan, compressor, `FxBus`.

The JT's drive, tone, chorus and delay process the **sum** of the
voices — one chorus, not one per voice — and that sum only exists inside
`voicesToTimbre()`, which the engine cannot see. So `JpCore::renderBlock()`
renders the whole `SynthCore` bus itself and writes it into **one carrier
voice**; `Jp8000Engine::voicesNextBlock()` empties the others, so the host then
"sums" one real block and N empty ones — the bus unchanged.

This needs no hook in the core, and the engine already owns its voices. The
consequence is that per-voice pan and FX1 are unavailable to this engine, which
is intended: it has its own bus FX and FX1 is not exposed (§10).

### 3.3 Sample rate and block size

- `kSampleRate = 47916.0f`, matching
  [Common.h:63](../firmware/src/app/synth/Common.h#L63). Upstream supports 44.1
  and 48 kHz from the same source; 47916 is the same construction.
- `kBlockSize` 128 → **32**, matching
  [Common.h:40](../firmware/src/app/synth/Common.h#L40).

Time-based constants derive from `kBlockMs` and follow automatically; per-block
accumulators do not. Glide was the known case and is rescaled 32/128.

### 3.4 Voices

`SynthCore` owns **8 voices across two layers**; the engine renders layer A and
ignores layer B, which is why Voice Mode is dropped. `Jp8000Engine::noteOn()`
claims a preenFM3 voice as a *ledger entry* — it keeps the mixer's count honest
and lets `Timbre` steal — and mirrors the note to `SynthCore`, which allocates
its own audio voices internally. `getMaxVoices()` is 8.

### 3.5 Gain staging

Two attenuations stack here, so the engine has to declare its own level:

- `SynthCore` scales every voice by `kVoiceGain` = **0.125**, so its 8-voice bus
  peaks at 1.0 (upstream's polyphony normalization).
- The mixer scales every timbre by `TIMBRE_CHAIN_REF` = **0.2**
  ([Timbre.h:35](../firmware/src/app/synth/Timbre.h#L35)), then compensates with
  `voiceSumGain() / 0.2` after the per-timbre compressor
  ([Timbre.h:306](../firmware/src/app/synth/Timbre.h#L306)).

`Jp8000Engine` therefore overrides `voiceSumGain()` to **1.0**. With the default
0.2 the mixer assumed a 0.2 bus and applied its own 0.2 with no compensation:
one note came out 18 dB down, a full chord 14 dB down. The trim is applied
*after* `instrumentCompressor_`, so the JT's per-timbre compressor sees the
quiet pre-trim level and stays idle — the engine's own FX chain and limiter do
the dynamics.

`master.volume` stays at its 0.8 default (it is not exposed, §9); the Mixer's
per-instrument volume is the level control.

## 4. Memory

The engine's runtime, `jpCore`, is **160 248 B** in RAM_D1:

| Piece | Size |
|---|---|
| `SynthCore` + `ParameterStore` + comb pool | 54.5 K |
| FX pool (drive / tone / mod) | 18.7 K |

Plus **121.7 K in RAM_D2** for the delay lines, and 6 saved patches × 187 B.

Region totals depend on which engines are enabled. With PFM3, DX7 and JT8000
built: RAM_D1 463 512 B (88 %), RAM_D2 126 128 B (96 %), RAM_D2B 126 964 B
(97 %). RAM_D2 is the tightest and holds the delay, which is why the delay is
not longer; RAM_D2B holds the host reverb's buffers, RAM_D1 the engine state
plus the FX2 delay.

RAM_D2 is arbitrated: PreenSamp keeps its sample buffers (64 KB) in the same
region, so a build with both engines is refused at compile time
(`PreenSampSample.cpp`). Enabling one or the other is the intended choice.

## 5. Persistence

The blob is the patch, the name and `TimbreSharedParams`:

| Field | Bytes |
|---|---|
| header (`version` = 2, `paramCount` = 187) | 4 |
| `Jp8000Params` (one byte per parameter) | 187 |
| preset name | 16 |
| `TimbreSharedParams` (carries the reverb send) | 140 |
| **total** | **347** of 1019 available |

A `static_assert` pins it. The header check refuses a blob whose version or
parameter count does not match, so a preset from the 114-parameter build is a
clean refusal rather than a patch shifted by 83 bytes. Upstream's `JTP1` codec
(CRC, engineering units, ~6 bytes a parameter) was **not** adopted: preenFM3
already has its own container and magic.

## 6. MIDI

Upstream's `ParamID` *is* the NRPN number (`id = section << 7 | index`), and the
generated table carries a curated CC for 17 of the parameters, so all three
hooks are lookups: `midiData()`, `midiParamFeedback()`, `midiPatchParam()`.
Received changes go through `propagateNewEngineParamValueFromExternal()`, so a
controller is not echoed its own message.

### 6a. JP-8000 / JP-8080 program import

A JP program sent as SysEx is imported into the current timbre. Both machines
work with the same decoder, because the 239-vs-248 byte difference is entirely
**above offset 0x49**, the highest byte `JpMap::applyPatch()` reads (name,
LFOs, oscillators, filter, envelopes, FX, bend, glide, mono). A short payload is
copied into a zero-filled 248-byte buffer and both formats import identically.

| | JP-8000 | JP-8080 |
|---|---|---|
| Payload | 239 B | 248 B |
| Message (`F0` stripped) | 250 B | 259 B |
| Address | `01 00 40 00` upper, `01 00 42 00` lower | same, plus the user bank at `02 xx xx xx`, and a performance's two parts at `03 pp 40/42` |

`Jp8000Sysex.cpp` accepts a DT1 with a payload of at least 74 bytes (`0x4A`,
the last byte the converter reads) at one of those addresses, and **rejects a
bad Roland checksum** rather than importing a corrupt patch.

**Decoding happens in the main loop, not the ISR.** MIDI decoding runs inside
the audio DMA callback, and `JpMap::applyPatch()` writes the parameter store
some two hundred times — control-plane work by `ParameterStore`'s own contract.
So the ISR only hands the message over:

```
audio ISR   newByte() -> forwardSysex(): copy into sysexStaging[],
              set sysexPending, enqueue a SYSEX_RECEIVED async action
main loop   processAsyncActions(): Timbre::handleSysex() -> the import,
              clear sysexPending
```

`forwardSysex()` drops a message while `sysexPending` is set — the staging
buffer holds one. A consequence worth stating: **a bank dump is not supported**
as a live transfer; each program imports as its message arrives and the rest
are dropped.

**Four buffers** sit between the wire and the decoder, and every one was sized
for a three-byte note:

| Buffer | Was | Now |
|---|---|---|
| TinyUSB MIDI RX FIFO ([tusb_config.h:29](../firmware/src/platform/usb/tusb_config.h#L29)) | 64 | **512** |
| `usbMidi` ring ([preenfm3.cpp:77](../firmware/src/app/preenfm3.cpp#L77)) | 64 | **288** |
| `usartBufferIn` ring (DIN) | 64 | **288** |
| `sysexBuffer` / `sysexStaging` | 256 | **288** |

A patch dump arrives as one burst of ~63 USB-MIDI packets. The overflow is
silent and misleading: the message reaches the decoder **truncated**, its `F7`
lands 59 bytes in, and `parse()` rejects it as too short — which looks exactly
like "the SysEx never arrived", while a one-packet note works. This affected the
DX7's 163-byte voice dump too. `SYSEX_BUFFER_SIZE` lives in
[MidiDecoder.h](../firmware/src/app/midi/MidiDecoder.h) so the rings and the
decoder cannot disagree.

Behaviour worth knowing:

- **The import takes the core over**, exactly as a note does.
- **The Patch scope is reset first** by the converter. `PatchShared` (delay, EQ,
  mod FX) and `Global` (tempo) keep their values, so an imported JP sound keeps
  your delay extras. The reverb send is a shared parameter and is not touched
  either.
- **The "lower" part is ignored.** It would land on layer B, which this port
  does not render.

A whole bank can be built offline:
[gen_jp8000_bank_from_syx.cpp](../tools/gen_jp8000_bank_from_syx.cpp) runs every
program through the same importer on the host and writes a `.bnk` (its header
has the build line and the slot layout). Feeding it the two Lightfinger volumes
with `upper` gives 128 slots, one per performance — 64 from each.

## 7. Reverb: the host's, not the engine's

Neither the JP-8000 nor the JP-8080 has a reverb at all — it is an upstream
addition, `scope: global`, absent from every JP patch. The engine used to carry
the upstream plate; it now uses **preenFM3's global reverb** instead, which is
shared by every engine and lives after the mixer.

What that bought and cost:

| | Plate (removed) | Global reverb (now) |
|---|---|---|
| RAM_D1 | 91.5 K pool + 3.9 K object | **freed** |
| RAM_D2B | — | 108 K of `FxBus` buffers (relocated, see below) |
| Per preset | `reverb.mix` in the blob | **the send** (§7.1) |
| Shared between timbres | no, one per timbre | **yes, one reverb for the mix** |
| Where it sits | after the engine's FX chain | after the timbre, before the mixer |

Both positions hear the engine's delay repeats — the plate was last in
`SynthCore::renderBlock()`, the global send is fed by `mixAdd()` after the
timetre is summed — so dropping the plate did not change *what* the reverb
hears.

**`FxBus` had to move.** Its buffers are 157 K across three regions, and RAM_D2
is the JT delay's home (121.7 K of 128 K). So `delay3`, `delay4`, `predelay`,
`diffuser1` and `diffuser2` live in **RAM_D2B**, and `inputBuffer1..4` in
**RAM_D3**. All three are AXI SRAM and DMA-reachable; only the placement
changed.

### 7.1 The send is preset data

`TimbreSharedParams` gained `float reverbSend` (0..1, default 0), so **every**
engine's preset carries one and a patch can be dry or drenched without touching
a global setting:

- `Synth::mixAdd()` reads `timbres_[t].sharedParams().reverbSend`;
- the Mixer's per-instrument "Reverb send" row is **gone** — it was a mixer-bank
  value, the wrong lifetime for a per-patch amount. Its serialised byte stays in
  the mixer bank (written, never read) so an existing `USER.MIX` is not shifted;
- the value is edited from a **shared** page (§9), so the same knob serves the
  JT8000 and every other engine;
- PFM3 stores it on flash as **one byte, percent** (0..100), placed in the
  three padding bytes after `presetName` — so `FlashSynthParams` stays **976 B**
  and the field costs nothing. The live value is a 0..1 float in 0.01 steps, so
  percent is exact. Old presets read 0 there (padding), i.e. dry.

`FxBus::processBlock()` early-returns while nothing is sent, so a preset with
the send at 0 costs no reverb CPU at all — the default.

### 7.2 Two algorithms were dropped before the plate went

Shimmer (123.5 K) had nowhere to live. Hall (56.8 K) was measured against the
plate and sat a few dB lower for a comparable tail — not worth a third of the
reverb budget. Both are removed the same way, and it is the pattern to copy:

- `ReverbRack::kTotalPoolFloats` counts what is built;
- `instance(kShimmer)` / `instance(kHall)` return `nullptr`;
- `setAlgorithm()` **ignores** a selection whose instance is null.

That last point is not cosmetic: without it, selecting a missing algorithm faded
the rack into a null instance and left the reverb **silent**.

### 7.3 A damping control is a frequency, not a coefficient

Worth keeping because it was a real bug: the hall mapped `damp` to a raw filter
coefficient (`n * 0.85f`). For a one-pole lowpass that is merely dull; for the
**in-loop highpass** — which is `x - LP(x)` — it put the corner at ~10 kHz, so
every lap round the tank discarded everything below 10 kHz and the tail died in
300 ms at 15 dB below the plate. `onePoleCoeff()` and `expSweep()` now live in
[ReverbPrimitives.h](../firmware/src/app/engine/jt8000/third_party/jt/core/dsp/ReverbPrimitives.h)
and every algorithm maps a knob to a corner frequency.

## 8. Delay

**int16 (Q15), 650 ms, stereo — 121.7 KB in RAM_D2.**

| | |
|---|---|
| `kMaxDelayMs` | 650 ms |
| `kDelayLen` | `msToSamples(650) + 2` = **31 148 samples per line** |
| `kDelaySamples` | `2 × kDelayLen` = 62 296 |
| `kDelayBytes` | **124 592 B** |

Two independent circular lines in one array, `[left][right]`, each int16 Q15.
The chain works in float, so the write does `v × 32768` **clamped**
(`fxToLine()`) and the read does `× (1/32768)` with linear interpolation between
the two nearest samples. The clamp is the point: a runaway feedback loop
**saturates instead of wrapping**, the one failure an int16 line has that a
float line does not. Reads outside ±2.0 or NaN are zeroed *and* scrubbed at the
source so corruption cannot re-enter the loop. Q15 costs ~96 dB of SNR on the
repeats, below the 16-bit DAC and below the dry path.

The pool is a file-scope array pinned to `.ram_d2` in
[JpCore.cpp:20](../firmware/src/app/engine/jt8000/JpCore.cpp#L20), **not** a
`JpCore` member: as a member it landed in `.ram_d1` and overflowed the region by
63 KB. `FxChain::beginDelay()` attaches the lines; `begin()` still carves only
the modulation pair from the float pool, so a null delay leaves the delay inert.

**Why 650 ms.** Of the 15 distinct delay times the 63 factory programs use, only
one exceeds 650 ms (the longest is 1056 ms). Upstream's 10 s ceiling was a
Teensy-PSRAM luxury. The cost is that a synced 1/2 (1000 ms) or 1/4D (750 ms) at
120 BPM clamps to 650 ms — irrelevant in practice, since all 63 programs run the
delay Free and none uses the tape engine.

**The JP's delay level is a send, not a mix.** A JP program's DELAY LEVEL
(`0x42`) leaves the dry at unity and adds wet on top; `fx.delay_mix` is a
**crossfade** (`_delayDryCached = 1.0f - wet`). Fed straight in, a JP program at
level 127 imported with **no dry signal at all** — the note vanished into its
own echoes. `JpMap` now halves it (`Xform::DelayLevel`, `raw / 2`), which is the
closest one crossfade can get: at maximum the dry and the wet are about equal.
The export side doubles it back so a patch still round-trips. This only became
visible with a bank that carries delay at all: the factory bank has
`fx.delay_effect = 0` in every slot because it was built from the 114-parameter
table, which had no delay parameters.

**CPU: 2.6 % of the 480 MHz budget**, the same with 8 voices or none — ~260
cycles per stereo sample. The Q15 conversion is a small part; the interpolation
and the block-rate caches are the bulk.

## 9. Editor

Five main pages of six buttons, each button carrying one state per facet of the
object it names:

| Page | Buttons → states |
|---|---|
| **OSC** | `O1` [WAVE·MOD·ARB] · `O2` [WAVE·MOD·ARB] · `MIX` · `XMOD` |
| **FILTER** | `CUT` · `VA` · `TONE` |
| **Env/Lfo** | `AMP` [TIME·SLOPE] · `FLT` [TIME·SLOPE] · `PIT` [TIME·SLOPE] · `LFO1` [RATE·DEPTH] · `LFO2` [RATE·DEPTH] · `MOD` |
| **FX** | `DLY` [TIME·TAPE] · `REV` [SEND] · `OUT` |
| **GLOBAL** | `VOICE` · `GLIDE` · `BEND` · `VEL` · `TEMPO` · `ARP` [CTRL·FEEL·4 gate rows] |

22 buttons, 9 of them stateful. The display allows six main pages
(`EditorMainMenu::editMenu[6]`); the sixth slot is not an engine page but the
generic **Info** popup, which the editor exposes through `getInfo()` (the same
mechanism as the DX7). Six buttons per page is `BUTTON_SWITCH_1..6`.
`EditorEngine` remembers one state byte per *button* in `enginePageState_`,
addressed through `BUTTONID_ENGINE_PAGE_1..16` — sixteen, not eight, because nine
buttons need a remembered state and a one-state button costs no slot.

The page header prints the button's name, so a state reads "AMP TIME" rather
than a bare "TIME" that three buttons share.

### What the editor does not expose

| Hidden | Count | Why |
|---|---|---|
| The JP-8000 model constants (`mix.xmod_type`, `mix.pwm_law`, `filter.engine`, `lfo1/2.rate_law`, `voice.env_law`) | 6 | every factory program uses the JP value; they are defaults, not decisions |
| `filter.drive` | 1 | a second drive next to `fx.drive` on the same page read as a duplicate |
| `master.volume` | 1 | the mixer's per-instrument output already owns the level |
| Arp accent and ratchet rows, plus upstream's step-edit scratch knobs | 36 | a 16-step grid is a different widget; the gate rows ship first |

`REV` on the FX page is **one** slot: the send into the host's reverb. It is a
*shared* parameter (`CONTEXT_COMMON`), so `EditorJp8000` derives from
`EditorParamPage` — that base already knows how to describe and edit common
slots — and delegates the four methods for it while keeping every
engine-specific override.

Two details made this show a name and a blank value at first:

- The common page positions a value with `flatIndex % 4`, a layout hint from
  the flat `Pfm3Preset`. A block with **no** flat mirror (the send is carried by
  the preset codec, not the flat float array) has no hint, so it now falls back
  to its own encoder's column.
- `updateEncoderValueWithoutCursor()` had **no `DISPLAY_TYPE_PERCENT` case** —
  the type simply fell through `default:` and printed nothing. The send is the
  first percent parameter on a shared page, so nothing had exercised it.

The gate rows are the pragmatic fallback: four steps per state, four states.
The full grid (gates, accents and ratchets at once) is the same machinery as the
preenFM3 arp pattern page (`EditorSlotKind::Custom` +
`EditorCustomContext::ArpPattern`), which keys on `CommonParamId` and needs a
parallel implementation for engine parameters.

### Colours

The panel look is the JP-8000's own: **black** body, **steel blue** panels and
buttons, **cream** lettering.

`COLOR_STEEL_BLUE` is a palette entry (`0x383c55`) in
[TftDisplay.cpp:158](../preen_lib/src/display/TftDisplay.cpp#L158). It has to be
declared in the enum *and* assigned in `tftPalette` — the array is a
zero-initialised global, so an enum entry with no palette line silently renders
black.

[EditorJp8000.cpp:264](../firmware/src/app/engine/jt8000/EditorJp8000.cpp#L264)
sets the theme: `backgroundColor` black; every other background
(`headerBackground`, `titleBackgroundColor`, `pageLabelBackground`, both button
fills, `infoPopupBackground`) steel blue; all normal text cream.

Two of those are not obvious:

- **Both button backgrounds are the same steel blue.** The selected page is told
  apart by its label (cream against gray-light) and the 2 px state bar under it,
  not by its fill.
- **`buttonTextInactive` is GRAY_LIGHT, not the theme's usual GRAY.** On steel
  blue, `COLOR_GRAY` is 1.9:1 contrast — a label that reads as broken rather
  than dimmed. GRAY_LIGHT is 3.8:1.

The oscilloscope trace and the level meter keep their own colours: they live in
the shared display code and are not the engine's to theme.

### Logo

The main page shows a 240x60 logo instead of the title text
([EditorJp8000.cpp:330](../firmware/src/app/engine/jt8000/EditorJp8000.cpp#L330)),
from `Jp8000Logo.h` — generated like the DX7, PFM3, 909 and TB303 logos:

```sh
python3 scripts/generateLogoTables.py jp-8000.png --name jp8000Logo \
    > firmware/src/app/engine/jt8000/Jp8000Logo.h
```

The source must be an indexed 16-colour PNG with an even width. The CLUT entries
are **RGB565-pre-swapped** (the DMA2D writes little-endian, the ILI9341 reads
big-endian), which is why the generated palette looks nothing like the PNG.
`IMAGE_JT8000` in [Common.h:31](../firmware/src/app/synth/Common.h#L31) guards
it; undefined, the editor falls back to the text title. Costs 7 280 B of
`.rodata`.

### Value display rules

Three encoder columns, 78 px apart from x = 6, so the third column has 78 px
before the edge. Names use the large font, at most 7 characters. Values use the
**small font** (8 px), padded to exactly 8 so a shorter value erases a longer
one. Continuous values are formatted to be readable rather than exact (`20.0k`
cutoff, `1.14s` envelope, `+12.0st` detune, `-100c` fine, `50%` for a 0..1
knob). Selects longer than 8 characters get an explicit short name — plain
truncation was ambiguous (`MoogDV L` was both LP4 and LP2).

## 10. Build

[CMakeLists.txt](../firmware/src/app/engine/jt8000/CMakeLists.txt) globs the
engine sources into `preenfm3_firmware` and builds `third_party/jt` as a static
library (it needs C++17; the firmware is C++11).

The library is built at **`-O3`**, not the firmware's `-Ofast`: `-ffast-math`
changes float semantics in the filter and oscillator feedback paths. It also
carries **`-ffunction-sections -fdata-sections`** — without them the library is
one `.text` and `--gc-sections` cannot drop anything, which cost ~9 KB of dead
DSP and made the SysEx importer look expensive.

`-funroll-loops` is the switch `-DJT8000_UNROLL`, default **OFF**: it doubles
the hot code (per-block path 26 K → 46 K against a 16 K I-cache) and is 78 KB
bigger. Measure both with `stats` before changing it.

Two rules that cost a phase to learn:

1. `target_compile_options()` reaches only the sources of its own target, so an
   engine library must apply the optimization flags itself. Built at `-O0`, one
   SuperSaw voice took 19 % of the audio budget.
2. The vendored tree is frozen; upstream is a reference, not a dependency.

## 11. Files touched outside the engine folder

| File | Why |
|---|---|
| `Common.h` | `REVERB_ENABLED` / `FX2_ENABLED` off, `PPMIMAGE_ENABLE` fix, `IMAGE_JT8000` |
| `PPMImage.h/.cpp` | `#ifdef` → `#if` (the macro is `0`; `#ifdef` compiled it in) |
| `Timbre.h/.cpp` | `friend`, `usesOwnArpeggiator()` checks |
| `SynthEngine.h` | `usesOwnArpeggiator()`, `reusesSameNoteVoice()` |
| `EditorEngine.h/.cpp` | `enginePageState_` 8 → 16 |
| `EditorCommon.cpp` | Arp/Fx menu follows `FX2_ENABLED` |
| `MidiDecoder.h/.cpp` | `SYSEX_RECEIVED` action, staging buffer, `SYSEX_BUFFER_SIZE` |
| `preenfm3.cpp` | `usbMidi` ring 64 → 288 |
| `tusb_config.h` | MIDI RX FIFO 64 → 512 |
| `TftDisplay.h/.cpp` | `COLOR_STEEL_BLUE` |
| `TimbreParams.h` | `TimbreSharedParams::reverbSend` |
| `Pfm3Preset.h`, `Pfm3FlashFormat.*`, `StaticAsserts.cpp` | the same field in the PFM3 flash format (1 byte in the `presetName` padding, **+0 B**) |
| `Synth.cpp` | `mixAdd()` takes the send from the preset, not the mixer |
| `ScreenMixer.cpp` | the Mixer's "Reverb send" row goes |
| `CommonParam.h`, `CommonParamTable.cpp`, `EditorCommon.cpp` | `CommonBlock::Reverb` + the shared "Rev" page |
| `FxBus.cpp` | buffers moved out of RAM_D2 |
| `Common.h` | `REVERB_ENABLED` back on |

`SynthEngine.h` was back to unmodified after phase 8c and is edited again only
for the two virtuals this engine needs.

## 12. Development phases

Each phase was finished and measured before the next started. The details live
in the code and the vendored `README.md`; this is the shape of the work.

| Phase | What | Notes |
|---|---|---|
| 0 | Skeleton | registered, silent, +2.8 K flash |
| 1 | The spike: one voice, one wave | vendored core in, +31 K RAM; CPU ceiling decided |
| 2 | The complete voice | 114 parameters, generated table |
| 3 | Poly / mono / unison / legato | policies on top of `Timbre::allocateVoice` |
| 4 | Bus FX (drive, tone, chorus) | +19.6 K for the mod pool |
| 5 | Persistence and MIDI | blob, NRPN = ParamID |
| 6 | Editor | five mains, one button per page (redesigned in 13) |
| 7 | Factory bank | `.bnk` generator, first CPU measurements |
| 8 | Make the room | three compile switches: **−224 K RAM** |
| 9 | `SynthCore` in, `JpCore` out | arp, sequencers, clock, layers, FX |
| 10 | Reverb | plate, +148 K; dropping shimmer **−70 K flash** |
| 11 | Delay | 0.65 s int16, +121.7 K RAM_D2, +0.4 K flash |
| 12 | The parameters worth having | reverb, delay, velocity, arp, tempo |
| 13 | Editor redesign | six pages of six buttons, states |
| 14 | Storage and bank v2 | blob version 2, one byte per parameter |
| 15 | JP-8000 / JP-8080 SysEx import | net **−3.4 K flash** |
| 16 | Plate out, host reverb in | **−95 K RAM_D1**, one shared send |

Phases 8-11 are the engine work; 12-15 are the consequences (table, UI, presets,
interop). Phase 8 had to come first: it is what pays for 9-11.

Phase 15 is the only net-negative phase: the importer brings ~5.4 K of converter
code back into the image, and the section flags let the linker drop ~9 K of dead
DSP it had been keeping.

### Bugs found along the way

Worth knowing, because each one was silent:

- **`kBlockSize` 128 → 32** rescales time constants automatically but not
  per-block accumulators. Glide was four times too fast.
- **The generator's `ui:` regex** required the map to end at `group`, so three
  parameters written as `{section: 9, group: 0, control: pot}` were missing from
  the table — including `env_pitch.depth`, which made the pitch envelope inert.
- **`kParams` as `static constexpr`** gave every translation unit its own 21 KB
  copy; three were in the image. `inline constexpr` merged them.
- **`renderBlock()` drains notes before parameters**, so a note queued with a
  poly-mode change played with the old mode and was then killed. Fixed with a
  public `drainParams()`.
- **A missing reverb algorithm faded the rack into silence** instead of keeping
  the running one (`setAlgorithm()` now ignores a null instance).
- **The delay level is a send, not a mix** (§8).
- **Four MIDI buffers sized for a note** truncated every SysEx (§6a).
- **`applyParams()` only set the 114 parameters in its table**, so the other 83
  kept whatever the store was constructed with — and seven of the 114 had
  drifted from the declared default.

## 13. What the presets use

Measured from the 63 factory programs: every one imported through `JpMap` and
every parameter classified by how many distinct values it takes.

| Bucket | Count |
|---|---|
| Varies across the 63 programs | **62** |
| Constant in all 63, but away from the default | 46 |
| Functional, no preset uses it | 189 |
| Dead — no handler at all | 15 |

Of the 62, **44 deviate in 11 or more programs** — `filter.env_amount` 58,
`fx.treble_gain` 58, `env_amp.release` 57, `env_filter.decay` 56,
`filter.cutoff` 54 — and only 8 deviate in 1-3 (`lfo1.waveform`, `fx.drive`,
`voice.legato`, `osc2.ring_mix`, `mix.osc1`, `env_pitch.attack`,
`voice.bend_range`, `voice.bend_range_down`).

The 46 constants are mostly the JP-8000 itself: `JpMap::applyPatch()` writes the
JP laws on purpose so an imported patch sounds like a JP. Those are **defaults,
not knobs** (§2). Eighteen more are the arpeggiator's step gates, all on — an
artefact of a section the JP-8080 SysEx cannot carry.

The 189 that no preset touches are the reverb (now removed), the delay's extras, the arp
control, the arp accents and ratchets, the oscillator extras (feedback, DC,
ring, arbitrary wave), velocity, and the sections this port does not carry.

**The measurement has a limit worth stating:** the JP-8080 SysEx cannot encode
the envelope slopes, the rate/PWM/X-mod laws, the OB-Xa modes or velocity
sensitivity, so "never used" partly measures the import path rather than user
intent. Nothing was deleted on this evidence — only demoted to a page or hidden.

## 14. Risks

| Risk | Mitigation |
|---|---|
| CPU headroom | 71.9 % at 8 voices, 74.6 % with the delay. Measured on the device, not estimated |
| RAM_D2 at 96 % | the delay is 121.7 K of 128 K; it is the first thing to shrink if anything else needs that region |
| `SynthCore` owns its voices and cannot use preenFM3's pool | carrier-voice rendering; the pool claim is real, so the mixer stays honest |
| preenFM3's arp and the JT arp both run | `SynthEngine::usesOwnArpeggiator()`; `Timbre` checks it in three places |
| A bank dump cannot be imported live | one message at a time; build the `.bnk` offline instead |
| Grid editors are the largest remaining UI work | arp gates ship as 4-step rows; the full grid is a separate job |
| Upstream changes after we vendor | the vendored copy is frozen |
| MIT upstream, GPLv3 firmware | compatible; keep the upstream headers intact |

## 15. Credits

Engine (oscillators, filters, envelopes, LFOs, effects, parameter table, patch
codec) © 2026 Kris Bishop, MIT — `github.com/bk40-home/Jteensy8000`. The
vendored files keep their notices. JP-8000 and JP-8080 are trademarks of Roland
Corporation; this engine is not made by, endorsed by or affiliated with them.
