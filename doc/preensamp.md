# PreenSamp engine — design and implementation plan

The **PreenSamp** engine (`PreenSampEngine`) is a sample-playback engine: it reads WAV
files from `0:/samples/` on the SD card, pitches them across the keyboard and
renders at `PREENFM_FREQUENCY` (47916 Hz). It is registered beside PFM3, DX7,
BYOS and 909 through [EngineList.def](../firmware/src/app/engine/EngineList.def)
and follows the engine contract in
[add_new_engine.md](add_new_engine.md).

Scope decided with the project owner:

- **One sample per timbre, pitched, up to 4 voices.** Each voice has its own
  phase and stream window; the sample data is shared.
- **One timbre only.** The engine may be active on a single timbre at a time;
  the mixer/editor rejects or replaces a second selection.
- **One shared streaming buffer.** Short samples are preloaded fully in RAM;
  only one long sample streams from SD at a time.
- **Arbitrary WAV input**, resampled on the fly (8/16/24-bit PCM, mono/stereo,
  any rate).
- **Hybrid RAM model**: load short samples whole, stream long ones.

Arp, Fx1 and Fx2 are engine-neutral and shared with every other engine; see
[common_params.md](common_params.md) for where that data lives.

## Streaming buffer — engine-level double buffer

Long samples stream through a **double buffer owned by the engine**: two halves
of `2k` or `4k` 16-bit mono frames (start with `2×4k` = 8 KiB per half, 16 KiB
total; Phase 0 confirms the size). The audio path only ever reads RAM:

- The audio ISR reads the active half.
- When the read pointer crosses into the second half, the engine swaps halves and
  raises a "refill wanted" flag.
- The main loop refills the now-inactive half from SD, one chunk per iteration.

The active half must hold well over the worst SD stall (tens of ms): at 47916 Hz
a `2k` half is ≈43 ms, a `4k` half ≈86 ms. Phase 0 measures the real stall to
pick between them.

Two hard constraints:

