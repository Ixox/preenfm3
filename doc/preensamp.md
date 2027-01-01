# PreenSamp engine — design and implementation plan

The **PreenSamp** engine (`PreenSampEngine`) is a sample-playback engine: it reads WAV
files from `0:/samples/` on the SD card, pitches them across the keyboard and
renders at `PREENFM_FREQUENCY` (47916 Hz). It is registered beside PFM3, DX7,
BYOS and 909 through [EngineList.def](../firmware/src/app/engine/EngineList.def)
and follows the engine contract in
[add_new_engine.md](add_new_engine.md).

Scope decided with the project owner:

- **One sample per timbre, pitched.** Four voices are shared by all the PreenSamp
  timbres. Each voice has its own play position and stream window.
- **Arbitrary WAV input**, resampled on the fly (8/16/24/32-bit PCM or 32-bit
  float, mono or stereo, any rate). A stereo file is played in stereo, or mixed to mono.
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
streams (bandwidth-wise). The engine plays at most four voices: the rest is a
safety margin.

**Latency, not bandwidth, is the limit.** A 32 KB burst takes ~19 ms and
some cards stall longer, so the active half must hold well over the worst stall.

**Wear:** SD endurance is program/erase cycles, i.e. **writes**. Streaming reads
do not wear the card; audio streaming is safe. NAND read-disturb is managed by
the card controller and is not a practical concern here.

## Memory budget

Measured from the current ELF (free space after the current firmware):

| Region | Free |
|--------|------|
| RAM_D2 | ~62 KiB (shared with the JT-8000 delay pool) |
| RAM_D1 | ~51 KiB |
| RAM_D2B | ~4 KiB |
| RAM_D2C (non-cacheable) | ~5 KiB |
| DTCM | ~11 KiB (incl. stack) |

Per half at 16-bit mono 47916 Hz: `2k` frames ≈ 4 KiB (≈43 ms), `4k` frames
≈ 8 KiB (≈86 ms). A `2×4k` double buffer is 16 KiB, plus the 8–16 KiB preload
cache.

> Final shipped sizes: 4 preload buffers of 2048 frames (4 KiB) + 4 voices × 2×2048
> halves (8 KiB/voice) + the 16 KiB recorder tap = **64 KiB** in `.ram_d2`.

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

**Shared voices:** several timbres can use PreenSamp. They share the four voices,
each with its own sample.

**Verified on hardware:** PreenSamp selectable in the Mixer; notes sound at the right
pitch; note-off stops cleanly.

### Phase 2 — WAV parsing and RAM playback ✅ (done)

Files: `PreenSampSample.h/.cpp` (shared single-instance sample + WAV loader).

- **WAV parser:** RIFF/WAVE, walks `fmt ` / `data` chunks. 8/16/24/32-bit PCM or
  32-bit float, also in the "extensible" format that many editors write; all are
  converted to 16-bit. Mono or stereo; files with more channels are
  refused. Any sample rate (resampled at playback). When the header gives more
  data than the file holds (a recording that was cut short), the file size is used.
- **RAM buffer:** `int16` mono, up to `PREENSAMP_MAX_FRAMES` = 49152 frames
  (96 KiB) in `.ram_d2`. The whole short WAV is loaded there.
- **Cache-safe load:** FatFs reads into a non-cacheable `.ram_d2c` chunk, the CPU
  copies/decodes into the `.ram_d2` buffer. `loaded` is cleared during the load
  so the audio ISR never reads a half-written buffer.
- **Playback:** read increment =
  `(sampleRate / PREENFM_FREQUENCY) * 2^((note-root)/12)` source frames per
  output frame; linear interpolation; one-shot or forward loop (`loopMode`). The
  position is a whole frame number plus a fraction, so the pitch stays exact
  however long the sample is.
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
  the other.
