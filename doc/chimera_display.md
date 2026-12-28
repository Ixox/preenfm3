# Chimera display driver — reverse-engineering notes

Analysis of the TFT path in the alternative **Chimera 0.3.0** firmware
(`CHIMERA.BIN`). The binary is a stripped Rust firmware for the same
STM32H753 / ILI9341 hardware as preenFM3.

This document is based on static analysis only. Addresses are virtual
addresses for this image, which is linked at **0x08020000**. They will not
match another build.

## TL;DR

- One **240 x 320 RGB565 framebuffer** (153,600 bytes), drawn by the CPU.
- Updates are flushed as **horizontal row bands**, not as 8 fixed screen
  parts and not as a full-screen copy every frame.
- The flush is **synchronous and blocking**: it bit-bangs DC/CS, sends the
  ILI9341 address-window commands, then streams pixels over SPI1.
- **No DMA and no DMA2D** are used for the display. SPI1 is polled
  byte-by-byte. There is no display interrupt.
- The UI draw function is called from a **free-running main loop**, not from
  a timer. There is no fixed frame rate: refresh speed is whatever
  "render + flush the dirty bands" costs.
- With the stock 32 MHz SPI1 clock, a full frame would take about 38 ms
  (~26 fps); a 40-row band about 4.8 ms. Typical UI updates only flush a few
  small bands, which is why it feels responsive.

## Binary and analysis notes

- Image: `CHIMERA.BIN`, Chimera Alpha 0.3.0.
- Base address: `0x08020000`; image size `0xD2C10` (863,248 bytes).
- Architecture: Cortex-M7, Thumb-2, Rust, stripped.
- Source paths are still present in panic strings:
  - `chimera-board/src/display.rs` at `0x080D0BA7`.
  - Panic sites for the row-range checks are at `display.rs` lines 84 and 86
    (location records at `0x080D3538` and `0x080D3548`).
- The release tarball only contains documentation and images, not source.

Useful commands for reproducing:

```sh
arm-none-eabi-objdump -D -b binary -m arm -M force-thumb \
  --adjust-vma=0x08020000 CHIMERA.BIN > chimera.dis
strings -t x CHIMERA.BIN | grep -i 'display\|framebuffer\|spi'
```

## Hardware mapping

The display side is the same panel and pinout as the stock firmware:

| Signal | Pin | Notes |
|--------|-----|-------|
| SPI1 SCK | PA5 | Stock pinout; the low-level writer always uses SPI1 |
| SPI1 MISO | PA6 | Stock pinout |
| SPI1 MOSI | PA7 | Stock pinout |
| DC | PD8 | GPIOD BSRR bit 8 |
| RESET | PD9 | GPIOD BSRR bit 9, pulsed during init |
| CS | PD10 | GPIOD BSRR bit 10 |
| Backlight | PE11 | Not re-verified in this analysis; stock uses TIM1_CH2 |

GPIOD base is `0x58020C00`; BSRR is at `0x58020C18`. GPIOA base is
`0x58020000`.

The reset pulse is generated through GPIOD BSRR at `0x0805793A` /
`0x08057948`. Note that the GPIOA block touched later in the same init
function (`0x08057AE4`) is the USB pin setup (PA11/PA12 as AF10), not the
SPI1 pin setup; the SPI1 pin mux is inherited from the board and is not
part of the traced display code.

## Initialization

The ILI9341 init sequence is at **`0x08057900`**. It uses the command
helpers described below and follows the usual ILI9341 sequence:

| Command | Length | Meaning |
|---------|--------|---------|
| `0xCB` | 5 | Power control A |
| `0xCF` | 3 | Power control B |
| `0xE8` | 3 | Driver timing control A |
| `0xEA` | 2 | Driver timing control B |
| `0xED` | 4 | Power on sequence control |
| `0xF7` | 1 | Pump ratio control |
| `0xC0` | 1 | Power control 1 |
| `0xC1` | 1 | Power control 2 |
| `0xC5` | 2 | VCOM control 1 |
| `0xC7` | 1 | VCOM control 2 |
| `0x36` | 1 | MADCTL, value **0x48** (MX + BGR) |
| `0x3A` | 1 | Pixel format, value **0x55** (16-bit RGB565) |
| `0xB1` | 2 | Frame rate control |
| `0xB6` | 3 | Display function control |
| `0xF2` | 1 | 3-gamma enable |
| `0x26` | 1 | Gamma set |
| `0x11` | 0 | Sleep out, then a delay |
| `0x29` | 0 | Display on |
| `0xE0` / `0xE1` | 15 + 15 | Positive/negative gamma curves |

Notes:

- `0x36 = 0x48` means MX (mirror X) and BGR, matching the stock portrait
  orientation.
- `0x3A = 0x55` is the 16-bit RGB565 mode.
- Gamma is written by the helper at `0x08057DC8`, which sends `0xE0` with
  15 bytes and `0xE1` with the next 15 bytes.
- Delays use a DWT cycle-counter helper initialized at `0x08057D84`
  (DWT_CTRL / CYCCNT). The init passes delay arguments of 12,500 and
  150,000; these are most likely microseconds (12.5 ms and 150 ms), which
  fits the ILI9341 reset/sleep-out timing, but the exact calibration was not
  recovered.

## Framebuffer and drawing model

The flush function reads the framebuffer pointer from the display object
(`[self]`) and treats it as a flat `[u16; 240 * 320]` array. The driver
draws directly into this buffer with normal Rust pixel/line/rectangle code;
there is no per-action DMA2D composition step.

What was observed:

- The framebuffer is full width: the column window is always
  `0x0000..0x00EF` (0..239).
- The flush unit is a **row range** `(y0, y1)`, not a fixed part number.
- The dirty ranges are kept as a small list of `(u16 start, u16 end)` pairs.
  In the UI draw function the list is built on the stack (around
  `sp+0xBA8`, with additional entries copied from `sp+0xF48`), and the
  present loop at `0x0805B7E4` calls `flush_rows` for each non-empty range.