- **`noteOn()` runs in the audio ISR.** MIDI is decoded inside the SAI callback
  and reaches `Timbre::noteOn()` from `MidiDecoder::newByte()`
  ([MidiDecoder.cpp:303](../firmware/src/app/midi/MidiDecoder.cpp#L303)).
  `noteOn()` must never touch the SD card. The "first half always loaded" idea
  therefore means a **preload cache filled when the sample is selected**, not at
  note-on.
- **FatFs is single-threaded** (`FF_FS_REENTRANT 0`,
  [ffconf.h:276](../third_party/fatfs/ffconf.h#L276)). All file access, streaming
  included, stays in the main loop and is serialized with preset/mixer/sequence
  I/O.

## Sample rate

The engine renders at `PREENFM_FREQUENCY` = 47916 Hz
([Common.h:49](../firmware/src/app/synth/Common.h#L49)). A fractional read
pointer performs rate conversion and pitch at once:

```
increment = (fileRate / 47916) * 2^((note - rootNote + fineTune) / 12)
```

Linear interpolation per output sample. A 48 kHz source has ratio 0.99825, so
resampling artifacts are negligible; a 44.1 kHz source is likewise fine. No
offline conversion is required.

## Built-in default sample

The firmware ships one sample so a PreenSamp timbre is never silent before a
file is chosen: **`OOWAHAHA.WAV`**, 16 kHz mono G.711 mu-law, 18 462 frames
(1.15 s), compiled into `.rodata` with a 256-entry decode table (about 19 KB).

- `PreenSampEngine::init()` calls `sampLoadDefault()`, which needs no FatFs and
  therefore runs before the SD card is mounted.
- It is browser **index 0**; SD files shift to 1..N. `sampLoadSample(0)` loads
  it again, so it stays reachable after picking a file.
- `PreenSampSample::readFrames()` decodes the mu-law bytes with
  `preensampDefaultSample_Table` when `fromFlash` is set; the preload window,
  the streaming refills and the waveform overview all go through it, so nothing
  else in the engine knows the sample is not a file. Decoding happens at fill
  time (main loop), never in the audio ISR.
- The Name page is inert for it: `sampLoadedSampleName()` is empty, so a preset
  stores no sample name and reloads to the default.
- A fresh PreenSamp timbre is named **OoWaHaHa**: `Timbre::init()` gives every
  engine its `getStorageDefaultName()` after the PFM3 defaults are copied, and
  PreenSamp returns that string (PFM3 returns `""` and keeps `"Pfm3 Sound"`).
- Regenerate with
  `tools/gen_preensamp_sample.py AUDIO.wav --rate 16000 --name preensampDefaultSample > firmware/src/app/engine/preensamp/PreenSampDefaultSample.h`.
  The script downmixes to mono, low-passes before decimating (no aliasing) and
  emits the mu-law table.

## SD card capability

SPI2 targets 15 MHz ([stm32h7xx_nucleo_bus.h:56](../third_party/adafruit_sd/stm32h7xx_nucleo_bus.h#L56)),
about 1.875 MB/s raw. Early estimates assumed ~600 KB/s sustained; **Phase 0
measured ~1.1–1.7 MB/s** (see below), so the estimates were conservative.
Multi-block reads use CMD18 bursts and FatFs `f_read()` DMAs directly into the
destination for aligned multi-sector reads
([ff.c:3935](../third_party/fatfs/ff.c#L3935)).

Measured sustained throughput (Phase 0, `bench.wav`): **~1.1 MB/s with 4 KB
chunks**, **~1.7 MB/s with 32 KB chunks** (32 KB read ≈ 19 ms). The theoretical
stream counts below use the conservative 1.1 MB/s figure:

| Format | Bytes/s | Streams @ 1.1 MB/s |
|--------|---------|--------------------|
| 16-bit mono 32 k | 62.5 KB/s | ~18 |
| 16-bit mono 47.9 k | ~93.6 KB/s | ~12 |
| 16-bit stereo 47.9 k | ~187 KB/s | ~6 |
| 8-bit µ-law mono 47.9 k | ~46.8 KB/s | ~24 |

So **16-bit mono 32 kHz needs ~62.5 KB/s**, and the card can sustain ~18 such
streams (bandwidth-wise). But the engine is intentionally limited to **one
streaming voice** (one shared stream buffer, single-timbre design) — the
bandwidth headroom is there for safety margin, not for polyphony.

**Latency, not bandwidth, is the limit.** A 32 KB burst takes ~19 ms and
some cards stall longer, so the active half must hold well over the worst stall.

**Wear:** SD endurance is program/erase cycles, i.e. **writes**. Streaming reads
do not wear the card; audio streaming is safe. NAND read-disturb is managed by
the card controller and is not a practical concern here.

## Memory budget

Measured from the current ELF (free space after the current firmware):

| Region | Free |
|--------|------|
| RAM_D2 | ~62 KiB (shared with the JT-8000 delay pool: the two engines cannot be built together) |
| RAM_D1 | ~51 KiB |
| RAM_D2B | ~4 KiB |
| RAM_D2C (non-cacheable) | ~5 KiB |
| DTCM | ~11 KiB (incl. stack) |

Per half at 16-bit mono 47916 Hz: `2k` frames ≈ 4 KiB (≈43 ms), `4k` frames
≈ 8 KiB (≈86 ms). A `2×4k` double buffer is 16 KiB, plus the 8–16 KiB preload
cache. One voice fits comfortably; this is why the engine is limited to one
timbre.

> Final shipped sizes: preload 2048 frames (4 KiB) per timbre + 4 voices × 2×2048
> halves (8 KiB/voice) + the 8 KiB recorder tap = **64 KiB** in `.ram_d2`.

**Format decision:** 16-bit is the default. µ-law halves RAM for the same
duration but is only needed if the benchmark forces very long halves. Buffer
length is set by SD stall, not by format.

## Cache coherency

`SD_read_DMA()` performs no cache maintenance
([sd_diskio.c:144](../third_party/fatfs/sd_diskio.c#L144)) and FatFs writes
directly into the caller buffer. If the stream buffer lives in cacheable
`.ram_d1`/`.ram_d2`/`.ram_d2b`, call `SCB_InvalidateDCache_by_Addr()` on the read
range before the CPU consumes it. `.ram_d2c` is non-cacheable but has only ~5 KiB
free, too small for the stream. The preload cache and stream buffer therefore
use a cacheable section plus explicit invalidation.

The stream, the preloads and the recorder tap are CPU-only, so they live in
`.ram_d2` (write-through, the same attributes as RAM_D1). The SD read chunk stays
in non-cacheable `.ram_d2c` and is `memcpy`-ed into the cacheable buffer.

---

## Phases

### Phase 0 — SD throughput and latency benchmark

**No UI needed.** Phase 0 is done entirely over the **existing USB console**
(`usb_console.cpp`), which already runs in the main loop and can call FatFs.
That is enough to size the buffer before any engine/editor exists.

**Test samples.** `scripts/gen_samples.py` writes 16-bit PCM WAVs into
`samples/` (copy that folder to the SD card as `0:/samples/`):

| File | Content | Purpose |
|---|---|---|
| `bench.wav` | 5 s mono 48 kHz (~480 KB) | throughput / latency |
| `short.wav` | 0.5 s mono 48 kHz (~48 KB) | fully-preloaded path |
| `long.wav` | 30 s mono 48 kHz (~2.8 MB) | streaming path |
| `stereo.wav` | 2 s stereo 44.1 kHz | channel + resample path |
| `beethoven.wav` / `beethoven_mono.wav` | 12.5 s piano (stereo 44.1k / mono 48k) | real streaming sample |

`beethoven.wav` is a **public-domain** recording (Beethoven, Piano Sonata 29,
2nd movement, bars 48–54) from Wikimedia Commons — good for a real listening
test of the streaming path.

**Console command** (added to `usb_console.cpp`):

- `sdls [path]` — list `0:/samples` (default) with file sizes, to confirm the
  samples were copied. (`ls`/`cd`/`pwd`/`push`/`del` are the general SD console
  commands; see [preenfm3_usb_console.md](preenfm3_usb_console.md).)
- After a `push`/`del` in `0:/samples`, the engine's `notifyFileChanged()` is
  called with `(type, path)`. It always invalidates the cached file list; if the
  changed file is the one currently loaded, `Updated` reloads it (new audio +
  waveform plot) and `Deleted` clears it back to `-----`.

**Measured (temporary benchmark, since reimplemented as `sdbench`):** reading
`bench.wav` in 4 KB chunks gave **~1.12 MB/s** sustained (118 chunks / 419 ms;
per-chunk min 1 ms, avg 3.6 ms, max 4 ms). A 16-bit mono stream needs ~96 KB/s,
so there is ~11× headroom and 4 KB stalls are only a few ms.

**Important finding — SD driver could wedge (fixed).** A 32 KB-chunk read
returned `FR_DISK_ERR`, and the following FatFs access then hung the **main
loop** (UI frozen) inside the SPI-DMA driver's `while (spi2TransferState == 0)`
([adafruit_802_sd.c](../third_party/adafruit_sd/adafruit_802_sd.c)), which had
**no timeout**. The benchmark command was removed, and the driver was hardened:

- every `while (spi2TransferState == 0)` wait (single-block read/write and the
  multi-block burst paths) is now bounded;
- every `SD_IO_WriteReadData_DMA(...) == HAL_BUSY` retry is bounded;
- on timeout the driver calls `HAL_SPI_Abort()` and returns
  `BSP_ERROR_PERIPH_FAILURE`, so a card error degrades to a read/write error
  instead of freezing the device.

Verified: repeated 32 KB reads (~1.7 MB/s, ~19 ms each) run without wedging, and
the console/UI stay responsive. Keep `sdls` (readdir only); large console reads
are not needed any more.

**Validating audio (later phases):** the firmware already exposes a USB audio
(UAC2) capture device — record it on the host and inspect the waveform for
dropouts/clicks. Use it to check that a streamed sample plays correctly and
without underrun; a continuous tone makes gaps obvious in the recording.

**Exit:** chosen half size (start `2×4k` frames = 8 KiB per half) and
short-sample threshold (start ~1 s 16-bit mono, ~96 KiB), both confirmed by the
measured `kbps` and `ms_max`. `sdls` is kept. The throughput measurement is
available again as the console command `sdbench`
([preenfm3_usb_console.md](preenfm3_usb_console.md#sd-benchmark)); the SD driver
busy-waits now have timeouts, so a large-chunk run no longer wedges the loop.

### Phase 1 — Skeleton and registration ✅ (done)

Files under `firmware/src/app/engine/preensamp/`:

| File | Purpose |
|------|---------|
| `PreenSampEngine.h/.cpp` | `PreenSampEngine : public SynthEngine` |
| `EditorPreenSamp.h/.cpp` | `EditorPreenSamp : public EditorEngine` |
| `PreenSampRegistration.cpp` | `EngineDescriptor` + editor singleton |
| `PreenSampParams.h` | root note, level, attack, release |
| `CMakeLists.txt` | glob sources, include dir |

Registration:

- One line in [EngineList.def](../firmware/src/app/engine/EngineList.def):
  `X(PREENSAMP, preensamp, PreenSampEngine, 6, preensamp)` (stable id **6**).
- Descriptor magic `0x50534D50` ("PSMP"); `displayName` `"SAMP"` (4 characters,
  the Mixer value column holds 6 at most).
- `friend class PreenSampEngine;` in
  [Timbre.h](../firmware/src/app/synth/Timbre.h) and
  [Voice.h](../firmware/src/app/synth/Voice.h).

Sound engine:

- `getMaxVoices() == PREENSAMP_MAX_VOICES` (4): chords and overlapping release
  tails play simultaneously. Each voice has its own phase and stream window.
- The engine is **silent until a WAV is loaded** (no built-in fallback tone).
- `voicesNextBlock()` renders every bound playing voice into its own
  `sampleBlock_`, applies the envelope, calls `fxAfterBlock(0,0,0)` and returns
  the number of playing voices (the framework sums them in
  `Timbre::voicesToTimbre()`).
- **Attack / Release envelope** (`ENV_ATTACK → SUSTAIN → RELEASE → IDLE`), per
  voice: `noteOff()` starts the release and the voice frees itself when the
  envelope reaches 0. Params 0..127 → 0..~2 s (squared curve). Defaults
  attack 0, release 20.
- **End of a one-shot.** With Loop `Off`, reaching the End marker starts the
  release envelope and the head keeps reading past the marker into the real tail
  of the file, so the fade has data. The note ends when either the envelope
  reaches 0 (normal) or the head reaches the end of the sample first (stop).
  With the End marker at 127 there is no tail, so it stops at the marker exactly
  as before, and Release 0 still stops immediately. A loop never leaves its
  region and is unaffected.
- Editor page exposes **Root / Level / Attack / Release** (E1..E4).

**Single-timbre enforcement:** last timbre to play a note owns the engine; the
previous owner is silenced (a file-static owner index).

**Verified on hardware:** PreenSamp selectable in the Mixer; notes sound at the right
pitch; note-off stops cleanly.

### Phase 2 — WAV parsing and RAM playback ✅ (done)

Files: `PreenSampSample.h/.cpp` (shared single-instance sample + WAV loader).

- **WAV parser:** RIFF/WAVE, walks `fmt ` / `data` chunks. PCM only; 8/16/24/32
  bit (24→16, 32→16); mono or stereo (stereo mixed to mono). Any sample rate
  (resampled at playback).
- **RAM buffer:** `int16` mono, up to `PREENSAMP_MAX_FRAMES` = 49152 frames
  (96 KiB) in `.ram_d2`. The whole short WAV is loaded there.
- **Cache-safe load:** FatFs reads into a non-cacheable `.ram_d2c` chunk, the CPU
  copies/decodes into the `.ram_d2` buffer. `loaded` is cleared during the load
  so the audio ISR never reads a half-written buffer.
- **Playback:** read increment =
  `(sampleRate / PREENFM_FREQUENCY) * 2^((note-root)/12)` source frames per
  output frame; linear interpolation; one-shot or forward loop (`loopMode`).
  Silent when no sample is loaded.
- **Parameters:** root note, level, attack, release, loop mode. The editor splits
  them across **Sample → Load / Env / Loop** sub-pages.
- **Loading trigger:** the sample browser UI (Phase 4). The old
  `romload` console command was removed; samples are selected on the PreenSamp page.

**Exit:** short WAVs play, pitch correctly, loop, and stop on note-off.

**DMA gotcha (important):** FatFs' SD path uses DMA, which **cannot access
DTCM** (stack and `.bss`). Any `FIL`, `DIR` or read buffer handed to FatFs must
live in a DMA-accessible region. The loader keeps `FIL`, the 2 KB read chunk and
the header scratch in `.ram_d2c` (non-cacheable). A `FIL` on the stack caused
`f_read()` to return garbage (RIFF check failed) — the symptom was a valid file
that failed to load.

### Phase 3 — Preload and streaming ✅ (done)

Layout in `PreenSampSample` (all in `.ram_d1`, 36 KiB total):

- **Resident preload window** — `PREENSAMP_PRELOAD_FRAMES` = 2048 frames (4 KiB),
  **shared by all voices**. It holds frames `[preloadStart, preloadStart+frames)`
  where `preloadStart` is the sample's **start pointer**, not necessarily 0.
  `noteOn()` reads it from RAM, so a note always begins instantly, never on an
  SD read. When the start pointer changes, the window is reloaded (debounced
  300 ms, `PREENSAMP_PRELOAD_DEBOUNCE_MS`) by `sampMaintenanceTask()` in the
  main loop — moving the encoder does not hammer the SD. Until the reload
  completes, playback keeps using the previous window (`activeStart_` is latched
  in `PreenSampEngine`); it switches to the new start when the reload lands. If
  the new start is still inside the current window, it is adopted immediately.
- **Per-voice double buffer** — `PREENSAMP_MAX_VOICES` (4) voices, each with two
  `PREENSAMP_STREAM_HALF` = 2048-frame halves (8 KiB per voice, 32 KiB total).
  Each half records its absolute `halfStart` and `halfValid` frame count. The
  audio ISR reads the half covering the voice's play head; the main loop fills
  the other (and re-anchors the window when the head jumps, e.g. loop wrap).
- **Buffered-range model.** Three read-only caches hold frames: the shared
  preload window and the voice's two halves. Each is just a frame range. What the
  head needs is the next `2*H` frames, cyclic across `loopEnd` for a loop, and a
  buffer is only reassigned when it holds none of them. The ISR publishes the
  loop region (`loopStart`, `loopEnd`) and `loopActive`; the main loop does the
  rest.
- **Resident loop.** When the whole loop region fits in the two halves (up to
  4096 frames), they are pinned to it once and filled: the head never leaves the
  window, so wrapping costs no SD access and reports 0 % load.
- **Wrap successor.** For a longer loop the two halves are kept adjacent, and the
  far one is anchored to the frames after the head's half, or to `loopStart`
  when that would run past `loopEnd`. The wrap therefore reuses what is
  resident instead of refetching it.
- **SD load.** `SD Load:` shows the worst cost of a completed read in the last
  display window, as a percentage of one stream half. It is sampled at the one
  moment where the cost is defined: when a half becomes complete, the head
  offset inside the buffer it is playing is recorded, so

  ```
  load% = 100 * (head offset when the half completed) / 2048
  ```

  Mono 16-bit, one voice, one half = 2048 samples = two 1024-sample SD reads:

  | Display | Head offset at completion | Margin left |
  |---|---|---|
  | `0 %` | 0 (nothing read, or an instant read) | 2048 samples |
  | `25 %` | 512 | 1536 samples |
  | `50 %` | 1024 | 1024 samples |
  | `80 %` | 1638 | 410 samples |
  | `100 %` | 2048 — the head had left the half, or read an unbuffered frame | 0 |

  So `0 %` means *no half completed in the window* (a resident short loop after
  its initial fill), not "the card is idle at a perfect speed". A real dropout —
  `sampReadFrame()` failing — forces 100 % directly.

  It is a read-latency measure, not a bandwidth one: the number is large when a
  refill finished late, whatever the transfer size.

Playback (`PreenSampEngine::voicesNextBlock`, ISR): each voice reads absolute
frame `i` via `sampReadFrame(v, ...)` (preload, then that voice's double
buffer). It publishes `voice.playFrame` each block so the main loop knows where
to read ahead.

Main loop (`PreenSampEngine::mainLoopTask` → `sampMaintenanceTask` +
`sampStreamTask`, only the owning timbre):
- first runs `sampMaintenanceTask()`: if a start edit has settled for 300 ms,
  reload the preload window from the new start and latch it,
- orders active voices by **least contiguous lookahead first**, so the
  most-starved (fast, high-pitched) voice is refilled ahead of the others,
- anchors the needed half at the voice's play head (or right after the preload
  window while the head is inside it),
- fills up to the whole remaining half, capped by a shared
  **`PREENSAMP_FILL_BUDGET_BYTES` = 8 KiB per iteration** across all voices, so a
  single call cannot stall the UI,
- keeps the lookahead half anchored so forward playback is seamless.

**Pitch vs lookahead:** the read head advances
`increment = (sampleRate / PREENFM_FREQUENCY) * 2^(semitones/12)` source frames
per output frame, so a half holds `PREENSAMP_STREAM_HALF / increment` output
samples — ~43 ms at the root note but ~10 ms two octaves up. High notes therefore
consume the buffer faster and need a higher refill rate; the 2048-frame halves
and 8 KiB/iteration budget are sized to cover several octaves of headroom.

One shared `FIL` is used for all voices (each fill seeks to that voice's source
offset). Per-voice `FIL`s are not viable because `FF_FS_TINY=0` puts a 512-byte
window in every `FIL` and RAM_D2C is nearly full.

Underrun: if a frame is not yet buffered, `sampReadFrame()` returns false and
the engine outputs silence for it — never blocks the ISR.

Serialization: all FatFs calls are in the main loop; the ISR never touches SD.

**DMA/cache:** WAV bytes are DMA-read into a `.ram_d2c` (non-cacheable) chunk
and CPU-decoded into the `.ram_d1` buffers, so no cache maintenance is needed on
the audio path. `FIL`/header scratch also live in `.ram_d2c`.

**Exit:** long samples stream without glitch; note-on is immediate (preload);
one-shot and loop both stop/continue correctly. Files larger than the preload
stream from SD for their whole length (e.g. `long.wav`, 30 s).

### SD load gauge

The number is sampled at the one moment where a read's cost is defined: when a
stream half becomes complete, `streamVoice()` records how far the head has
travelled into the buffer it is playing.

```
load% = 100 * (head offset in its buffer when the half completed) / 2048
```

Mono 16-bit, one voice, one half = 2048 samples = two 1024-sample SD reads:

| Display | Head offset at completion | Margin left |
|---|---|---|
| `0 %` | 0 — no half completed in the window | 2048 samples |
| `25 %` | 512 | 1536 samples |
| `50 %` | 1024 | 1024 samples |
| `80 %` | 1638 | 410 samples |
| `100 %` | 2048 — the head had left the half, or read an unbuffered frame | 0 |

`0 %` therefore means *nothing was read from the card in this window* (a fully
preloaded sample after its first fill), not "the card was perfectly fast". A
genuine underrun — `sampReadFrame()` failing with no re-anchor in progress —
forces 100 % directly. A frame missing *while* a half is being re-anchored is the
refill moving the window under the head: it costs a sample or two, is masked by
the envelope, and does not raise the alarm.

`EditorPreenSamp::slowTick()` shows the **peak** of the last window as a single
percentage at `getStatusMessagePosY()` in small chars (`SD Load: 12%`), then
resets it. It is only repainted when the value changes. Colour: green < 50,
yellow < 90, red ≥ 90.

A healthy loop stays in the low single digits; a rising or red value means the
2048-frame halves (and 8 KiB/iteration fill budget) are too small for the
current main-loop load.

### Phase 4 — Editor ✅ (done)

Two main-menu pages (bottom buttons): **Play** and **Record**, plus the shared
**Arp/Fx** page. The **Play** menu has three sub-pages, in this order:
**Sample**, **Edit**, **Env**.

**Play → Sample**

| Encoder | Control |
|---|---|
| E1 | **Sample browser** — steps through the `.wav` files in `0:/samples` and loads the selected one (main loop). Shows the full 8.3 base name. |
| E3 | Root note |
| E4 | **Voices** — polyphony of this timbre in the shared four-voice pool |

`Voices` is not a `PreenSampParams` field: it writes the mixer's
`numberOfVoices` through `propagateNewMixerValueFromExternal()`, so the mixer
clamps it to `getEngineMaxVoices()` and re-clamps the other PreenSamp timbres
exactly as if the value had been edited on the Mixer page. The "from external"
variant is used so the Mixer screen is only repainted when it is the screen
showing.

**Play → Env**

| Encoder | Control |
|---|---|
| E1 | Attack |
| E2 | Release |
| E3 | Level |

**Play → Edit**

| Encoder | Control |
|---|---|
| E1 | **Start** (sample index) |
| E2 | **End** (sample index) |
| E3 | Loop: `Off` (one-shot) / `On` (forward loop) |
| E4 | **Zoom** of the waveform view, 1.0x … 100.0x |
| E6 | **Xfade**: `No` / `Yes` (default) — equal-power crossfade at the loop point |

Switches 4/5/6 on the Edit page are **action buttons**, not page selectors: they
are drawn as black buttons with a green border and grey text and never change the
page. Switch 4 is **Zoom** and fits the view to the start/end selection: the zoom
is rounded *down* to an allowed value, then `viewStart` is set to `start`, so the
start marker sits at the left edge and the end marker lands at the right edge or
a little inside it (the window is usually slightly wider than the selection).

Start/End are stored as 14-bit fractions of the file (`PREENSAMP_POS_MAX` =
16383) and shown as the **sample index** they resolve to, so a loop point can be
read against an audio editor. They clamp immediately: playback start/loop-wrap uses
`start`, one-shot/loop stop uses `end`; moving either while a note plays
re-clamps the read phase.

One encoder detent moves a marker by about one pixel of the **visible window**
(`step = 16384 × viewFrames / (frames × 127)`), so the resolution follows the
zoom; at 1.0x this is 129 units per detent, the same feel as the old 0..127
range.

The zoom step depends on the current value: **0.1** below 2.0x, **0.5** from
2.0x to 10.0x, **2.0** above 10.0x, up to a maximum of **100.0x**. Stepping down
uses the band just below the current value, so 2.0x goes back to 1.9x and 10.0x
back to 9.5x instead of jumping over the boundary.

**Loop crossfade (`Xfade`).** With `Yes`, the last 256 source frames before
`end` are mixed with the 256 frames that follow `start`, and the head wraps to
`start + 256` instead of `start`:

```
w = (phase - (end - 256)) / 256         0 .. 1
s = s_end * sqrt(1 - w) + s_start * sqrt(w)
phase -= loopLen - 256                  on wrap -> start + 256
```

Equal power (`sqrt` law) because the two sides are usually uncorrelated; a
linear fade would dip ~3 dB in the middle. The fade length is capped at half the
loop, so a short loop cannot overlap itself.

No extra memory and no streaming change are needed: `buildNeededRanges()`
already buffers the frames after `loopStart` whenever the head is within a
stream window of `loopEnd`, so the partner side is always resident. If a partner
frame is missing (underrun) the sample passes through unfaded rather than
dropping out. `Xfade` is forced to `Yes` when a preset is loaded.

`loopMode` is `PREENSAMP_LOOP_ONESHOT` (0, shown `Off`) or `PREENSAMP_LOOP_FORWARD`
(1, shown `On`). There is no ping-pong mode: a preset saved by an older build
with `loopMode = 2` is clamped to a forward loop when it is loaded.

**Record main page.** The second main-menu page, labelled `Record`. It always
opens on its **Record** sub-page (`editPage_ == 0`) and never on `Name`:
`mainLoopTask()` resets the remembered sub-page whenever the editor is left for
the main menu. Opening the page mutes playback (`sampEnterSamplerMode()`) but
captures nothing until the record action is pressed.

| # | Button | Action |
|--:|--------|--------|
| 1 | Switch 1 | red disc (`Font_Large` glyph 130): start a take; press again to stop |
| 2 | Switch 2 | `Cancel`, drawn only while a take runs: stop and **delete** the file |

Both are action buttons (black fill, green border) drawn by
`drawEditorButton()`, never page selectors. Stopping with the disc keeps the
take, loads it into the timbre and switches to the **Name** sub-page with the
first free `RECnnnnn` already in the field. `Cancel` calls
`sampRecorderCancel()` + `sampRecorderShutdown()`, so the file is removed and the
page stays put.

While the page is idle the (empty) waveform area shows the name the next take
will use (`sampRecorderNextName()`, e.g. `REC00002`). It is recomputed whenever
that area is repainted, so a rename or a delete updates it.

**Name sub-page.** All six buttons are action buttons (black fill, green border,
white text) and none is a page selector:

| # | Button | Action |
|--:|--------|--------|
| 1 | Switch 1 | **Save**: rename the take, then back to the Record page |
| 2 | Switch 2 | **Cancel**: delete the take, then back to the Record page |
| 3 | Switch 3 | space |
| 4 | Switch 4 | `0` |
| 5 | Switch 5 | `A` |
| 6 | Switch 6 | next character |

`goBackToRecordPage()` only switches the page; `preparePage()` sees the page key
change and re-enters the Record page, which rebuilds its status lines, blink and
action buttons.

One status line under the waveform is owned by the page, in the small font at
`getStatusMessagePosY()` (= `oscilloY + oscilloH + 8`, 248): `WAIT USB` /
`REC m:ss` / `SD ERR` in green (blank when idle), padded to 9 columns, followed at a
fixed column by `DROP n` in **red**. The drop field is padded to 12 columns, so a
count falling back to 0 leaves no tail. `DROP` counts only the **current** take:
the tap is attached when capture starts (not when the take is requested, so the
wait is not counted) and the count is cleared when the take ends. The waveform
area blinks red while `PREENSAMP_REC_RECORDING`, and shows the next take name
when idle.

The tap is attached by the recorder itself (`sampRecorderTask()`, at start) and
detached on every exit, so `usbInputDropped()` starts at 0 for each take instead
of counting the backlog accumulated while the page sat idle.

The browser scans `0:/samples` once with `f_opendir`/`f_readdir` (case-insensitive
`.wav` extension, up to `PREENSAMP_MAX_FILES` = 32 files), caches the names, and
`sampLoadSample(index)` builds the full path and calls the Phase 2/3 loader.
The cached list is then **sorted alphabetically** (shared `selectionSort()` in
`preen_lib/include/SelectionSort.h`, same algorithm as the bank listing), and the
current selection is re-mapped to the loaded file so a rescan does not move the
highlight. The browser **does not wrap**: E1 stops at the first/last sample.
The selected name is shown under E1 (first 5 chars, big font).

**Waveform instead of the live oscilloscope.** The PreenSamp engine returns
`wantsLiveOscillo() == false`, so `ScreenEditor::refreshOscilloBG()` disables the
live audio trace. `EditorPreenSamp::drawAlgorithm()` paints a static min/max
waveform (blue) of the **visible window** in the oscillo rect, with
**yellow = start**, **red = end**, and the anchored marker (the zoom pivot)
drawn 2 px wide.

**Sample view (zoom / scroll).** The view is state of the editor, never stored in
the preset: `zoomX10_` (10…100), `viewStart_`, `viewAnchor_` (0 = start, 1 = end,
the cursor that was moved last; start at boot).

- `viewFrames = frames × 10 / zoomX10_`; at 1.0x it is the whole file and
  `viewStart_` is forced to 0.
- **E4** zooms around the anchor: the anchor keeps its **exact screen column**
  (`viewStart = anchorFrame − anchorX × viewFrames / width`) and the window is
  clamped to the file, so only the file edges can move the cursor off its column.
  The view is never scrolled to reveal the other marker: that would move the
  followed cursor, and zooming around a cursor that shifts is unusable.
- **E1/E2** move a marker and make it the anchor. The window does not move while
  the marker stays inside it. When the marker leaves the window it re-enters from
  the **opposite edge**: leaving on the left puts it at the right edge, leaving
  on the right puts it at the left edge. The view thus scrolls by about one
  window per crossing, and the cursor sweeps across the plot.
- A new sample resets the view to 1.0x on the full file.

The overview (`int16_t overviewMin/Max[160]` plus `overviewStart`/`overviewFrames`
in `PreenSampSample`) covers the **visible window**, not the whole file, so the
plot keeps one column per pixel at any zoom. It is built **lazily by
`mainLoopTask()`** (thread mode), a few columns per call: for each column it seeks
to an evenly-spaced frame and reads a small 128-frame window (no full-file pass),
then paints the columns incrementally so the UI never stalls.

The envelope is stored at full 16-bit resolution. It was 8-bit (`min >> 8`) at
first, which looked fine at 1.0x — the whole-file peak uses the full 8-bit range —
but a zoomed-in window is normalised by its own, much smaller peak, so the same
trace was drawn with only a handful of levels and looked pixelated. Keeping the
previous `overviewPeak` across a window rebuild and letting it grow while the
columns are built also stops the trace collapsing to the raw scale during the
rebuild that every zoom step triggers. It is reset on each
sample load and rebuilt in ~2–3 s.

When the view changes (zoom or scroll) the markers are redrawn immediately, the
plot is repainted from the previous envelope as a preview, and
`sampOverviewReset(viewStart_, viewFrames())` is scheduled 150 ms after the last
encoder detent, so turning E4 does not trigger a storm of SD reads.

**Important:** it must **not** run from `slowTick()`. `slowTick()` used to be
driven by the SysTick ISR, and doing FatFs/SD I/O there corrupted the streaming
file (the sample stopped after ~1 s). The overview build/draw happens in
`EditorPreenSamp::mainLoopTask()`, reached via
`ScreenCoordinator::mainLoopTask()` → `ScreenEditor::mainLoopTask()` from
`preenfm3Loop()`. `slowTick()` now runs from the main loop too (250 ms), but it
only queues TFT actions for the status lines.

The overview reads the file through its **own `FIL` handle and buffer**
(`sampOverviewFile` / `sampOverviewChunk` in `.ram_d2c`), opened lazily
while building and closed when done. It must **not** use the streaming
`sampFile`: sharing that handle made the overview's seeks move the stream's
file cursor. Two independent `FIL`s on the same file are allowed by FatFs.

`init()` calls `parent->insertEditor(this)`; theme and page tables follow the
909/BYOS template. `EditorSlotKind::Action` is used for the browser slot so it
does not go through the engine-parameter path.

**Exit:** select a sample, see its waveform, and edit every parameter.

### Phase 5 — Persistence

- `getStorageBlob()` / `loadStorageBlob()` with a fixed-size file name plus the
  parameters, and include `TimbreSharedParams` (restore with
  `Timbre::setSharedParams()`), per [add_new_engine.md](add_new_engine.md).
- `getStorageMagic()` returns `PREENSAMP_PRESET_MAGIC_V2`.

Blob layout (`maxSize` = `ALIGNED_PATCH_SIZE - 5` = 1019 bytes):

| Offset | Size | Content |
|---|---|---|
| 0 | 7 | `PreenSampParams` |
| 7 | 16 | `presetName` (13 chars, padded) |
| 23 | 136 | `TimbreSharedParams` |
| 159 | 13 | sample base name (`KICK.WAV`, NUL padded) — V2 only |

The sample is referenced **by base name**, not by index: the browser list is
rebuilt from the card on every boot, so an index would not survive. On load the
name is matched case-insensitively against the scanned list; when it is missing
the sample is cleared, the engine stays silent and the browser shows `-----`.
The blob carries the sample name; presets written with the earlier `ROMP`/
`ROMQ` magics are no longer recognised.

`loadStorageBlob()` therefore touches FatFs. Every caller is on the main loop
(preset load from the menu or from `processAsyncActions()`); it must stay there.

**Exit:** save/reload a preset and a mixer slot; the sample name and params are
restored.

### Phase 6 — Verification

- `cmake --build build -j"$(nproc)"`; check the memory report (RAM_D1/D2 tight).
- Flash with `st-flash --reset write build/firmware/p3_1_04.bin 0x08020000`.
- Test: sample selection, pitch across the keyboard, looping, long-sample
  streaming, note-on latency, preset save/load, and a concurrent preset load for
  underrun.
- Drive the UI with `scripts/read_state.sh` and
  [navigation_page_tree.md](navigation_page_tree.md).

---

## Risks and mitigations

| Risk | Mitigation |
|------|------------|
| SD stall longer than half | Size halves from Phase 0 worst case; underrun fade/loop |
| SD/SPI busy-wait hang | All transfer waits now time out → `HAL_SPI_Abort()` + error (Phase 0) |
| Main-loop stutter during refill | Refill one chunk per loop iteration |
| Cache incoherency on stream buffer | `SCB_InvalidateDCache_by_Addr()` after each read |
| RAM pressure | One voice, one shared stream, 16-bit; µ-law only if needed |
| Second sampler timbre | Enforced single-timbre selection |
| FatFs reentrancy | All I/O in the main loop, serialized with storage |

## Out of scope

- Multisample / velocity layers / keyzones.
- Polyphonic streaming (more than one streaming voice).
- Writing samples to SD from the firmware.
