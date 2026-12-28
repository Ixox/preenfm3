# PreenSamp — multi-timbral design

**Status: phases A–D done, phase E planned.** The sample state is per timbre,
every helper takes a sample index, the voice pool is shared and its size is
derived per timbre, and `Voices` is editable on `Sound → Sample` (E4). Only phase
E (sampler mode across all timbres, console fan-out) is left.

## Goal

A PreenSamp timbre keeps its own WAV, but the four stream voices are a **static
pool shared by all timbres**:

- one timbre may use all four voices,
- or two timbres two each,
- or four timbres one each,
- never more than four in total.

The voice count is not a new parameter: it is the existing per-timbre
`numberOfVoices` from the mixer state
([MixerState.cpp](../firmware/src/app/synth/MixerState.cpp)), which is already
stored in the mixer bank per timbre and already clamped by the framework. It
simply becomes visible and editable on the `Sound → Sample` page
([EditorPreenSamp.cpp:98](../firmware/src/app/engine/preensamp/EditorPreenSamp.cpp#L98)).

Selecting PreenSamp on a timbre takes **one** voice if one is free. If none is
free the timbre is **blocked**: the framework mutes it (`getMaxVoices() == 0`)
and the editor replaces the waveform with

```
All 4 voices are already taken.
Modify the voice allocation
in the Mixer
```

drawn by `drawVoicesBlocked()`
([EditorPreenSamp.cpp](../firmware/src/app/engine/preensamp/EditorPreenSamp.cpp)).
The banner is refreshed when the state flips, so lowering another timbre's count
in the Mixer clears it without leaving the page.

While blocked the timbre is fully inactive, not just silent:

- `PreenSampEngine::mainLoopTask()` releases any voice the timbre still holds,
  so its sample stops and its slots go back to the pool, and it skips preload
  maintenance (nothing to prepare for a sample that cannot play);
- `EditorPreenSamp::encoderTurned()` ignores every encoder, so the sample cannot
  be changed while it cannot be played;
- the browser row shows `-----` instead of a file name.

## Before phases A-C: one timbre owned everything

[PreenSampSample.h:77](../firmware/src/app/engine/preensamp/PreenSampSample.h#L77)
is a singleton (`sampData()`,
[PreenSampSample.h:123](../firmware/src/app/engine/preensamp/PreenSampSample.h#L123))
holding:

| Member | Used for |
|---|---|
| `preload`, `preloadStart`, `preloadFrames` | the 4 KiB resident window around the start pointer |
| `frames`, `sampleRate`, `channels`, `bitsPerSample`, `dataOffset` | the loaded WAV |
| `fileFramePos`, `fileOpen` | the streaming `FIL` (`sampFile`, [PreenSampSample.cpp:44](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L44)) |
| `voice[4]` | the four stream slots, two halves of 2048 frames each; each also carries `tailEnd`, the last frame a one-shot will play |
| `overviewMin/Max[160]` (int16) + window | the waveform, at full 16-bit resolution |
| `pendingStart`, `preloadDirty` | the debounced preload reload |

Everything else is global too: the overview `FIL`
([PreenSampSample.cpp:51](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L51)),
the browser list and current index
([PreenSampSample.cpp:1330](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L1330),
[:1332](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L1332)), the
sampler-mode flag and the borrowed staging.

Ownership used to be enforced by `sampOwnerTimbre` (deleted in phase B)
([PreenSampEngine.cpp](../firmware/src/app/engine/preensamp/PreenSampEngine.cpp)):
`noteOn()` silences the previous owner
([PreenSampEngine.cpp:363](../firmware/src/app/engine/preensamp/PreenSampEngine.cpp#L363)),
and only the owner's `mainLoopTask()` runs the maintenance and the stream task
([PreenSampEngine.cpp:818](../firmware/src/app/engine/preensamp/PreenSampEngine.cpp#L818)).
`getMaxVoices()` was a constant 4
([PreenSampEngine.h:77](../firmware/src/app/engine/preensamp/PreenSampEngine.h#L77));
it is now derived (see *Voice pool*).

## Voice pool

The pool is **derived**, never stored:

```
engineMax(t) = 4 − Σ numberOfVoices of the other timbres whose engine is PREENSAMP
```

`getMaxVoices()` returns `engineMax(t)`, so:

| Situation | `engineMax` | Result |
|---|---:|---|
| one timbre, nothing else | 4 | can grow to 4 |
| T1 = 3, T2 selects PreenSamp | 1 | T2 starts at 1, can grow to 1 |
| T1 = 4, T2 selects PreenSamp | **0** | **blocked** |
| T1 lowers 4 → 2 | T2 becomes 2 | no bookkeeping, the value follows |

`getMaxVoices() == 0` is already the framework's "engine is silent" convention:

- `Synth::buildNewSampleBlock()` skips such a timbre
  ([Synth.cpp:321](../firmware/src/app/synth/Synth.cpp#L321)),
- `Timbre::clampVoicesToEngineMax()` forces `numberOfVoices = 0`
  ([Timbre.cpp:444](../firmware/src/app/synth/Timbre.cpp#L444)),
- the mixer shows the timbre as muted.

So a blocked timbre costs nothing in the audio path; only the editor has to
explain why.

### Stereo voices take two places

A stereo voice counts for two in the pool:

```
places(t)    = 4 − Σ numberOfVoices × placesPerVoice() of the other PREENSAMP timbres
engineMax(t) = places(t) / 2 in stereo, but 1 when places(t) = 1; else places(t)
```

`placesPerVoice()` is a virtual of [SynthEngine.h](../firmware/src/app/synth/SynthEngine.h),
1 by default, also used by `Synth::reclampSharedVoices()`. For PreenSamp it is 2 only
when the timbre really plays in stereo. This is decided in the main loop by
[updateStereo()](../firmware/src/app/engine/preensamp/PreenSampEngine.cpp#L776): the file is stereo, `Stereo` is `On` and there are
two places. With one place the timbre plays one mono voice, so loading a stereo preset
never takes a voice from another timbre. It also lowers `numberOfVoices` when needed.

### Why the clamp is sequential, not derived

`getMaxVoices()` answers "what may this timbre use right now" from the *other*
timbres' current counts. That is correct in the steady state, but it cannot
resolve a stored state that already over-commits: with two stored values of 4,
each sees 4 taken by the other and both compute 0.

`Synth::reclampSharedVoices()`
([Synth.cpp:585](../firmware/src/app/synth/Synth.cpp#L585)) therefore walks the
timbres in order with a running total and caps each to what is left, then
`numberOfVoicesChanged()` is applied. The invariant "sum ≤ 4" holds after that,
and from then on the derived formula and the sequential one agree.

### Default 1 on selection

`Synth::mixerValueChanged()` sets `numberOfVoices = getEngineMaxVoices()` when the
engine changes
([Synth.cpp:697](../firmware/src/app/synth/Synth.cpp#L697)). Taking everything
free would be wrong. Add one virtual to
[SynthEngine.h](../firmware/src/app/synth/SynthEngine.h):

```c
virtual uint8_t initialVoiceCount() const { return getMaxVoices(); }
```

and use it at that one call site. Every other engine is unchanged; PreenSamp
returns `getMaxVoices() > 0 ? 1 : 0`.

## Four places for the samples

At most four timbres can use PreenSamp (`maxInstances`), so there is memory for four
loaded samples, not six: `PREENSAMP_PLACES`. A **place** is a `PreenSampSample` and its
`FIL`. The preload buffers are given apart, see *Four preload buffers*.

- `sampData(timbre)` gives the sample in the place of the timbre. Without a place, it
  gives a sample that is never loaded, so the timbre is silent.
- A timbre takes a place when it loads a sample
  ([takePlace()](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L210)): a free one, or the one of a timbre that has
  another engine now. A timbre that leaves PreenSamp keeps its place until then, so
  coming back does not read the card.
- What must survive is not in the place: the markers and settings are in the engine of
  the timbre, and the path of the sample is in `sampPaths`, one per timbre. Loading a
  sample without a place only remembers its path, and a preset can still be saved.
- `PreenSampEngine::mainLoopTask()` calls [sampEnsureLoaded()](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L253): when the
  timbre has lost its place, it takes one and loads the sample again, with the same
  settings.

## Four preload buffers

There is one preload buffer for each voice of the pool: a timbre that can play has one, or
two in stereo, and a timbre without voices has none. A stereo voice takes two places in
the pool, so four are always enough.

[sampSetPreloads()](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L481) is called
by the main loop of each timbre with the number it needs. When a buffer is missing because
another timbre has not given its own back yet, it is asked again at the next loop. A timbre
that has another engine loses its buffers when they are needed.

## Per-timbre sample, shared voice pool

`PreenSampSample` becomes an array of four (the places above), **without** its
`voice[]` member. The four stream slots stay a single shared pool:

```
sampPreload[4][2048]        int16   4 × 4 KiB   RAM_D1
sampStream[4][2][2048]      int16   32 KiB      RAM_D1   (unchanged)
voice[4]                    shared, each with uint8_t sample  ← new owner field
```

- `sampData(timbre)` replaces `sampData()`; every helper takes a sample index.
- `PreenSampVoiceState` gains `uint8_t sample;`, set when the slot is acquired
  ([sampVoiceAcquire()](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L726)).
- `sampReadFrame()` resolves the slot to its sample, then to that sample's
  preload.
- Maintenance and streaming move out of the engine and run **once per main
  loop**, through the engine descriptor's `mainLoop` hook next to the USB
  recorder, over all four slots. `sampStreamTask()` already orders voices by
  least lookahead, so it keeps working unchanged.
- `sampOwnerTimbre` and the "silence the previous owner" block are deleted;
  `noteOn()` just plays.
- `sampGlobalTask()`
  ([PreenSampSample.cpp:1230](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L1230))
  runs once per main loop from `preensampMainLoop()`
  ([PreenSampRegistration.cpp](../firmware/src/app/engine/preensamp/PreenSampRegistration.cpp)),
  called by `SynthEngineFactory::mainLoop()`: preload
  maintenance for every timbre, then one `sampStreamTask()` pass over
  the shared pool. It returns immediately in sampler mode.
- The browser list stays shared; the **current selection is per timbre**
  (`sampCurrentSample()`,
  [PreenSampSample.cpp:1436](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L1436),
  becomes `sampCurrentSample(timbre)`).
- `sampOverviewTask()`
  ([PreenSampSample.h:284](../firmware/src/app/engine/preensamp/PreenSampSample.h#L284))
  takes a sample index, and because the overview `FIL` is **shared** it must
  **close and reopen** that handle on the requested sample's path whenever the
  displayed timbre changes — otherwise one timbre's waveform is plotted from
  another's file.
- `notifyFileChanged()` reloads every timbre whose sample references the file.

### Editor state: per sample, except the gauge

Three accessors are global today and must be split carefully:

| Accessor | Becomes | Why |
|---|---|---|
| `sampLoadGeneration()` ([PreenSampSample.cpp:1632](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L1632)) | **per sample** | the editor compares it to detect a reload; a shared counter makes timbre 2 reloading refresh timbre 1's page |
| `sampCurrentSample()` | **per sample** | each timbre browses its own file |
| `sampLoadPeak()` / `sampLoadReset()` ([PreenSampSample.cpp:988](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L988)) | **stays global** | it measures SD read cost, a device-wide resource: `SD Load` shows the worst read of **any** timbre, which is what matters when four voices stream at once |

`loadMaxPercent` therefore stays a single shared value, updated by whichever
sample completes a half, and cleared once per display window.

## RAM

Measured on the current build (`arm-none-eabi-nm -S`):

```
sampInstance       0x358 = 856 B   .bss      (DTCMRAM)
sampFile           0x228 = 552 B   .ram_d2c
sampOverviewFile   0x228 = 552 B   .ram_d2c
sampPreload       0x1000 = 4 KiB   .ram_d1
sampStream        0x8000 = 32 KiB  .ram_d1
```

| Item | Today | Target | Region |
|---|---:|---:|---|
| Preload windows | 4 KiB | **16 KiB** | RAM_D1, **+12 KiB** |
| Stream halves | 32 KiB | 32 KiB | RAM_D1, unchanged (shared pool) |
| Sample state (4 × 856 B) | 856 B | 3 424 B | **DTCMRAM, +2 568 B** |
| `FIL` handles | 2 | **5** | RAM_D2C, **+1 656 B** |

The whole `PreenSampSample` struct — including the 16-bit overview arrays — lives
in DTCMRAM (`.bss`), not RAM_D1.

Resulting totals:

Measured after phase A (six sample slots at that time, now four, see *Four places for
the samples*):

| Region | Before | After phase A |
|---|---:|---:|
| DTCMRAM | 105 320 B (80 %) | 109 180 B (**83 %**) |
| RAM_D1 | 384 508 B (73 %) | 404 988 B (**77 %**) |
| RAM_D2 | 121 992 B (93 %) | 121 992 B (93 %) |
| RAM_D2B | 96 676 B (74 %) | 99 988 B (**76 %**) |
| RAM_D2C | 30 736 B (94 %) | 30 160 B (**92 %**) |
| FLASH | 757 946 B (39 %) | 759 986 B (39 %) |

Two placement decisions came out of the measurement:

- the six streaming `FIL`s went to **RAM_D2B** (30 KB free), not RAM_D2C: a
  `FIL` is CPU-only (`FF_FS_TINY == 0` keeps the sector window in `FATFS`), and
  RAM_D2C had no room for six more. Putting them in RAM_D2 took that region to
  95.6 %, over the 95 % budget threshold.
- the shared overview `FIL` stays in RAM_D2C, next to its chunk buffer, and is
  **reopened per sample** (see below).

RAM_D2C still holds the shared overview handle; it is the tightest region at
92 %, with ~2.6 KB free.

## Streaming capacity

Four independent readers at 16-bit mono ≈ 96 KB/s each = **384 KB/s**, against
the 1.12 MB/s measured in [preensamp.md](preensamp.md) Phase 0. The per-iteration
fill budget (`PREENSAMP_FILL_BUDGET_BYTES` = 8 KiB) is shared, so with four
voices playing each gets ~2 KiB per pass — the least-lookahead-first ordering
already handles that.

The preload stays **2048 frames per timbre** (64 ms at 32 kHz): it must outlast
a main-loop stall that starts exactly at note-on, and the worst measured
iteration is 36 ms (`sdprof`, `loop: max=36 ms`).

## Phases

Each phase ends with a build and a hardware check, so the firmware is usable at
every step.

| Phase | Content | Check |
|---|---|---|
| **A** ✅ | `PreenSampSample` per timbre, `sampData(timbre)`, helpers take a sample index. Behaviour still single-timbre. | one timbre plays and records as before |
| **B** ✅ | Shared voice pool with a sample owner per slot; one global maintenance/stream task from `preenfm3Loop()`; delete `sampOwnerTimbre`. | two timbres, different WAVs, both stream; `SD Load` sane |
| **C** ✅ | `getMaxVoices()` derivation, `initialVoiceCount()`, clamping on engine change and mixer load. | select PreenSamp on 4 timbres → 1 voice each; 5th impossible; T1=4 blocks T2 |
| **D** | Editor: blocked banner (done), per-timbre browser selection (done in phase A), `Voices` on `Sound → Sample` (still to do). | the numbers match the mixer and survive a mixer-bank reload |
| **E** | Sampler mode silences all four and borrows staging from slot 0; console/`notifyFileChanged` fan-out. | record while other timbres use PreenSamp |

## Two implementation notes

- Once maintenance and streaming move to `preenfm3Loop()`,
  `PreenSampEngine::mainLoopTask()`
  ([PreenSampEngine.cpp:818](../firmware/src/app/engine/preensamp/PreenSampEngine.cpp#L818))
  becomes empty and can be removed; `Timbre::mainLoopTask()` still forwards to it.
- `getMaxVoices()` is called from the audio ISR
  ([Synth.cpp:321](../firmware/src/app/synth/Synth.cpp#L321)), so the derived sum
  over the four timbres is evaluated roughly 16 times per block. That is a few
  dozen instructions — fine, but keep it a loop over a small fixed array and do
  not add anything heavier there.

## Risks

| Risk | Mitigation |
|---|---|
| RAM_D2C is nearly full (2 032 B free) | overview `FIL` shared; if a 4th stream `FIL` ever misses, move a DMA-visible buffer out of `.ram_d2c` (e.g. `sampHdrBuf`, the overview chunk) |
| Four concurrent `FIL` cursors | FatFs already supports several `FIL` per volume (the overview has its own today) |
| Four streams competing for the fill budget | least-lookahead-first ordering, per-voice budget already implemented |
| A stored mixer whose PreenSamp voices sum to more than 4 | `afterNewMixerLoad()` keeps the **stored** `numberOfVoices` and clamps it down ([Synth.cpp:618](../firmware/src/app/synth/Synth.cpp#L618)), so a stored 2 + 2 loads as 2 + 2. A sum above 4 is resolved by `reclampSharedVoices()` with a **running total in timbre order** (stored 4 + 4 gives 4 + 0): the plain derived formula would compute 0 for both and deadlock the pool |
| Preset compatibility | none: the sample name is already stored per timbre in the blob, and `numberOfVoices` lives in the mixer bank; `PSMP` keeps its layout |

## Not in scope

- more than four sample voices,
- sharing one WAV between timbres (each timbre loads and preloads its own copy).