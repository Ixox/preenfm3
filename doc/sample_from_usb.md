# Sampling from USB — design and implementation plan

> Status: **implemented** (Phases 7.1–7.3). Phase 7.0 (SD write validation) and
> Phase 7.5 (hardware verification) are still pending; nothing has been flashed
> yet.

This document describes how the PreenSamp engine becomes a **sampler**: it records
the audio the USB host sends to the preenfm3 and writes it to a WAV file in
`0:/samples`. Playback stays the existing PreenSamp path described in
[preensamp.md](preensamp.md); this document only adds capture.

The USB input tap is deliberately **generic**: the recorder is its first
consumer, but another engine can attach to the same stream and read the same
48 kHz frames without stealing the recorder's data.

## Scope and confirmed decisions

- **One recording at a time**, mono or stereo, 16-bit PCM, **32 kHz**.
- The file is a standard WAV written to `0:/samples/RECnnnnn.WAV`.
- **Maximum length: 16 M frames**, about 8 min 44 s: 32 MiB in mono (64 KB/s),
  64 MiB in stereo (128 KB/s).
- SD write speed is around **200 KB/s** (to be confirmed by the Phase 7.0
  4 KiB benchmark). A mono recording uses about 32% of that, a stereo one
  about 64%.
- USB input ring: **16 KiB** (4096 stereo frames, 85 ms at 48 kHz). It is always
  stereo; the recorder does the mix for a mono file.
- Entering the **Record** page stops PreenSamp playback and puts the engine in
  **sampler mode**. The recorder borrows 8 KiB of the existing 32 KiB voice
  stream area for its staging, so the staging is not new RAM. Leaving the page
  releases it and playback resumes.
- The common ring is therefore the **only new large allocation** (in RAM_D2).
- A new main-menu page **Sample** sits beside the existing **Sound** page
  (`Play` in the first versions).
- **Sample** has two buttons: **Name** and **Record**.
- Pressing **Record** starts capture; pressing **Record** again stops it.
  Leaving the Record page (another page, Menu or Edit) also stops it.
- When recording stops, the new file is rescanned and **loaded automatically**
  so it is ready to play when the Record page is left.
- **Name** opens the reusable name editor and renames the currently loaded
  sample in `0:/samples`.
- The host must play audio to the preenfm3 USB audio playback device. The
  firmware does not generate the input.

## Implementation status

| Item | State |
|---|---|
| Input of the recorder (`record_input.c`) | done, stereo ring owned by the consumer (16 KiB in PreenSamp) |
| 48→32 mono/stereo resampler + WAV writer (`PreenSampRecorder`) | done |
| Sampler mode (stop voices, borrow 8 KiB staging) | done |
| `NameEditor` in `firmware/src/app/ui` | done |
| `ScreenMenu` refactor onto `NameEditor` | done |
| PreenSamp `Sound` / `Record` menus, Name and Record pages | done |
| SD write validation | pending |
| Hardware verification | pending |

Deviations from the original plan:

- The temporary `sdbench` / `usbin` / `rec` console commands were **not** added:
  nothing can be flashed yet, so the recorder is exercised from the UI only.
- The playback menu is now `Sound` and the recording menu `Record` (main pages 0
  and 1). Arp/Fx is opened from `Sound`.
- The recorder can also record one instrument, and the tap, the resampler, the
  start of a take, the numbering and the Record page have changed since this plan:
  see [preensamp.md](preensamp.md) for how they work now.

## Why the tap is where it is

The host→device audio path already exists:

