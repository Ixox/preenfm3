# V3 board: one firmware or two?

Audit of what it takes to run the preenFM3 firmware on the new mainboard
(`mainboard_176_v3`) and how it shares the code with the three existing boards.

Status: **in progress** (2026-12-19). Detection, V3 pins, the bootloader check, the V3
firmware build and the SD card driver are written (§7). Pins were compared using the
KiCad netlist (V3, control board v2.1) and the PCB files (existing boards), in the
separate `preenfm3-pcb` repository. Nothing was tested on a V3
board yet.

Related: [hardware.md](hardware.md), [memory_map.md](memory_map.md),
[pfm3_external_ram.md](pfm3_external_ram.md).

---

## 1. Conclusion

**One source, one common bootloader, two firmware builds.**

| File | For | State |
|---|---|---|
| `p3_boot_<version>.bin` | All boards | Written (1.11) |
| `p3_<version>.bin` | Existing boards | Same build as before |
| `v3_<version>.bin` | V3 | Written, not tested on a board |

- **Why two firmwares:** memory is allocated at build time. With a single firmware, the
  existing boards would fix the internal RAM budget of V3. With two, V3 can place large
  buffers in its SDRAM.
- **Why one bootloader:** it has no memory problem, and one file for all boards is simpler.
- V3 is detected with the resistors already on the board. **No PCB change is needed.**
- With two firmwares, the wrong file can be flashed. A marker in the V3 firmware lets the
  bootloader refuse it (§5.5).

A V3 board cannot use bootloader 1.10 or older.

---

## 2. What changes on V3

"Existing" means the LQFP100, LQFP144 and LQFP176 boards.

### 2.1 Same pins: nothing to do

| Function | Pins |
|---|---|
| Audio outputs 1-4 (SAI1) | PE2-PE6 |
| TFT SPI bus (SPI1) | PA5, PA6, PA7 |
| MIDI (USART1) | PB6, PB7 |
| USB | PA11, PA12 |
| Control board LED signal | PB1 |
| 8 MHz crystal, SWD | PH0/PH1, PA13/PA14 |

### 2.2 Moved or replaced

| Function | Existing boards | V3 | Work |
|---|---|---|---|
| Buttons/encoders DATA, LOAD, CLK | PA0/PA1/PA2 (100), PF2/PF1/PF0 (144, 176) | PI2, PI0, PI1 | Pins are already run-time variables |
| TFT CS / DC / RESET | PD10 / PD8 / PD9 | PA4 / PB2 / PD4 | `#define` → variables |
| TFT backlight | PE11 (TIM1_CH2) | PA9 (TIM1_CH2) | Same timer and channel, only the pin changes |
| Test LED | PE1 | PA8 | `#define` → variable |
| SD card | SPI2 (PB14, PB15, PA9) + CS PE12 | SDMMC2, 4 bits (PC1, PD7, PB14, PB15, PG11, PB4), card detect PD6 | **New driver** |
| Audio outputs 5-6 (SAI2, third DAC) | PD11 | **Not present** | UI and routing (§5.3) |

### 2.3 New hardware

| Hardware | Connection | Needed to boot? |
|---|---|---|
| 32 MB SDRAM (W9825G6KH-6) | FMC, SDRAM bank 1 | No |
| 16 MB flash (W25Q128JVS) | QUADSPI bank 1 | No |
| Headset mic | ADC3, PH4 | No |
| Onboard PDM mic | DFSDM1, PB0 / PC5 | No |
| Debug serial port | UART4, PB8 / PB9 | No |
| 6 RGB LEDs (control board v2.1, RGB version) | PB1, WS2812 protocol | No |
| 13th button (control board v2.1) | Free input of the existing chain | No |

Everything in this table can be added later, one item at a time.

### 2.4 Why the current firmware cannot run on V3

Six pins it drives belong to the SDRAM on V3: PD8, PD9, PD10 (TFT), PE1 (LED), PE11
(backlight) and PE12 (SD CS). PA9, its SD clock, is the V3 backlight. The screen, SD
card and buttons would all be dead. This is why detection must come before any pin
is driven.