- **Buffered-range model.** Three read-only caches hold frames: the shared
  preload window and the voice's two halves. Each is just a frame range. What the
  head needs is the next `2*H` frames: up to `loopEnd`, then on from `loopStart`.
  The main loop looks for the first of them that is in no buffer, and loads it in a
  half whose frames are all behind the head. The ISR publishes the loop region
  (`loopStart`, `loopEnd`) and `loopActive`; the main loop does the rest.
- **Blocks and the loop.** A block stops at `loopStart`, and the loop is cut in equal
  blocks of at most 2048 frames
  ([blockLength()](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L1025)). So the block at `loopStart` is simply the one that
  follows the last block of the loop: it is read while the head plays that last
  block, and the loop start needs no memory of its own. With equal blocks, the last
  one is never very short, which would leave no time for the read.
- **Resident loop.** When the whole loop fits in the two halves (up to 4096 frames),
  its blocks stay in them: the wrap costs no SD access and reports 0 % load. If the
  loop is changed under a playing note, the halves that do not match its blocks any
  more are replaced
  ([wrongHalf()](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L1072)).
- **SD load.** `SD Load:` shows the worst cost of a completed read in the last
  display window, as a percentage of one stream half. It is sampled at the one
  moment where the cost is defined: when a half becomes complete, the head
  offset inside the buffer it is playing is recorded, so

  ```
  load% = 100 * (head offset when the half completed) / 2048
  ```

  With a loop, the buffer being played can be shorter than 2048 frames: its real
  length is used, and the value never exceeds what the frames left before the hole
  give ([readCostPercent()](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L1001)).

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
- loads the first missing frames: right after the preload window at the start of a
  note, at the play head after a jump,
- fills up to the whole remaining half, capped by a shared
  **`PREENSAMP_FILL_BUDGET_BYTES` = 8 KiB per iteration** across all voices, so a
  single call cannot stall the UI,
- so the two halves follow each other and forward playback is seamless.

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

A note-on in the audio ISR can restart a voice while the main loop reads the card
for it. [planRefill()](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L1112) chooses the read with the interrupts off,
the read itself runs with them on, and its result is dropped when the voice was
restarted in between (`generation` counter).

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
percentage at the bottom of the box of the waveform, in small chars (`SD Load: 12%`),
then resets it. Nothing is shown at 0 %, nor on the Arp/Fx page. It is only repainted
when the value changes. Colour: green < 50,
yellow < 90, red ≥ 90.

A healthy loop stays in the low single digits; a rising or red value means the
2048-frame halves (and 8 KiB/iteration fill budget) are too small for the
current main-loop load.

### Phase 4 — Editor ✅ (done)

Two main-menu pages (bottom buttons): **Sound** and **Record**. The **Sound** menu
has these buttons, in this order: **Sample**, **Trim**, **Env**, **Mod** and
**Arp/Fx**. The last one opens the page shared with the other engines; leaving it
goes back to **Sound**.

The `prod` firmware writes LITE over the logo, in the Mixer and on the main page
(`PREENSAMP_LITE`, `drawLiteTag()` in
[EditorEngine.cpp](../firmware/src/app/ui/EditorEngine.cpp)). Nothing else changes.

**Sound → Sample**

| Encoder | Control |
|---|---|
| E1 | **Sample browser** — steps through the `.wav` files in `0:/samples` and loads the selected one (main loop). Shows the full 8.3 base name. |
| E3 | **Root** — the key that plays the sample at its own pitch, shown as a note: `C-4` is 60. Same notation as the Mixer and the Sequencer |
| E4 | **Voices** — polyphony of this timbre in the shared four-voice pool |
| E5 | **Stereo** — `On` or `Off`, `-` for a mono file. See *Stereo* |
| E6 | **Fine** — cents added to the pitch, -50 to +50. A new sample puts it back to 0 |

#### Stereo

With `Stereo` `On`, the two channels of a stereo file are played left and right. With
`Off`, they are mixed to mono, as in the older firmwares.

