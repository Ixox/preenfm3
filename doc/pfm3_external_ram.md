# External RAM: LQFP144 + SDRAM study

Design notes for a future preenFM3 hardware revision that moves the MCU from
LQFP100 to LQFP144 and adds a 16-bit SDRAM on the FMC, so FX2 can offer seconds
of delay instead of 42.7 ms.

Status: **study, not implemented**. Nothing here is in the firmware yet.

Related: [memory_map.md](memory_map.md), [hardware.md](hardware.md),
[jteensy8000_engine.md](jteensy8000_engine.md).

---

## 1. Why

The two large delay buffers are the only reason RAM is tight, and both are
deliberately short:

| Buffer | Size today | Max delay | Where |
|---|---|---|---|
| FX2 per-timbre line (`Timbre::delayBuffer`) | 49,152 B (6 × 8 KB) | 42.7 ms | RAM_D1 |
| JT-8000 delay line (`jpDelayPool`) | 124,592 B | 650 ms | RAM_D2 |

FX2 is the one that feels the ceiling: 42.7 ms is a slap-back, not a delay. The
goal is a **much longer FX2 delay**, with **one firmware for both the existing
boards and the new one**.

The current board is LQFP100 and **two layers**
([controlboard](../hardware/controlboard/pfm3_ctrl.kicad_pcb)); the MCU exposes
no FMC on 100 pins, so external memory needs a package change.

---

## 2. Today's memory map (measured)

Build: PFM3, PreenSamp, DX7, 9W9, TB303, FMINI, BYOS (JT8000 out).

| Region | Used | Size | % |
|---|---|---|---|
| ITCMRAM | 51,464 B | 64,512 | 79.77 |
| DTCMRAM | 118,944 B | 131,072 | 90.75 |
| RAM_D1 | 471,252 B | 524,288 | 89.88 |
| RAM_D2 | 67,072 B | 131,072 | 51.17 |
| RAM_D2B | 126,964 B | 131,072 | 96.87 |
| RAM_D2C | 26,800 B | 32,768 | 81.79 |
| RAM_D3 | 45,928 B | 65,536 | 70.08 |
| FLASH | 1,263,726 B | 1,966,080 | 64.28 |

Free SRAM today: ~53 KB in RAM_D1, 64 KB in RAM_D2 (only while JT8000 is out),
20 KB in RAM_D3. That is enough for one long line, not for six.

---

## 3. What the two delay buffers do

### FX2 (`Timbre::delayBuffer`)