---

## 3. Detecting V3

### 3.1 PD0-PD3 are not enough

On V3, PD0 and PD1 are SDRAM data lines. They normally read 1, but after a reset in the
middle of an SDRAM read the chip may still be driving them, so their value cannot be trusted.

### 3.2 How it works

[readBoardType()](../preen_lib/src/board/preenfm3lib.c#L107) reads the pins with pull-ups, after a wait of at
least 20 µs. PD2 and PD3 are both 0 only on V3 and later boards (R35, R36):

| Board | PD0 | PD1 | PD2 | PD3 |
|---|---|---|---|---|
| LQFP176 | 0 | 0 | 0 | 1 |
| LQFP144 | 0 | 0 | 1 | 0 |
| LQFP100 | 0 | 0 | 1 | 1 |
| **V3 and later** | ignored | ignored | **0** | **0** |

When PD2 and PD3 are both 0,
[readBoardTypeFromV3()](../preen_lib/src/board/preenfm3lib.c#L92) reads the revision:

| PI9 | PI10 | PI11 | Board |
|---|---|---|---|
| 1 | 1 | 1 | V3 (R32, R30, R31 not fitted) |
| The 7 other values | | | Future boards |

These pins do not exist on the 100 and 144-pin chips, so they are read only in this case.
On an unknown board, the code stops without driving any pin.

### 3.3 Conflict with an earlier plan

[pfm3_external_ram.md](pfm3_external_ram.md) §7.1 proposes reading PD1 first as a
"new board" bit. PD1 normally reads 1 on V3, so that rule would catch V3 by mistake.
The PD2/PD3 test must come first. The same document gives `0x60000000` as the SDRAM
address; for SDRAM bank 1 it is `0xC0000000`.

---

## 4. The options

| | A. One binary | B. One source, two builds | C. Separate firmware |
|---|---|---|---|
| Files to release | 1 | 2 | 2 |
| Wrong file flashed | Impossible | Possible, needs a check in the bootloader | Possible |
| Internal RAM | Limited by the existing boards | Each build uses its own | Each uses its own |
| Engine list | Same file, some engines V3-only at run time | Can differ | Can differ |
| Bug fixes | Once | Once, two builds to test | Twice |
| CPU cost | Negligible: pins read from variables | None | None |

**Decision: B, with a common bootloader.** This audit first recommended A. B was chosen
because memory placement is then a simple `#if`, and V3 does not have to fit in the internal
RAM of the existing boards. The rules:

- **Memory and buffer sizes:** `#if PFM3_HAS_SDRAM`.
- **Normal code:** `if (PFM3_HAS_SDRAM)` or `#if`. The define is always 0 or 1.
- **Pins:** chosen at run time, because the bootloader and the firmware share this code.

---

## 5. Work needed for V3 to match the existing boards

### 5.1 Pins

**Done.** The pins are variables, declared in
[preenfm3_pins.h](../preen_lib/include/preenfm3_pins.h) and set once at boot:

- existing boards: [setPinsBeforeV3()](../preen_lib/src/board/preenfm3lib.c#L120);
- V3: [setPinsV3()](../preen_lib/src/board/preenfm3lib.c#L159).

On V3, SPI2 is not started: its pins are the V3 backlight and SD data lines.

### 5.2 SD card

**Written, not tested on a V3 board.** FatFs
([sd_diskio.c](../third_party/fatfs/sd_diskio.c)) and the bootloader's USB disk
([usb_msc.c](../bootloader/src/platform/usb/usb_msc.c)) call a common layer,
[sd_card.h](../preen_lib/include/sd_card.h), which picks the driver from the detected board:

| Board | Driver |
|---|---|
| Existing | SPI: [adafruit_802_sd.c](../third_party/adafruit_sd/adafruit_802_sd.c), not modified |
| V3 | SDMMC2: [sd_card_sdmmc.c](../preen_lib/src/storage/sd_card_sdmmc.c) |

The V3 driver:

- **Speed:** 4 data lines at 20 MHz, 10 MB/s at most. The clock source is PLL2R (160 MHz),
  because the default one, PLL1Q, is too fast.
- **DMA:** the one built into SDMMC2. It needs 4-byte aligned buffers and cannot reach DTCM;
  other buffers are copied through the 512-byte buffer of the SPI driver.
- **USB during SD access:** the driver polls the end of the transfer and calls
  [sdServiceUsb()](../third_party/adafruit_sd/adafruit_802_sd.c#L269) while it waits. It uses no
  interrupt.
- **Card detect (PD6)** is not used: without a card, the initialisation fails.

Possible later: 40 MHz (20 MB/s at most) with the high-speed mode of the card, after tests on
the board. 25 MB/s is the limit at 3.3 V.

### 5.3 Audio: 4 outputs instead of 6

The audio clock comes from SAI1, which is unchanged. SAI2 can keep running on V3: its
pin is not connected, so the third buffer is simply not heard.

**Decision:** on V3, outputs 5-6 cannot be selected, and a mixer saved with them is changed
to 3-4 when it is loaded ("5" to "3", "6" to "4"). The file on the card only changes if the
mixer is saved again.

- The number of stereo outputs is
  [NUMBER_OF_STEREO_OUTPUTS](../firmware/src/app/synth/Common.h#L73): 2 on V3, 3 on the existing boards.
- It limits the [instrument output](../firmware/src/app/ui/ScreenMixer.cpp#L103), the
  [reverb output](../firmware/src/app/ui/ScreenMixer.cpp#L222) and the
  [USB route](../firmware/src/app/ui/Menu.cpp#L394) settings.
- Every mixer load, default mixer included, goes through
  [restoreFullState()](../firmware/src/app/synth/MixerState.cpp#L264), which makes the change. The USB route is changed when
  the [settings are loaded](../firmware/src/app/preenfm3.cpp#L623).

### 5.4 Buttons and encoders

**First step: no new code.** The
[current reading loop](../preen_lib/src/input/Encoders.cpp#L92) works on PI0-PI2 once
the pins are set, and the button order is the same.

The SPI2 + DMA reading planned for V3 is an optimisation for later. Two points:

- The firmware stores the first bit received in bit 0. The PCB note
  (`controlboard_spi_scan.md`) uses MSB first, which reverses the order. Use LSB first
  to keep the current button table.
- [SPI2_IRQHandler()](../firmware/src/platform/cubemx/stm32h7xx_it.c#L297) is tied to
  the SD card and must depend on the board.

### 5.5 Bootloader

One bootloader serves all boards. It uses about 64 KB of its 128 KB.

**The marker.** A V3 firmware has
[PFM3_BOARD_MARKER_V3](../preen_lib/include/FirmwareUpdate.h#L26) in an unused word of its vector table, at
byte `0x1C` of the file. All other firmwares, old releases included, have 0 there.

| Board | Accepts |
|---|---|
| Existing | Everything except a file with the V3 marker |
| V3 | Only a file with the V3 marker |

- **Before erasing,** the bootloader
  [checks the file](../bootloader/src/bootloader.cpp#L623) and shows "Wrong board" if it does
  not match.
- **Before starting the firmware,** it
  [checks the flash](../bootloader/src/bootloader.cpp#L618). If it does not match, the menu opens with
  "No valid firmware".
- ST-Link, DFU and bootloaders 1.10 and older do not check the marker. The firmware
  therefore checks the board itself: on the wrong one it stops and blinks the control board LED.

Owners of existing boards do not need to update their bootloader. V3 boards need version 1.11
for their first flash (SWD or USB DFU).

---

## 6. New hardware

| Feature | On existing boards | Points to watch |
|---|---|---|
| SDRAM | Never accessed | See below |
| External flash | Never accessed | Data only: logos, samples (§6.4) |
| Headset mic (ADC3) | Menu hidden | Its DMA only reaches RAM_D3, which is cached today: it needs a small non-cached area. Its clock is not locked to the audio clock |
| PDM mic (DFSDM1) | Menu hidden | Locked to the audio clock, normal DMA. The simpler mic to start with |
| RGB LEDs | Not available | See §6.2 |
| Back button (13th) | Not available | See §6.3 |

**SDRAM.** Only the V3 build uses it:

- large buffers go in their own linker section;
- no initialised variables and no C++ objects with a constructor there: both are set up
  before the SDRAM is ready;
- initialise it before the display and the audio, and add an MPU region for it.

With a kernel clock of 240 MHz the SDRAM can run at 80 or 120 MHz. Start at 80 MHz:
120 MHz is probably above the STM32H743 limit (check the datasheet).

### 6.1 V3-only engines and the 2 MB flash

V3-only engines are left out of the firmware for the existing boards, so they cost nothing
there. V3 has the same 2 MB chip and needs all the engines.

Measured on 2026-12-19 (1,920 KB available after the bootloader):

| Build | Flash used |
|---|---|
| PFM3, PreenSamp, DX7 (current list) | 862 KB, 45 % |
| Every engine except JT8000 | 1,300 KB, 68 % |
| JT8000 alone | 223 KB, 12 % |
| **Every engine, JT8000 included (sum)** | **about 1,523 KB, 79 %** |

About 400 KB would remain on V3, nearly two more engines the size of JT8000. V3 drivers also
come out of that.

**Internal RAM runs out first.** JT8000 adds 57 KB to RAM_D1, which has 51 KB left with
all the other engines. It also shares RAM_D2 with PreenSamp: the two can be built together,
but only 572 bytes are left there
([jpDelayPool](../firmware/src/app/engine/jt8000/JpCore.cpp#L20)). On V3:

- The PreenSamp buffers move to SDRAM: RAM_D2 is free for JT8000.
- About 6 KB are then missing in RAM_D1: another buffer has to move too, for example a delay line.
- **The display buffers stay in internal RAM.** The DMA2D draws in bursts, as fast as the memory
  allows: a full-screen fill would keep the SDRAM busy for about 1 ms, longer than an audio block
  (0.67 ms), and slow down the voices and the delays that read it. See also
  [pfm3_external_ram.md](pfm3_external_ram.md).

With the first V3-only engine, V3 will need its own engine list: there is one
[EngineList.def](../firmware/src/app/engine/EngineList.def) today.

### 6.2 RGB LEDs

The LEDs belong to the control board, not to the mainboard: v2.1 exists in two versions, RGB
and single LED, and works on any mainboard. The software cannot tell them apart.
**Decision:** a menu setting, ["Rgb leds"](../firmware/src/app/ui/Menu.cpp#L460), "No" by default. It applies at once.

- **Driver:** [leds_rgb.c](../preen_lib/src/leds/leds_rgb.c). PB1 becomes the output of TIM3 (channel 4), fed by
  DMA1 stream 3, without interrupt. Updating the 6 LEDs takes about 0.18 ms.
- **Brightness:** each colour channel is a level from 0 to 32, limited by
  [MAX_BRIGHTNESS](../preen_lib/src/leds/leds_rgb.c#L8), about 1/8 of the maximum.
- **Library:** the C++ class [Leds](../preen_lib/include/leds.h#L44), one global object `leds`
  ([leds.cpp](../preen_lib/src/leds/leds.cpp)). It keeps a colour and a mode (off, on, blink) for each
  LED, plus a flash. Animations belong to the caller. Colours are `0xRRGGBB` with levels
  from 0 to 32: yellow at half brightness is `0x101000`.
  - `reset()`: all LEDs off, white, flashes stopped. Nothing touches the LED pin before the first call.
  - `setColor(led, color)`, `on(led)`, `off(led)`.
  - [flash(led, ms, color)](../preen_lib/src/leds/leds.cpp#L66): the LED shows `color` for `ms`,
    whatever its state, then goes back to its state. One flash per LED: a new call replaces the one
    in progress. [flash(led, ms)](../preen_lib/src/leds/leds.cpp#L60) uses the colour of the LED.
  - [blink(led, period)](../preen_lib/src/leds/leds.cpp#L76): 30 ms flash every `period` ms, without
    any other call. Calling it again with the same period does not restart the cycle.
  - [tic()](../preen_lib/src/leds/leds.cpp#L165): every 1 ms. RGB frames are sent when a colour
    changes, at least 20 ms apart, plus a refresh every second.
  - Simple LED (RGB off): lit by blinks and flashes only, not by a steady `on()`, so the beat flash of
    the sequencer works as before. [isRgb()](../preen_lib/include/leds.h#L52) lets a caller use another
    display for it: the bootloader progress does nothing, and the simple LED keeps its idle blink.
  - Methods only write variables, so they can be called from an interrupt.
- **LED numbers:** 1-2-3 on the top row, 4-5-6 on the bottom row, left to right. Their positions
  in the chain are 5, 3, 4, 6, 1, 2 ([leds_rgb.h](../preen_lib/src/leds/leds_rgb.h)), converted by
  [rgbTic()](../preen_lib/src/leds/leds.cpp#L119).
- **Start-up rainbow:** the firmware plays a 1.5 s rainbow with
  [rainbow()](../preen_lib/src/leds/leds.cpp#L89), called in [preenfm3.cpp](../firmware/src/app/preenfm3.cpp#L185).
  The bootloader does not call it. States set during the animation are kept and shown right after it
  (the current instrument, for example). Flashes during the animation are dropped. Nothing happens with
  the simple LED.
- **Current instrument:** the LED of the instrument (instrument n = LED n) is steady, on every page.
  The other LEDs are off. Yellow (red 16, green 16), or red 16 on the Sequencer page when its REC is
  armed ([updateInstrumentLeds()](../firmware/src/app/synth/SynthState.cpp#L563)). It is called when
  the instrument changes, when the page changes, when the REC arm changes
  ([isRecordArmed()](../firmware/src/app/ui/ScreenSequencer.cpp#L103)), at start-up and when
  `Rgb leds` is switched on. A sequencer state loaded with REC armed shows at the next of these events.
- **Beat:** one LED per beat, in blue for 100 ms: beat 1 on LED 2, beat 2 on LED 3, beat 3 on LED 5,
  beat 4 on LED 6. Blue 32 on the first beat, 16 on the others
  ([Sequencer.cpp](../firmware/src/app/midi/Sequencer.cpp#L449)). The flash replaces the colour of the
  current instrument while it lasts.
- **MIDI input:** with RGB LEDs, the small `o` under the instrument number on the Mixer page is not
  drawn. The LED of the instrument flashes green 32 for 100 ms instead, on every page
  ([noteOn()](../firmware/src/app/ui/ScreenCoordinator.cpp#L325)). On the current instrument it goes
  from yellow to green and back. If the beat and a note hit the same LED, the last flash wins.
- With "No", PB1 stays a simple on/off output, as today.
- **Bootloader:** [readSettings()](../bootloader/src/bootloader.cpp#L367) reads `backbutton` and
  `rgbleds` from `0:/pfm3/Settings.txt` at start and after SD card access. If the file is missing,
  both are "No".
  - Idle ([ledsShowIdle()](../bootloader/src/bootloader.cpp#L100)): the LEDs flash blue one after another (1, 2, 3, 6, 5, 4), each for 250 ms every 500 ms.
  - SD card access: LED 2 blinks green while reading, LED 3 red while writing
    ([ledsShowActivity()](../bootloader/src/bootloader.cpp#L351)). With the Back button on, Back
    exits ("Press BACK to exit"); MENU still works.
  - Formatting: green progress; flashing: yellow progress
    ([ledsShowProgress()](../bootloader/src/bootloader.cpp#L123)). Each LED is 1/6 of 100%, the next
    LED lights in proportion. Formatting moves one 128 KB sector at a time.
  - All LEDs are turned off before a reboot and before DFU mode, since WS2812 LEDs keep their
    colour through a reset.
- The blink that signals the wrong firmware ([main.c](../firmware/src/app/main.c)) still uses the
  simple LED: it is not visible on an RGB board.

To do: colours that depend on the current page or menu, and animations.

### 6.3 Back button

Control board v2.1 has a 13th button, a dedicated **Back** button. Until now Menu and Back
were the same button. Like the RGB LEDs, it does not depend on the mainboard.

- **Decision:** a menu setting, ["Back button"](../firmware/src/app/ui/Menu.cpp#L454), "No" by default. On older control
  boards the input is not connected, so it must stay on "No".
- It is bit 26 of the chain, the last entry (index 18) of the
  [button table](../preen_lib/src/input/Encoders.cpp#L26). It is ignored when the setting is "No".

| Button | Setting "No" | Setting "Yes" |
|---|---|---|
| Menu, in an editor page | Goes back to the editor main page | Opens the main menu |
| Menu, elsewhere outside the menus | Opens the main menu | Same |
| Menu, inside a menu | [Goes back one level](../firmware/src/app/ui/ScreenMenu.cpp#L583) | [Jumps to the main menu page](../firmware/src/app/ui/ScreenMenu.cpp#L571) |
| Back, inside a menu | – | Goes back one level |
| Back, in an editor page | – | Goes back to the editor main page |
| Back, elsewhere | – | Nothing |

Back also closes the Info popup. The direct jump leaves each menu page cleanly, so a preset
that was only being previewed is restored.

### 6.4 External flash

**Decision:** data only (logos, samples).

- Existing boards have no external flash. Anything they also display or play, such as the
  current logos, must stay in internal flash. Moving data out only saves space for
  **V3-only** content.
- The `.bin` does not contain this data, so it has to be copied into the external flash:
  for example from a file on the SD card, with a version number to know when to update it.
- If the data is missing, the firmware must still start and work normally.

## 7. Suggested order

| Step | Content | State | Test on |
|---|---|---|---|
| 1 | Detection | Written | All |
| 2 | Bootloader marker check | Written | All |
| 3 | V3 pins: screen, buttons, LED, backlight | Written | All |
| 4 | V3 build: `PFM3_HAS_SDRAM`, marker, board check in the firmware | Written | Existing boards |
| 5 | SD layer + SDMMC2, firmware and bootloader | Written | All |
| 6 | SDRAM: init, boot test, linker section, then the PreenSamp buffers | To do | V3 |
| 7 | 4-output handling in the UI, Back button | Written | All |
| 8 | Engines and effects that use SDRAM | To do | V3 |
| 9 | RGB LED driver, bootloader settings and LEDs | Written | Control board v2.1, or a WS2812 strip on any board |
| 10 | LED colours per page, external flash, mics, SPI2 reading | To do, one by one | V3 |

After step 7, V3 does what the existing boards do, except outputs 5-6.

### Main risks

| Risk | Protection |
|---|---|
| An existing board is taken for a V3 | Wait before reading the ID pins (§3.2) |
| The SD layer breaks existing boards | Leave the SPI driver itself untouched |
| Wrong firmware flashed | Marker checked by the bootloader, board checked by the firmware (§5.5) |
| Less testing on old boards | Test every release on an existing board and on V3 |

---

## 8. Decisions and open points

Answered on 2026-12-19:

| Subject | Decision |
|---|---|
| Firmware | One source, two builds (existing boards, V3), one common bootloader |
| Later boards | Detected with PI9-PI11 |
| Boards covered | V3 (`mainboard_176_v3`) is the only new board. The existing boards (IDs 1, 2, 3) stay as they are |
| Outputs 5-6 on V3 | Not selectable, changed to 3-4 when a mixer is loaded |
| LED type | Menu setting, "No" by default |
| V3-only engines | Accepted, with attention to flash use (§6.1) |
| 13th button | Dedicated Back button, menu setting, "No" by default |
| Menu button with a Back button | Always jumps to the main menu page |
| External flash | Data only: logos, samples |
| RGB LEDs | Animations, colours depending on the page or menu |

To settle when the feature is written:

- The colour of each page and the animations.
- How the external flash is filled (assumed: from a file on the SD card).
