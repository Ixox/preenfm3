# USB Audio (capture / device to host)

The firmware exposes a **USB Audio Class 2 (UAC2) duplex device** plus
**USB-MIDI** on the same cable, as one composite device. It runs on
**TinyUSB v0.21.0** (vendored in `third_party/tinyusb/`), not the ST USB
Device Library.

- UAC2, PCM, **48000 Hz**, selected by the "Usb Audio" setting:
  - **2/2 24b** (default): one duplex function, 24-bit. Capture is the sum of
    the three stereo DACs; playback is mixed into the **selected DAC pair**
    (default `out 1-2` = DAC1). The capture is tapped before the mix, so the
    host never records itself.
  - **2/6 16b**: one duplex function with a 6-channel capture
    (DAC1/2/3 interleaved on a single clock domain) and a 2-channel playback
    (host -> selected DAC pair), both 16-bit. One function = one
    card/clock/PCM device. See
    [2/6 16b](#26-16b-one-duplex-function).
- MIDI and audio coexist as a single composite device: `0483:5723`,
  product `"preenfm3"`.

## Menu setting

`MENU -> Config -> Usb Audio` selects `Off`, `2/2 24b` (default) or
`2/6 16b`. The value is stored as `usbaudio=0/1/2` in the config file and
is read **at boot**, so a reboot is required to apply a change:

- **Off** (`0`): a MIDI + CDC descriptor; the audio function, its interfaces and
  endpoints are absent. The host sees MIDI and the CDC console, but no PCM.
- **2/2 24b** (`1`): the 1-function duplex descriptor (USB-MIDI + UAC2 24-bit
  capture/playback, 2 channels).
- **2/6 16b** (`2`): USB-MIDI + one UAC2 duplex function with a 6-channel
  capture and a 2-channel playback (one card with 6 capture + 2 playback
  channels). 5/9 endpoints, 306/320 FIFO words.

Directly below `Usb Audio`, **`Usb route`** (`usbaudioout=0/1/2`) routes the
2-channel USB playback to:

- **`out 1-2`** (`0`, default): DAC1
- **`out 3-4`** (`1`): DAC2
- **`out 5-6`** (`2`): DAC3

It applies to both USB audio modes and is applied on OK without a reboot. It
has no effect when `Usb Audio` is `Off`. The USB capture is pre-mix, so the
host never records the USB playback, whichever output is selected.

It is independent of `Usb Midi`, which only gates USB MIDI output today.

## Device layout

Device descriptor: `bcdUSB = 0x0200`, `bDeviceClass = MISC`,
`bDeviceSubClass = COMMON`, `bDeviceProtocol = IAD`. The table below is the
default `2/2 24b` layout; `2/6 16b` uses its own descriptor set (see
[below](#26-16b-one-duplex-function)).

| Interface | Alt | Class | Endpoints |
|-----------|-----|-------|-----------|
| 0 | 0 | Audio / AudioControl (MIDI) | — |
| 1 | 0 | Audio / MIDIStreaming | bulk OUT `0x01`, bulk IN `0x81`, 64 B |
| 2 | 0 | Audio / AudioControl (UAC2) | — |
| 3 | 0 | Audio / AudioStreaming IN | — |
| 3 | 1 | Audio / AudioStreaming IN | isochronous IN `0x82`, 288 B, 1 ms |
| 4 | 0 | Audio / AudioStreaming OUT | — |
| 4 | 1 | Audio / AudioStreaming OUT | isochronous OUT `0x02`, 288 B, 1 ms |

The audio function has an IAD (`bFirstInterface = 2`, 3 interfaces,
`bFunctionProtocol = 0x20`). The descriptor is a local duplex macro in
`usb_descriptors.c`, based on TinyUSB's UAC2 headset example:

- Audio EP: 288 bytes = 48 frames × 2 ch × 3 B, `bInterval = 1`.
- UAC2 clock source ID 4; capture path 1 (mic) → 2 (feature unit) → 3
  (USB streaming); playback path 5 (USB streaming) → 6 (headphones).
- No AC interrupt endpoint and no feedback endpoint (endpoint budget).
- The feature unit/terminal controls are answered but only store values;
  mute/volume do not affect the stream.

## TinyUSB configuration

`firmware/src/platform/usb/tusb_config.h`:

```c
CFG_TUD_MIDI                                  1
CFG_TUD_AUDIO                                 1
CFG_TUD_AUDIO_ENABLE_EP_IN                    1
CFG_TUD_AUDIO_ENABLE_EP_OUT                   1
CFG_TUD_AUDIO_ENABLE_FEEDBACK_EP              0
CFG_TUD_AUDIO_FUNC_1_SAMPLE_RATE              48000
CFG_TUD_AUDIO_FUNC_1_N_BYTES_PER_SAMPLE_TX    3
CFG_TUD_AUDIO_FUNC_1_N_CHANNELS_TX            6
CFG_TUD_AUDIO_FUNC_1_N_BYTES_PER_SAMPLE_RX    3
CFG_TUD_AUDIO_FUNC_1_N_CHANNELS_RX            2
CFG_TUD_AUDIO_EP_SZ_IN                        576
CFG_TUD_AUDIO_EP_SZ_OUT                       288
CFG_TUD_AUDIO_FUNC_1_EP_IN_SZ_MAX             576
CFG_TUD_AUDIO_FUNC_1_EP_IN_SW_BUF_SZ          1728
CFG_TUD_AUDIO_FUNC_1_EP_OUT_SZ_MAX            288
CFG_TUD_AUDIO_FUNC_1_EP_OUT_SW_BUF_SZ         1152
```

These are the maximum buffers shared by both modes. TinyUSB takes the real
per-function format from the endpoint descriptor, so the
`N_BYTES_PER_SAMPLE_*` values above are not what the host sees.

Device stack files in `firmware/src/platform/usb/`:

| File | Role |
|------|------|
| `tusb_config.h` | TinyUSB configuration |
| `usb_glue.c/.h` | PA11/PA12 AF10, OTG FS clock/IRQ, `tusb_init()`, `usbTask()` |
| `usb_descriptors.c` | Device/config/string descriptors (MIDI + UAC2 duplex) |
| `usb_midi.c/.h` | MIDI TX ring + RX poll into `preenfm3_usbDataReceive()` |
| `usb_audio_tx.c/.h` | UAC2 control callbacks, capture top-up, playback drain (single function) |

`firmware/src/platform/cubemx/stm32h7xx_it.c` routes `OTG_FS_IRQHandler` to
`tusb_int_handler(0, true)`. `main.c` calls `usbInit()` and `usbTask()`.

## UAC2 control requests

Linux queries the clock at probe. TinyUSB has no default implementation, so
`usb_audio_tx.c` implements `tud_audio_get_req_entity_cb()` (and a small
`tud_audio_set_req_entity_cb()` for mute/volume):

- entity 4 (clock source): `GET_CUR` sample frequency, `GET_RANGE` (one
  sub-range, 48000..48000), `GET_CUR` clock valid.
- entity 2 (feature unit): mute/volume current value and volume range.
- entity 1 (input terminal): connector control.

Without the clock `GET_RANGE` answer, Linux reports
`parse_audio_format_rates_v2v3(): unable to retrieve number of sample rates`
and creates no PCM device.

## Audio data path

Capture (device → host):

1. In both SAI callbacks (`preenfm3.cpp`) after `buildNewSampleBlock()`,
   `usbAudioPush()` feeds the three stereo DAC buffers. In mode 1 it sums them
   in int64 and clamps to 24-bit; in mode 2 it interleaves DAC1/2/3 as six
   channels. The push happens before the playback mix, so the host never
   records itself.
2. `usb_audio.c` resamples 47916 → 48000 with a persistent linear phase and a
   servo on the ring fill; the ring holds **int32** left-justified frames.
3. `usbAudioPullPacked()` pops 48 frames and packs them: 2ch 24-bit
   little-endian (288 B) in mode 1, 6ch 16-bit little-endian (576 B) in
   mode 2.
4. `usbAudioTask()` tops up the TinyUSB IN FIFO whenever it has room for a
   full packet (it no longer writes exactly one packet per millisecond). This
   is the pacing fix: UI/display stalls no longer underrun the FIFO.

Playback (host → device):

1. `usbAudioPlaybackDrain()` (called from the 1 kHz SysTick) drains
   `tud_audio_n_available()` from the OUT FIFO, in whole frames (6-byte 2ch
   24-bit in mode 1, 4-byte 2ch 16-bit in mode 2), and
   `usbAudioPlaybackPush()` unpacks them into a 48 kHz int32 ring. Keeping
   this out of the main loop prevents TFT/UI stalls from starving the 6 ms
   OUT FIFO.
2. The SAI callback calls `usbAudioPlaybackPull()`: it resamples
   48000 → 47916 (output-driven, linear, ring-fill servo) and returns int32
   frames. The ring only primes/resumes once it is half full
   (`USB_AUDIO_PB_PREFILL`), so an underrun cannot immediately re-prime with
   an almost empty ring and underrun again.
3. `mixUsbPlayback()` in `preenfm3.cpp` adds those frames to the **selected
   DAC pair** (`Usb route`, default DAC1) and clamps to the 24-bit range, after
   the capture push (no loopback).

The synth runs at 47916 Hz, not 48000 Hz; the resampler absorbs the
difference. There is no feedback endpoint: the capture IN is asynchronous and
the playback OUT is adaptive, both resampled on the device.

### Fixes included here

- **int32 interpolation overflow**: the linear-interpolation difference is
  computed in `int64_t` before the multiply (`(int64_t)l - prevL`), not in
  `int32_t`. The old code could wrap on large sample swings and produce
  broadband noise.
- **FIFO pacing**: `usbAudioTask()` tops up the TinyUSB IN FIFO instead of
  writing one packet per `HAL_GetTick()` millisecond. The old pacing
  underran the FIFO whenever the main loop was late.
- **Playback prefill + deterministic drain**: playback starts/resumes only
  when its ring is half full, and the OUT FIFO is drained from the 1 kHz
  SysTick rather than the main loop. This removes the periodic click caused
  by repeated underrun/re-prime cycles when the UI stalled the main loop.

## 2/6 16b (one duplex function)

The `2/6 16b` setting is **one UAC2 duplex function** carrying a
6-channel capture (DAC1/2/3 interleaved on a single clock domain) and a
2-channel playback (host -> selected DAC pair), both 16-bit. Because it is a single
function, the host groups the channels into one card/clock/PCM device (the
same presentation pattern as a multi-channel audio interface).

- **OTG1_FS limits**: `EP_MAX_FS = 9` (EP0 + 8 data), `DFIFO_DEPTH_FS = 320`
  words. No feedback endpoints, no AC interrupt endpoints.
- **Layout**: USB-MIDI (interfaces 0/1) + one audio function at interfaces
  2/3/4: AC 2, AS IN 3 (EP `0x82` IN), AS OUT 4 (EP `0x02` OUT), one shared
  clock source (ID 4).
- **Capture**: 6 channels, 16-bit, 48 frames/ms -> 576 B/ms = 144 FIFO words.
- **Playback**: 2 channels, 16-bit, 48 frames/ms -> 192 B/ms; shared RX FIFO
  `34 + 2 * 48 = 130` words.
- **Budget**: 144 TX + 130 RX + EP0 16 + MIDI 16 = **306 / 320** words,
  **5 / 9** endpoints.
- **16-bit only**: 24-bit does not fit (6ch 24-bit needs 216 TX + 178 RX).
  A single-function 4-in/4-out is also impossible (354/320).
- **Mixing**: capture channels 0..5 are DAC1 L/R, DAC2 L/R, DAC3 L/R; playback
  is added to the selected DAC pair (`Usb route`, default DAC1), after the
  capture push (no loopback).
- **Host grouping**: one ALSA card with one PCM device
  (`hw:CARD=preenfm3,0`) carrying 6 capture + 2 playback channels. PipeWire
  `pro-audio` shows one 6-channel source node and one 2-channel sink node under
  that device.
- **Buffers**: one 768-frame int32 6-channel capture ring plus one 768-frame
  int32 stereo playback ring in `.ram_d2b`; RAM_D2B at ~74%.
- A reboot is required: the setting only selects the descriptor set at boot.

## USB-MIDI

`usb_midi.c` uses the TinyUSB **packet** API (`tud_midi_packet_read()`), because
`preenfm3_usbDataReceive()` expects 4-byte USB-MIDI event packets (it parses
the CIN nibble and cable number). `tud_midi_stream_read()` would strip the CIN
and the notes would be dropped. MIDI Out is queued with `usbMidiQueue()` and
sent with `tud_midi_stream_write()`.

## Files

| File | Change |
|------|--------|
| `firmware/src/platform/usb/*` | TinyUSB device stack (config, glue, descriptors, MIDI, audio TX) |
| `firmware/src/app/synth/usb_audio.c/.h` | Capture/playback rings, 16/24-bit pack/unpack, resamplers |
| `firmware/src/app/preenfm3.cpp` | `usbAudioPush()` from both SAI callbacks; playback mixed into the selected DAC pair |
| `firmware/src/app/midi/MidiDecoder.cpp` | `usbMidiQueue()` instead of `USBD_LL_Transmit()` |
| `firmware/src/platform/cubemx/stm32h7xx_it.c` | `tusb_int_handler(0, true)` |
| `firmware/src/app/main.c` | `usbInit()` / `usbTask()` |
| `third_party/tinyusb/` | Vendored TinyUSB v0.21.0 (`src/`, `LICENSE`) |

## Verification

On Linux:

```sh
arecord -l
# card N: preenfm3 ... device 0: USB Audio
cat /proc/asound/cardN/stream0      # Capture: S24_3LE, 2 ch, 48000, EP 0x82
arecord -D hw:CARD=preenfm3 -f S24_3LE -r 48000 -c 2 -d 2 /tmp/cap.wav
aplay   -D hw:CARD=preenfm3 -f S24_3LE -r 48000 -c 2 /tmp/cap.wav
```

`arecord` exits 0 and writes 288044 bytes for 2 s (96000 frames × 3 B × 2 ch
+ 44 header). The device now also has a playback PCM, so Bitwig/PipeWire list
it as duplex. `amidi -l` shows `preenfm3 MIDI 1`.

For `2/6 16b`, `stream0` reports a 6-channel `S16_LE` capture (EP `0x82`)
and a 2-channel `S16_LE` playback (EP `0x02`) under the **same** PCM device
(`/proc/asound/pcm` shows one line for the preenfm3, with both playback and
capture). Under PipeWire, switch the card to the `pro-audio` profile to get
the 6-channel source and stereo sink (`pactl set-card-profile
alsa_card.usb-... pro-audio`).

Set `Usb route` to `out 1-2`, `out 3-4` and `out 5-6` and confirm the analog
playback follows the selected DAC pair. The 6-channel USB capture remains
synth-only (the USB playback is mixed after the capture tap), so it does not
contain the host playback on any setting.

Benign kernel messages at probe:

- `Warning! Unlikely small volume range (=180)` — informational; the feature
  unit reports -90..+90 dB in 1 dB steps.
- `Quirk or no altset; falling back to MIDI 1.0` — snd-usb-midi informational.

## Notes / landmines

- **TinyUSB DFIFO depth**: `third_party/tinyusb/src/portable/synopsys/dwc2/dwc2_stm32.h`
  is patched to `DFIFO_DEPTH_FS 320` (the H7 OTG1_FS has 1.25 KB = 320 words).
  Upstream hardcodes 1024, which places TX FIFOs outside the physical FIFO and
  yields zero-length isochronous packets.
- **CDC console bandwidth**: the console bulk endpoints are 32 bytes
  (`CFG_TUD_CDC_TX/RX_EPSIZE`), which is the first thing to raise if the console
  feels slow. The DFIFO budget is already tight (316/320 words), so going to
  64 bytes needs a trade elsewhere. Measure first with the console command
  `usbbench`; see [preenfm3_usb_console.md](preenfm3_usb_console.md#usb-benchmark).
- 24-bit is packed little-endian as 3 bytes/sample; `S24_3LE` on Linux.
- The capture is tapped before the playback mix, so the host does not record
  its own playback (no loopback), whichever DAC pair `Usb route` selects.
- The audio `bInterval`/packet size is fixed at 48 frames/ms; the resampler
  must keep up, so do not increase the block size without checking CPU load.
- The ST USB Device Library was removed; nothing in `firmware/` uses `USBD_*`
  or `HAL_PCD` any more.