- The driver also has a direct partial-flush path: the UI element function
  at `0x08051714` calls `flush_rows(140, 180)` immediately after drawing
  that band.
- No second framebuffer / back buffer was found in the flush path. The
  string `framebuffer taken once` at `0x080D328C` suggests a single
  `Option<Framebuffer>`-style static. Because the flush is synchronous and
  the UI loop is single-threaded, drawing and SPI transfer do not overlap;
  this avoids tearing without double buffering, but blocks the UI during the
  transfer.

## Flush path

### `flush_rows(y0, y1)` — `0x0805361C`

Inputs: `r0` = display object, `r1` = first row, `r2` = one past last row.

Sequence:

1. Send `0x2A` (column address set) with the constant bytes
   `00 00 00 EF` from `0x080D1254`. This selects columns 0..239 for every
   band.
2. Send `0x2B` (page address set) with four bytes built from `y0` and
   `y1 - 1`, big-endian.
3. Send `0x2C` (memory write).
4. Set **DC high**, **CS low** through GPIOD BSRR.
5. Stream framebuffer rows from `y0` to `y1 - 1` in chunks of up to
   **256 pixels = 512 bytes**.
6. Set **CS high** and call the delay helper (`0x080CAD4C`).

The row bounds are checked at `display.rs` lines 84 and 86; the panic
locations are the two `Location` records at `0x080D3538` and `0x080D3548`.

### Command helpers

| Helper | Address | Behaviour |
|--------|---------|-----------|
| `write_cmd_data(cmd, data, len)` | `0x08053714` | CS low, DC low, send command, DC high, send data, CS high |
| `write_cmd(cmd)` | `0x08053750` | CS low, DC low, send command, CS high |
| low-level SPI write | `0x080C8008` | blocking byte loop on SPI1 (`0x40013000`) |

DC/CS are controlled directly with GPIOD BSRR:

- DC low: write `0x01000000` (reset PD8).
- DC high: write `0x00000100` (set PD8).
- CS low: write `0x04000000` (reset PD10).
- CS high: write `0x00000400` (set PD10).

### SPI transfer

`0x080C8008` always uses the **SPI1** register block at `0x40013000`. It
sets the transfer size in CR2, enables the peripheral, then polls the status
register and moves bytes through TXDR/RXDR. There is no DMA stream
programming and no completion interrupt in this path.

The SPI1 peripheral itself (master mode, prescaler, clock source) is set up
by `stm32h7xx-hal` outside the display code. The exact prescaler was not
recovered from the stripped image. The stock firmware uses PLL2P = 64 MHz
and a `/2` prescaler, i.e. about **32 MHz SCK**; the same 512-byte chunking
in Chimera is consistent with that, but treat 32 MHz as an assumption.

## Refresh rate and scheduling

The UI draw function is at **`0x08057E10`** (a very large function with
about 4 KiB of stack). It is called from the loop at **`0x08028CC8`**:

```text
0x08028D0A  ... setup / once init ...
0x08028D5A  bl 0x08057E10      ; draw + flush
0x08028D5E  bmi 0x08028D0A     ; continue while the result is negative
```

There is no timer tick, no vblank wait, no frame counter, and no fixed frame
period in this loop. It is effectively:

```c
while (ui_draw_and_flush() < 0) {
    /* poll/prepare UI state, draw, flush dirty bands, repeat */
}
```

If nothing changed, the dirty list is empty and the pass does no SPI
traffic. If something changed, the pass blocks inside the SPI transfer and
then continues. The effective refresh rate is therefore
`1 / (render time + flush time)`, not a configured Hz.

This is viable because the time-critical work is interrupt-driven: audio
runs from DMA1_Stream0, MIDI from USART1, and the input scan from SysTick.
The display loop has no hard real-time deadline. The trade-off is that a
long band transfer blocks the UI loop; the SysTick input scan still runs,
but the next frame cannot start until the transfer finishes.

This is the main difference from the stock driver, which paces
`pushToTft()` to one part every 20 ms.

Rough bounds, assuming a 32 MHz SPI1 clock:

| Flushed area | Pixels | Bytes | Transfer time |
|--------------|--------|-------|---------------|
| Full 240x320 frame | 76,800 | 153,600 | ~38.4 ms (~26 fps) |
| 240x40 band | 9,600 | 19,200 | ~4.8 ms |
| 240x20 band | 4,800 | 9,600 | ~2.4 ms |

The actual frame rate depends entirely on how much of the screen changed.
A cursor blink or a single parameter value only flushes a small band; a
screen change flushes the corresponding larger ranges.

## Row bands, the range list, and examples

### What `y0` and `y1` mean

The driver addresses the panel by rows:

- `y0` = first row of the band, **inclusive**. Row 0 is the top row.
- `y1` = one past the last row, **exclusive**. The last row sent is
  `y1 - 1`.
- Band height = `y1 - y0`.
- If `y0 == y1`, the band is empty and is skipped.
- The framebuffer offset is `y0 * 240 * 2` bytes.

```text
y = 0     top row
...
y = 100   y0   <- first row sent
y = 101
...
y = 117        <- last row sent (y1 - 1)
y = 118   y1   <- first row NOT sent
...
y = 319   bottom row
```

The ILI9341 page-address command (`0x2B`) takes an inclusive start and end,
so `flush_rows(y0, y1)` sends `y0` and `y1 - 1`.

### Why it is a band, not a rectangle

The driver only tracks vertical ranges. The x extent of a drawing operation
is dropped because the flush always sets the column window to the full panel
width:

```text
dirty rectangle: x = 100..121, y = 100..117
dirty band:      x = 0..239,   y = 100..117
```

