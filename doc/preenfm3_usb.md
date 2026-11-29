# preenfm3 USB

## Scope

This document describes the USB side of the preenfm3 firmware:

- device identity and strings;
- how the `Usb Audio` setting selects a descriptor set;
- the three firmware configurations (MIDI + CDC, 2/2 24-bit + CDC, 2/6 16-bit + CDC);
- interfaces, endpoints and buffer budgets;
- TinyUSB configuration;
- the enumeration and initialisation sequence;
- the class glue for MIDI, UAC2 audio and the CDC console;
- the separate bootloader USB mass-storage device.

The console protocol itself is documented in
[doc/preenfm3_usb_console.md](preenfm3_usb_console.md). UAC2 audio is
documented in [doc/usb_audio.md](usb_audio.md) and
[doc/tiny_usb_port.md](tiny_usb_port.md).

## Device identity

The firmware is a USB full-speed composite device:

| Field | Value |
|---|---|
| VID | `0x0483` |
| PID | `0x5723` |
| `bcdUSB` | `0x0200` |
| `bcdDevice` | `0x0100` |
| EP0 size | 64 bytes |
| Configurations | 1 |
| Manufacturer string | `Xavier Hosxe` |
| Product string | `preenfm3` |
| Serial string | 24 hex characters from the STM32 UID |
| Language ID | `0x0409` (English) |

The custom PID is deliberate: ST's `0x5740` is the standard CDC Virtual COM
Port PID, and hosts tend to label the audio interface as a serial port when it
is used. `0x5723` keeps the composite device distinct.

All three configurations include the CDC console, so the device descriptor
always uses the USB MISC/IAD class (`bDeviceClass = TUSB_CLASS_MISC`, subclass
`MISC_SUBCLASS_COMMON`, protocol `MISC_PROTOCOL_IAD`). Only the configuration
descriptor changes with `Usb Audio`.

## Settings that affect USB

The relevant settings are in the firmware's MIDI/Config menu
([firmware/src/app/ui/Menu.cpp](../firmware/src/app/ui/Menu.cpp)):

| Setting | Values | Effect on USB |
|---|---|---|
| `Usb Midi` | `Off`, `In`, `In/Out` | MIDI routing/behaviour only. The USB-MIDI interface is always present in every descriptor set. |
| `Usb Audio` | `Off`, `2/2 24b`, `2/6 16b` | Selects the descriptor set and the UAC2 class mode at boot. `Off` means no audio; MIDI and the CDC console remain. |
| `Usb route` | `out 1-2`, `out 3-4`, `out 5-6` | Selects the USB playback destination. Does not change descriptors. |

Defaults ([firmware/src/app/synth/SynthState.cpp](../firmware/src/app/synth/SynthState.cpp)):

```text
MIDICONFIG_USB           = 2   (In/Out)
MIDICONFIG_USB_AUDIO     = 1   (2/2 24b)
MIDICONFIG_USB_AUDIO_OUT = 0   (out 1-2)
```