- **A stereo voice counts for two** of the four shared voices: one timbre can play two
  notes in stereo. `Voices` is lowered when it has to be. Back to mono, it gets its
  number back, or what the other timbres left. A number changed by hand meanwhile is kept
  (`updateStereo()` in [PreenSampEngine.cpp](../firmware/src/app/engine/preensamp/PreenSampEngine.cpp)).
- A new stereo sample is `On`. With only one voice left by the other timbres it stays
  `Off`, and turning it `On` shows `1 voice left`.
- A preset saved with `On` keeps it. With only one voice left it plays in mono, until the
  other timbres leave two. The other timbres never lose a voice.
- A preset of an older firmware is `Off`: it sounds as before.
- Changed while a note plays, what was read ahead is lost: a short hole in the sound.
- `Find`, `Snap`, the crossfade level and the waveform use the two channels mixed. `Norm`
  uses the louder one, so that none is above full scale.

In the code, a stereo voice takes a second stream slot, only for its buffer
(`PreenSampVoiceState::rightSlot`): the file holds the two channels side by side, so one
read fills both ([streamVoice()](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L1185)), and the card works as
much as for the same file in mono.

The preload buffers follow the same rule: there are four, one for a mono sample and two
for a stereo one ([sampSetPreloads()](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L481)). An
instrument without voices has none. Turning `Stereo` `On`, or giving a first voice to an
instrument, reads the start of the sample from the card again. Turning it `Off` mixes the
two buffers into one.

#### Find