This is deliberate: the address-window setup stays simple and constant, and
the pixel stream can be sent as a linear run from the framebuffer. The cost
is horizontal overdraw: unchanged pixels to the left and right of the
changed text are sent again for the dirty rows.

### The range list

The dirty ranges are kept in a **small scratch list for the current draw
pass**, not in a persistent global bitmap. The UI function builds the list on
its stack (around `sp+0xBA8`, with additional entries around `sp+0xF48`) and
the present loop at `0x0805B7E4` walks it:

```text
for each (y0, y1) in list:
    if y0 != y1:
        flush_rows(y0, y1)
```

Observed properties:

- Non-overlapping updates are kept as separate entries. A draw at `y=100`
  followed by a draw at `y=200` produces two bands, not one giant band.
- Overlapping or adjacent updates are likely merged or extended so the same
  rows are not flushed twice. The exact merge policy was not fully decoded.
- The list is small and fixed-size. At least two or three range slots were
  observed. If it fills, the driver must merge or fall back to a larger
  range; the exact overflow policy was not recovered.
- The list is per pass. The next pass starts with an empty list. This is not
  the same as the stock driver's persistent `tftDirtyBits` bitmap.
- The present loop iterates in list order; no sorting was observed.

There is also a direct partial-flush path: the UI element function at
`0x08051714` calls `flush_rows(140, 180)` immediately after drawing that
band. If a draw uses that path, it can be flushed before a later draw. In
the general dirty-list path, all ranges are accumulated and flushed at the
end of the pass.

### Example: text "42" at (100, 100)

Assume `(x=100, y=100)` is the top-left of the text cell and the cell is
11x18 pixels (the stock big-font cell). The two glyphs occupy:

```text
x = 100..121   (two 11-pixel cells)
y = 100..117   (18 rows)
```

1. The drawing code writes the glyph pixels into the framebuffer, for
   example:
   ```text
   fb[(100 + row) * 240 + 100 + col] = pixel;
   ```
   It may also fill the cell background. The x range is known to the drawing
   code, but it is not part of the dirty band.

2. The tracker records a vertical range:
   ```text
   (y0, y1) = (100, 118)
   ```
   `118` is exclusive, so the band covers rows `100..117`. If "4" and "2"
   are drawn as separate operations, their overlapping y ranges may be
   merged into one band.

3. At the end of the pass, `flush_rows(100, 118)` sends:
   ```text
   0x2A  00 00 00 EF     ; column window: x = 0..239
   0x2B  00 64 00 75     ; page window:   y = 100..117
   0x2C                  ; memory write
   ```
   `0x64` is 100 and `0x75` is 117. It then sets DC high and CS low, streams
   the framebuffer rows in 512-byte chunks, and sets CS high.

4. The transfer is:
   ```text
   240 columns * 18 rows = 4,320 pixels
   4,320 * 2 bytes       = 8,640 bytes
   ```
   At the assumed 32 MHz SPI clock this is about 2.16 ms. Only those 18 rows
   go over SPI; the other 302 rows are untouched. The flush still sends the
   unchanged pixels at `x = 0..99` and `x = 122..239` for those rows, because
   the granularity is vertical only.

### Example: two updates before the flush

Draw at `y=100` and, before the pass flushes, draw at `y=200`. Assuming the
same 18-row cell:

```text
list = [ (100, 118), (200, 218) ]
```

The first update is not lost, and the two bands are not merged into
`(100, 218)`. The present loop flushes them separately:

```text
; first band
0x2A  00 00 00 EF
0x2B  00 64 00 75     ; 100..117
0x2C + 8,640 bytes

; second band
0x2A  00 00 00 EF
0x2B  00 C8 00 D9     ; 200..217
0x2C + 8,640 bytes
```

`0xC8` is 200 and `0xD9` is 217. Rows `118..199` are never sent. At 32 MHz
each band is about 2.16 ms, so the two together are about 4.32 ms.

If the two updates overlap, for example `y=100..117` and `y=110..127`, the
driver is expected to merge or extend the range to avoid flushing the
overlap twice; the exact policy was not fully decoded.

## Interrupts and DMA

Besides the HardFault handler at `0x080CDE78`, the vector table contains
only four non-default IRQ handlers:

| Handler | Address | Role |
|---------|---------|------|
| `SysTick_Handler` | `0x080209F8` | HC165 encoder/button scan, not display |
| `DMA1_Stream0_IRQHandler` | `0x08020300` | Audio (SAI) DMA |
| `USART1_IRQHandler` | `0x08020D90` | DIN MIDI |
| `DMA2_Stream0_IRQHandler` | `0x0802C1E0` | SD card DMA (card statistics use DWT) |

Notably absent:

- `SPI1_IRQHandler` is the default handler; SPI1 interrupts are not used.
- There are no DMA1/DMA2 stream handlers for SPI1.
- `DMA2D` is not referenced at all (no `0x52001000` peripheral accesses).
- The display path has no completion interrupt and no asynchronous state.

So the display is entirely polled and synchronous. The only DMA interrupt
handlers in the vector table are audio (DMA1 Stream 0) and SD card
(DMA2 Stream 0); the display has none. The SysTick handler is the input
scanner, not the display refresh source.

## Comparison with the stock preenFM3 display driver

| Aspect | Stock preenFM3 | Chimera 0.3.0 |
|--------|----------------|---------------|
| Framebuffer | RGB565 + A8 foreground/background buffers | One RGB565 framebuffer |
| Composition | DMA2D blends (M2M_BLEND) | CPU writes pixels directly |
| Update unit | 8 fixed horizontal parts | Arbitrary `(y0, y1)` row ranges |
| Scheduling | Action queue, one action step per tick, one part every 20 ms | Synchronous draw + flush in a free-running loop |
| Transfer | SPI DMA, completion callback | Polled SPI1, blocking |
| Interrupts | SPI DMA completion | None |
| Dirty tracking | `tftDirtyBits` (8 parts) | List of dirty row ranges |