[MIDICONFIG_USB_AUDIO](../firmware/src/app/ui/Menu.h#L27) is the only setting
that changes the USB descriptors.
It is read once at boot in [preenfm3Init()](../firmware/src/app/preenfm3.cpp#L103):

```text
usbConsoleInit();
usbInit(synthState.fullState_.midiConfigValue[MIDICONFIG_USB_AUDIO]);
```

Changing `Usb Audio` therefore requires a reboot. The value is captured in
[usbAudioMode](../firmware/src/platform/usb/usb_descriptors.c#L7) before
[tusb_init()](../third_party/tinyusb/src/tusb.h#L169); the host enumerates
afterwards.

`Usb Midi` does not remove the MIDI interface from the descriptor. It controls
the MIDI behaviour/routing (for example, whether USB MIDI OUT is sent). The
interface and its endpoints remain enumerated in all three configurations.

## Descriptor selection and initialisation

[usbInit(mode)](../firmware/src/platform/usb/usb_glue.c#L9) in
[firmware/src/platform/usb/usb_glue.c](../firmware/src/platform/usb/usb_glue.c)
does the following, in order:

1. Enable GPIOA, configure PA11/PA12 as OTG FS alternate function 10.
2. Enable the USB OTG FS clock, set `OTG_FS_IRQn` priority to 4, enable the IRQ.
3. Enable the USB voltage detector.
4. [usbDescriptorsSetMode(mode)](../firmware/src/platform/usb/usb_descriptors.c#L9)
   stores the mode in the static
   [usbAudioMode](../firmware/src/platform/usb/usb_descriptors.c#L7) variable
   ([usb_descriptors.c](../firmware/src/platform/usb/usb_descriptors.c)).
5. [usbAudioInit(mode)](../firmware/src/platform/usb/usb_audio_tx.c#L32)
   configures the UAC2 class state and the app-side audio mode.
6. [tusb_init()](../third_party/tinyusb/src/tusb.h#L169) starts the TinyUSB
   device stack.

The descriptor callbacks
([usb_descriptors.c](../firmware/src/platform/usb/usb_descriptors.c)) are
called by TinyUSB during host enumeration, after
[tusb_init()](../third_party/tinyusb/src/tusb.h#L169):

| Callback | What it returns |
|---|---|
| `tud_descriptor_device_cb()` | `desc_device` (MISC/IAD) for all modes. |
| `tud_descriptor_configuration_cb()` | `desc_configuration_midi_cdc` (mode 0), `desc_configuration` (mode 1), or `desc_configuration_6out2in` (mode 2). |
| `tud_descriptor_string_cb()` | Language ID, manufacturer, product, serial number. |

[OTG_FS_IRQHandler()](../firmware/src/platform/cubemx/stm32h7xx_it.c#L288) in
[firmware/src/platform/cubemx/stm32h7xx_it.c](../firmware/src/platform/cubemx/stm32h7xx_it.c)
calls [tusb_int_handler()](../third_party/tinyusb/src/device/usbd.h#L107).

The main loop calls [usbTask()](../firmware/src/platform/usb/usb_glue.c#L30)
([firmware/src/app/main.c](../firmware/src/app/main.c)), which runs:

```text
tud_task()
usbMidiTask()
usbAudioTask()
usbConsoleTask()
```

[tud_task()](../third_party/tinyusb/src/device/usbd.h#L95) processes
enumeration, control requests and class events; the three class tasks move data
between TinyUSB and the application.

## Firmware descriptor sets

There are three configuration descriptor sets and one device descriptor. The
`Usb Audio` setting selects the configuration before `tusb_init()`.

### Descriptor declarations

All declarations are in
[usb_descriptors.c](../firmware/src/platform/usb/usb_descriptors.c).

| `Usb Audio` | Mode | Configuration descriptor | Device descriptor |
|---|---|---|---|
| `Off` | 0 | `desc_configuration_midi_cdc` ([L106](../firmware/src/platform/usb/usb_descriptors.c#L106)) | `desc_device` ([L198](../firmware/src/platform/usb/usb_descriptors.c#L198)) |
| `2/2 24b` | 1 | `desc_configuration` ([L93](../firmware/src/platform/usb/usb_descriptors.c#L93)) | `desc_device` ([L198](../firmware/src/platform/usb/usb_descriptors.c#L198)) |
| `2/6 16b` | 2 | `desc_configuration_6out2in` ([L175](../firmware/src/platform/usb/usb_descriptors.c#L175)) | `desc_device` ([L198](../firmware/src/platform/usb/usb_descriptors.c#L198)) |

- All three modes include the CDC console, so the device descriptor is always
  MISC/IAD; only the configuration descriptor changes.
- The configuration callback is
  [tud_descriptor_configuration_cb()](../firmware/src/platform/usb/usb_descriptors.c#L183);
  the device callback is
  [tud_descriptor_device_cb()](../firmware/src/platform/usb/usb_descriptors.c#L217).
- The selected mode is stored by
  [usbDescriptorsSetMode()](../firmware/src/platform/usb/usb_descriptors.c#L9) in
  [usbAudioMode](../firmware/src/platform/usb/usb_descriptors.c#L7).
- The composite bodies are built by
  [TUD_AUDIO20_DUPLEX_2CH_DESCRIPTOR](../firmware/src/platform/usb/usb_descriptors.c#L29)
  and
  [TUD_AUDIO20_DUPLEX_6IN_2OUT_DESCRIPTOR](../firmware/src/platform/usb/usb_descriptors.c#L126).
- The total-length constants are
  [CONFIG_TOTAL_LEN](../firmware/src/platform/usb/usb_descriptors.c#L91),
  [CONFIG_MIDI_CDC_LEN](../firmware/src/platform/usb/usb_descriptors.c#L104) and
  [CONFIG_6OUT2IN_LEN](../firmware/src/platform/usb/usb_descriptors.c#L173).
- Strings are declared in
  [string_desc_arr](../firmware/src/platform/usb/usb_descriptors.c#L232) and
  returned by
  [tud_descriptor_string_cb()](../firmware/src/platform/usb/usb_descriptors.c#L252).

### Mode 0: `Usb Audio = Off` (MIDI + CDC console)

Descriptor: [`desc_configuration_midi_cdc`](../firmware/src/platform/usb/usb_descriptors.c#L106)

| Item | Value |
|---|---|
| Interfaces | 0 MIDI, 1 MIDI streaming, 2 CDC communication, 3 CDC data (total 4) |
| Device class | `0xEF/0x02/0x01` (MISC/IAD) |
| Endpoint `0x01` | MIDI OUT, 64 bytes |
| Endpoint `0x81` | MIDI IN, 64 bytes |
| Endpoint `0x83` | CDC notify, interrupt, 8 bytes |
| Endpoint `0x03` | CDC data OUT, bulk, 32 bytes |
| Endpoint `0x84` | CDC data IN, bulk, 32 bytes |
| UAC2 | absent |
| CDC console | present |

This is not "USB MIDI off"; it is "USB audio off". The MIDI interface and the
CDC console remain available; there is no audio function.

### Mode 1: `Usb Audio = 2/2 24b`

Descriptor: [`desc_configuration`](../firmware/src/platform/usb/usb_descriptors.c#L93)

| Interface | Purpose |
|---|---|
| 0 | USB-MIDI |
| 1 | USB-MIDI streaming |
| 2 | UAC2 audio control |
| 3 | UAC2 audio streaming IN (capture) |
| 4 | UAC2 audio streaming OUT (playback) |
| 5 | CDC communication |
| 6 | CDC data |

Endpoints:

| Endpoint | Direction | Size | Purpose |
|---|---|---|---|
| `0x01` | OUT | 64 | USB-MIDI |
| `0x81` | IN | 64 | USB-MIDI |
| `0x82` | IN | 288 | UAC2 capture, 2ch 24-bit at 48 kHz |
| `0x02` | OUT | 288 | UAC2 playback, 2ch 24-bit at 48 kHz |
| `0x83` | IN | 8 | CDC notify (declared; notifications disabled) |
| `0x84` | IN | 32 | CDC data IN |
| `0x03` | OUT | 32 | CDC data OUT |

UAC2 is one duplex function: one IAD, one audio-control interface, two
audio-streaming interfaces, one clock source and feature units. There is no
AC interrupt endpoint and no feedback endpoint. Capture is asynchronous;
playback is adaptive.

DFIFO budget in this layout is 292/320 words. The audio mode uses 8 of the 9
available endpoints, with the CDC function included.

### Mode 2: `Usb Audio = 2/6 16b`

Descriptor: [`desc_configuration_6out2in`](../firmware/src/platform/usb/usb_descriptors.c#L175)

Same interface numbers 0..6 as mode 1. Endpoints:

| Endpoint | Direction | Size | Purpose |
|---|---|---|---|
| `0x01` | OUT | 64 | USB-MIDI |
| `0x81` | IN | 64 | USB-MIDI |
| `0x82` | IN | 576 | UAC2 capture, 6ch 16-bit at 48 kHz |
| `0x02` | OUT | 192 | UAC2 playback, 2ch 16-bit at 48 kHz |
| `0x83` | IN | 8 | CDC notify (declared; notifications disabled) |
| `0x84` | IN | 32 | CDC data IN |
| `0x03` | OUT | 32 | CDC data OUT |

The capture channels are DAC1/2/3 interleaved into one 6-channel stream. The
playback is stereo to DAC1. One IAD and one audio-control interface group the
channels into one ALSA PCM device.

DFIFO budget is 316/320 words (144 TX + 130 RX + 32 CDC), 8/9 endpoints. The
32-byte CDC endpoints are chosen specifically to fit this budget.

## Endpoint and buffer budget

The firmware's
[tusb_config.h](../firmware/src/platform/usb/tusb_config.h) sets the maximum
resources for both audio modes; the descriptors carry the actual per-mode
format and endpoint sizes.

| Setting | Value | Meaning |
|---|---|---|
| `CFG_TUD_MAX_SPEED` | full speed | 12 Mbit/s |
| `CFG_TUD_ENDPOINT0_SIZE` | 64 | EP0 |
| `CFG_TUD_MIDI_RX_BUFSIZE` | 64 | MIDI RX FIFO |
| `CFG_TUD_MIDI_TX_BUFSIZE` | 128 | MIDI TX FIFO |
| `CFG_TUD_CDC_TX_BUFSIZE` | 1024 | CDC TX FIFO |
| `CFG_TUD_CDC_RX_BUFSIZE` | 256 | CDC RX FIFO |
| `CFG_TUD_CDC_TX_EPSIZE` | 32 | CDC bulk IN packet |
| `CFG_TUD_CDC_RX_EPSIZE` | 32 | CDC bulk OUT packet |
| `CFG_TUD_CDC_NOTIFY` | 0 | CDC notifications disabled |
| `CFG_TUD_AUDIO_FUNC_1_SAMPLE_RATE` | 48000 | UAC2 sample rate |
| `CFG_TUD_AUDIO_FUNC_1_N_BYTES_PER_SAMPLE_TX` | 3 | max capture bytes/sample |
| `CFG_TUD_AUDIO_FUNC_1_N_CHANNELS_TX` | 6 | max capture channels |
| `CFG_TUD_AUDIO_FUNC_1_N_BYTES_PER_SAMPLE_RX` | 3 | max playback bytes/sample |
| `CFG_TUD_AUDIO_FUNC_1_N_CHANNELS_RX` | 2 | max playback channels |
| `CFG_TUD_AUDIO_EP_SZ_IN` | 576 | max capture endpoint size |
| `CFG_TUD_AUDIO_EP_SZ_OUT` | 288 | max playback endpoint size |
| `CFG_TUD_AUDIO_FUNC_1_EP_IN_SW_BUF_SZ` | 1728 | UAC2 capture software FIFO |
| `CFG_TUD_AUDIO_FUNC_1_EP_OUT_SW_BUF_SZ` | 1152 | UAC2 playback software FIFO |
| `CFG_TUD_AUDIO_ENABLE_FEEDBACK_EP` | 0 | no feedback endpoint |
| `CFG_TUD_MSC` | 0 | no mass storage in firmware |
| `CFG_TUD_HID` | 0 | no HID |
| `CFG_TUD_VENDOR` | 0 | no vendor class |

The 2/2 24-bit descriptor uses 288-byte audio endpoints. The 2/6 16-bit
descriptor uses 576 bytes for the 6-channel capture and 192 bytes for the
2-channel playback. Mode 0 has no audio endpoints; it uses only the MIDI and
CDC endpoints.

## Class glue

### USB-MIDI ([usb_midi.c](../firmware/src/platform/usb/usb_midi.c))

- 256-byte TX ring
  ([usbMidiQueue()](../firmware/src/platform/usb/usb_midi.c#L12)).
- [usbMidiTask()](../firmware/src/platform/usb/usb_midi.c#L37) flushes the TX
  ring into
  [tud_midi_stream_write()](../third_party/tinyusb/src/class/midi/midi_device.h#L119).
- RX:
  [tud_midi_packet_read()](../third_party/tinyusb/src/class/midi/midi_device.h#L123)
  -> [preenfm3_usbDataReceive()](../firmware/src/app/preenfm3.cpp#L563) in
  [firmware/src/app/preenfm3.cpp](../firmware/src/app/preenfm3.cpp).
- [preenfm3_usbDataReceive()](../firmware/src/app/preenfm3.cpp#L563) inserts
  MIDI bytes into the `usbMidi` ring and handles MIDI-thru.
- The audio ISR
  ([preenfm3DecodeMidiIn()](../firmware/src/app/preenfm3.cpp#L375)) drains that
  ring into [MidiDecoder](../firmware/src/app/midi/MidiDecoder.h#L71).
- The MIDI interface is present in all three descriptor sets, regardless of the
  `Usb Midi` routing setting.

### UAC2 audio

- [firmware/src/platform/usb/usb_audio_tx.c](../firmware/src/platform/usb/usb_audio_tx.c)
  is the TinyUSB UAC2 class glue: control state, capture packing, playback
  FIFO draining.
- [firmware/src/app/synth/usb_audio.c](../firmware/src/app/synth/usb_audio.c)
  owns the application-side 48 kHz ring buffers and the 48 kHz <-> 47916 Hz
  resamplers.
- Capture: SAI ISR ->
  [usbAudioPush()](../firmware/src/app/synth/usb_audio.c#L106) -> app ring ->
  [usbAudioTask()](../firmware/src/platform/usb/usb_audio_tx.c#L192) ->
  [usb_audio_tx.c](../firmware/src/platform/usb/usb_audio_tx.c) -> host.
- Playback: host ->
  [usb_audio_tx.c](../firmware/src/platform/usb/usb_audio_tx.c) ->
  [usbAudioPlaybackPush()](../firmware/src/app/synth/usb_audio.c#L235) -> app
  ring ->
  [usbAudioPlaybackDrain()](../firmware/src/platform/usb/usb_audio_tx.c#L169)
  from the 1 kHz [preenfm3Tic()](../firmware/src/app/preenfm3.cpp#L330) -> SAI.
- [usbAudioInit(mode)](../firmware/src/platform/usb/usb_audio_tx.c#L32)
  configures the class;
  [usbAudioSetMode(mode)](../firmware/src/app/synth/usb_audio.c#L83)
  configures the app ring/resampler for 2ch or 6ch capture.

### CDC console ([usb_console.cpp](../firmware/src/platform/usb/usb_console.cpp))

- Interfaces 5 (COMM) and 6 (DATA) in audio modes 1/2; interfaces 2 (COMM) and
  3 (DATA) in mode 0.
- 32-byte bulk endpoints; 1 KB TX FIFO; 256 B RX FIFO.
- [usbConsoleInit()](../firmware/src/platform/usb/usb_console.cpp#L1030)
  registers
  [ConsoleParamListener](../firmware/src/platform/usb/usb_console.cpp#L145)
  before the SAI DMA starts.
- [usbConsoleTask()](../firmware/src/platform/usb/usb_console.cpp#L1035) runs
  from [usbTask()](../firmware/src/platform/usb/usb_glue.c#L30) and handles the
  compact text protocol, parameter events, binary dump and screenshots.
- The CDC console is present in all three modes.
- The protocol and host page are in
  [doc/preenfm3_usb_console.md](preenfm3_usb_console.md).

## Bootloader USB (separate device)

The bootloader is a different USB device. It exposes the SD card as USB mass
storage and has no MIDI, audio or CDC console.

| Item | Value |
|---|---|
| VID | `0x0483` |
| PID | `0x572A` |
| Classes | MSC only |
| Interfaces | 1 (MSC) |
| Endpoints | `0x01` OUT, `0x81` IN, 64 bytes |
| `CFG_TUD_MSC` | 1 |
| `CFG_TUD_MSC_EP_BUFSIZE` | 512 |
| Audio/MIDI/CDC/HID/vendor | 0 |

Files
([bootloader/src/](../bootloader/src/), [bootloader/](../bootloader/)):

- `bootloader/src/platform/usb/usb_glue.c` / `usb_glue.h` — USB GPIO/clock/IRQ,
  [usbMscInit()](../bootloader/src/platform/usb/usb_msc.c#L22),
  [tusb_init()](../third_party/tinyusb/src/tusb.h#L169),
  [usbTask()](../bootloader/src/platform/usb/usb_glue.c#L25),
  [usbDeinit()](../bootloader/src/platform/usb/usb_glue.c#L29).
- `bootloader/src/platform/usb/usb_descriptors.c` — MSC-only device and
  configuration descriptors.
- `bootloader/src/platform/usb/usb_msc.c` — SCSI callbacks and SD-card block
  access, with a DMA-accessible bounce buffer.
- `bootloader/src/platform/usb/tusb_config.h` — MSC-only TinyUSB config.
- `bootloader/src/main.c`, `bootloader/src/bootloader.cpp` — bootloader loop,
  firmware file handling and update.
- `bootloader/src/stm32h7xx_it.c` — USB OTG interrupt.
- `bootloader/CMakeLists.txt` — explicit USB source list.

Both firmware and bootloader use the vendored TinyUSB stack from
[third_party/tinyusb/](../third_party/tinyusb/). The firmware's
[tusb_config.h](../firmware/src/platform/usb/tusb_config.h) enables MIDI, CDC
and UAC2; the bootloader's
[tusb_config.h](../bootloader/src/platform/usb/tusb_config.h) enables MSC and
disables the others.

## Firmware USB files

Files under ([firmware/src/platform/usb/](../firmware/src/platform/usb/),
[firmware/src/app/](../firmware/src/app/)):

| File | Purpose |
|---|---|
| `firmware/src/platform/usb/usb_glue.c` / `.h` | Board bring-up, descriptor mode, `tusb_init()`, `usbTask()` pump. |
| `firmware/src/platform/usb/usb_descriptors.c` / `.h` | Device, configuration and string descriptors; `usbDescriptorsSetMode()`. |
| `firmware/src/platform/usb/tusb_config.h` | TinyUSB class enable and buffer/endpoint configuration. |
| `firmware/src/platform/usb/usb_console.cpp` / `.h` | CDC console. |
| `firmware/src/platform/usb/usb_midi.c` / `.h` | USB-MIDI class glue. |
| `firmware/src/platform/usb/usb_audio_tx.c` / `.h` | UAC2 class glue. |
| `firmware/src/app/synth/usb_audio.c` / `.h` | 48 kHz ring buffers and resamplers. |
| `firmware/src/app/main.c` | Main loop calls `usbTask()` and `preenfm3Loop()`. |
| `firmware/src/app/preenfm3.cpp` | `usbConsoleInit()`, `usbInit()`, MIDI/audio ISR hooks, console screen hold. |
| `firmware/src/platform/cubemx/stm32h7xx_it.c` | `OTG_FS_IRQHandler()`. |
| `firmware/CMakeLists.txt` | Globbed firmware sources; `src/platform/usb` include path. |
| `third_party/CMakeLists.txt` | TinyUSB sources: device core, DWC2 port, audio/MIDI/CDC/MSC classes. |

## Related documents

- [doc/preenfm3_usb_console.md](preenfm3_usb_console.md) — CDC console
  protocol, parameter model and Web Serial page.
- [doc/usb_audio.md](usb_audio.md) — UAC2 capture/playback design and wiring.
- [doc/tiny_usb_port.md](tiny_usb_port.md) — TinyUSB port record for firmware
  and bootloader.
- [doc/hardware.md](hardware.md) — MCU, USB, audio, display, buttons and MIDI
  reference.