Switch 6 is an action button, **Find**: it finds the pitch of the sample and sets `Root`
and `Fine` ([sampFindRoot()](../firmware/src/app/engine/preensamp/PreenSampAnalysis.cpp#L103)).

- It reads 4096 frames at 7 places, between `LoopSt` and `End` with Loop `On`, else
  between `Start` and `End`, and keeps the pitch that most of them agree on. A short
  region is read at one place.
- The pitch is found with the YIN method
  ([sampDetectPitch()](../firmware/src/app/engine/preensamp/PreenSampAnalysis.cpp#L35)), then measured over up to 8 periods
  to get the cents.
- Without a clear pitch, it shows `No pitch` and changes nothing.
- Many sounds play an octave below their key. Press it again to set `Root` one octave
  higher, and again to go back. The message `Again: +1 oct` or `Again: -1 oct` says what
  the next press does
  ([findRoot()](../firmware/src/app/engine/preensamp/EditorPreenSamp.cpp#L1342)).
- A chord can have a common period: a major chord is found two octaves below its root.
- The PreenSamp instruments are silent meanwhile: the frames are read in the stream
  buffers.

`Voices` is not a `PreenSampParams` field: it writes the mixer's
`numberOfVoices` through `propagateNewMixerValueFromExternal()`, so the mixer
clamps it to `getEngineMaxVoices()` and re-clamps the other PreenSamp timbres
exactly as if the value had been edited on the Mixer page. The "from external"
variant is used so the Mixer screen is only repainted when it is the screen
showing.

**Sound → Env** and **Sound → Mod**

`Env` is the volume of the note. `Mod` has two states, `Env2` and `Lfo`: press the
button again to switch.

| Encoder | Env | Env2 | Lfo |
|---|---|---|---|
| E1 | Attack | Attack | Shape: Sin, Tri, Saw, Square, Rand |
| E2 | Release | Decay | Speed: 0.05 to 20 Hz, or a note length with Sync |
| E3 | Gain | Sustain | Sync: follow the MIDI clock |
| E4 | Velo | Release | Restart: each note starts its own LFO |
| E5 | | Fx1: destination | Fx1: destination |
| E6 | | Amount, -100 to 100 | Amount, -100 to 100 |

- **Gain** goes from -40 to +40 dB in steps of 0.5 dB, with `Off` below. At 0 dB, a
  full-scale sample plays at full scale. A new sample puts it back to 0 dB.
- Switch 6 of `Env` is an action button, **Norm**: it sets `Gain` so that the loudest
  point between `Start` and `End` is at full scale (the louder channel in stereo). Press it again for 0 dB. It never
  goes above +40 dB, and the file is not modified. The search reads the whole selection
  ([sampPeakSearchTask()](../firmware/src/app/engine/preensamp/PreenSampAnalysis.cpp#L286)): the progress is shown in place of `SD Load`.
  Turning an encoder, pressing `Norm` or changing page cancels it.
- **Velo** is how much the velocity changes the level. At 0, the default, the
  velocity is ignored; at 127 the level follows it fully.
- **Env2** and **Lfo** move one setting of Fx1: `Param1`, `Param2` or `Mix`. The
  amount is added to the value of the Arp/Fx page; 100 covers the whole range.
  With the default amount, 0, they do nothing. When both have the same
  destination, they add up.
- Each stage of Env2 lasts from 0 to 10 s and is linear. Env2 does not end the note:
  the first envelope does, so a long Env2 release is cut by a short `Release`.
- With `Sync`, the speed goes from 4 bars to 1/32, with triplets. The LFO is
  aligned on the song position, except with `Restart`.

The settings are in [PreenSampModParams](../firmware/src/app/engine/preensamp/PreenSampParams.h#L81). They are computed once
per block and applied to each voice by [applyFx1()](../firmware/src/app/engine/preensamp/PreenSampEngine.cpp#L297).

**MIDI.** The pitch bend range is ±2 semitones. The hold pedal keeps the notes. When
all the voices are taken, a new note replaces the oldest one. When it is a note of
the same instrument, what remains of the old sound goes to 0 in 2 ms, without a
click.

**Sound → Trim**, press again for **Loop**

| Encoder | `Trim` | `Loop` |
|---|---|---|
| E1 | **Start** (sample index) | **LoopSt** (sample index): where the loop starts again. `-` when Loop is `Off` |
| E2 | **End** (sample index) | **End**, the same value |
| E3 | | **Loop**: `Off` (one-shot) / `On` (forward loop) |
| E4 | | **Xfade**: crossfade at the loop point, `Off`, 128, 256 (default), 512 or 1024 frames, shown in ms. `-` when Loop is `Off` |
| E6 | **Zoom** of the waveform view, from 1.0x to one sample per pixel | the same |

The note plays from `Start` to `End` once, then repeats from `LoopSt` to `End`: the
attack is heard only once.

- `LoopSt` is the same as `Start` until it is moved, and follows it. Put it back on
  `Start` and it follows it again.
- It cannot be before `Start` nor after `End`. When `Start` goes past it, the loop
  begins at `Start` ([sampLoopStart()](../firmware/src/app/engine/preensamp/PreenSampParams.h#L228)). `End` pushes it back.
- A new sample or a new take puts it back on `Start`.

Switch 6 is an **action button**, not a page selector: it is drawn
as a black button with a green border and grey text and never changes the page. It
is labelled **Fit** on `Trim`, and fits the view to `Start`..`End`. When the view already shows
that, it fits `LoopSt`..`End` instead, so pressing it again and again switches between
the two. With Loop `Off`, or `LoopSt` on `Start`, it always fits `Start`..`End`. The
zoom is rounded *down* to an allowed value, so the first marker sits at the left edge
and the end marker lands at the right edge or a little inside it. The zoom then
follows the first marker.

On `Loop`, it is labelled **Snap** and moves `LoopSt` to the nearby frame where the sound
is the most like what it is at `End`
([sampFindLoopStart()](../firmware/src/app/engine/preensamp/PreenSampAnalysis.cpp#L228)). `End` does not move. Press it again to put
`LoopSt` back.

- It searches 1024 frames on each side, or a quarter of the loop when that is less, and
  not before `Start`.
- It compares the 512 frames that come before, as the crossfade does. Near the beginning
  of the file, it also uses what comes after.
- Messages: `No match` when nothing is alike enough (drums, noise, a pitch that moves),
  `Best place` when `LoopSt` is already there, `Loop is off`.
- Like `Find`, it stops the notes that are playing.

`Start`, `End` and `LoopSt` are **frame numbers**
([PreenSampPositions](../firmware/src/app/engine/preensamp/PreenSampParams.h#L104)), so a loop point can be read against
an audio editor. `End` is the first frame that is not played: its maximum is the
length of the sample. `End` and `LoopSt` apply immediately, also to the notes that are
playing. The values travel as `float`, so they are exact up to 16.7 million frames
(8.7 minutes at 32 kHz), then in steps of 2.

One encoder detent moves a marker by about one pixel of the **visible window**
(`step = viewFrames / 190`), so the resolution follows the zoom: at the maximum zoom,
one detent is one frame.

When the length of the file changes, for example when it is sent again by the console,
the markers keep their proportions
([sampSetLength()](../firmware/src/app/engine/preensamp/PreenSampParams.h#L155)).

The zoom step depends on the current value: **0.1** below 2.0x, **0.5** from
2.0x to 10.0x, **2.0** up to 100x, **20** up to 1000x, then 200 and 2000. The maximum
is **one sample per pixel**: it depends on the length of the sample, for example 448x
for 55624 frames ([maxZoomX10()](../firmware/src/app/engine/preensamp/EditorPreenSamp.cpp#L460)).
From 10000x the value is shown in thousands (`15kx`). Stepping down
uses the band just below the current value, so 2.0x goes back to 1.9x and 10.0x
back to 9.5x instead of jumping over the boundary.

**Loop crossfade (`Xfade`).** The end of the loop is mixed with the frames that come
**before** `LoopSt`, then the head goes on at `LoopSt`: the loop repeats every
`End - LoopSt` frames, whatever the crossfade.

```
start = LoopSt - X          the loop that is played and streamed
w     = (frame - (End - X)) / X                        0 .. 1
s     = (s_end * sqrt(1 - w) + s_start * sqrt(w)) * level
frame -= End - start - X    at End -> LoopSt
```

- When there are not enough frames before `LoopSt`, the rest is taken after `End`
  ([sampPlaceFade()](../firmware/src/app/engine/preensamp/PreenSampParams.h#L277)). With less than 32 frames in all, for example a loop of
  the whole file, the crossfade is taken from the loop, which is then `X` frames shorter.
- `X` is at most half of the loop. When the loop is too long to stay in the stream
  buffers, it is also at most half a block, so that the next block can be read in time
  ([sampPlayedLoop()](../firmware/src/app/engine/preensamp/PreenSampParams.h#L296)).
- `level` keeps the volume constant. Two sides that are not alike need the `sqrt` law
  alone, but two sides in phase would be up to 3 dB too loud. 300 ms after the last
  change of the loop, the main loop measures how much they are alike, from -0.5 to 1
  ([measureFade()](../firmware/src/app/engine/preensamp/PreenSampEngine.cpp#L792)), and
  `level = 1 / sqrt(1 + 2 * alike * sqrt(w * (1 - w)))`.

It needs no other buffer: the streamer reads a loop that starts at `LoopSt - X`. If a
frame of the other side is missing, the sample is played without the crossfade. This
happens at the first turn of a loop of a few ms, before the first read of the card. When
`Start` is in the last 2048 frames of the file, what is before `Start` is not read: the
crossfade does not use it.

`Xfade` is saved in the preset as 0 (`Off`), 1 (256), 2 (128), 3 (512) or 4 (1024): the older
firmwares only had `No` (0) and `Yes` (1), and read the others as `Yes`. The presets saved
before Velo, Env2 and Lfo existed load with 256.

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
name of the take already in the field. Start and End go back to the whole
file. `Cancel` calls
`sampRecorderCancel()` + `sampRecorderShutdown()`, so the file is removed and the
page stays put.

| Encoder | Control |
|---|---|
| E1 | **Source**: `USB`, `Inst 1` to `Inst 6`, or `Mix` (all of them). The instruments that use PreenSamp are skipped: they are silent on this page. Not saved, `USB` at power-on |
| E2 | **Bars**: `Off` (at power-on), `1`, `2`, `4` or `8`. Not saved, and fixed during a take. See *Bars* |
| E3 | **Chan**: `Mono` (at power-on) or `Ster`. Not saved, and fixed during a take |

The name of the take, or of the next one, is on the right of the page title. It follows the highest
`RECnnnnn` of the card, up to `REC99999`. The `samples` folder is created at the
first take if the card does not have it.

**Meter and waveform.** They show the source as the recorder receives it, before
and during a take: the instrument after its volume, compressor and effects, but
before the pan and the reverb, or `Mix`. `Level` is the loudest peak of the last second;
`CLIP` means that the take is distorted. The waveform is grey while listening and
red while recording. A red vertical line shows where the drawing is. [updateRecordMonitor()](../firmware/src/app/engine/preensamp/EditorPreenSamp.cpp#L2197) draws them 25 times per
second and stores nothing.

**Mix.** It is the sum of the three stereo outputs, with the pan and the reverb, copied by
[recordInputPushMix()](../firmware/src/app/synth/record_input.c#L151) at the end of each audio block. The
instruments that use PreenSamp are silent on this page, so they are not in it, and neither is the
sound of USB. It is taken before the limiter of the outputs: instruments that are too loud together
give `CLIP`.

**Mono or stereo.** With `Chan` on `Ster`, the file has two channels, for USB and for an
instrument. An instrument is taken before its pan, so a mono engine gives the same sound on both
sides. With `Mono`, the two sides are mixed: half of the sum. The meter follows: in stereo it shows the
louder side, in mono the mix. The tap is always in stereo, and the recorder does the mix
([sampRecorderSetStereo()](../firmware/src/app/engine/preensamp/PreenSampRecorder.cpp#L602)). A stereo take writes
128 KB/s instead of 64. The longest take is about 8 min 44 s for both: 32 MiB in mono, 64 MiB in stereo.
After the take, `Stereo` is `On` if there are two voices for it, see *Stereo*.

**Bars.** The take is a loop of that many bars of the sequencer, and ends by itself:

- With the sequencer running, it waits for a bar: any bar for `1`, the bar 1 or 3 for `2`, the bar 1 for `4`
  and `8`. The page shows `WAIT BAR`.
- With the sequencer stopped, the disc starts it from the bar 1, after its count-in, and it is stopped at
  the end of the take, or by `Cancel`.
- With an external MIDI clock, the take waits for the start of the other machine.
- The sample is then loaded with `Loop` `On`, `LoopSt` at 0 and `Xfade` `Off`, and `Name` opens. The
  disc stops the take before its end, without these loop settings.

The sequencer marks the place of each bar in the tap ([recordInputMarkBar()](../firmware/src/app/synth/record_input.c#L257)),
and the recorder starts the file there ([findBar()](../firmware/src/app/engine/preensamp/PreenSampRecorder.cpp#L541)), to
one audio block (0.7 ms). The length comes from the tempo, as the sequencer plays it. With a MIDI clock, it is
measured between the marks. Do not change the tempo during a take. What still sounds at the end, like a
reverb, is cut: start the take while the sequencer runs, so the beginning has the tail of the previous pass.
From USB, the delay of the computer is not corrected.

**Start of a take.** With `Bars` `Off`, it waits for the first sound above -50 dB and keeps up to
1.5 ms before it.

**Conversion to 32 kHz.** The tap runs at 48 kHz for USB and at
`PREENFM_FREQUENCY` for an instrument. A 32-tap low-pass filter, built at boot by
[buildFir()](../firmware/src/app/engine/preensamp/PreenSampRecorder.cpp#L78), removes what is above 16 kHz: without it, the
bright sounds come back as false lower notes.

**Name sub-page.** A keyboard on the screen, see `NameEditor` in
[NameEditor.cpp](../firmware/src/app/ui/NameEditor.cpp): E2 and E3 choose a key, which is
written at the cursor at once, and E1 moves in the name. It is at the place of the waveform and the level meter, which come back when
the page is left. None of the buttons is a page selector:

| # | Button | Action |
|--:|--------|--------|
| 1 | Switch 1 | **Save**: rename the take, then open `Sound > Sample`. An empty name keeps `RECnnnnn` |
| 2 | Switch 2 | **Cancel**: delete the take, then back to the Record page |
| 3 | Switch 3 | **Clear**: replace the character at the cursor by a space. Long press: empty the name |
| 4 | Switch 4 | **Delete**: the character at the cursor, or the one before after the end of the name |
| 5 | Switch 5 | **Insert**: a space at the cursor |
| 6 | Switch 6 | **Type**: write the key and go to the next character, for the same letter twice |

Save and Cancel only act on the take just recorded. If its file could not be
loaded, the page opens on nothing, so another sample can never be renamed or
deleted by mistake.

`goBackToRecordPage()` only switches the page; `preparePage()` sees the page key
change and re-enters the Record page, which rebuilds its status lines, blink and
action buttons.

One status line at the bottom of the box of the waveform is owned by the page, in the
small font, see `setStatus()`: `WAIT USB` (the computer sends nothing), `WAITING` (no
sound yet), `REC m:ss` or `SD ERR` in green, followed by `DROP n` in red when the
tap lost frames during the current take. On the Name page it is above the buttons.

The page keeps the tap attached while it is open
([sampRecorderMonitor()](../firmware/src/app/engine/preensamp/PreenSampRecorder.cpp#L626)), so the meter works between the takes.

The browser scans `0:/samples` once with `f_opendir`/`f_readdir` (case-insensitive
`.wav` extension, up to `PREENSAMP_MAX_FILES` = 128 files), caches the names, and
`sampLoadSample(index)` builds the full path and calls the Phase 2/3 loader.
The cached list is then **sorted alphabetically** (shared `selectionSort()` in
`preen_lib/include/SelectionSort.h`, same algorithm as the bank listing), and the
current selection is re-mapped to the loaded file so a rescan does not move the
highlight. The browser **does not wrap**: E1 stops at the first/last sample.
The selected name is shown under E1 (first 5 chars, big font).

**Waveform instead of the live oscilloscope.** The PreenSamp engine returns
`wantsLiveOscillo() == false`, so `ScreenEditor::refreshOscilloBG()` disables the
live audio trace. `EditorPreenSamp::paintWave()` paints a static min/max
waveform (blue) of the **visible window** in a box of 200 x 106 pixels. What is before the
start and after the end is dark, and the loop has a lighter background. Each marker is a
line with a flag: **red = start**, **green = end**, **yellow = loop start** (when Loop is
`On`), and
the anchored marker (the zoom pivot) drawn 2 px wide. When the loop start is on the
start, the red line hides it. The shared Arp/Fx pages show the steps or the
effects at this place instead.

The whole box is painted at once by `paintCanvas()`, from the current state.
`requestWave()` asks for it, and does nothing when it is already waiting in the TFT queue.

The right of the page title shows the name of the sample and its length in seconds, see
`getPageInfo()` in
[EditorPreenSamp.cpp](../firmware/src/app/engine/preensamp/EditorPreenSamp.cpp).

**Sample view (zoom / scroll).** The view is state of the editor, never stored in
the preset: `zoomX10_` (10 = 1.0x), `viewStart_`, `viewAnchor_` (start,
end or loop start: the marker that was moved last; start at boot). When Loop is
turned `Off` while it is the loop start, the zoom goes back to the start marker.

- `viewFrames = frames × 10 / zoomX10_`; at 1.0x it is the whole file and
  `viewStart_` is forced to 0.
- **E6** zooms around the anchor: the anchor keeps its **exact screen column**
  (`viewStart = anchorFrame − anchorX × viewFrames / width`) and the window is
  clamped to the file, so only the file edges can move the cursor off its column.
  The view is never scrolled to reveal another marker: that would move the
  followed cursor, and zooming around a cursor that shifts is unusable.
- **E1/E2/E4** move a marker and make it the anchor. The window does not move while
  the marker stays inside it. When the marker leaves the window it re-enters from
  the **opposite edge**: leaving on the left puts it at the right edge, leaving
  on the right puts it at the left edge. The view thus scrolls by about one
  window per crossing, and the cursor sweeps across the plot.
- A new sample resets the view to 1.0x on the full file.

The overview (`int16_t overviewMin/Max[190]` plus `overviewStart`/`overviewFrames`
in `PreenSampSample`) covers the **visible window**, not the whole file, so the
plot keeps one column per pixel at any zoom. It is built **lazily by
`mainLoopTask()`** (thread mode), a few columns per call: for each column it seeks
to its first frame and reads at most 128 frames (no full-file pass), then paints the
columns incrementally so the UI never stalls. There is one column per pixel. When all
its frames are read, a column also takes the first frame of the next one, so that the
columns touch and draw a continuous line.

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
encoder detent, so turning E6 does not trigger a storm of SD reads.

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
- `getStorageMagic()` returns [PREENSAMP_PRESET_MAGIC](../firmware/src/app/engine/preensamp/PreenSampEngine.h#L17).

Blob layout (`maxSize` = `ALIGNED_PATCH_SIZE - 5` = 1019 bytes):

| Offset | Size | Content |
|---|---|---|
| 0 | 10 | `PreenSampParams` |
| 10 | 16 | `presetName` (13 chars, padded) |
| 26 | 136 | `TimbreSharedParams` |
| 162 | 13 | sample base name (`KICK.WAV`, NUL padded) |
| 175 | 20 | `PreenSampModParams`: Velo, Env2, Lfo, loop start. Starts with the tag `MOD1` |
| 195 | 20 | `PreenSampPositions`: markers in frames and length of the sample. Starts with the tag `POS1` |
| 215 | 8 | `PreenSampTuning`: Fine, Stereo and Gain. Starts with the tag `TUN1`, and is used only when `hasTuning` is set in `PreenSampModParams` |

Presets saved before Velo, Env2 and Lfo existed have no tag: they load with the
default values, which change nothing to the sound. An older firmware ignores
these blocks.

`Gain` replaces the `Level` of the older firmwares (0 to 200, 100 = 0 dB). `Level` is still
saved, up to +6 dB, and is converted when the preset has no gain or another one.

The positions of the markers are stored twice: as 14-bit fractions of the file in
`PreenSampParams` and `PreenSampModParams`, for the older firmwares, and as exact frames
in `PreenSampPositions`. The exact ones are used only when they agree with the
fractions: an older firmware that saves the preset again changes the fractions and may
leave the exact markers of another state behind. A preset without them loads with its
fractions, and `End` at its maximum becomes the real end of the file.

The sample is referenced **by base name**, not by index: the browser list is
rebuilt from the card on every boot, so an index would not survive. On load the
name is matched case-insensitively against the scanned list; when it is missing
the sample is cleared, the engine stays silent and the browser shows `-----`.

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
| RAM pressure | Four shared voices, 16-bit; a stereo one counts for two |
| FatFs reentrancy | All I/O in the main loop, serialized with storage |

## Out of scope

- Multisample / velocity layers / keyzones.