The stock driver spreads a redraw over many ticks and throttles the flush
to 20 ms, which is safe but adds latency. Chimera does the opposite: it
keeps a full framebuffer, draws with the CPU, and immediately pushes only
the changed rows. That removes the action-queue and DMA2D setup latency and
gives much finer dirty granularity, at the cost of blocking the UI while
the SPI transfer runs.

## Deeper analysis: making the stock preenFM3 display more responsive

The stock preenFM3 driver already has the right hardware pieces: DMA2D
composition and SPI1 DMA. The responsiveness problem is mostly **scheduling**,
not raw SPI bandwidth.

### Where the time goes

For a single changed value on the editor screen:

1. The UI loop calls `ScreenCoordinator::refreshAllScreenByStep()` and the
   screen pushes one or more `TFTAction`s.
2. `TftDisplay::tic()` is called from SysTick at 1 kHz
   (`firmware/src/app/preenfm3.cpp:298`). It processes **at most one action
   per call** (`preen_lib/src/display/TftDisplay.cpp:317`). So `N` actions
   cost at least `N` ms, plus DMA2D time.
3. A part is flushed at most once per **20 ms**
   (`TftDisplay.cpp:322`). The first flush after the change can therefore
   wait up to 20 ms.
4. The SPI DMA transfer is `height * 240 * 2` bytes. At 32 MHz:
   - 40-row part: 19,200 bytes, about **4.8 ms**;
   - 50-row buttons part: 24,000 bytes, about **6 ms**.
5. `HAL_SPI_TxCpltCallback()` only unselects and clears the in-progress flag
   (`firmware/src/app/preenfm3.cpp:362-366`). It does **not** start the next
   dirty part, so the next part waits for the next 20 ms slot.

Worst-case latency for a small update is therefore roughly:

```text
up to 20 ms pacing + 1 ms per action + 4.8 ms SPI = 25-30 ms
```

even though the SPI transfer itself is only 4.8 ms. For a full-screen
redraw, 8 parts at 20 ms pacing is **160 ms minimum**, plus action
processing. The SPI transfer alone would be 38.4 ms; the pacing adds about
120 ms of dead time.

### Findings in the current code

1. **The 20 ms pacing is the dominant latency.**
   `TftDisplay.cpp:322` only calls `pushToTft()` when
   `HAL_GetTick() - tftPushMillis_ > 20`. This is independent of whether the
   previous SPI transfer is still running or how much data is dirty.

2. **`pushToTftInProgress_` is unused.**
   It is set at `TftDisplay.cpp:691` and cleared at `703`/`711`, but never
   read. As a result:
   - `pushToTft()` can be called while a transfer is in progress.
     `HAL_SPI_Transmit_DMA()` returns `HAL_BUSY`, but `pushToTft()` still
     returns `true` and `tic()` updates `tftPushMillis_`, delaying the retry
     by another 20 ms.
   - `tic()` keeps processing actions while SPI DMA reads `tftMemory`, so a
     new draw can modify the part currently being transmitted. That can tear
     the image.
   - `pushingPart_` is set but never used to gate drawing.

3. **The dirty bit is cleared before the transfer completes.**
   `TftDisplay.cpp:690-691` clears `tftDirtyBits_` immediately after
   `HAL_SPI_Transmit_DMA()` returns `HAL_OK`. If the transfer fails,
   `pushToTftError()` (`708`) does not restore the bit, despite its comment.
   The part may never be refreshed again. A new draw to the part during the
   transfer sets the bit again, so the part is retried, but the current
   transfer may already contain a mix of old and new pixels.

4. **Action processing is capped at one action per millisecond.**
   `tic()` is called from SysTick at 1 kHz and processes at most one
   `TFTAction` per call. A screen with 200 character/button actions therefore
   needs at least 200 ms to compose, before the first part is even flushed.
   The `refreshAllScreenByStep()` caller throttles at 100 pending actions
   (`firmware/src/app/preenfm3.cpp:205-207`), so the queue fills and the UI
   loop stalls.

5. **`ILI9341_SetAddressWindow()` is blocking, but small.**
   It uses `HAL_SPI_TransmitReceive()` for the `0x2A`/`0x2B`/`0x2C`
   commands (`third_party/ili9341/ili9341.c:66-86`). That is about 9 bytes at
   32 MHz plus HAL overhead, negligible compared with the 20 ms pacing. It
   does mean that starting the next part from the SPI TX-complete interrupt
   would block that interrupt for a few microseconds; acceptable, but a flag
   plus main-loop handoff is safer.

6. **The single framebuffer is not protected during SPI DMA.**
   `tftMemory` is read by SPI DMA while the CPU/DMA2D may write to it. The
   `__DSB()` before the transfer only orders the writes; it does not prevent
   later writes. The `pushToTftInProgress_` flag was clearly intended to
   serialize this, but it is not wired. Without double buffering or gating,
   reducing the pacing can increase the chance of tearing.

7. **The 8 fixed parts overdraw.**
   A single 18-row character in the 40-row values part sends 19,200 bytes
   instead of 8,640 bytes. This is secondary to the pacing/action rate, but
   it also increases the window in which a race can occur.

### Ranked changes

Status note: changes 1, 2 and 4 are implemented by the two plans below.
Change 3 is implemented with clear-at-start plus restore-on-error semantics
instead of completion-time clearing. Changes 5 and 6 remain future work.

#### 1. Completion-driven flush (high impact, low risk)

Do not wait for the 20 ms timer. When the SPI transfer completes, start the
next dirty part as soon as DMA2D is ready.

Two safe ways:

- In `HAL_SPI_TxCpltCallback()` (`preenfm3.cpp:362`), after
  `pushToTftFinished()`, set a flag `tftFlushPending_ = true`. In `tic()`,
  if `tftFlushPending_ && !pushToTftInProgress_ && PFM_IS_DMA2D_READY()`,
  call `pushToTft()` immediately, before the 20 ms check.
