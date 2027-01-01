# Memory map

Where the firmware puts its data, how each region behaves, and the rules for
placing new buffers. The MPU/cache correctness details (barriers, DMA
coherency) are in [improvements.md](improvements.md); this page is about
placement and budget.

The MCU is an STM32H753 (Cortex-M7, 480 MHz) with 1 MB of regular SRAM split
across the D1/D2/D3 domains, plus 128 KB DTCM and 64 KB ITCM. The firmware is
linked at `0x08020000`, after the 128 KB bootloader, and the linker script is
[firmware/preenfm3_2MB.ld](../firmware/preenfm3_2MB.ld).

All numbers below are from a single non-LTO build of firmware 1.99. Treat them as
a snapshot; the build prints the current values, and the budget check fails
above 95 % in any RAM region.

## Table of Contents

- [Region overview](#region-overview)
- [How placement is declared](#how-placement-is-declared)
- [Placement rules](#placement-rules)
- [Startup and binary caveats](#startup-and-binary-caveats)
- [Current contents](#current-contents)
- [Engine buffers](#engine-buffers)
- [Compile-time and build-time checks](#compile-time-and-build-time-checks)
- [Remaining tight spots](#remaining-tight-spots)
- [Checking usage](#checking-usage)

---

## Region overview

| Region | Origin | Size | MPU / cache | Startup init | Intended use | Used | % |
|---|---|---|---|---|---|---|---|
| ITCMRAM | `0x00000004` | 63 KB | none configured; never cached | none (zeroed) | hot FM tables, user waveforms, time-critical code | 51,464 B | 79.77 |
| DTCMRAM | `0x20000000` | 128 KB | none configured; never cached | `.data` copied, `.bss` zeroed | hot per-sample state, waveform tables, user buffers, stack | 103,584 B | 79.03 |
| RAM_D1 | `0x24000000` | 512 KB | MPU R1, write-through | none (zeroed) | display buffers, engine state, FX delay lines | 471,732 B | 89.98 |
| RAM_D2 | `0x30000000` | 128 KB | MPU R2, write-through | none (zeroed) | SAI audio buffers, the original engine of the Mixer (144 B), then the JT-8000 delay pool **or** the PreenSamp sample buffers | 67,072 B | 51.17 |
| RAM_D2B | `0x30020000` | 128 KB | MPU R3, write-through | none (zeroed) | CPU-only audio: global FX/reverb buffers | 126,964 B | 96.87 |
| RAM_D2C | `0x30040000` | 32 KB | MPU R5, non-cacheable, shareable | none (zeroed) | SD/SPI2 DMA and FatFs buffers | 26,800 B | 81.79 |
| RAM_D3 | `0x38000000` | 64 KB | MPU R4, write-back | none (zeroed) | cold data: sequencer, preset mirrors, FX input buffers | 45,928 B | 70.08 |
| FLASH | `0x08020000` | 1920 KB | — | — | code, `.rodata`, `.data` load image | 1,238,758 B | 63.01 |

Total SRAM used is 893,544 B (about 82.6 % of the 1,056 KB available). DTCM is
at 79.03 %, RAM_D2B is at 96.87 % and RAM_D1 is at 89.98 %.

This snapshot enables **PFM3, PreenSamp, DX7, 9W9, TB303, FMINI and BYOS** —
every engine except JT8000. The engine list changes both RAM_D1 and RAM_D2
substantially; see [Engine buffers](#engine-buffers) for the per-engine sizes
and the configurations that do not fit.

DTCM and ITCM are not described by the MPU: the Cortex-M7 TCMs are accessed
directly and are never cached. That is why hot tables in ITCM gave a large
speed-up compared to the same tables in non-cacheable `.ram_d2c`.

## How placement is declared

By default, every global with an initialiser lands in `.data` and every
zero-initialised global in `.bss`; both are placed in **DTCMRAM**.

Explicit placement uses a section attribute whose name matches an output
section in the linker script:

| Section | Region | Declared as |
|---|---|---|
| `.ram_d1` | RAM_D1 | `RAM_D1_SECTION` (`preen_lib/include/TftDisplay.h`, `firmware/src/app/preenfm3.cpp`) |
| `.ram_d2` | RAM_D2 | `RAM_D2_SECTION` |
| `.ram_d2b` | RAM_D2B | raw `__attribute__((section(".ram_d2b")))` / `RAM_D2B_SECTION` |
| `.ram_d2c` | RAM_D2C | raw `__attribute__((section(".ram_d2c")))` / `RAM_D2C_SECTION` |
| `.ram_d3` | RAM_D3 | `RAM_D3_SECTION` |
| `.instruction_ram` | ITCMRAM | raw `__attribute__((section(".instruction_ram")))` |

The macro definitions are duplicated between `TftDisplay.h` and
`preenfm3.cpp`; keep them in sync.

## Placement rules

1. **DTCM** — data read or written every sample by the CPU, plus the stack.
   Also the home of the six waveform tables and the small user data buffers
   (scales, envelope curves) because both TCMs are zero-wait. Never put
   mutable user data here if ITCM has room.
2. **ITCM** — instruction fetch, the fixed FM lookup tables (`sintab`,
   `exp2tab`, `lut`, the envelope increment table) and the mutable user
   waveform buffers. It is the fastest memory for both code and data.
3. **RAM_D1** — large buffers that are written by the CPU or consumed by the
   display path (`tft` object and its framebuffers), FX delay lines (the FX2
   delay and the global FX delays), and engine state arrays that are too big
   for DTCM.
4. **RAM_D2** — audio data close to the SAI DMA: the three DAC waveform
   buffers, then the JT-8000 engine's delay pool (56.2 KB) and the PreenSamp sample
   buffers (68 KB). Write-through cacheable, so CPU writes reach memory
   without an explicit clean. It also holds the 144 bytes of
   [originalEngine_](../firmware/src/app/synth/Timbre.cpp#L36), the settings
   that come back with the original engine of an instrument.
5. **RAM_D2B** — CPU-only audio buffers for the global FX/reverb (delay,
   predelay, diffusers). Write-through cacheable. The only DMA here is the SD card, for
   the 1.6 KB of buffers of PreenWave with `PREENWAVE_LITE` (small and prod firmwares),
   which invalidates the cache after a read.
6. **RAM_D2C** — the SPI2/SD DMA and FatFs buffers. Non-cacheable, so no cache
   maintenance is needed (the safety property from the MPU work). Do not put
   per-sample lookup tables here.
7. **RAM_D3** — cold bulk data that no DMA touches: sequencer steps/actions
   and the editor/storage PFM3 preset mirrors. Write-back caching is fine.
8. **FLASH** — code and constants. Read-only data lives in `.rodata`; the six
   waveform tables also have a `const` copy there as the boot-time load image
   for the DTCM buffers.

## Startup and binary caveats

`startup_stm32h753vitx.s` copies `.data` from its flash load address
(`_sidata`) and zeroes `.bss`, both in DTCMRAM. The custom sections
(`.ram_d1`, `.ram_d2`, `.ram_d2b`, `.ram_d2c`, `.ram_d3`,
`.instruction_ram`) are marked `(NOLOAD)` in the linker script, and the build
also removes them from the flash image (`-R` flags in
`firmware/CMakeLists.txt`). They have **no initialisation path**.

To make their contents deterministic, `ZeroCustomRam()` in
`firmware/src/app/main.c` clears every custom section from the startup code,
after `SystemInit()` and before `__libc_init_array()`. Objects with
constructors are therefore safe: the memory is zero before the constructor
runs. Because the custom sections are cleared, the waveform tables are copied
from their flash load image by `initWaveTables()` at the start of
`Synth::init()`.

Two rules follow:

- A static initialiser on an object placed in a custom section is **silently
  ignored**. Zero-initialise at declaration and fill the data from code at
  runtime (as `msfaInit()` does for the ITCM tables).
- Flash the generated `p3_1_04.bin`, not the ELF: only the binary is known
  to contain exactly the flash load image.

## Current contents

Largest symbols per region, from
`arm-none-eabi-nm --print-size --size-sort` on the firmware ELF.

**DTCM** — 118,944 B

| Bytes | Symbol |
|---|---|
| 18,900 | `synth` (contains `Timbre timbres_[6]` and 20 `Voice`) |
| 8,196 | `sinTable` |
| 6,408 | `SynthEngineFactory::pfm3Engines_` (6 × PFM3 engine) |
| 3,840 ×4 | `sawTable`, `squareTable`, `sinPosTable`, `sinOrZeroTable` (512 + 256 + 128 + 64 floats) |
| 3,072 | `scalaFrequency` (6 × 128 floats) |
| 2,048 | `sinSquareTable` (512 floats) |
| 1,728 | `ep_in_sw_buf` (USB) |
| 1,664 | `sequencer` |
| 1,608 | `synthState` |
| 1,032 | `__malloc_av_` |
| 1,028 | `panTable` |
| 768 | `algoOpInformation` |

**ITCM** — 51,464 B

| Bytes | Symbol |
|---|---|
| 24,576 | `userWaveform` (6 × 1024 floats: 1016 for the seven levels) |
| 8,192 ×2 | `exp2tab`, `sintab` |
| 6,404 | `Pfm3Env::incTab` |
| 4,100 | MSFA `lut` |

**RAM_D1** — 471,732 B (build: PFM3, PreenSamp, DX7, 9W9, TB303, FMINI, BYOS)

| Bytes | Symbol |
|---|---|
| 153,600 | `tftMemory` |
| 49,152 | `Timbre::delayBuffer` (FX2, 6 × 2048 floats) |
| 45,192 | `drum909Kits_` (9W9, 15,968 since there are two kits, see [Engine buffers](#engine-buffers)) |
| 28,676 | `FxBus::delay1Buffer` |
| 29,440 | `voiceMemory_` (20 voices × 1,472, shared by the engines; replaces one array per engine) |
| 23,956 | `FxBus::delay2Buffer` |
| 16,616 | `tft` (`FirmwareTftDisplay`) |
| 14,336 | `tftForeground` (28,512 at the time of the total above, which also had 28,000 for `tftBackground`, removed since) |
| 8,192 | `Pfm3Lfo::invTab` |
| 6,144 | `midiNoteScale` |
| 5,472 | `Preenfm3Engine::pfm3Params_` |
| 1,052 | `pfm3PresetTmp` |

**RAM_D2** — 67,072 B, or 126,128 B in a JT-8000 build

| Bytes | Symbol |
|---|---|
| 32,768 | `sampStream` (PreenSamp: 4 voices × 2 halves) |
| 24,576 | `sampPreloads` (PreenSamp: one window per timbre) |
| 8,192 | `recInputRing` (PreenSamp recorder tap) |
| 512 ×3 | `waveform1` … `waveform3` |

The JT-8000 adds `jpDelayPool` (57,508 B, 1200 ms at half the sample rate). A build
with both engines has 572 B left in RAM_D2.

**RAM_D2B** — 126,964 B

| Bytes | Symbol |
|---|---|
| 27,156 | `FxBus::delay3Buffer` |
| 20,368 | `FxBus::delay4Buffer` |
| 18,432 | `capRing` |
| 17,104 | `FxBus::diffuserBuffer4` |
| 16,000 | `FxBus::predelayBuffer` |
| 11,592 | `FxBus::diffuserBuffer2` |
| 6,144 | `pbRing` |
| 5,844 | `FxBus::diffuserBuffer3` |
| 4,324 | `FxBus::diffuserBuffer1` |

With `PREENWAVE_LITE`, the SD card buffers of PreenWave (`readBuffer`, `wavFile`, `wavDir`,
`wavInfo`) add 1,656 B.

**RAM_D2C** — 26,800 B

| Bytes | Symbol |
|---|---|
| 8,192 | `storageBuffer` (loads and saves; also the FFT of PreenWave when it loads a WAV table) |
| 3,840 | `dx7BankAlloc` |
| 1,920 ×4 | `preenFMBankAlloc`, `preenFMMixerAlloc`, `preenFMSequenceAlloc`, `scalaScaleFileAlloc` |
| 1,024 | `lineBuffer` |
| 560 | `USERFatFS` |
| 512 ×2 | `fileXferBuf`, `dummySector` |
| 128 | `dx7PackedPatch` |

**RAM_D3** — 45,928 B

| Bytes | Symbol |
|---|---|
| 32,768 | `stepNotes` |
| 6,312 | `pfm3Presets_` (6 × `Pfm3Preset` editor mirrors) |
| 2,440 | `FxBus::inputBuffer3` |
| 1,780 | `FxBus::inputBuffer4` |
| 1,032 | `backupTimbre_` (ScreenMenu snapshot) |
| 908 | `FxBus::inputBuffer1` |
| 688 | `FxBus::inputBuffer2` |

**FLASH** — the six waveform tables also have a `const` copy in `.rodata`
(18,436 B) as the load image for the DTCM buffers, together with the preset
defaults and the code. Only the first level of each shape is in flash:
`buildWaveLevels()` computes the others at boot. `exp2_harm` (4,096 B) is read
from flash.

## Engine buffers

Each engine brings its own large buffers ([firmware/src/app/engine/](../firmware/src/app/engine/)).
They are declared in the engine's own sources and placed with an explicit
section attribute, so enabling an engine in
[`EngineList.def`](../firmware/src/app/engine/EngineList.def) adds its whole
footprint to the build: these sizes are per engine and only exist when that
engine is listed. One row per engine and region, so `Bytes` is that engine's
subtotal for that region. Sizes are from the snapshot above, plus a PFM3 +
JT8000 build for the JT8000 rows.

| Engine | Biggest buffers | Bytes | Region |
|---|---|---|---|
| PFM3 | `Pfm3Lfo::invTab`, `pfm3Params_` | 13,664 | RAM_D1 |
| PFM3 | six waveform tables (`sinTable`, `sawTable`, `squareTable`, `sinPosTable`, `sinOrZeroTable`, `sinSquareTable`) | 25,604 | DTCM |
| PFM3 | `userWaveform` (6 × 1024 floats), `Pfm3Env::incTab` | 30,980 | ITCM |
| DX7 | `sintab`, `exp2tab`, `lut` (MSFA fixed tables) | 20,484 | ITCM |
| DRUM909 | `drum909Kits_` (two kits, 909 and 808 models) | 15,968 | RAM_D1 |
| TB303 | `tb303Synths_` (two synths), `tb303Engines` (six instances) | 3,824 | RAM_D1 |
| FMINI | `tracks` (one per timbre) | 10,368 | RAM_D1 |
| PREENSAMP | `sampStream` (4 voices × 2 halves), `sampPreloads` (one window per timbre), `recInputRing` (USB tap) | 65,536 | RAM_D2 |
| JT8000 | `jpDelayPool` (1200 ms delay line, half rate) | 57,508 | RAM_D2 |
| JT8000 | `jpCore` (`SynthCore` + `ParameterStore` + comb/FX pools) | 58,672 | RAM_D1 |

PFM3, DX7, BYOS and PreenWave keep the state of their voices in the same memory,
`voiceMemory_` in [VoiceMemory.cpp](../firmware/src/app/engine/common/VoiceMemory.cpp):
a voice plays for one engine at a time. There is one slot per voice, as big as the
largest state of the engines in the build:

| Engine | State of a voice | Slot when it is the largest | 20 slots |
|---|---|---|---|
| PFM3 | 1,448 | 1,472 | 29,440 |
| DX7 | 1,016 | 1,024 | 20,480 |
| PreenWave | 536 | 544 | 10,880 |
| BYOS | 24 | 32 | 640 |

With one array per engine, the full firmware needed 20,304 B more. The totals of the
snapshot above are from before.

The 909 and the TB303 are limited to two timbres (`maxInstances`) and only have
memory for two. A timbre takes its place when it selects the engine, and keeps it
until another one needs it: `EnginePlaces::take()` in
[EnginePlaces.h](../firmware/src/app/engine/common/EnginePlaces.h). This saved
38,192 B of RAM_D1. The totals of the snapshot above are from before.

PFM3 and DX7 are the only engines that place data in ITCM (PFM3's user
waveforms and envelope table, MSFA's fixed FM tables). PFM3's waveform tables
stay in DTCM because they are read every sample. The largest engine buffers are
JT8000's `jpCore` (58,672 B) and the shared `voiceMemory_` (29,440 B) in RAM_D1, and
JT8000's delay pool (124,592 B) in RAM_D2.

The six per-timbre engine instances are small (120 B for DX7 up to 7,008 B for
DRUM909) and live in DTCM, except TB303, whose array is in RAM_D1 and
is therefore listed above. The 20 shared `Voice` objects, `Timbre::delayBuffer`
(the FX2 delay, 49,152 B) and the `FxBus` buffers belong to the firmware, not to
an engine: they are present whatever the engine list.

### Not all engines fit at once

Two independent limits, both hit by the current engine set:

- **RAM_D2 is shared.** JT8000 (56.2 KB of delay line) and PreenSamp (68 KB of
  sample buffers) both need it. With both in the build, 572 B are left.
- **RAM_D1 overflows without PreenSamp.** With PFM3, DX7, 9W9, TB303, FMINI,
  BYOS and JT8000 the section needed 529,924 B in a 524,288 B region — 5,636 B
  over, so the link failed. It was measured with six 909 kits and six 303 synths,
  not again since there are two.

Measured configurations:

| Engines enabled | RAM_D1 | RAM_D2 | Result |
|---|---|---|---|
| PFM3 + JT8000 | 439,012 B (83.7 %) | 126,128 B (96.2 %) | fits, RAM_D2 is the tight one |
| PFM3, PreenSamp, DX7, 9W9, TB303, FMINI, BYOS | 471,252 B (89.9 %) | 67,072 B (51.2 %) | fits, the snapshot above |
| every engine | ≥ 529,924 B | — | does not fit: both limits above |

The prod firmware (PFM3, PreenSamp, DX7, 909, TB303, JT8000, BYOS and PreenWave with
`PREENWAVE_LITE`), measured on 2026-12-31:

| Region | Used | Left |
|---|---|---|
| FLASH | 1,863,422 B | 100 KB |
| RAM_D1 | 479,068 B | 44 KB |
| DTCM | 121,320 B | 9 KB |
| RAM_D2 | 130,660 B | 412 B |
| RAM_D2B | 128,620 B | 2 KB |

A build that wants all of them needs one of the two big buffers reduced: the
JT delay from 650 ms to 325 ms frees 62 KB, or PreenSamp's stream halves
(2,048 frames each) can be shortened, at the cost of more SD refills.

## Compile-time and build-time checks

`firmware/src/app/synth/StaticAsserts.cpp` fails the build if the on-flash
format or the DTCM budget changes silently:

- `sizeof(ArpAdvancedParams) == 40`
- `sizeof(Pfm3Preset) == 1052`
- `sizeof(FlashSynthParams) == 976`
- the two envelope-curve flash blocks are 16 and 8 bytes
- `arpAdvanced` offsets inside `Pfm3Preset` / `FlashSynthParams` (1008, 936)
- `presetName`, `envCurves1To4` and `envCurves5To6` offsets inside
  `FlashSynthParams` (720, 896, 912)
- `MAX_NUMBER_OF_VOICES <= 127`
- `sizeof(Timbre) <= 4096` and `sizeof(SynthState) <= 2048`, so a large array
  cannot be re-inlined into a DTCM-resident object

`cmake/check_firmware_memory.cmake` runs as a post-build step and fails the
build when a RAM region is above 95 %. It prints the used size of every
region, so the current budget is visible in every build.

## Remaining tight spots

- **DTCM (79.03 %)** holds the six waveform tables and the hot per-sample
  state; ITCM has ~12 KB free for hot code and small tables.
- **The PFM3 voices live in RAM_D1**, in the shared `voiceMemory_` (29,440 B for
  20 voices). Only `OscState::index`/`frequency` are touched per sample; the lines
  stay cache-resident. Moving it there cost 31.5 % → 31.7 % CPU at 10 voices
  (no FX) and freed 22.6 KB of DTCM at 16 voices.
- **RAM_D2B is at 96 %**, the tightest region: the global reverb's buffers.
  RAM_D2 is at 96 % in a JT-8000 build (its delay pool) but only 51 % with
  PreenSamp, whose sample buffers moved there from RAM_D1. **RAM_D1 is at
  89 %** and has about 51 KB free. A new large buffer must either fit in
  RAM_D3/DTCM/RAM_D1 or replace an existing one. The post-build check turns a
  silent overflow into a build failure.
- **`userWaveform` is in ITCM** (24.6 KB). If ITCM is ever needed for code,
  that buffer is the first candidate to move to RAM_D1; user-waveform playback
  would then go through the cache.
- **RAM_D2C is no longer empty**: it holds the non-cacheable SD/SPI2/FatFS DMA
  buffers (26,800 B, 81.79 %). **RAM_D2B** holds the global reverb's CPU-only
  buffers and is write-through cacheable; the FX2 delay lives in RAM_D1.
- **RAM_D2 is shared** by JT8000 and PreenSamp, and almost full with both. All the engines together still do not fit, because
  of RAM_D1.
- **`nullNames`** in `ScreenMixer.cpp` is a zero-length array used as an
  empty name table. It consumes no RAM despite the symbol size reported by
  `nm`.

## Checking usage

```sh
arm-none-eabi-size -A build/firmware/preenfm3_firmware.elf
arm-none-eabi-nm --print-size --size-sort --radix=d build/firmware/preenfm3_firmware.elf
```

The first command gives the per-section sizes (sum them per region to
reproduce the `Used` column above); the second lists symbols by size, which
can be bucketed by address range to find what fills each region. `cmake
--build build` also runs the budget check and prints the per-region summary.

## See also

- [improvements.md](improvements.md) — MPU regions, cache coherency, hardware
  performance items.
- [pfm3_external_ram.md](pfm3_external_ram.md) — moving to LQFP144 with an
  external SDRAM on the FMC for longer FX2 delays.
- [compilation.md](compilation.md) — build flags, LTO and the toolchain.
- [hardware.md](hardware.md) — MCU, audio and display wiring.
- [what_pfm3preset_is.md](what_pfm3preset_is.md) — how the flat PFM3 preset
  mirror relates to the live engine parameters.