1. `usbAudioPlaybackDrain()` reads the TinyUSB OUT FIFO from the 1 kHz SysTick
   ([usb_audio_tx.c:275](../firmware/src/platform/usb/usb_audio_tx.c#L275),
   [preenfm3.cpp:302](../firmware/src/app/preenfm3.cpp#L302)).
2. `usbAudioPlaybackPush()` unpacks 2-channel frames to left-justified `int32`
   and writes the playback ring
   ([usb_audio.c:361](../firmware/src/app/synth/usb_audio.c#L361)).
3. `usbAudioPlaybackPull()` resamples 48 kHz → 47916 Hz for the DAC
   ([usb_audio.c:426](../firmware/src/app/synth/usb_audio.c#L426)).

The tap is step 2, for three reasons:

- It is the **native 48 kHz host stream**, before the device's 48 kHz → 47916 Hz
  resampler. Recording that and converting to 32 kHz is exact and does not
  depend on the playback resampler.
- It is **independent of the playback ring**. Even when the DAC ring is full and
  drops a frame, the recorder still sees it.
- It works in both USB audio modes (`2/2 24b` and `2/6 16b`) because
  host→device is always 2-channel.

It is **not** the USB capture path: capture is device→host (the synth output),
not the audio we want to sample.

## Generic USB input tap

New module: `firmware/src/app/synth/record_input.h/.c`.

### Ring

- Stereo `int16_t` frames (left, right), native 48 kHz. The mix to mono and the
  48→32 conversion are in the recorder.
- `REC_INPUT_RING_FRAMES = 4096` in `PreenSampRecorder.cpp` → **16 KiB**, 85 ms
  at 48 kHz. The ring is registered with `recordInputSetRing()` at boot, so a build
  without PreenSamp does not reserve it.
- 32-byte aligned, `.ram_d2`.
- One producer (`usbAudioPlaybackPush()`), several independent consumers.
- Overwrite-oldest ring:
  - The producer only writes `writePos`; it never touches consumer cursors.
  - Each consumer owns its `readPos` and `dropped` counter.
  - If a consumer falls behind by more than the ring size, it detects
    `writePos - readPos > N`, skips to `writePos - N`, and counts the lost
    frames.
  - A consumer **claims** frames (`readPos = r + n`) before copying them, so
    the producer cannot overwrite the range being copied until the ring wraps.
- Ordering: `volatile` cursors plus `__DMB()` after writing data and before
  advancing `writePos`, and after claiming and before copying.
- No cache maintenance for the ring: it is CPU-only and never handed to DMA.

### Ring sizing

The ring is a **stall buffer**, not an audio delay. A consumer that keeps up
reads near `writePos`; the ring size only says how far it may fall behind
before old frames are overwritten. The size is set by the longest main-loop
stall during which the recorder cannot drain it, not by the audio rate.

The input ring fills at 192 bytes/ms (48 kHz × 2 channels × 2 bytes). While the
Record page is active the PreenSamp stream task is stopped, so the SD bus only carries
the recorder's writes. With SD writes at ~200 KB/s, a 4 KiB write takes
~20.5 ms and the ring fills ~3.9 KiB. Add UI/TFT work (~1 KiB): the realistic
worst case is ~4.9 KiB.

| Ring | Stereo frames | Covers |
|---:|---:|---:|
| 8 KiB | 2048 | 43 ms |
| 16 KiB | 4096 | 85 ms |
| 32 KiB | 8192 | 171 ms |

**16 KiB is the default** (4096 stereo frames, 85 ms): 4x the ~20.5 ms write and
2.2x the worst measured stall (39 ms). 8 KiB covers 43 ms, just above that stall;
32 KiB is only useful for a card that stalls for hundreds of milliseconds and is
not expected here.

### Producer

`usbAudioPlaybackPush()` unpacks each packet into a small staging buffer and
commits it once, after the loop:

```c
if (i < tapCount) {
    tapFrames[2 * i] = (int16_t)((uint32_t)l >> 16);
    tapFrames[2 * i + 1] = (int16_t)((uint32_t)rr >> 16);
}
...
pbWrite = w;
if (tapCount > 0) {
    recordInputPushUsb(tapFrames, (uint32_t)tapCount);
}
```

- `tapFrames` is 144 stereo frames (576 B) in `.bss`, the largest packet the
  drain produces.
- One `recordInputPushUsb()` call per USB packet: one `__DMB()`, one
  `recordInputWrite` publish and one peak update, instead of per frame.
- `recordInputWantsUsb()` is checked **once per packet**, so an idle device
  does not even fill the staging buffer.
- The tap converts the left-justified `int32` to `int16` (`l >> 16`,
  `r >> 16`), so both USB audio modes produce the same format.
- The tap is independent of the playback ring: it runs even when the DAC ring
  is full and would drop the frame.

### Consumers

A consumer is identified by a small enum:

```c
enum {
    RECORD_INPUT_CONSUMER_RECORDER = 0,
    RECORD_INPUT_CONSUMER_COUNT
};
```

The recorder uses `RECORD_INPUT_CONSUMER_RECORDER`. Adding a consumer is one
enum value plus its own `recordInputAttach()`; each keeps its own cursor and drop
count, so a slow consumer can lose old frames without affecting the others.

### Ring storage

The ring buffer itself is **not** owned by `record_input.c`. Whichever
subsystem wants the tap provides the storage and registers it once at boot:

```c
bool recordInputSetRing(int16_t* ring, uint32_t frames);   // frames: power of two
```

With no ring registered the producer and every reader return immediately, so a
build without a consumer spends no RAM on the tap. The recorder keeps the ring
in `PreenSampRecorder.cpp` (16 KiB, `.ram_d2`) and registers it from the
PreenSamp descriptor's `initDsp` hook, which `SynthEngineFactory::initDsp()`
calls before USB audio starts.

### API

```c
bool     recordInputSetRing(int16_t* ring, uint32_t frames);   // boot only
void     recordInputAttach(int consumer);    // main loop only; resets cursor
void     recordInputDetach(int consumer);
uint32_t recordInputAvailable(int consumer);
uint32_t recordInputRead(int consumer, int16_t* dstStereo, uint32_t maxFrames);
uint32_t recordInputDropped(int consumer);
uint16_t recordInputPeak(bool stereo);       // UI input meter
bool     recordInputStreaming(void);         // a frame arrived recently
```

- `recordInputAttach()` is main-loop only. It sets `readPos = writePos` and clears
  the consumer's drop count, so a new recording starts from "now".
- `recordInputRead()` copies at most `maxFrames` stereo frames into `dstStereo`
  and returns the number copied. The caller compares
  `recordInputDropped()` before and after to detect gaps.
- `recordInputPeak()` is a decaying peak updated by the producer; the UI uses it
  for the Record page level: the louder side in stereo, the mix in mono.
- The ring is **48 kHz**. A consumer running at 47916 Hz must resample itself.
  The recorder resamples to 32 kHz (see below).

## 48 → 32 kHz conversion

The USB input is 48 kHz stereo; the file is 32 kHz, mono or stereo.

### Mix to mono

For a mono file, the recorder mixes each 48 kHz frame before resampling
([recordInputMix()](../firmware/src/app/synth/record_input.h#L97)):

```c
mono = ((int32_t)l + (int32_t)r) >> 1;
```

This matches the PreenSamp loader's own stereo→mono mix
([PreenSampSample.cpp:379](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L379)),
so a recorded file and a loaded stereo file behave the same way.

### Resample

The ratio is exactly **3:2**, which keeps the resampler simple:

- Q16 phase accumulator, step = `48000 / 32000 = 1.5`.
- Baseline: linear interpolation, same style as the rest of the firmware.
- Because the ratio is exact, the phase only takes two values (integer and
  half). A **2-phase polyphase FIR** can replace the interpolator later without
  changing the recorder API if linear downsampling aliases too much.
- Resampler state (`prev`, `cur`, `phase`) persists across main-loop calls.
- Output: `int16_t` mono or stereo, 32 kHz. Each channel has its own filter history.

### Drops

If the input ring reports dropped frames, the recorder:

1. resets the resampler state (the input timeline has a hole),
2. writes `dropped * 2 / 3` output silent frames, rounded, so the file timeline
   stays aligned,
3. increments a visible overrun counter.

The overrun counter is shown on the Record page; a healthy recording keeps it
at 0.

## WAV recorder

New module: `firmware/src/app/engine/preensamp/PreenSampRecorder.h/.cpp`.

### File format and naming

- Path: `0:/samples/REC00001.WAV`, `REC00002.WAV`, …
- 8.3-safe, 8-character base name, uppercase for the browser.
- 16-bit PCM, 32 kHz, **1 or 2 channels**.
- `blockAlign = 2 * channels`, `byteRate = 32000 * blockAlign`.
- Data size = `outputFrames * blockAlign`.
- Longest take: `16,777,216 frames / 32000 ≈ 524 s ≈ 8 min 44 s`.

Name discovery reuses `sampScanSamples()`
([PreenSampSample.cpp:1364](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L1364))
to find existing `RECnnnnn` names, then `f_stat()` to confirm the chosen name
is free. No second directory scanner is needed.

### 512-byte header

Sample data starts at offset 512, so FatFs can use direct multi-sector writes
instead of copying every chunk through its 512-byte window.

| Offset | Size | Content |
|---:|---:|---|
| 0 | 4 | `RIFF` |
| 4 | 4 | RIFF size = `504 + dataSize` |
| 8 | 4 | `WAVE` |
| 12 | 4 | `fmt ` |
| 16 | 4 | 16 |
| 20 | 2 | 1 (PCM) |
| 22 | 2 | 1 (mono) or 2 (stereo) |
| 24 | 4 | 32000 |
| 28 | 4 | 64000 |
| 32 | 2 | 2 |
| 34 | 2 | 16 |
| 36 | 4 | `JUNK` |
| 40 | 4 | 460 |
| 44 | 460 | zero padding |
| 504 | 4 | `data` |
| 508 | 4 | data size |
| 512 | … | PCM frames |

On stop, patch the RIFF size at offset 4 and the data size at offset 508, then
`f_close()`. The existing PreenSamp parser walks chunks, so `JUNK` is harmless.

### State machine

```
IDLE -> START_REQUESTED -> WAITING -> RECORDING -> STOP_REQUESTED -> IDLE
                                  \-> ERROR
```

- `start()` only sets a request; the task does the FatFs work in the main loop.
- `WAITING`: file is open, waiting for the first USB frame. The UI shows
  `WAIT USB`. If no frame arrives within ~10 s, stop and delete the empty file.
- `RECORDING`: drain ring → mix → resample → append to the WAV staging buffer →
  write.
- `STOP_REQUESTED`: drain remaining frames, flush staging, patch header,
  `f_close`, rescan, auto-load, return to `IDLE`.
- `ERROR`: `f_open`/`f_write` failure, card full, etc. Patch what was written if
  possible, close, show `SD ERR`.
- The maximum length is checked while recording; reaching it triggers a normal stop
  so the file is valid.

### Buffers and SD budget

- `FIL` + 512-byte header in `.ram_d2c` (DMA-accessible; ~1.1 KiB). RAM_D2C has
  ~3.1 KiB free and is configured non-cacheable for DMA
  ([main.c:751](../firmware/src/app/main.c#L751)).
- 4 KiB input staging + 4 KiB WAV staging **borrowed from `sampStream`**;
  no new RAM_D1 staging allocation (see
  [Sampler-mode RAM ownership](#sampler-mode-ram-ownership)).
- Write at most **one 4 KiB chunk per main-loop iteration**.
  - 32 kHz mono 16-bit = **64 KB/s** → one 4 KiB write every 64 ms; stereo =
    **128 KB/s** → one every 32 ms.
  - At the expected ~200 KB/s, a 4 KiB write takes ~20.5 ms; the card is busy
    about 32% of the time in mono, 64% in stereo.
  - The 16 KiB ring absorbs the write stall plus UI work; the PreenSamp stream
    task is stopped in sampler mode.
- RAM_D1 is write-through cacheable
  ([main.c:692](../firmware/src/app/main.c#L692)). Clean the WAV staging buffer
  with `SCB_CleanDCache_by_Addr()` before `f_write()` anyway; it is cheap and
  robust. The buffer is 32-byte aligned.
- All FatFs calls stay in the main loop. FatFs is not reentrant
  ([ffconf.h:276](../third_party/fatfs/ffconf.h#L276)), so the recorder is
  serialized with sampler streaming, preset I/O and the USB console.

### Errors and recovery

- `f_write()` short write or `FR_DENIED` → stop with `SD ERR`; patch the header
  with the bytes actually written and close.
- USB input absent for the whole `WAITING` window → delete the empty file.
- Host stops mid-recording → keep writing silence and show `NO IN`; the user
  stops. Trailing silence can be trimmed with the PreenSamp Start/End markers.
- Leaving the Record page while `WAITING` or `RECORDING` → stop and close
  cleanly.

### Auto-load

After a successful close:

1. `sampInvalidateSamples()` and `sampScanSamples()`,
2. find the new file by name,
3. `sampLoadSample()` so the new file is loaded and shown
   ([PreenSampSample.cpp:1459](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L1459)),
4. rebuild the waveform overview as usual.

`sampLoadSample()` writes the 4 KiB preload and the sample metadata, not the
borrowed 8 KiB staging area. The engine's stream task is gated in sampler mode,
so auto-load is safe while the page is still active. Playback is allowed when
the Record page is left.

Raise `PREENSAMP_MAX_FILES` from 32
([PreenSampSample.h:220](../firmware/src/app/engine/preensamp/PreenSampSample.h#L220))
to 64 so recordings do not silently fall off the browser list.

## Sampler-mode RAM ownership

Entering the Record page must stop the PreenSamp engine before the recorder touches
the voice stream area. The engine keeps its 4 KiB preload window; the recorder
borrows the first 8 KiB of the 32 KiB `sampStream` array for its two staging
buffers.

### Borrowed layout

`sampStream` is `PREENSAMP_MAX_VOICES * 2 * PREENSAMP_STREAM_HALF` int16 frames
([PreenSampSample.cpp:36](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L36),
[PreenSampSample.h:24](../firmware/src/app/engine/preensamp/PreenSampSample.h#L24)),
4 × 2 × 2048 × 2 B = **32 KiB**:

| Range | Size | Owner while sampler mode is active |
|---|---:|---|
| `sampStream + 0` | 4 KiB | Recorder 48 kHz stereo input staging |
| `sampStream + 4 KiB` | 4 KiB | Recorder 32 kHz WAV staging: 2048 mono or 1024 stereo frames |
| `sampStream + 8 KiB` | 24 KiB | Unused |

Both staging buffers are 32-byte aligned. The 4 KiB preload
([PreenSampSample.cpp:33](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L33))
is **not** borrowed; it stays with the engine so a cancelled recording can
resume the previous sample immediately.

### Entering sampler mode

`sampEnterSamplerMode()` (main loop only):

1. sets a global sampler-mode flag,
2. asks every PreenSamp engine to release its voices,
3. waits for **two audio blocks** using a counter incremented at the end of
   `voicesNextBlock()`
   ([PreenSampEngine.cpp:484](../firmware/src/app/engine/preensamp/PreenSampEngine.cpp#L484)),
   with a short timeout,
4. marks all voice windows invalid (`fillHalf = -1`, `active = false`),
5. returns the borrowed staging pointer.

While the flag is set:

- `PreenSampEngine::noteOn()` ignores notes
  ([PreenSampEngine.cpp:363](../firmware/src/app/engine/preensamp/PreenSampEngine.cpp#L363)),
- `PreenSampEngine::voicesNextBlock()` releases any remaining voice and returns
  silence,
- `PreenSampEngine::mainLoopTask()` skips `sampMaintenanceTask()` and
  `sampStreamTask()`
  ([PreenSampEngine.cpp:818](../firmware/src/app/engine/preensamp/PreenSampEngine.cpp#L818),
  [PreenSampSample.cpp:1289](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L1289),
  [PreenSampSample.cpp:1242](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L1242)).

The two-block wait guarantees the audio ISR is no longer reading the stream area
before the recorder writes it. If the counter does not advance within the
timeout, entering sampler mode fails and the UI reports an error rather than
risking audio corruption.

### Leaving sampler mode

`sampExitSamplerMode()` (main loop only):

1. stops any active recording, closes the file (auto-loading the partial
   recording), and releases the staging,
2. invalidates every voice window so the first new note refills from SD,
3. clears the flag.

Playback then resumes normally. If a recording was auto-loaded, it is ready to
play.

### Safety rules

- No sample load or stream refill may write `sampStream` while the flag is
  set. `sampLoadWav()`
  ([PreenSampSample.cpp:529](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L529)),
  `sampLoadSample()` and `sampReloadCurrent()`
  ([PreenSampSample.cpp:1613](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L1613))
  only touch the preload and metadata, which is safe; the stream task is gated.
- A preset/mixer load that changes the sample must happen after the Record page
  is left. Leaving the page stops recording and exits sampler mode first.
- A MIDI note arriving while the page is active is dropped. There is no queue:
  the user plays again after leaving.
- The common USB ring is **not** borrowed. It is filled by the USB producer
  before and during sampler mode, so it must remain a separate allocation.

## Generic name editor

The MENU screen already has a text-entry interaction, but it is **not reusable**
as a component. It is the `MENUTYPE_ENTERNAME` path inside `ScreenMenu`:

- the buffer is `FullState::name[13]` and the cursor is
  `FullState::menuSelect`
  ([Menu.h:148](../firmware/src/app/ui/Menu.h#L148)),
- encoder 0 selects the character and encoder 3 changes it
  ([ScreenMenu.cpp:901](../firmware/src/app/ui/ScreenMenu.cpp#L901)),
- buttons 1–4 insert space / `0` / `A` / `a`, button 5 advances, button 0 saves
  ([ScreenMenu.cpp:1131](../firmware/src/app/ui/ScreenMenu.cpp#L1131)),
- the character helpers are private (`changeCharSelect`
  [ScreenMenu.cpp:926](../firmware/src/app/ui/ScreenMenu.cpp#L926),
  `copyAndTransformString`
  [ScreenMenu.cpp:1632](../firmware/src/app/ui/ScreenMenu.cpp#L1632),
  `moveExtensionAtTheEnd`
  [ScreenMenu.cpp:1610](../firmware/src/app/ui/ScreenMenu.cpp#L1610)),
- the name is drawn at a fixed position inside
  `ScreenMenu::displayMenuState`
  ([ScreenMenu.cpp:1684](../firmware/src/app/ui/ScreenMenu.cpp#L1684)),
- the commit action is a `switch` on menu states.

It is coupled to `ScreenMenu`, `FullState`, `MenuState`, the fixed draw
position and the menu button semantics, so `EditorPreenSamp` cannot call it.

### Firmware-only component

Put the component in the firmware UI folder:

- `firmware/src/app/ui/NameEditor.h`
- `firmware/src/app/ui/NameEditor.cpp`

The firmware build globs `firmware/src` recursively
([CMakeLists.txt:5](../firmware/CMakeLists.txt#L5)), so no CMake edit is needed.
`firmware/src/app/ui` is already on the firmware include path
([CMakeLists.txt:129](../firmware/CMakeLists.txt#L129)), so `ScreenMenu` and
`EditorPreenSamp` can include `"NameEditor.h"`.

The bootloader does not compile `firmware/src`, so this component never enters
the bootloader flash image. It depends on `TftDisplay`, `TFT_COLOR` and standard
C; keeping it limited to those types makes it reusable across firmware screens.

Proposed API:

```cpp
enum class NameEditorMode : uint8_t { Text, File };
enum class NameEditorResult : uint8_t { Editing, Saved, Cancelled };

struct NameEditorTheme {
    TFT_COLOR background;
    TFT_COLOR text;
    TFT_COLOR selectedText;
    TFT_COLOR selectedBackground;
    TFT_COLOR buttonBackground;
    TFT_COLOR buttonText;
    TFT_COLOR buttonTextInactive;
    TFT_COLOR secondaryButtonText;
    TFT_COLOR mutedButtonText;
    uint8_t x;
    uint16_t y;
    uint16_t buttonY;
    uint8_t buttonDy;
};

class NameEditor {
public:
    void begin(char* buffer, uint8_t length, NameEditorMode mode,
               const NameEditorTheme& theme);
    void cancel();
    bool isActive() const;
    NameEditorResult encoderTurned(int encoder, int ticks);
    NameEditorResult buttonPressed(int button);
    void draw(TftDisplay* tft) const;
    const char* text() const;
    uint8_t cursor() const;
};
```

- The caller owns `buffer` and provides `length` editable characters (8 for an
  8.3 sample base name, 12 for preset names).
- `Text` mode preserves the current printable ASCII 32..127 set.
- `File` mode restricts to `A-Z`, `0-9`, `-`, `_` and space, and uppercases.
  The host appends the fixed extension.
- `encoderTurned`: encoder 0 moves the cursor; encoder 3 changes the selected
  character.
- `buttonPressed`: 0 = Save, 1 = space, 2 = `0`, 3 = `A`, 4 = `a` (or `A` in
  file mode), 5 = next character (copying the current character, as today).
- `draw` paints the name field and the six bottom buttons; the host draws the
  page header and background.

### Refactor `ScreenMenu`

- Add a `NameEditor nameEditor_` member.
- On entering a `MENUTYPE_ENTERNAME` state, call
  `nameEditor_.begin(fullState->name, 8 or 12, Text, themeAdapter)`.
- Forward encoder 0/3 and buttons 0..5 to the editor.
- On `Saved`, run the existing commit switch; on `Cancelled`, go back.
- Replace the name drawing block with `nameEditor_.draw(tft_)`.
- Keep `copyAndTransformString()` and `moveExtensionAtTheEnd()` in `ScreenMenu`
  as host helpers; the component only edits the base text.

### PreenSamp Name page

- Add a `NameEditor nameEditor_` and a 9-byte `nameBuffer_` to `EditorPreenSamp`.
- The Name page is an `EditorPageState` under the Sample menu.
- On page entry, if a sample is loaded, copy the base name of
  `sampLoadedSampleName()`
  ([PreenSampSample.cpp:1588](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L1588))
  into `nameBuffer_` (strip `.WAV`), and call
  `begin(nameBuffer_, 8, File, sampTheme)`.
- If no sample is loaded, show `-----` and ignore the edit keys.
- Forward encoder 0/3 to the editor. Buttons 0 and 2..5 are remapped onto the
  editor's indices; button 1 opens the Record page. Menu/Edit cancels.
- Save workflow:
  1. trim trailing spaces and append `.WAV`,
  2. reject an empty or unchanged name,
  3. `f_stat()` the target; if it exists, show `EXISTS` and stay,
  4. stop all PreenSamp voices and wait two audio blocks (reuse the sampler-mode
     stop helper, without borrowing the stream area),
  5. `sampClearCurrent()` closes the sample and overview files
     ([PreenSampSample.cpp:1620](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L1620)),
  6. `f_rename("0:/samples/OLD.WAV", "0:/samples/NEW.WAV")`,
  7. rescan and reload the renamed sample
     ([PreenSampSample.cpp:1364](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L1364),
     [PreenSampSample.cpp:1459](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L1459)).
- Capture the old `0:/samples/OLD.WAV` path before step 5; `sampClearCurrent()`
  clears the loaded path.
- All FatFs calls stay in the main loop. `f_rename()` must not run while the
  sample file is open or streaming.

### Memory

- `NameEditor` state: ~32 B in `.bss`.
- PreenSamp name buffer: 9 B.
- `ScreenMenu` reuses the existing `FullState::name[13]`, so no extra buffer
  there.
- Flash: ~1–2 KiB in the firmware image only; the bootloader binary is
  unchanged.

## UI

### Main menu

The existing `Sound` menu stays at page 0
([EditorPreenSamp.cpp:161](../firmware/src/app/engine/preensamp/EditorPreenSamp.cpp#L161)).

Add:

- page 1: **Sample** menu with two bottom buttons:
  - **Name** — edits the base name of the currently loaded sample.
  - **Record** — opens the Record page and starts capture.

**Arp/Fx** is no longer on the main menu: it is button 5 of **Sound**.

The bottom row becomes: `Sound`, `Record`.

### Record page

- Entering the page stops PreenSamp playback and enters **sampler mode**: note-on is
  ignored and the voice stream area is borrowed for staging.
- No encoder parameters for v1.
- Big status: `READY` / `WAIT USB` / `REC` / `STOP` / `NO IN` / `SD ERR`.
- The status is two fixed-width small lines at `(60, 240)` and `(60, 252)`:
  state/duration, then `DROP n` (always shown, including 0). Padding to a fixed
  width prevents a shorter status from leaving a stale tail from the previous
  one.
- Elapsed time `MM:SS`, computed from output frames / 32000.
- Input level bar driven by `recordInputPeak()`.
- Small overrun counter (`DROP n`) if the ring overflows.
- The existing `SD Load: x%` indicator stays on the Sound pages; on the Record
  page it is replaced by the record status
  ([EditorPreenSamp.cpp:1656](../firmware/src/app/engine/preensamp/EditorPreenSamp.cpp#L1656)).
- `slowTick()` only reads volatile recorder state and queues TFT actions; it
  must not touch the SD card.
- `drawAlgorithm()` can paint the record status/level in the waveform area.

### Name page

- Edits the base name of the currently loaded sample; the `.WAV` extension is
  fixed and not editable.
- If no sample is loaded, shows `-----` and ignores the edit keys.
- Uses the generic `NameEditor` (see
  [Generic name editor](#generic-name-editor)):
  - encoder 0 selects the character,
  - encoder 3 changes the character,
  - the **Save** button (bottom-left) saves,
  - the **Rec** button opens the Record page,
  - the next buttons insert space / `0` / `A`,
  - the last button advances to the next character.
- The **Rec** button is **not** swallowed by the editor: the Record page must
  stay reachable from the Name page. The other buttons are remapped onto the
  editor's own indices. Menu/Edit cancels.
- Save workflow:
  1. trim trailing spaces and append `.WAV`,
  2. reject an empty or unchanged name,
  3. reject an existing target (`EXISTS`),
  4. stop all PreenSamp voices and wait two audio blocks (reuse the sampler-mode
     stop helper, without borrowing the stream area),
  5. `sampClearCurrent()` closes the sample and overview files
     ([PreenSampSample.cpp:1620](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L1620)),
  6. `f_rename()` inside `0:/samples`,
  7. rescan and reload the renamed sample
     ([PreenSampSample.cpp:1364](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L1364),
     [PreenSampSample.cpp:1459](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L1459)).
- Errors (`EXISTS`, `ERR`, `NO SAMPLE`) stay on the page; the editor remains
  open.

### Button behavior

- Press **Record** from the Sample menu: enter the Record page (stop playback,
  enter sampler mode) and start.
- Press **Record** again: stop.
- Press another bottom button, **Menu** or **Edit**: stop, release the staging,
  exit sampler mode and leave the page.
- After stop, rescan and load the new file automatically. It is ready to play
  when the page is left.
- **Name** page: edit the current sample's base name; Save renames the file and
  reloads it. Menu/Edit cancels.

The button handling lives in `EditorPreenSamp::buttonPressed()`
([EditorPreenSamp.cpp:1474](../firmware/src/app/engine/preensamp/EditorPreenSamp.cpp#L1474)).
The recorder request functions are called from the main loop, never from the
audio ISR.

## Main-loop integration

The recorder is reached through the PreenSamp engine descriptor's `mainLoop`
hook, which `SynthEngineFactory::mainLoop()` calls once per `preenfm3Loop()`
pass, after the per-timbre `mainLoopTask()` loop
([preenfm3.cpp:203](../firmware/src/app/preenfm3.cpp#L203)):

```c
SynthEngineFactory::mainLoop();   // -> preensampMainLoop() -> sampRecorderTask()
```

The main loop already runs `usbTask()` then `preenfm3Loop()` in `main()`
([main.c:228](../firmware/src/app/main.c#L228)). The recorder service is global,
so it is independent of which timbre owns the PreenSamp engine and of the editor's
page lifetime. The v1 UI policy still stops it when the Record page is left; the
service can keep running in the background later if that policy changes.

Order and budget:

1. `midiDecoder.processAsyncActions()`
2. per-timbre engine `mainLoopTask()` — in sampler mode it returns without
   maintenance or streaming, so there are no PreenSamp SD reads
3. `SynthEngineFactory::mainLoop()` — `sampRecorderTask()` (one 4 KiB WAV write
   maximum) then `sampGlobalTask()`
4. UI work

During normal playback the loop can see an 8 KiB PreenSamp read. During sampler mode
the only audio I/O is the recorder's 4 KiB write, which is why the recording
ring can be 16 KiB (85 ms). The editor's waveform overview build is paused in sampler
mode too, so it adds no SD reads during recording.

## Memory budget

Measured from the current ELF (after the feature was implemented):

| Region | Used | Left |
|---|---:|---:|
| RAM_D1 | 384,508 / 524,288 B (73%) | ~136 KiB |
| RAM_D2C | 30,736 / 32,768 B (94%) | ~1 KiB |
| DTCMRAM | 103,960 / 131,072 B (79%) | ~26 KiB |
| RAM_D2 | 121,992 / 131,072 B (93%) | ~8 KiB |
| RAM_D2B | 96,676 / 131,072 B (73%) | ~33 KiB |
| FLASH | 741,538 / 1,966,080 B (38%) | ~1.2 MiB |

RAM_D1 grew by the ring (368,124 → 384,508 B at the time of the measurement,
with a 16 KiB stereo ring; the ring is in RAM_D2 now). RAM_D2C is now
the tightest region at ~1 KiB free; adding another FatFs handle would need the
`FIL` count reviewed.

### Detailed RAM consumption

| Item | Region | Size | Cost |
|---|---|---:|---|
| Common USB input ring (stereo) | RAM_D2 | 16,384 B | **new** |
| Ring cursors, drops, peak, flags | `.bss` | ~32 B | **new** |
| Recorder 48 kHz stereo input staging | borrowed `sampStream` | 4,096 B | reused |
| Recorder 32 kHz WAV staging | borrowed `sampStream` | 4,096 B | reused |
| Recorder state + resampler | `.bss` | ~64 B | **new** |
| `NameEditor` state + PreenSamp name buffer | `.bss` | ~40 B | **new** |
| Tap staging (`tapFrames`, 144 stereo frames) | `.bss` | 576 B | **new** |
| Recorder `FIL` | RAM_D2C | ~552 B | **new** |
| WAV header buffer | RAM_D2C | 512 B | **new** |
| PreenSamp preload window (unchanged) | RAM_D1 | 4,096 B | existing |
| PreenSamp voice stream area (unchanged) | RAM_D1 | 32,768 B | existing, borrowed in sampler mode |
| Optional other-engine reader | `.bss` / RAM_D1 | ~0.5–1 KiB | only if used |

**Net new RAM: 16 KiB in RAM_D2 + ~1.1 KiB in RAM_D2C + ~90 B in `.bss`.**

The 8 KiB recorder staging is not additional: it is the first 8 KiB of the
existing 32 KiB `sampStream` array
([PreenSampSample.cpp:36](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L36)).
The 4 KiB preload
([PreenSampSample.cpp:33](../firmware/src/app/engine/preensamp/PreenSampSample.cpp#L33))
stays with the engine.

The 32 KiB `sampStream` area is still 32 KiB; only
8 KiB of it is used while sampler mode is active.

### Per-engine cost

- PreenSamp playback engine: **0 new bytes**; its 36 KiB of buffers already exist.
- PreenSamp sampler/recorder: the 8 KiB borrowed staging above.
- Another engine that reads USB input: ~0.5–1 KiB for its own FIFO and 48→47916
  resampler, only if it uses the tap.

Flash cost is roughly 5–8 KiB for the new tap, recorder and UI code; the
firmware has ample flash headroom.

## Phases

### Phase 7.0 — SD write benchmark and sizing

Temporary console command, similar to the old `sdbench`:

- Write a 1 MB file in 2/4/8 KiB chunks; measure total throughput, per-chunk
  min/avg/max, and `f_close()` time. The expected write speed is ~200 KB/s, so
  a 4 KiB chunk should take ~20.5 ms.
- Optionally repeat while reading a large WAV through the PreenSamp streamer to
  measure bus interaction; recording itself runs with streaming stopped.
- Size the ring from the measured worst stall: `stall_ms × 192 B/ms × 1.5`,
  rounded up to a power of two. 16 KiB is 4096 stereo frames = 85 ms.
- Remove the command after recording the numbers.

**Exit:** measured write throughput and worst stall; chosen ring/chunk sizes.

### Phase 7.1 — Generic USB input tap

- Add `record_input.h/.c`, ring, consumer cursors, peak, streaming flag.
- Call `recordInputPushUsb()` from `usbAudioPlaybackPush()`.
- Add a temporary console command to dump `available`, `dropped`, `peak`,
  `streaming`.
- Build/flash and confirm the tap sees host audio without disturbing playback.

**Exit:** host audio reaches the ring at 48 kHz; playback and USB MIDI are
unaffected.

### Phase 7.2 — Resampler and WAV recorder service

- Add `PreenSampRecorder` with start/stop/task, file naming, 512-byte header,
  48→32 mono resampler, staging, header patch, 32 MiB cap, error handling.
- Add sampler mode: stop all PreenSamp voices, gate note-on/streaming, wait two audio
  blocks, borrow the first 8 KiB of `sampStream` for staging, and invalidate
  voice windows on exit.
- Drive it first from a temporary console command (`rec 5` = record 5 seconds)
  before any UI.
- Pull the WAV from the SD card and verify: 32000 Hz, 16-bit, mono, correct
  duration, no gaps.

**Exit:** a valid 32 kHz mono WAV is written to `0:/samples` and loads/plays in
the PreenSamp engine.

### Phase 7.3 — Generic name editor and UI

**7.3a — Extract the name editor into `firmware/src/app/ui`:**

- Add `firmware/src/app/ui/NameEditor.h` and
  `firmware/src/app/ui/NameEditor.cpp`. The firmware build globs them, so no
  CMake edit is needed.
- Move the MENU text-entry interaction into the component: cursor selection,
  character change, space/0/A/a shortcuts, next-character, save/cancel.
- Refactor `ScreenMenu` to use it for create/rename preset, mixer and sequence
  names. No behaviour change.
- Keep the component firmware-only; do not add it to `preen_lib`, so the
  bootloader binary is unchanged.

**7.3b — Sample/Name/Record pages:**

- Add the Sample main menu, Name page, Record page, status/time/level display.
- The Name page edits the loaded sample's 8.3 base name and renames the file.
- Enter sampler mode when the Record page is opened; leave it when the page is
  left.
- Implement start/stop/leave behavior.
- Move Arp/Fx to page 2.
- Update [navigation_page_tree.md](navigation_page_tree.md).

**Exit:** MENU create/rename flows still work; the PreenSamp Name page renames a
recording and reloads it; press Record, play host audio, press Stop, the new
sample appears and plays.

### Phase 7.4 — Integration and polish

- Verify entering the Record page stops PreenSamp streaming and that the SD bus only
  carries the recorder's writes; check overruns and UI responsiveness.
- Handle card full / write failure / no USB input / quick start-stop.
- Auto-load the new sample; raise `PREENSAMP_MAX_FILES` to 64.
- Remove temporary console commands.
- Update this document and [usb_audio.md](usb_audio.md).

**Exit:** no build warnings, memory report checked, docs updated.

### Phase 7.5 — Hardware verification

- Build and check the memory report.
- Flash when requested.
- Host test: play a 48 kHz tone to the preenfm3, record, stop, pull the WAV,
  inspect with `soxi`/Python.
- Play the recorded sample across the keyboard; check pitch, loop and
  streaming.
- Record a real musical phrase and listen for gaps.
- Test USB audio `Off`, no host stream, SD full, and leaving the page
  mid-recording.
- Enter the Record page while notes are held; verify the voices stop, MIDI
  notes are ignored, and leaving the page resumes playback.
- Verify no stale audio is heard after leaving (voice windows invalidated).
- MENU: create and rename preset, mixer and sequence names; verify identical
  behaviour after the refactor.
- PreenSamp Name page: rename a recording; check the file on SD, browser list,
  auto-reload and playback.
- Test empty, unchanged, existing, lower-case and 8-character names.
- Test rename while the sample is playing; verify voices stop and no stale
  audio.
- Test Name with no sample loaded.
- Drive the UI with `scripts/read_state.sh` and
  [navigation_page_tree.md](navigation_page_tree.md).

## Files to touch

Paths are relative to the repository root; firmware sources live under
[firmware/src](../firmware/src).

| File | Change |
|---|---|
| `firmware/src/app/synth/record_input.h/.c` | New generic tap ring + consumer API |
| `firmware/src/app/synth/usb_audio.c` | Call `recordInputPushUsb()` from `usbAudioPlaybackPush()` |
| `firmware/src/app/ui/NameEditor.h/.cpp` | Reusable firmware-only text/name editor |
| `firmware/src/app/ui/ScreenMenu.h/.cpp` | Refactor MENU create/rename to the shared `NameEditor` |
| `firmware/src/app/engine/preensamp/PreenSampRecorder.h/.cpp` | New WAV recorder + 48→32 mono resampler || `firmware/src/app/engine/preensamp/EditorPreenSamp.h/.cpp` | Sample menu, Name/Record pages, status display, enter/leave sampler mode, rename workflow |
| `firmware/src/app/engine/preensamp/PreenSampSample.h/.cpp` | Sampler-mode flag, 8 KiB borrow from `sampStream`, invalidate voice windows, rename/close helper, raise `PREENSAMP_MAX_FILES` to 64 |
| `firmware/src/app/engine/preensamp/PreenSampEngine.h/.cpp` | Gate note-on, voice rendering and stream task while sampler mode is active |
| `firmware/src/app/preenfm3.cpp` | Call `SynthEngineFactory::mainLoop()` in the main loop |
| `doc/navigation_page_tree.md` | Add Sample/Name/Record navigation |
| `doc/usb_audio.md` | Document the input tap |

The firmware build globs sources recursively
([CMakeLists.txt:5](../firmware/CMakeLists.txt#L5)), so new firmware files need
no CMake edit. `preen_lib` is untouched.

## Risks and mitigations

| Risk | Mitigation |
|---|---|
| SD write stalls longer than the ring | 16 KiB covers 85 ms, more than twice the worst measured 39 ms stall; 32 KiB fallback |
| Recording while the PreenSamp engine streams | Prevented by sampler mode: entering the Record page stops `sampStreamTask()`, so the SD bus only carries the recorder's writes |
| Overview builder reads SD during recording | Pause `EditorPreenSamp::mainLoopTask()` overview building in sampler mode; resume on exit |
| Audio ISR reads the borrowed stream area | Gate `noteOn`, `voicesNextBlock` and `mainLoopTask`; wait two audio blocks after entering sampler mode before writing staging |
| Stale voice data after leaving the page | Invalidate all voice windows on exit; the first new note refills from SD |
| Preset/sample load while staging is borrowed | Leave the Record page first; auto-load only touches the preload, and the stream task is gated |
| MENU rename regression after refactor | Keep behaviour identical; test preset/mixer/sequence create and rename |
| Renaming an open or playing sample | Stop voices, wait two blocks, `sampClearCurrent()` before `f_rename()` |
| Target name exists / invalid 8.3 | File-mode character filter, `f_stat()`, show `EXISTS` |
| `f_rename()` failure | Reload the old sample and show `ERR` |
| Bootloader flash impact | None: `NameEditor` lives under `firmware/src/app/ui` and is not compiled by the bootloader |
| FatFs reentrancy | All recording I/O in the main loop, serialized |
| DMA/cache on the WAV buffer | 32-byte aligned borrowed `sampStream` staging, `SCB_CleanDCache_by_Addr()` before `f_write()` |
| USB audio off / host not streaming | `WAIT USB` state + timeout; delete the empty file |
| Power loss mid-recording | Optional periodic header patch every ~10 s; otherwise the file is recoverable up to the last patch |
| Browser file cap | Raise `PREENSAMP_MAX_FILES` to 64; use `f_stat()` to avoid name collisions |
| 48→32 aliasing | 32-tap low-pass filter |

## Out of scope

- Renaming files other than the currently loaded sample.
- Bootloader integration; the name editor is firmware-only.
- Recording the internal synth output (USB capture path).
- More than one simultaneous recording.
- Background recording with a global `REC` indicator after leaving the page.