- Or call `pushToTft()` directly from the callback. The SPI is idle after TX
  complete, so the blocking address-window writes are safe, but a flag is
  less fragile.

Also make `pushToTft()` return `false` when it cannot start a transfer, and
only update `tftPushMillis_` when a transfer actually started.

Expected: the part-to-part gap drops from 20 ms to roughly 0-1 ms; a small
update latency becomes the SPI transfer time (~4.8 ms) plus action
processing.

#### 2. Process actions continuously, not one per SysTick (high impact, medium risk)

Split `tic()` into two responsibilities:

- a timer/flush tick that stays in SysTick;
- an action-processing loop that runs from the main loop
  (`preenfm3Loop()`) while `PFM_IS_DMA2D_READY()` and a time budget allows.

Pseudo-code:

```c
/* main loop, thread mode */
while (tft.hasPendingActions() &&
       PFM_IS_DMA2D_READY() &&
       budget_not_exhausted()) {
    tft.processOneAction();
}
```

or keep `tic()` but add a `maxActions` parameter and call it from the main
loop with a small budget. Avoid an unbounded loop in SysTick; audio and MIDI
interrupts must remain responsive.

Expected: a text-heavy screen that currently takes hundreds of ms to compose
drops to tens of ms. The DMA2D transfer for an 11x18 character is only a few
microseconds; the 1/ms cap is the real limit.

#### 3. Wire the in-progress flag and clear the dirty bit on completion (medium)

- `pushToTft()`: if `pushToTftInProgress_` is true, return `false`.
- `pushToTftFinished()`: clear the dirty bit for `pushingPart_`, then clear
  the flag. This removes the "lost part on error" problem.
- `pushToTftError()`: restore the dirty bit for `pushingPart_` and clear the
  flag.
- `tic()`: do not process actions that target `pushingPart_` while a transfer
  is in progress, or use a double buffer.

Expected: no lost updates on SPI errors, no 20 ms penalty from a HAL_BUSY
retry, and reduced tearing.

#### 4. Row-range dirty tracking (medium impact, medium effort)

Replace the 8-bit `tftDirtyBits_` with a small list of `(y0, y1)` row
ranges. Keep the full-width column window. This reduces the bytes sent for
small updates by about 2x for an 18-row character and gives finer dirty
granularity than the fixed 40/30/50-row parts.

This is the Chimera approach, but it can be added on top of the existing
DMA2D/action pipeline. It is most useful after the pacing and action-rate
fixes; otherwise the 20 ms/1 ms limits dominate.

#### 5. Double buffer or part buffer for overlap (larger change)

To compose the next frame while SPI sends the current one, use either:

- a second full framebuffer (153,600 bytes; RAM_D1 has 512 KB but the current
  display buffers already use about 265 KB, so this is tight), or
- a ping-pong part buffer (for example two 40-row buffers, 2 x 19,200 bytes)
  and have DMA2D compose/copy the dirty part into the inactive buffer.

The part buffer is cheaper and enough to overlap the SPI transfer with the
next composition. It also removes the single-buffer tearing race. The cost is
an extra DMA2D copy per part or a change in the drawing target.

#### 6. Smaller wins

- Reduce `TFT_DRAW_FILL_TFT` from 4 steps to one or two DMA2D fills.
- Batch a text string into one A8/RGB565 composition instead of one action
  per character, reducing both action count and DMA2D setup.
- Keep `tftMemory` write-through or make it non-cacheable, but document the
  invariant; do not rely on `__DSB()` to prevent later writes.
- Do not increase the SPI clock. 32 MHz is already above the panel's nominal
  write rating; the bottleneck is scheduling, not SCK.

### Expected result

| Scenario | Current | Completion-driven flush | + continuous actions |
|----------|---------|-------------------------|----------------------|
| One 18-row text change | up to ~25-30 ms | ~5-8 ms | ~5-8 ms |
| Full-screen text redraw | 160 ms pacing + 200+ ms actions | 160 ms pacing + actions | ~50-80 ms |
| Full-screen transfer floor | 38.4 ms | 38.4 ms | 38.4 ms |

The 32 MHz SPI bus sets a hard floor of about 38.4 ms per full 240x320 frame
(~26 fps). The goal is to approach that floor for full-screen updates and to
make small updates take only the band transfer time.

### Measurement

Before changing anything, measure:

- time between `pushToTft()` start and `pushToTftFinished()`;
- time spent in `tft.tic()` per SysTick;
- number of pending actions in `tftActions_`;
- time between a draw and the first flush of its part.

The existing DWT cycle counter (`firmware/src/platform/clock/dwt.h`) and the
`SHOW_CPU_USAGE` path can be reused, or toggle a spare GPIO around the
functions and watch it with a scope.

## Implementation plan: preenFM3 row dirty bitmap (Option A)

Status: implemented. This applies to the stock preenFM3 driver, not to
Chimera. `cmake --build build -j"$(nproc)"` passes with the scheduler
refactor below (RAM_D1 400,400 B / 76%, FLASH 592,520 B / 30%). Hardware
verification is still required.

Confirmed decisions:

- `TFT_MAX_BAND_HEIGHT = 128` rows. This keeps the SPI DMA size below the
  16-bit `Size` parameter of `HAL_SPI_Transmit_DMA()`:
  `128 * 240 * 2 = 61,440` bytes.
- Minimal dirty-bit lifetime change: clear the flushed rows when the DMA
  starts, and restore them in `pushToTftError()`. Completion-time clearing
  with in-flight/redirty masks is out of scope.
- `TFT_DRAW_FILL_TFT` becomes a single full-screen DMA2D R2M fill.

Files touched:

- `preen_lib/include/TftDisplay.h`
- `preen_lib/src/display/TftDisplay.cpp`

### 1. Header data model

Add:

```cpp
#define TFT_WIDTH           240
#define TFT_HEIGHT          320
#define TFT_DIRTY_WORDS     ((TFT_HEIGHT + 31) / 32)
#define TFT_MAX_BAND_HEIGHT 128
```

Replace the current fields around `TftDisplay.h:263-272`:

```cpp
uint16_t areaHeight_[TFT_NUMBER_OF_PARTS];
uint16_t areaY_[TFT_NUMBER_OF_PARTS];
uint32_t tftDirtyBits_;
uint8_t part_;
uint8_t pushingPart_;
```

with:

```cpp
uint32_t dirtyRows_[TFT_DIRTY_WORDS];
uint16_t nextDirtyRow_;
uint16_t pushingY0_;
uint16_t pushingY1_;   // exclusive
volatile bool pushToTftInProgress_;
```

The implemented type is `volatile bool` because the SPI completion/error ISR
reads and writes it. Keep `pushToTftInProgress_`; it is now actually read. Remove the
`TFT_PART_*` enum, `TFT_PART_*_BITS` and `TFT_NUMBER_OF_PARTS` macros from
`TftDisplay.h:28-66`; a repo-wide grep shows they are only used by
`TftDisplay.cpp` and `TftDisplay.h`.

### 2. Bitmap helpers

Add private helpers:

```cpp
void markRows(uint16_t y0, uint16_t y1);      // [y0, y1)
void clearRows(uint16_t y0, uint16_t y1);     // [y0, y1)
void markAllDirty();
bool anyDirty() const;
bool findNextDirtyRun(uint16_t startRow,
                      uint16_t& y0, uint16_t& y1) const;
```

Implementation notes:

- Clamp `y0`/`y1` to `0..TFT_HEIGHT`.
- Set/clear bits with word masks; a range can span multiple words.
- `markAllDirty()` can use `memset(dirtyRows_, 0xFF, sizeof(dirtyRows_));`.
- `findNextDirtyRun()` scans from `startRow` to 319, then wraps to 0. It
  returns the first contiguous run of set bits, capped at
  `TFT_MAX_BAND_HEIGHT`. A bit-by-bit scan over 320 rows is cheap; a word
  scan is optional.
- After a run, set `nextDirtyRow_` to `y1`, or 0 if `y1 == TFT_HEIGHT`.

### 3. Replace `setDirtyArea()`

Replace the eight part tests at `TftDisplay.cpp:280-314` with:

```cpp
void TftDisplay::setDirtyArea(uint16_t y, uint16_t height) {
    uint32_t end = (uint32_t)y + height;
    if (y >= TFT_HEIGHT || end <= y) {
        return;
    }
    if (end > TFT_HEIGHT) {
        end = TFT_HEIGHT;
    }
    markRows(y, (uint16_t)end);
}
```

This coalesces overlapping updates automatically: `y=100..117` and
`y=110..127` become one run `100..127`.

### 4. Rewrite `pushToTft()`

Replace the part-rotation loop at `TftDisplay.cpp:660-700` with:

```cpp
bool TftDisplay::pushToTft() {
    if (!tftRefreshing_ || pushToTftInProgress_ || !anyDirty()) {
        return false;
    }
    if (!PFM_IS_DMA2D_READY()) {
        return false;
    }

    uint16_t y0, y1;
    if (!findNextDirtyRun(nextDirtyRow_, y0, y1)) {
        return false;
    }

    ILI9341_Select();
    if (ILI9341_SetAddressWindow(y0, y1 - 1) != HAL_OK) {
        ILI9341_Unselect();
        return false;
    }

    PFM_SET_PIN(ILI9341_DC_GPIO_Port, ILI9341_DC_Pin);
    __DSB();

    uint32_t offset = (uint32_t)y0 * TFT_WIDTH * 2;
    uint32_t size = (uint32_t)(y1 - y0) * TFT_WIDTH * 2;

    pushingY0_ = y0;
    pushingY1_ = y1;
    pushToTftInProgress_ = true;
    clearRows(y0, y1);

    if (HAL_SPI_Transmit_DMA(&ILI9341_SPI_PORT,
                             (uint8_t*)tftMemory + offset,
                             (uint16_t)size) != HAL_OK) {
        markRows(y0, y1);
        pushToTftInProgress_ = false;
        ILI9341_Unselect();
        return false;
    }

    nextDirtyRow_ = (y1 >= TFT_HEIGHT) ? 0 : y1;
    return true;
}
```

Key points:

- `pushToTftInProgress_` is checked first, so a second transfer is not
  attempted while SPI DMA is active.
- `pushToTft()` returns `false` when it cannot start, so `processActions()`
  simply retries on the next main-loop iteration. There is no 20 ms
  `tftPushMillis_` gate anymore.
- The 128-row cap satisfies the HAL 16-bit DMA size limit.
- Clearing at start keeps the current behaviour: a draw that arrives during
  the transfer re-sets the bits and is flushed again later.
- The in-flight range and flag are set before `HAL_SPI_Transmit_DMA()`, so a
  fast completion/error callback sees the correct range. If the DMA start
  fails, the range is restored and the flag is cleared.

### 5. Completion and error

`pushToTftFinished()` remains simple because the bits were cleared at start:

```cpp
void TftDisplay::pushToTftFinished() {
    ILI9341_Unselect();
    pushToTftInProgress_ = false;
}
```

`pushToTftError()` restores the in-flight range:

```cpp
void TftDisplay::pushToTftError() {
    ILI9341_Unselect();
    markRows(pushingY0_, pushingY1_);
    pushToTftInProgress_ = false;
}
```

Implemented: `markRows()` saves/restores `PRIMASK` and runs with interrupts
disabled, so the SPI-error path cannot race a `setDirtyArea()` update.
`pushToTft()` sets `pushingY0_`, `pushingY1_` and `pushToTftInProgress_`
before starting the SPI DMA, so a fast completion or error callback sees the
correct in-flight range.