- `float[2048]` per timbre, 6 timbres = 49,152 B in RAM_D1
  ([Timbre.h:385](../firmware/src/app/synth/Timbre.h#L385),
  [Timbre.cpp:39](../firmware/src/app/synth/Timbre.cpp#L39)).
- One line shared by all FX2 types: flange, chorus, dimension, doubler,
  tripler, bode, wide, delay-crunch, ping-pong, diffuser, grain 1/2, stereo
  band-pass ([TimbreFx.cpp:232](../firmware/src/app/synth/TimbreFx.cpp#L232)).
- 2048 samples = 42.7 ms at 47,916 Hz; chorus uses the half buffer (21 ms).
- Per sample, worst case (chorus): **1 float write + 3 Hermite reads (4 taps
  each)** = 13 float accesses.
- `Wide` and `DelayCrunch` map the delay-time parameter linearly over the whole
  buffer; `PingPong` uses the stereo half, so it needs its own mapping when the
  line grows.

### JT-8000 (`jpDelayPool`)

- `int16[2 × 31,147]` = 124,592 B in RAM_D2
  ([JpCore.cpp:20](../firmware/src/app/engine/jt8000/JpCore.cpp#L20)).
- Stereo 650 ms line with tape-style modulation and interpolation
  ([FxChain.cpp:929](../firmware/src/app/engine/jt8000/third_party/jt/core/dsp/FxChain.cpp#L929)).
- Per sample: 4 int16 reads (2 taps × 2 channels) + 2 int16 writes.
- Upstream already ran it from PSRAM on the Teensy ("Sanitise PSRAM reads"
  comment in the same file).

---

## 4. Package and interface

From the device header in the tree: **FMC present, QUADSPI present, no
OCTOSPI**.

| Interface | Signals | LQFP100 | LQFP144 | LQFP176 |
|---|---|---|---|---|
| QUADSPI PSRAM | 6 | yes | yes | yes |
| FMC 16-bit SDRAM | 38 | no FMC | **yes** | yes |
| FMC 32-bit SDRAM | 52 | no | no (needs D16-D31) | yes |

The FMC signal locations are **fixed by the die** and identical on 144 and 176.
LQFP176 only adds ports H/I, which the FMC needs for the *upper* 16 data bits —
the only reason to go 176. A 16-bit SDRAM fits LQFP144.

LQFP144 has 114 I/O. The current design uses roughly 35-40; the SDRAM needs 38,
leaving ~40 free after the relocations below.

---

## 5. Memory technology and cost

Latency per 32 B cache line is the metric that matters; bandwidth is a
non-issue (the audio path needs < 5 MB/s).

| Option | Pins | 32 B line | 6 FX2 timbres (96 lines/block) | Board |
|---|---|---|---|---|
| FMC SDRAM 16-bit @100 MHz | ~38 | ~250 ns | ~3.6 % of the audio budget | 4 layers recommended |
| FMC async SRAM 10 ns | ~38 | ~400 ns | ~5.7 % | 4 layers |
| FMC async PSRAM 70 ns | ~38 | ~700 ns | ~10 % | 2-4 layers |
| QUADSPI PSRAM | 6 | ~800 ns | ~11.5 % | 2 layers OK |

Async memories get no burst from the FMC (16 separate word cycles per line), so
they are not better than QUADSPI despite the pin cost.

Prices, checked 2026 (single-unit distributor values are 2-4× reel prices; the
legacy-SDRAM market is tight and some parts are EOL):

| Size | Part | Package | Single | ~1k |
|---|---|---|---|---|
| 8 MB | Winbond `W9864G6KH-6` | TSOP54 | ~$4 (LCSC 1+) | ~$2.3-3 |
| 8 MB | Alliance `AS4C4M16SA` | TSOP54/BGA | €7-11 | ~$2-3 |
| 8 MB | AP Memory `APS6404L-3SQR` (QUADSPI) | SOP-8 | $2.63-2.90 | ~$1.5-2 |
| 16 MB | `AS4C8M16SA` / `IS42S16800` | TSOP54 | ~$4-5 | ~$3-4 |
| 32 MB | Winbond `W9825G6KH-6` | TSOP-54-10.2mm | $5.40 | **~$3.8-4.8, JLCPCB `C62246`** (Extended, 6k+ in stock) |
| 32 MB | Micron `MT48LC16M16A2` | TSOP54 | **EOL**, $70-80 | do not design in |

A 4-layer 100 × 100 mm panel run costs roughly $3-8 more per board than 2-layer
at low volume, which can exceed the memory price itself.

**Decision: 4-layer board + `W9864G6KH-6` (8 MB, 16-bit, TSOP54).**

---

## 6. Pin plan (LQFP144)

Pin numbers are the H743/H753 LQFP144 pinout. `PD3 = 1` identifies the new
board; see §7.

### 6.1 FMC / SDRAM — new, 38 signals

| Pin | Port | New function | Old function |
|---|---|---|---|
| 85 | PD14 | FMC_D0 → DQ0 | free |
| 86 | PD15 | FMC_D1 → DQ1 | free |
| 114 | PD0 | FMC_D2 → DQ2 | board-ID bit |
| 115 | PD1 | FMC_D3 → DQ3 | board-ID bit |
| 58 | PE7 | FMC_D4 | free |
| 59 | PE8 | FMC_D5 | free |
| 60 | PE9 | FMC_D6 | free |
| 63 | PE10 | FMC_D7 | free |
| 64 | PE11 | FMC_D8 | free |
| 65 | PE12 | FMC_D9 | **SD card CS** |
| 66 | PE13 | FMC_D10 | free |
| 67 | PE14 | FMC_D11 | free |
| 68 | PE15 | FMC_D12 | free |
| 77 | PD8 | FMC_D13 | **TFT DC** |
| 78 | PD9 | FMC_D14 | **TFT RESET** |
| 79 | PD10 | FMC_D15 | **TFT CS** |
| 10 | PF0 | FMC_A0 | **HC165 CLK** (144/176) |
| 11 | PF1 | FMC_A1 | **HC165 LOAD** |
| 12 | PF2 | FMC_A2 | **HC165 DATA** |
| 13 | PF3 | FMC_A3 | free |
| 14 | PF4 | FMC_A4 | free |
| 15 | PF5 | FMC_A5 | free |
| 50 | PF12 | FMC_A6 | free |
| 53 | PF13 | FMC_A7 | free |
| 54 | PF14 | FMC_A8 | free |
| 55 | PF15 | FMC_A9 | free |
| 56 | PG0 | FMC_A10 | free |
| 57 | PG1 | FMC_A11 | free |
| 87 | PG2 | FMC_A12 (only needed by the 32 MB part; wire it anyway) | free |
| 89 | PG4 | FMC_BA0 | free |
| 90 | PG5 | FMC_BA1 | free |
| 141 | PE0 | FMC_NBL0 → LDQM | free |
| 142 | PE1 | FMC_NBL1 → UDQM | **LED_TEST** |
| 49 | PF11 | FMC_SDNRAS | free |
| 132 | PG15 | FMC_SDNCAS | free |
| 26 | PC0 | FMC_SDNWE | free |
| 28 | PC2_C | FMC_SDNE0 (chip select) | free |
| 29 | PC3_C | FMC_SDCKE0 | free |
| 93 | PG8 | FMC_SDCLK | free |

`PC2_C`/`PC3_C` are the analog-switch pads on this package; they work as digital
FMC pins as long as the analog switch (`PxxSO`) stays disabled.

`PE2-PE6` are `FMC_A19-A23`, never needed by an SDRAM (max A12), so **SAI1 keeps
its pins**.

### 6.2 Relocated signals

| Signal | Old pin | New pin | Note |
|---|---|---|---|
| TFT CS | 79 (PD10) | 40 (PA4) | SPI1_NSS, software CS |
| TFT DC | 77 (PD8) | 46 (PB0) | |
| TFT RESET | 78 (PD9) | 48 (PB2) | |
| SD card CS | 65 (PE12) | 73 (PB12) | next to SPI2 (74-76) |
| LED_TEST | 142 (PE1) | 100 (PA8) | |
| HC165 DATA | 12 (PF2) | 133 (PB3) | |
| HC165 LOAD | 11 (PF1) | 134 (PB4) | |
| HC165 CLK | 10 (PF0) | 135 (PB5) | |

### 6.3 Board detection straps

| Pin | Port | Old board | New board |
|---|---|---|---|
| 117 | PD3 | 0 (ID bit) | **1** — generation: new hardware |
| 116 | PD2 | 0 (ID bit) | **0** — revision bit 0 |
| 118 | PD4 | free | **0** — revision bit 1 |

### 6.4 Unchanged

| Pin | Port | Function |
|---|---|---|
| 1 | PE2 | SAI1_MCLK_A |
| 2 | PE3 | SAI1_SD_B |
| 3 | PE4 | SAI1_FS_A |
| 4 | PE5 | SAI1_SCK_A |
| 5 | PE6 | SAI1_SD_A |
| 41 | PA5 | SPI1_SCK (TFT) |
| 42 | PA6 | SPI1_MISO |
| 43 | PA7 | SPI1_MOSI |
| 74 | PB13 | SPI2_SCK (SD) |
| 75 | PB14 | SPI2_MISO |
| 76 | PB15 | SPI2_MOSI |
| 136 | PB6 | USART1_TX (MIDI DIN) |
| 137 | PB7 | USART1_RX |
| 103 | PA11 | USB_DM |
| 104 | PA12 | USB_DP |
| 80 | PD11 | SAI2_SD_A (DAC 2/3) |
| 47 | PB1 | LED_CONTROL |
| 105 | PA13 | SWDIO |
| 109 | PA14 | SWCLK |
| 23 | PH0 | HSE_IN |
| 24 | PH1 | HSE_OUT |
| 25 | NRST | reset |
| 138 | BOOT0 | boot select |
| 143 | PDR_ON | power-on reset |
| 6 | VBAT | battery |
| 32 | VREF+ | analog reference |
| 33 | VDDA | analog supply |

`PA0-PA2` (pins 34-36) are the HC165 pins on the **LQFP100** board only; free on
the new 144 board, so the 100-board branch keeps them.

### 6.5 Still free

`PA0-PA3`, `PA9`, `PA10`, `PA15`, `PB8-PB11`, `PC1`, `PC4-PC9`, `PC10-PC12`,
`PD5-PD7`, `PD12`, `PD13`, `PG3`, `PG6`, `PG7`, `PG9-PG14`, plus every VDD/VSS.

---

## 7. One firmware for old and new boards

### 7.1 Detection

The existing board ID is 4 straps on PD0-PD3 read with internal pull-ups
([preenfm3lib.c:37](../preen_lib/src/board/preenfm3lib.c#L37)):

| typeId | Macro | PD0 | PD1 | PD2 | PD3 | Board |
|---|---|---|---|---|---|---|
| 1 | `PFM3_LQFP176_ID` | 0 | 0 | 0 | 1 | LQFP176 |
| 2 | `PFM3_LQFP144_ID` | 0 | 0 | 1 | 0 | LQFP144 |
| 3 | `PFM3_LQFP100_ID` | 0 | 0 | 1 | 1 | LQFP100 |
| 0, 4-15 | - | any other combination | | | | `PFM3_LQFP_UNKNOWN` |

`PD0` and `PD1` are **0 on every existing board**, which is what makes `PD1` a
usable generation bit.

**New boards: `PD1` is the generation bit.** Read it first:

| PD1 | Meaning |
|---|---|
| 0 | existing board - read the full 4-strap ID as today |
| 1 | new board - the ID is `PD0`/`PD1` only, `PD2` and `PD3` are not straps |

| PD1 | PD0 | typeId | Meaning |
|---|---|---|---|
| 1 | 0 | 4 | new board, revision 0 |
| 1 | 1 | 12 | future revision |

`PD2` and `PD3` are then free for peripherals. In particular `PD2` is the only
pin that carries `SDMMC1_CMD`, so this is what makes SDMMC1 usable at all.

New board: 10 kΩ from PD1 to 3.3 V, 10 kΩ from PD0 to GND. Use real resistors,
not the MCU's internal pull-ups.

Firmware:

```c
/* PD1 is the generation bit. */
if (HAL_GPIO_ReadPin(GPIOD, GPIO_PIN_1) == GPIO_PIN_SET) {
    /* New board: PD2/PD3 are free for peripherals (PD2 = SDMMC1_CMD). */
    pfm3_stm32H7_type = PFM3_NEW_BOARD;      /* typeId 4 */
} else {
    switch (typeId) { 1: 176, 2: 144, 3: 100, default: unknown }
}
```

The read happens before any peripheral GPIO is configured.

**Conflict with the SDRAM plan.** The FMC variant in this document uses `PD0` and
`PD1` as `FMC_D2`/`FMC_D3`, so it cannot use them as straps. The `PD1`
generation bit applies to new boards **without** SDRAM (for example a 144 board
whose goal is SDMMC1); an FMC board needs a different discriminator.

### 7.2 The pins must become runtime variables

The new board moves the TFT, SD CS, LED_TEST and HC165 pins off the FMC bus.
For one binary to serve both boards, these must be selected at runtime:

| Signal | Old pins | New pins |
|---|---|---|
| TFT CS / DC / RESET | PD10 / PD8 / PD9 | PA4 / PB0 / PB2 |
| SD card CS | PE12 | PB12 |
| LED_TEST | PE1 | PA8 |
| HC165 DATA/LOAD/CLK | PF2 / PF1 / PF0 | PB3 / PB4 / PB5 |

`HC165_*` is already a runtime variable. The others are `#define`s in
[preenfm3_pins.h](../preen_lib/include/preenfm3_pins.h) used in about a dozen
places, almost all in
[preenfm3lib.c](../preen_lib/src/board/preenfm3lib.c); they become globals set
by the detection branch.

The bootloader has its own pin set
([main.h:69](../bootloader/include/main.h#L69): SD CS PE10, TFT CS/DC/RESET
PE11-PE13) and no board detection; it needs the same treatment, or a separate
build for the new board.

### 7.3 FMC init gated by the board type

`MX_FMC_Init()` runs only on the FMC board type, before `synth.init()` and
before the SAI starts. The old boards skip it entirely. Note that the FMC board
cannot use the `PD1` generation bit of §7.1 (PD0/PD1 are `FMC_D2`/`FMC_D3`
there), so it needs its own discriminator.

---

## 8. 8, 16 or 32 MB — what changes

The 54-pin TSOP-II footprint is shared across 64/128/256 Mbit 16-bit SDRAMs, so
the board can take any of them:

| Size | Example part | Row / column bits | Extra address pin | Linker length | FMC change |
|---|---|---|---|---|---|
| 8 MB | `W9864G6KH-6` | 12 / 8 | none | 8M | — |
| 16 MB | `AS4C8M16SA` | 12 / 9 | none | 16M | column bits 8 → 9 |
| 32 MB | `W9825G6KH-6` | 13 / 9 | A12 → PG2 | 32M | row bits 12 → 13 |

### 8.1 What changes on the board

Going from 8 MB to 32 MB needs **exactly one extra connection: A12**.

- In the shared 54-pin TSOP-II footprint the A12 pin is **NC on the 8 MB part**
  and populated on the 256 Mbit part. Connect it to `FMC_A12` = **PG2 (pin 87)**
  and nothing else changes on the memory bus.
- Data `DQ0-DQ15`, `LDQM`/`UDQM`, `BA0`/`BA1`, `/CS`, `/RAS`, `/CAS`, `/WE`,
  `CKE`, `CLK` and `A0-A11` are the same pins in the same footprint.
- 16 MB (128 Mbit) also does **not** need A12 (12 row + 9 column bits); it only
  changes the FMC column-bit setting.
- Wire A12 anyway: one trace today makes the 32 MB part a drop-in later. A13 and
  above are never needed (512 Mbit and up are not on the roadmap).

Software, per size:

| Setting | 8 MB | 16 MB | 32 MB |
|---|---|---|---|
| FMC row bits | 12 | 12 | 13 |
| FMC column bits | 8 | 9 | 9 |
| Auto-refresh count (`FMC_SDRTR`) | for 4K rows | for 4K rows | for 8K rows |
| `.extram` length | 8M | 16M | 32M |
| Linker script depends on the part | yes | yes | yes |

Everything else is identical: same timing class at 100 MHz, same init sequence,
same pins.

Capacity, shared evenly between six timbres at 47,916 Hz:

| Size | float, full rate | int16, full rate | int16, half rate |
|---|---|---|---|
| 8 MB | 7.3 s per timbre | 14.6 s | 29 s |
| 16 MB | 14.6 s | 29 s | 58 s |
| 32 MB | 29 s | 58 s | 117 s |

A single timbre using the whole 8 MB gets 43.7 s float.

8 MB is already far beyond what FX2 needs (2 MB would give ~1.8 s per timbre);
16/32 MB only make sense if the memory is also used for something else.

Sourcing now favours the 32 MB part: the `W9825G6KH-6` is in the JLCPCB parts
library as **`C62246`** (TSOP-54-10.2mm, 0-70 °C, 166 MHz, Extended part, 6k+ in
stock, ~$3.8-4.8), so it can be assembled with the board, at a price close to the
8 MB part. It is an Extended part, so add JLCPCB's one-time extended-part fee
(~$3) to the BOM. With A12 already wired to PG2 it is a drop-in: set the FMC row
bits to 13, the refresh count for 8K rows, and the `.extram` length to 32M.

The only caveats are the higher current draw of a 256 Mbit part and the fact that
nothing in the firmware needs that capacity yet; both are harmless.

---

## 9. Firmware integration

### 9.1 Linker

Add to [preenfm3_2MB.ld](../firmware/preenfm3_2MB.ld):

```ld
EXTRAM (xrw) : ORIGIN = 0x60000000, LENGTH = 8M   /* FMC bank 1 */
```

with an output section `.extram (NOLOAD)`, like the existing `.ram_*` sections.
Add `-R .extram` to `FIRMWARE_OBJCOPY_REMOVE` in
[firmware/CMakeLists.txt](../firmware/CMakeLists.txt) and to
`scripts/create_object*.sh`, and add the region to
[check_firmware_memory.cmake](../cmake/check_firmware_memory.cmake).

### 9.2 MPU

The region must be **normal memory, write-back cacheable, non-shareable,
execute-never** (the same attributes as RAM_D3, not the write-through used for
RAM_D1/RAM_D2). Write-through would send every 2/4 B store to the QSPI/FMC bus
individually; write-back coalesces them into 32 B line evictions.

Add region 6 in `MPU_RegionConfig()`
([main.c:656](../firmware/src/app/main.c#L656)), base `0x60000000`, size 8/16/32
MB.

No cache maintenance is needed: the buffers are CPU-only, never touched by DMA.
Keep it that way (do not point DMA2D or the SPI DMA at `.extram`).

### 9.3 Init

- Enable the FMC clock (HCLK3) and the 38 GPIOs as **AF12**, speed "very high".
- `MX_FMC_Init()`: SDRAM bank 1, 16-bit, row/column bits per the part, CAS 2 at
  100 MHz, tRCD/tRP/tRFC from the datasheet. W9864G6KH-6 is a 166 MHz part, so
  100 MHz has large margin.
- Wait for the SDRAM power-up delay (~100 µs) and the refresh cycles before the
  first access.
- Do **not** zero the whole region with the generic startup `ZeroCustomRam()`
  ([main.c:51](../firmware/src/app/main.c#L51)): 8 MB of `memset` at boot is tens
  of milliseconds. The delay lines are zeroed when the effect starts, or with a
  chunked task.
- Optional: a boot-time write/read pattern test, reporting through the console.

### 9.4 FX2 long line

Keep the 8 KB/timbre float line in RAM_D1 for the modulated effects (chorus,
flange, dimension, doubler, tripler only need ≤ 21 ms) and add **one shared long
line** in `.extram` for the delay effects:

- `Wide`, `DelayCrunch`: their time parameter maps linearly over the whole
  buffer, so a bigger buffer extends the range with no parameter change.
- `PingPong` uses the stereo half and its own mapping; it needs an explicit
  size parameter when moved to the long line.
- One line means one owner at a time: the timbre that selects a long-delay
  effect claims it, and switching clears it with the same "mute lap" the JT
  delay uses on a delay-preset change (input-only writes for one buffer lap).
- int16 storage (Q15) halves the memory and is far below the effect's own
  filtering; the JT line already proves it.

### 9.5 JT-8000

Moving `jpDelayPool` to `.extram` frees the whole 121.7 KB of RAM_D2 for
PreenSamp, which is what currently prevents both engines from being built
together (`#error` in
[PreenSampSample.cpp](../firmware/src/app/engine/preensamp/PreenSampSample.cpp)).
It costs ~0.3 % of the audio budget (8 cache lines per block).

---

## 10. Performance estimate

Audio rate 47,916 Hz, `BLOCK_SIZE` 32 → 668 µs per block.

| Use | Cache lines / block | At ~250 ns (SDRAM) | Share |
|---|---|---|---|
| JT delay (2 taps × 2 ch) | 8 | ~2 µs | 0.3 % |
| FX2, 1 timbre (chorus) | 16 | ~4 µs | 0.6 % |
| FX2, 6 timbres (chorus) | 96 | ~24 µs | 3.6 % |

Compared with QUADSPI PSRAM (~800 ns/line), the SDRAM is roughly 3× cheaper per
miss. The 6-timbre chorus case is the worst pattern (three taps far apart in the
same line buffer) and still leaves 96 % of the block budget.

---

## 11. Layout and hardware notes

- 4 layers recommended: L1 signals, L2 GND, L3 3.3 V, L4 signals.
- Place the SDRAM on the same side as the MCU, as close as practical (≤ 25 mm).
- Match **DQ + DQM to SDCLK within ±5 mm**; address/control ±10-15 mm is fine at
  10 ns.
- Keep SDCLK on one layer, GND-referenced, short, no layer change. Optional
  22-33 Ω series on SDCLK and address/control.
- 100 nF per VDD/VDDQ pin, 4.7-10 µF bulk next to the chip; single 3.3 V rail for
  the W9864G6KH.
- Keep the FMC bus away from the DAC outputs and the SAI area; 38 traces at
  100 MHz are the main new EMI risk in the synth.
- The FMC is on the opposite side of the package from SAI1, which helps.

---

## 12. Validation plan

1. SDRAM write/read pattern test at boot (before enabling the delay), report
   through the USB console.
2. Measure the header CPU% with the long delay active on 1 and 6 timbres; compare
   with §10.
3. Scope SDCLK and DQ at the memory pins (overshoot, setup/hold).
4. Run the same binary on an old LQFP100 board and on the new board; check the
   TFT, SD, encoders and MIDI on both.
5. Audio: 24-hour loop with the delay feedback near maximum (no dropout).
6. Check that JT8000 + PreenSamp both build and play when the JT line is in
   `.extram`.

---

## 13. Open questions

- Board-level: keep SAI1 on PE2-PE6 (yes, FMC does not need A19-A23).
- Does the new board keep the 4-bit old ID readable on PD0/PD1? No — PD3 is the
  generation bit and PD0/PD1 are SDRAM.
- 8 MB vs 32 MB: 8 MB is already more than FX2 needs; 32 MB is now the same
  price class and assembled by JLCPCB (`C62246`), so it is the safer default if
  the memory may later hold samples or a longer JT delay.
- Bootloader: new runtime-pin branch, or a separate build for the new board.
- FX2 long line: per-timbre (expensive in MB) or one shared line with an owner
  (recommended).

---

## 14. References

- [memory_map.md](memory_map.md) — regions, placement rules, engine buffers.
- [hardware.md](hardware.md) — MCU, SAI, SPI, SD, TFT, encoders, board ID.
- [jteensy8000_engine.md](jteensy8000_engine.md) — JT delay line, RAM_D2.
- [Timbre.h](../firmware/src/app/synth/Timbre.h#L385) — FX2 buffer size.
- [TimbreFx.cpp](../firmware/src/app/synth/TimbreFx.cpp) — FX2 effects.
- [JpCore.cpp](../firmware/src/app/engine/jt8000/JpCore.cpp#L20) — JT delay pool.
- [FxChain.cpp](../firmware/src/app/engine/jt8000/third_party/jt/core/dsp/FxChain.cpp) — JT delay DSP.
- [preenfm3_pins.h](../preen_lib/include/preenfm3_pins.h) — pin macros.
- [preenfm3lib.c](../preen_lib/src/board/preenfm3lib.c) — board ID and pin setup.
- [preenfm3_2MB.ld](../firmware/preenfm3_2MB.ld) — linker script.
- [check_firmware_memory.cmake](../cmake/check_firmware_memory.cmake) — region budget.