### 6. Full-screen fill

At `TftDisplay.cpp:401-420`, replace the `areaY_`/`areaHeight_` chunk loop
with one full-screen DMA2D fill:

```cpp
MODIFY_REG(hdma2d.Instance->CR, DMA2D_CR_MODE, DMA2D_R2M);
WRITE_REG(hdma2d.Instance->OCOLR, tftPalette565[currentAction_.param5]);
MODIFY_REG(hdma2d.Instance->OOR, DMA2D_OOR_LO, 0);
MODIFY_REG(hdma2d.Instance->NLR,
           (DMA2D_NLR_NL | DMA2D_NLR_PL),
           (TFT_HEIGHT | (TFT_WIDTH << DMA2D_POSITION_NLR_PL)));
WRITE_REG(hdma2d.Instance->OMAR, (uint32_t)tftMemory);
PFM_START_DMA2D();
markAllDirty();
currentAction_.actionType = 0;
```

Remove `newAction.param3 = TFT_NUMBER_OF_PARTS - 1;` from `clear()` at
`TftDisplay.cpp:757-760`. DMA2D is not limited by the SPI 16-bit size, so a
single 240x320 fill is fine.

### 7. Other call sites

- The oscillo call sites now use `setDirtyArea(TFT_OSCILLO_Y, 110)` (old
  parts 4-6 = rows 160..269).
- `TFT_RESTART_REFRESH` sets `nextDirtyRow_ = 0;`.
- Constructor: initializes `pushingY0_ = pushingY1_ = 0`,
  `nextDirtyRow_ = 0`, and calls `markAllDirty()`.
- `TftDisplay::reset()` does not call `markAllDirty()`. It clears the action
  queue and re-inits the panel; the main loop then regenerates the screen
  (`fmDisplay3.setRefreshStatus(21)`). This avoids repainting stale content
  before the new screen actions arrive.

### 8. Build and verification

Build per `AGENTS.md`:

```sh
cmake --build build -j"$(nproc)"
```

Check the memory report. The bitmap adds about 40 bytes and removes the two
8-entry arrays, so the change should be neutral or slightly smaller.

Hardware checks:

1. Single character at `y=100`: the `0x2B` page window should be `100..117`
   and the transfer should be 18 rows (8,640 bytes), not 40 rows.
2. Draw at `y=100`, then `y=200` before the flush: two separate runs.
3. Overlapping `y=100..117` and `y=110..127`: one merged run `100..127`.
4. Full-screen clear: runs cover `0..319`, split at 128 rows (three
   transfers).
5. Oscilloscope/algorithm pages: rows `160..269` are dirty.
6. Top and bottom edges: `y=0..39` and `y=270..319`.
7. If possible, trigger an SPI error and verify `pushToTftError()` restores
   the range.

Measure before/after:

- bytes per single-character update;
- time from draw to first flush;
- full-screen clear time;
- number of SPI transfers per screen update.

### 9. Out of scope / risks

- The row bitmap was implemented together with the scheduler refactor below,
  so the 20 ms pacing and the one-action-per-millisecond cap are gone. The
  row bitmap reduces bytes per update; the scheduler removes the latency
  between updates.
- Tearing can still occur if an action writes to the in-flight rows during
  SPI DMA. The in-flight/redirty mask or a double/part buffer is a later
  step.
- Do not raise the SPI1 clock. 32 MHz is already above the panel's nominal
  write rating; the limit here is scheduling, not SCK.
- The 128-row cap is required by the HAL SPI DMA `Size` type. Do not raise it
  above 136 rows (`136 * 240 * 2 = 65,280`, just under 65,535).

## Implementation plan: scheduler refactor (points 1 and 2)

Status: implemented. `cmake --build build -j"$(nproc)"` passes for both the
firmware and the bootloader. The bootloader keeps the SysTick-driven path
(`ticTimer` + `processActions`) because it has no main loop.

### Goal

Remove the two remaining latency sources in the stock display path:

1. `TftDisplay::tic()` was called from SysTick at 1 kHz and only attempted
   `pushToTft()` every 20 ms (`TftDisplay.cpp:374`). A modification could
   wait up to 20 ms before its band started.
2. `tic()` processed at most one TFT action per SysTick. Text-heavy screens
   composed at roughly one action per millisecond.

### Target split

SysTick (`preenfm3Tic()`, `preenfm3.cpp:280`):

- `tft.ticTimer(...)` only:
  - `ILI9341_ReadPowerMode` check every 500 ms and `tftMustBeReset_`
    handling;
  - `TFT_WAITCYCLE` countdown, once per millisecond;
  - no action switch, no `pushToTft()`, no 20 ms check.

Main loop (`preenfm3Loop()`, `preenfm3.cpp:159`):

- generate UI actions with `refreshAllScreenByStep()` as today;
- call `tft.processActions(TFT_MAX_ACTIONS_PER_LOOP)`.

SPI Tx complete ISR (`HAL_SPI_TxCpltCallback()`, `preenfm3.cpp:362`):

- call `tft.pushToTftFinished()` only;
- do not start a transfer and do not run blocking address-window writes in
  the ISR.

### `processActions()`

```cpp
void TftDisplay::processActions(uint8_t maxSteps) {
    for (uint8_t n = 0; n < maxSteps; n++) {
        if (!PFM_IS_DMA2D_READY()) {
            break;
        }
        if (currentAction_.actionType == 0) {
            if (tftActions_.getCount() == 0) {
                break;
            }
            uint32_t primask = __get_PRIMASK();
            __disable_irq();
            currentAction_ = tftActions_.remove();
            currentActionStep_ = 0;
            __set_PRIMASK(primask);
        }
        if (currentAction_.actionType == TFT_WAITCYCLE) {
            break; // handled by ticTimer()
        }
        processActionStep(); // existing switch + additionalActions()
    }

    // Start the next dirty band as soon as the bus is free.
    if (!pushToTftInProgress_ && anyDirty()) {
        pushToTft();
    }
}
```

- `processActionStep()` is the existing switch body from `tic()` (char,
  small char, fill area, oscillo, algo, etc.), without the flush/pacing
  preamble and without the `TFT_WAITCYCLE` case.
- `additionalActions()` remains after the switch.
- `TFT_MAX_ACTIONS_PER_LOOP` is 8. The `PFM_IS_DMA2D_READY()` check stops the
  loop as soon as DMA2D is busy, so this is a CPU budget for non-DMA2D
  steps, not a fixed delay.
- No separate `tftFlushPending_` flag is needed. The main loop polls
  `pushToTftInProgress_` and `anyDirty()` each iteration. When the SPI
  transfer completes, `pushToTftFinished()` clears the in-progress flag and
  the next main-loop iteration starts the next band.

### `ticTimer()`

```cpp
void TftDisplay::ticTimer(bool checkDisplayPower) {
    uint32_t currentMillis = HAL_GetTick();

    if (checkDisplayPower && (currentMillis - tftGetStatusMillis_) > 500) {
        // existing ILI9341_ReadPowerMode / tftMustBeReset_ block
        ...
        return;
    }

    if (currentAction_.actionType == TFT_WAITCYCLE) {
        currentAction_.param2--;
        if (currentAction_.param2 == 0) {
            currentAction_.actionType = 0;
        }
    }
}
```

- `TFT_WAITCYCLE` stays in the 1 kHz path so its countdown keeps its current
  meaning. `processActions()` stops when the current action is a wait.
- Remove the `(currentMillis - tftPushMillis_) > 20` check and the
  `pushToTft()` call from this function. `tftPushMillis_` can be removed if
  it is no longer used for diagnostics.
- The display-power check only sets `tftMustBeReset_`; it does not clear
  actions and does not flush. The main loop's `tft.reset()` clears actions.

### Main-loop integration

In `preenfm3Loop()`, the call is placed after the oscilloscope refresh and
the TFT auto-reinit block, so a detected TFT reset clears the queue before
new work is processed:

```cpp
while (fmDisplay3.needRefresh() && tft.getNumberOfPendingActions() < 100) {
    fmDisplay3.refreshAllScreenByStep();
}

/* oscilloscope refresh */
/* TFT auto-reinit / tft.reset() */

tft.processActions(TFT_MAX_ACTIONS_PER_LOOP);
```

`TFT_MAX_ACTIONS_PER_LOOP` is 8 in the current implementation.
`processActions()` is called every main-loop iteration, including when
`needRefresh()` is false, so the queue and dirty rows drain.

### Completion and error

- `pushToTftFinished()`: unselect and clear `pushToTftInProgress_`. The next
  main-loop `processActions()` call starts the next dirty band.
- `pushToTftError()`: unselect, restore `pushingY0_..pushingY1_` bits, and
  clear `pushToTftInProgress_`. The next `processActions()` retries.
- `pushToTft()` already sets `pushingY0_`/`pushingY1_` and
  `pushToTftInProgress_` before `HAL_SPI_Transmit_DMA()`, so a fast
  completion or error callback sees the correct range.

### `TFT_WAITCYCLE` and other timing-sensitive actions

`TFT_WAITCYCLE` is the only action that depends on the 1 kHz cadence. Keep it
in `ticTimer()` as above. `TFT_RESTART_REFRESH`, `TFT_PAUSE_REFRESH`,
`TFT_DRAW_FILL_TFT` and the multi-step DMA2D actions can stay in
`processActions()`.

### Concurrency

- `tftActions_` is now produced and consumed in the main loop; `insert()`,
  `remove()`, and `clearActions()` are all main-loop-only. No cross-context
  critical section is needed.
- `markRows()` already saves/restores `PRIMASK`; `setDirtyArea()` from
  `processActions()` cannot be torn by `pushToTftError()` from the SPI ISR.
- `clearRows()` and `pushToTft()` are main-loop-only. `pushToTftInProgress_`
  is false before the DMA start, so no SPI error callback can race the clear.
- The SPI ISR only calls `pushToTftFinished()`/`pushToTftError()`; it never
  starts a transfer or runs the blocking address-window writes.

### Verification

Build:

```sh
cmake --build build -j"$(nproc)"
```

Hardware checks:

1. Single character at `y=100`: measure time from draw to first SPI CS low.
   Expect well under 1 ms, not up to 20 ms.
2. Type a multi-character string: it should compose in a few main-loop
   iterations, not one character per millisecond.
3. Full-screen clear: the 128-row bands should start back-to-back, with no
   20 ms wait between them.
4. Oscilloscope/algo and overlapping bands still refresh.
5. `TFT_WAITCYCLE` still waits the same number of milliseconds; check the
   screens that use it.
6. Check CPU usage and audio/MIDI stability. `processActions()` runs in
   thread mode; audio DMA and USART1 interrupts can preempt it.

### Out of scope / risks

- Double/part buffering to eliminate tearing remains a separate change.
- If the main loop is blocked for a long time (SD file load, etc.), the
  display stalls until it resumes. There is no ISR-side fallback in this
  plan; adding one would reintroduce a cross-context flag.
- Do not raise the SPI clock.

## Caveats

- The binary is stripped; function names are descriptive, not symbolic.
- The SPI1 prescaler and the exact DWT delay calibration were not recovered
  from the image. The 32 MHz figure is inherited from the stock hardware
  description.
- The framebuffer's exact RAM section/address was not extracted. The driver
  only requires it to be a flat 240 x 320 `u16` array.
- The backlight path was not re-verified in this analysis.
- Refresh-rate numbers are transfer-time estimates, not measured frame
  times. Real performance depends on the dirty area and on how much time the
  Rust drawing code spends per frame.
