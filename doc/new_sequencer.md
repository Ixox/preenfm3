# New sequencer — design

Redesign of the preenFM3 sequencer: replace the **Seq / Step** modes with a
page-tab screen, fix the grid resolution, move the sequence length to the
**sequence** (not the instrument), and add per-step **gate** and **probability**.

This document is the implementation plan: target behaviour, data model, the
playback algorithm, the UI layout and the file-level changes. Nothing is
implemented yet.

## Why

The current sequencer
([ScreenSequencer](../firmware/src/app/ui/ScreenSequencer.cpp)) has two modes
(`SEQ_MODE_NORMAL`, `SEQ_MODE_STEP`) selected by bottom buttons and reuses the
same six encoders for different things per mode. That leaves no room for
per-step expression, groove or editing helpers.

Two structural problems:

- **Grid resolution is accidental.** The step index is `timer >> 4` with
  `MAX_PER_BEAT = 256` ([Sequencer.h:33](../firmware/src/app/midi/Sequencer.h#L33)),
  i.e. 16 steps per beat = **64 steps per bar** (1/64 notes). That is 4× finer
  than a usual 16th-note sequencer.
- **Length is per instrument.** `instrumentTimerMask_[6]`
  ([Sequencer.cpp:316](../firmware/src/app/midi/Sequencer.cpp#L316)) is shared by
  the live-recorded sequencer and the step sequencer. It belongs to the
  **sequence** (12 of them, [Sequencer.h:27](../firmware/src/app/midi/Sequencer.h#L27)).

## Hard constraint: the 4-bar master timeline

The master timeline is a **12-bit counter**: `0..4095` ticks, where
`256` ticks = 1 beat and `1024` ticks = 1 bar
([Sequencer.cpp:205](../firmware/src/app/midi/Sequencer.cpp#L205),
[Sequencer.cpp:220](../firmware/src/app/midi/Sequencer.cpp#L220)). It wraps
every **4 bars**, for both the internal and the external clock.

Consequences:

- A sequence can be at most **4 bars** long. This is fine: a 16-step/bar,
  4-bar pattern = 64 steps, the classic groovebox length.
- Because the loop is done with `timer & mask`, the loop length must be a power
  of two, i.e. **1, 2 or 4 bars** (1024 / 2048 / 4096 ticks). 3 bars is not
  supported (already the case today, see
  [Sequencer.cpp:88](../firmware/src/app/midi/Sequencer.cpp#L88)).

Arbitrary step lengths (polymeters) are a later phase and need per-instrument
running counters; they are **out of scope** for Phase 1.

## Two sequencers today: keep both?

The firmware already contains **two independent sequencers**, both per
instrument and both saved in the same bank record.

### `stepNotes` — the step grid

`StepSeqValue stepNotes[20][128]` (20 480 B, `.ram_d3`), defined at
[Sequencer.h:56](../firmware/src/app/midi/Sequencer.h#L56):

| byte | meaning |
|---|---|
| `values[0]` | gate 0..100 + bit 7 = tie continuation (`STEP_TIE_BIT`) |
| `values[1]` | probability 0..100 (0 = 100 %) |
| `values[2]` | velocity |
| `values[3..5]` | up to 3 notes |

- Quantised to steps, supports **chords** and **ties**.
- 20 sequences; each instrument picks one via `instrumentStepSeq_[t]`.
- Edited on the STEPS page; also filled by step recording
  (`insertNote()` when the STEPS page is visible, then `stepRecordNotes()`).

### `actions` — the live recorder

`SeqMidiAction actions[2048]` (16 384 B, `.ram_d3`), defined at
[Sequencer.h:42](../firmware/src/app/midi/Sequencer.h#L42):

| field | meaning |
|---|---|
| `when` | tick position (2 bits measure + 2 bits beat + 8 bits) |
| `nextIndex` | linked-list pointer to the next event |
| `actionType` | `NONE` / `NOTE` / `CC` / `CLEAR` |
| `param1` | note number |
| `param2` | velocity |

- One **linked list per instrument** (`actions[instrument * 2]` is the head).
- Tick-accurate: records exactly what was played, no quantisation.
- Filled by `Synth::noteOn()` → `insertNote()` while recording
  ([Sequencer.cpp:545](../firmware/src/app/midi/Sequencer.cpp#L545)).
- Only `SEQ_ACTION_NOTE` is ever written today; `CC`/`CLEAR` are unused.

### Comparison

| | `actions` | `stepNotes` |
|---|---|---|
| Kind | event list, tick-accurate | step grid, quantised |
| Layout | linked list, 8 B/event, 2048 shared | 12 × 256 × 8 B |
| Per instrument | own chain | picks one of 20 sequences |
| Notes per entry | 1 | up to 6 (3 soon) |
| Chords / ties | no | yes (`unique`) |
| Length | per instrument (new) | per sequence |
| Editing | play + record | STEPS page |
| UI today | `SEQ_MODE_NORMAL` | `SEQ_MODE_STEP` |

### Is having both a good design?

**Yes in principle** — they serve two real, different needs: programmed parts
(drums, bass) on the grid, and unquantised performance capture in `actions`.
Most grooveboxes offer both (Elektron, Deluge, MPC). Because they are
per-instrument, "909 on the grid + live lead on another track" already works.

**Decision: keep both (option A).** The current implementation is two
half-features; the problems and how each is addressed:

1. **They share the loop length** (both use `instrumentTimerMask_[instrument]`),
   so a 1-bar grid loop and a 4-bar live take cannot coexist on one instrument.
   *Fix:* give `actions` its own per-instrument length
   (`actionsBars_[NUMBER_OF_TIMBRES]`, 1/2/4) and its own cached mask. UI: the
   **Track page `LIVE` state** sets it per track (see
   [Track page](#track-page-button-1)).
2. **They stack silently.** *Fix:* make the layers **visible** — the TRACK row
   shows `S` (step sequence active) and `L` (live take active) next to `R`/`M`.
   Mixing both is a feature (layering), but it must be observable. Removing a
   layer already has a primitive: `Sequencer::clear(instrument)` empties the
   live take and `stepClearAll()` the grid, so no new "layer enable" state is
   needed.
3. **`actions` is one global event pool.** *Kept on purpose*: a single pool is
   simpler than per-instrument budgets. Dropping 64/bar pays for growing it from
   2048 to **3072** events (see [RAM budget](#ram-budget)), ~6 minutes of dense
   playing. The only caveat remains that a very busy instrument can exhaust it
   for the others, which the memory indicator already surfaces.
4. **Two UIs** were the reason for the Seq/Step mode split. *Fix:* the page-tab
   redesign removes the split; recording becomes a per-instrument property
   (`R` on the TRACK page), not a screen mode.
5. **No bridge between them.** *Not required for A.* A "quantise this live take
   into the grid" action is a nice-to-have, deferred to an optional phase.
6. **`unused` padding byte.** *No action.* `SeqMidiAction` is
   `uint16 when + uint16 nextIndex + 3 × uint8` = 7 bytes, which the compiler
   pads back to 8 for alignment, so removing the field saves nothing. Packing
   the struct would save 2 KB of 16 KB at the cost of unaligned accesses — not
   worth it.

## Data model

### Timing constants (unchanged)

| Name | Value | Meaning |
|---|---|---|
| `MAX_PER_BEAT` | 256 | ticks per beat |
| beats/bar | 4 | |
| ticks/bar | 1024 | `256 * 4` |
| master range | 4096 | 4 bars |

### Resolution

Per sequence, steps per bar ∈ `{16, 32}` (default **16**). It maps to a right
shift of the tick counter:

| Resolution | shift | ticks/step | steps for 1/2/4 bars |
|---|---|---|---|
| 16 | `>> 6` | 64 | 16 / 32 / 64 |
| 32 | `>> 5` | 32 | 32 / 64 / 128 |

**64 steps/bar is dropped.** At 194 px of grid it would be 3 px per cell, which
is not editable, and the 4-bar master timeline caps the useful length anyway
(see [Hard constraint](#hard-constraint-the-4-bar-master-timeline)). Fast rolls
are covered by ratchets (Phase 4) instead.

Dropping 64 halves the maximum steps per sequence (256 → **128**), which is what
frees the RAM used below for more sequences and a bigger live-recording pool.
Old 64/bar patterns are approximated at 32/bar on load
(see [Storage](#storage)).

### Sequence length

Per sequence, in **bars** ∈ `{1, 2, 4}` (default **4**). Derived values:

```
stepsPerBar   = resolution
ticksPerStep  = 1024 / stepsPerBar        // 64 or 32
loopTicks     = bars * 1024               // 1024 / 2048 / 4096
timerMask     = loopTicks - 1             // power of two - 1
lengthSteps   = bars * stepsPerBar        // <= 128
```

New per-sequence arrays in `Sequencer`
([Sequencer.h](../firmware/src/app/midi/Sequencer.h)):

```cpp
uint8_t sequenceBars_[NUMBER_OF_STEP_SEQUENCES];        // 1, 2 or 4 (0 -> default 4)
uint8_t sequenceResolution_[NUMBER_OF_STEP_SEQUENCES];  // 16 or 32 (0 -> default 16)
```

`instrumentTimerMask_[6]` stays but becomes **derived/cached**: recomputed from
`instrumentStepSeq_[instrument]` whenever the sequence, its length or its
resolution changes (see [Playback](#playback)). This keeps the hot loop
branch-free (still an array lookup + `&`).

### Live-take length (the `actions` layer)

The `actions` layer (live recording) gets its **own** length, so it no longer
shares the step sequence's loop. Per instrument, in bars ∈ `{1, 2, 4}`
(default 4):

```cpp
uint8_t  actionsBars_[NUMBER_OF_TIMBRES];        // 0 -> default 4
uint16_t actionsTimerMask_[NUMBER_OF_TIMBRES];   // derived cache, bars*1024-1
```

Both masks are recomputed in `recomputeInstrumentTimers()`. Playback uses
`instrumentTimerMask_[i]` for the step grid and `actionsTimerMask_[i]` for the
live take, so a 1-bar grid loop can run under a 4-bar live take on the same
instrument.

Live recording has no resolution of its own: it is stored tick-accurate, so
only its loop length matters.

### Sequence slots

There are **20 sequences**, and **any sequence can be assigned to any
instrument**. `instrumentStepSeq_[t]` holds the sequence index (`0..19`) used by
instrument `t`; nothing ties sequence numbers to instruments.

- The SEQ page's sequence-number encoder selects `1..20` freely.
- `setInstrumentStepSeq()` accepts `0..19`.
- The default mapping is `instrumentStepSeq_[t] = t` (instrument 1 → sequence 1,
  instrument 2 → sequence 2, …), and the remaining sequences (7–20) start
  unused. Two instruments may even share one sequence (a "unison" pattern),
  which is harmless and sometimes useful.
- Copy/paste operates on the instrument's current sequence.
- `stepSeqActivated_[20]` grows with the count; it is 1 byte per sequence.

Because the assignment is free, a **pattern** is a saved copy of the whole
6-instrument assignment (see [PATTERN page](#pattern-page-button-5)).

### Per-step data

`StepSeqValue` ([Sequencer.h:56](../firmware/src/app/midi/Sequencer.h#L56)) is
8 bytes. Reduce the note slots from **5 to 3** (3 simultaneous notes per step is
enough) to free bytes for expression:

```
values[0]  gate         0..100   (bit 7 = tie continuation, STEP_TIE_BIT)
values[1]  probability  0..127   (0 = 100%, otherwise 1..100 scaled)
values[2]  velocity     1..127
values[3]  note 1
values[4]  note 2
values[5]  note 3
values[6]  micro-timing (reserved, later phase)
values[7]  ratchet      (reserved, later phase)
```

The step size is unchanged (8 bytes). Reducing to 3 notes also fixes a latent
out-of-bounds read: the playback loops test `values[3 + n]` with `n < 6`, i.e.
up to `values[8]` past the 8-byte union
([Sequencer.cpp:358](../firmware/src/app/midi/Sequencer.cpp#L358)).

### Why this byte order

The order is chosen from **what old firmware ever wrote**:

| byte | old meaning | safe for new use? |
|---|---|---|
| `[0]`, `[1]` | never written | always 0 in old files |
| `[2]` | velocity | keep |
| `[3..5]` | notes 1–3 | keep |
| `[6]`, `[7]` | notes 4–5 | may contain note data |

- **Gate and probability (Phase 2) live in `[0]`/`[1]`**, bytes that are always
  0 in old files, so they work on old patterns with **no migration step**.
- **Micro-timing and ratchet (Phase 4) live in `[6]`/`[7]`**, the bytes freed by
  dropping notes 4–5; they become meaningful only when the note count drops.

**Migration requirement:** an old file with 4 or 5 notes per step has note data
in `[6]`/`[7]`. After the switch those bytes would be read as micro-timing and
ratchet → wrong playback. The v2→v3 load must therefore **explicitly zero
`values[6]` and `values[7]`** for every step (those notes are intentionally
dropped), while leaving `[0]`/`[1]` as they are (0 → gate full, probability
100 %).

Accessors to add in `Sequencer`:

```cpp
uint8_t stepGate(int seq, int step);          // values[0]
uint8_t stepProbability(int seq, int step);   // values[1]
void    setStepGate(int seq, int step, uint8_t g);
void    setStepProbability(int seq, int step, uint8_t p);
```

`insertNote()`'s cap `stepNumberOfNotesOn_ < 5`
([Sequencer.cpp:518](../firmware/src/app/midi/Sequencer.cpp#L518)) becomes `< 3`.

## Playback

### Recompute the cached mask

```cpp
void Sequencer::recomputeInstrumentTimers() {
    for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
        int seq = instrumentStepSeq_[i];
        uint8_t bars = sequenceBars_[seq] ? sequenceBars_[seq] : 4;
        instrumentTimerMask_[i] = (uint16_t)(bars * 1024 - 1);
        instrumentShift_[i] = shiftForResolution(sequenceResolution_[seq]); // 6/5/4
    }
}
```

Call it from `setInstrumentStepSeq()`
([Sequencer.cpp:780](../firmware/src/app/midi/Sequencer.cpp#L780)),
`setSequenceBars()`, `setSequenceResolution()` and after loading a state.

### Step index and loop

In [`mainSequencerTic()`](../firmware/src/app/midi/Sequencer.cpp#L257) the
loop math is unchanged (`current16bitTimer_ & instrumentTimerMask_[i]`), only
the mask now comes from the sequence. The step index in
[`processActionBetwen()`](../firmware/src/app/midi/Sequencer.cpp#L358) uses the
per-instrument shift instead of the hard-coded `>> 4`:

```cpp
uint8_t currentIndex = endTimer >> instrumentShift_[instrument];
...
uint8_t previousIndex = (currentIndex - 1) & (instrumentTimerMask_[instrument] >> instrumentShift_[instrument]);
```

At 32/bar `instrumentShift_` is 5 and at 16/bar 6.

### Gate

A note is held until the next step retriggers or the step ends. With gate, the
note must be released `gate` fraction of the step after it starts. Per
instrument:

```cpp
uint16_t instrumentGateOffTimer_[NUMBER_OF_TIMBRES]; // absolute tick of the pending note-off
bool     instrumentGatePending_[NUMBER_OF_TIMBRES];
```

When a step starts a note, compute
`gateTicks = ticksPerStep - (gate * ticksPerStep / 100)` (gate 0 = full step, so
no early off) and set `instrumentGateOffTimer_[i] = stepStartTick + gateTicks`.
In the tick loop, before processing the next step, if
`currentTick >= instrumentGateOffTimer_[i] && instrumentGatePending_[i]`, send
the note-offs and clear the flag.

### Ties

A step is a **tie continuation** when bit 7 of `values[0]` is set *and* its
`values[3..5]` are the same as the previous step's: the note keeps sounding
instead of being retriggered. `stepRecordNotes()` sets the bit on every step of
a multi-step entry except the first; editing a step (`changeCurrentNote()`)
clears it so the edited note attacks. Gate is independent of the tie: the gate
byte's low 7 bits carry the percentage, so gate 0 with no tie bit is a full-step
note.

### Probability

Decide once per step trigger:

```cpp
// stable per (sequence, step, pass) so tracks don't all drop together
uint32_t h = hash32(seq * 256 + step, passCounter);
bool play = probability == 0 || (h % 100) < probability;
```

If `!play`, skip the note-on and remember the step did not sound
(`instrumentStepSounded_[i] = false`) so the following note-off is not sent for
a note that never started.

## UI

### Global layout

The screen is 240×320. Bottom buttons 1–6 become **page tabs** (like the
editor), the encoders edit the current page.

```
┌────────────────────────────────────────┐ y=0
│ SEQ Seq 03                     42%     │  header, 21px
├────────────────────────────────────────┤ y=22
│ 4:1                            Int 120 │  above beat bar (y=50)
│ ▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐ │  beat bar (y=62)
│                                        │
│            PAGE CONTENT                │  y=72..262
│                                        │
├────────────────────────────────────────┤ y=266
│ [ TRACK  ] [ STEPS  ] [ GROOVE ]       │  tabs row 1 (y=270)
│ [ SEQ    ] [ PATT   ] [ HELP   ]       │  tabs row 2 (y=299)
└────────────────────────────────────────┘ y=320
```

- Header: `SEQ`, sequence name, memory %.
- **Bar:beat** (`4:1`) sits just above the beat bar on the left, and the clock
  (`Int 120` / `Ext`) just above it on the right (y=50).
- The active tab is drawn highlighted (yellow background); the others dark.
- A **short press of the `SEQUENCER` key** toggles play/stop; a **long press**
  stops and rewinds.

### Navigation: pages and the bottom bar

There is no separate HOME level: the sequencer always shows one page. The six
bottom buttons are:

| Button | Content |
|---|---|
| 1 | **Track** — multi-state `SEQ / MUTE / SOLO` (indicator below) |
| 2 | **SEQ** — sequence editor, multi-state `N/V/G` ↔ `P/M/R` (indicator below) |
| 3 | **Edit** — multi-state `Groove / Patt / Seq` (indicator below) |
| 4 | **Play** — bordered button, big-font char 129, red when running / grey when stopped; short press = play/stop, long press = stop + rewind |
| 5 | dynamic bordered button: **REC toggle** on the Track page (char 130, red when armed / grey off), **delete** on the SEQ page (char 131, red), **mode switch** on the Pattern and Groove pages (char 132, white when the top block is active, yellow when the bottom block is active) |
| 6 | **Help** — bordered button |

Pressing a page tab selects that page; pressing the **already-active** Track,
SEQ or Edit tab **cycles its state** (editor style). The Edit tab selects one
of the three edit pages (`Groove`, `Patt`, `Seq`) via its state. Each of those
pages has the same shape: a **top block** and a **bottom block**, each with a
header line, and two rows of `label` + `value` cells.

`MENU` goes to the synth menu (there is no intermediate level).

The multi-state tabs use a small indicator below the button: **yellow** for the
active state segment, **dark yellow** for the others. Adding states to another
tab is a per-tab change in `drawBottomButton()` plus its encoder handler.

### TRACK page (button 1) — multi-state tab

Instrument list, one row per timbre, with status. The Track tab is a **4-state
button** with an indicator below it: `SEQ / LIVE / MUTE / SOLO` (default `SEQ`).
Pressing the Track tab while it is already active cycles the state **forward**;
holding Track and pressing SEQ cycles it **backward**. The state decides what
encoders 1..6 do to tracks 1..6:

- `SEQ`: assign the track's sequence, 1..20 (turn right/left to step). This is
  the **only** place the instrument→sequence association is edited from, and it
  writes through to the current pattern.
- `LIVE`: cycle the live-take length `1 → 2 → 4 → 1` (`actionsBars_`). In this
  state the `-<n>` after the record glyph is highlighted.
- `MUTE` / `SOLO`: turn right = on, turn left = off.

Live **recording is not a tab state** any more. It is toggled by the dynamic
**button 5** (big-font char 130): red when the current instrument is armed,
grey when off. Recording is **exclusive** (at most one instrument armed) and
**follows the current instrument**: switching instruments moves the arm to the
new one. Incoming MIDI notes are recorded into the **current instrument**
regardless of their channel.

The row is highlighted for the current track; `Prev/Next` select it.

A **`pattern:`** indicator at the top of the page shows the current pattern
number and name (`pattern: 01 Main`), **left-aligned** and all in small chars.
The instrument rows start below it.

```
┌────────────────────────────────────────┐
│ SEQ Seq 03                     42%     │
├────────────────────────────────────────┤
│ 4:1                            Int 120 │
│ ▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐ │
│                                        │
│ pattern: 01 Main                       │
│                         Seq Live Mix   │
│ 1 Bass       03-4  R-4    MS     ▐     │
│ 2 Lead       07-2  R-2    M-     ▐     │
│ 3 Pad        01-4  -      --     ▐     │
│ 4 909        12-1  -      --     ▐     │
│ 5 --         05-1  -      M-     ▐     │
│ 6 --         05-1  -      M-     ▐     │
│                                        │
│ [ TRACK  ] [ SEQ    ] [ Edit   ]       │
│ [ Play   ] [        ] [ Help   ]       │
└────────────────────────────────────────┘
```

- `SEQ` state: E1..E6 set each track's sequence (1..20), writing through to the
  current pattern.
- `LIVE` state: E1..E6 cycle the live-take length (1/2/4); the `-<n>` after the
  record glyph highlights.
- `MUTE` state: E1..E6 mute/unmute per track.
- `SOLO` state: E1..E6 solo/unsolo per track (any solo mutes the others).
- Button 5 (char 130): toggle recording for the current instrument.
- Each row shows: timbre name (first **5** chars, then char 126 if longer),
  **`<seq>-<bars>`** (e.g. `03-4` = sequence 3, 4 bars), then the **record
  glyph + live-take length** (`R-4`, red when armed), then the **`M`/`S`** flags,
  then the vertical meter.
- The sequence **number** takes the active-flag colour while the Track tab is in
  `SEQ` mode (where the encoders edit it), and **dark gray** otherwise. The
  trailing `-<bars>` length always stays **dark gray**.
- `M` = muted (white when on), `S` = soloed (yellow when on); when off, the
  letter of the currently-selected state is highlighted `GRAY`, the other is
  `GRAY_DARK`.
- The record glyph's `-<n>` is the live-take length (`actionsBars_`); the
  `<seq>-<n>` bars is the step-sequence length.

### SEQ page (button 2)

This is the main editing page. We **do not copy the current page verbatim**: the
visual language stays (velocity blocks, yellow cursor, `Note/Velo` readout at the
bottom), but the grid geometry is redesigned because the resolution is now
variable (16/32/64 steps per bar) instead of hard-coded to 64.

What the current page does
([ScreenSequencer.cpp:244](../firmware/src/app/ui/ScreenSequencer.cpp#L244)):

- 4 rows × 64 columns, 3 px per step, one row per bar.
- One block per run of tied steps (same note, continuation bit set), block
  colour = `COLOR_BLUE` or `COLOR_CYAN_LIGHT` (chord).
- 4 px yellow cursor above the row.
- `Note:` and `Velo:` readout for the cursor step at the bottom.
- No playhead, no gate, no probability.

What we keep: blocks, tied-note grouping, cursor, bottom readout, chunked
refresh, **step recording from MIDI** (see [Adding notes](#adding-notes)). What
we add: adaptive cell width, adaptive row height (no empty rows), velocity as
block height, playhead, gate indicator, probability dimming, per-row playhead,
`Gate:` readout.

#### Geometry

Screen 240×320. The grid height is **shared by the bars that actually exist**:
a 1-bar sequence uses the whole height for one tall row, a 4-bar sequence uses
four short rows. No space is wasted on inactive bars.

Fixed constants:

| Name | Value | Meaning |
|---|---|---|
| `Y_START_SEQ` | 72 | top of the sequencer body |
| `X_START_STEP` | 28 | left edge of the grid |
| grid width | 194 | `X_START_STEP .. 222` |
| `GRID_TOP` | 127 | top of the first row |
| `GRID_BOTTOM` | 247 | bottom of the last row |
| `GRID_H` | 120 | `GRID_BOTTOM - GRID_TOP` |
| `CURSOR_H` | 4 | cursor bar height |
| `GAP` | 10 | vertical room for cursor + gap per row |

Derived per sequence (`bars` ∈ 1/2/4):

```
rowH      = GRID_H / bars          // 120 / 60 / 30
barH      = rowH - GAP             // 110 / 50 / 20  (max velocity height)
cellW     = 194 / resolution       // 12 / 6 / 3
rowOf(st) = st / resolution        // 0 .. bars-1
colOf(st) = st % resolution
x(st)     = X_START_STEP + colOf(st) * cellW
rowTop(r) = GRID_TOP + r * rowH
baseline(r) = rowTop(r) + barH
```

| Bars | `rowH` | `barH` (max block) | Rows on screen |
|---|---|---|---|
| 1 | 120 | 110 | 1 tall row |
| 2 | 60 | 50 | 2 rows |
| 4 | 30 | 20 | 4 rows |

So a short sequence gets a much higher-resolution velocity display (110 px
instead of 20 px), which is the main reason not to draw empty rows.

Changing the length (SEQ page E2) re-lays out the grid: the redraw is a full
grid refresh (status 21..10).

#### Adding notes

There are two ways to put notes into a step, and both must be kept:

1. **Step recording from MIDI** (the current behaviour). While the STEPS page is
   active, playing the keyboard records into the step(s) under the cursor:

   ```
   MIDI note-on  -> Synth::noteOn      -> Sequencer::insertNote(v>0)   accumulate
   MIDI note-off -> Synth::noteOff     -> Sequencer::insertNote(v=0)   last one:
                                          ScreenSequencer::newNoteEntered()
                                            -> stepRecordNotes()  write steps
                                            -> stepCursor_ += stepSize_  advance
   ```

   Chord support: up to 3 notes are accumulated before the last note-off writes
   them together (`tmpStepValue_`, capped at 3 after the note reduction).
   `stepRecordNotes()` writes the same value into every step covered by the
   cursor, so a cursor of 4 records a 4-step-long note (tie). This is exactly how
   the current page records, see
   [`Sequencer::insertNote()`](../firmware/src/app/midi/Sequencer.cpp#L515) and
   [`ScreenSequencer::newNoteEntered()`](../firmware/src/app/ui/ScreenSequencer.cpp#L807).

   Notes are always written into the **instrument shown** on the page
   (`stepCurrentInstrument_`), regardless of which MIDI channel they came from.

2. **Encoder edit** — E4 transposes the note of the cursor step(s)
   (`changeCurrentNote`). On an empty step it creates a note, so a sequence can
   be built entirely without a keyboard. E5 sets velocity, E6 sets gate.

Both paths must keep working after the redesign. The routing lives in the
screen, not in `Sequencer`: `ScreenSequencer::isStepRecording()` is true only
while the sequencer screen is visible **and** the STEPS page is active, so a
note can never be written into the grid from another page or another screen.
The partial chord is flushed by `Sequencer::cleanCurrentState()`, called on every
tab change and on every synth-mode change.

#### Cell rendering (per resolution)

The block is drawn from `baseline - blockH` to `baseline`, where
`blockH = 1 + (velocity * (barH - 1)) / 127` (1 .. `barH`). Because `barH`
depends on the number of bars, a 1-bar sequence shows velocity with 110 px of
range and a 4-bar one with 20 px.

| Resolution | `cellW` | Block width | Gate indicator | Note text |
|---|---|---|---|---|
| 16 | 12 | 10 | yes | no (bottom line) |
| 32 | 6 | 4 | yes (1 px) | no |

- **Empty step**: nothing (or a 1 px dot on the baseline).
- **Single note**: solid block, `COLOR_BLUE`.
- **Chord (2–3 notes)**: `COLOR_CYAN_LIGHT` (as today).
- **Tied run** (consecutive steps that continue the same note): one block
  spanning the run, as today.
- **Probability < 100 %**: draw the block in `COLOR_GRAY_LIGHT` instead of blue
  so "may not play" is visible at a glance.
- **Gate**: a **1 px `COLOR_ORANGE` line 2 px above the top of the block**, at
  **all resolutions**, whose width is the *sounding* length
  (`blockW - gate*blockW/100`). Gate is a **percentage 0..100**: 0 (full) draws
  the full block width, 100 draws the shortest marker (staccato). Editing
  the gate redraws only that 1 px line plus the readout (no full-row refresh).

#### Row vertical layout (per bar row)

Blocks grow up from the baseline; the gate line sits above the block:

```
 gate line .......... blockTop - 3     (1 px orange, width = sounding length)
 gap ................ 2 px
 block top .......... baseline - blockH - 1
 block bottom ....... baseline - 2
 baseline ........... baseline         (1 px white)
 beat ticks ......... baseline + 1 .. +3   (1 px wide, at each beat)
 cursor ............. baseline + 3 .. +6   (CURSOR_H = 4)
```

Block height reserves 4 px at the top of the row so the gate line always fits
(`blockH = 1 + velocity * (barH - 5) / 127`).

Keeping ticks and cursor at fixed, separate offsets is what stops the tick size
from changing as notes are edited or the cursor moves.

#### Playhead

A **2 px wide `COLOR_RED` marker on the baseline / tick strip only** (from
`baseline` down `TICK_H+1` px), at the current step column, drawn after the
blocks. Keeping it on the thin baseline strip (not over the block area) means it
can be erased by repainting just the baseline and its tick — no black smears
behind it. It follows the playing bar: it moves right within a row and drops to
the next row at the bar boundary. It is the only time-varying element on this
page; it is redrawn alone (restore the old column strip, draw the new one) on
each step change, never a full grid redraw.

The playhead is driven from the sequencer tick (`sequencerStepTic()` →
`refreshPlayhead()`), using the current step index, so it follows playback and
also works when the transport is stopped (it stays on the last step).

#### Cursor

- **Cursor**: `CURSOR_H` (4 px) tall yellow bar low in the gap **below each
  row's baseline** (`baseline + 5`, below the beat ticks), width
  `stepSize * cellW - 1`, growing **forward** from `stepCursor_` (never
  realigned back), starting at
  `x(stepCursor)`, on the cursor's own row. It sits in the gap under the bars so
  it never overlaps the velocity blocks. Moving the cursor redraws only the old
  and new cursor rects.

There is **no horizontal end line**: each bar already has its own row and
baseline, which shows the loop layout.

**1 bar** — one tall row, `barH = 110`, so velocity has fine resolution:

```
┌────────────────────────────────────┐
│ █  ▃  ▅  ▇  ▅  ▃  ▁  █  ▁  ▃  ▅   │ one row, tall blocks
│         ▲▲▲▲ cursor                 │
└────────────────────────────────────┘
```

**2 bars** — two medium rows, `barH = 50`:

```
┌────────────────────────────────────┐
│ █ ▃ ▅ ▇ ▅ ▃ ▁ █ ▁ ▃ ▅ ▇ ▅ ▃ ▁ █    │ bar 1
│ ▁ ▃ ▅ ▇ ▅ ▃ ▁ █ ▁ ▃ ▅ ▇ ▅ ▃ ▁ █    │ bar 2
│         ▲▲▲ cursor                  │
└────────────────────────────────────┘
```

**4 bars** — four short rows, `barH = 20` (today's look):

```
┌────────────────────────────────────┐
│ █ ▃ ▅ ▇ ▅ ▃ ▁ █ ▁ ▃ ▅ ▇ ▅ ▃ ▁ █    │ bar 1
│ ▁ ▃ ▅ ▇ ▅ ▃ ▁ █ ▁ ▃ ▅ ▇ ▅ ▃ ▁ █    │ bar 2
│ █ ▁ ▃ ▅ ▇ ▅ ▃ ▁ █ ▁ ▃ ▅ ▇ ▅ ▃ ▁    │ bar 3
│ ▁ ▃ ▅ ▇ ▅ ▃ ▁ █ ▁ ▃ ▅ ▇ ▅ ▃ ▁ █    │ bar 4
│         ▲▲▲ cursor                  │
└────────────────────────────────────┘
```

#### Header and bottom readout

- Header line above the grid: `T<instrument> <timbre name>` on the left,
  `Seq <n>` on the right (as today, cases 15).
- Bottom readout: **one row, three compact fields** (labels abbreviated so they
  fit). The Steps tab has **two states**; the readout and the E4/E5/E6 meaning
  change with the state (the tab shows a 2-segment indicator below it; pressing
  the active Steps tab cycles the state).

  **State 1** (default) — `N:` note, `V:` velocity, `G:` gate:
  ```
  N: C3      V: 100     G: 8%
  ```
  - `N`: note name + octave of the first note (`values[3]`), blank if empty.
  - `V`: `values[2]`.
  - `G`: `values[0] & 0x7F` as a percentage (`0` → `tie`).

  **State 2** — `P:` probability, `M:` micro-timing, `R:` ratchet:
  ```
  P: 50%     M: 12      R: 2
  ```
  - `P`: `values[1]` (stored 0..100, 0 = 100 %).
  - `M`: `values[6]` (micro-timing).
  - `R`: `values[7]` (ratchet, 1 = off).
  - Each field is padded with spaces so shorter values leave no stale
    characters.

#### Encoders and keys

The bottom buttons are **page tabs** (see [Page tabs](#page-tabs)), so they are
not step actions. Step actions use the encoders and long presses:

| Input | Action |
|---|---|
| E1 | move cursor (`stepSize` per tick, wraps within the sequence) |
| E2 | cursor size (1, 2, 4, 8, 16, 32 — clamps to `resolution`) |
| E3 | sequence number 1..20 |
| **state 1** E4 | note of the cursor step(s) (semitones) |
| **state 1** E5 | velocity of the cursor step(s) |
| **state 1** E6 | gate of the cursor step(s) (0 = full, then 1..100 %) |
| **state 2** E4 | probability of the cursor step(s) (0 = 100 %) |
| **state 2** E5 | micro-timing of the cursor step(s) (delay within the step) |
| **state 2** E6 | ratchet of the cursor step(s) (1 = off, 2..4 hits) |
| `SEQUENCER` + E1 | scrub the playhead, one beat per detent |
| `SEQUENCER` + E2 | scrub the playhead, 1/16 bar (64 ticks) per detent |
| **press active SEQ tab** | cycle state 1 ↔ state 2 |
| **button 5** | `Del` — delete the notes under the cursor step(s) (char 131); **long press** clears the whole sequence |
| Play button (4) short press | play / stop |
| `SEQUENCER` long press | stop + rewind |
| `Prev` / `Next instrument` | select the instrument shown |
| `Prev` / `Next` long press | `-` copies the notes under the cursor (popup "Notes copied"), `+` pastes them at the cursor (nothing else touched) |

The `Clear` action is also on the SEQ page (E6), so long-press is only a
shortcut.

#### Refresh strategy

Drawing the grid can produce hundreds of `TFTAction`s, more than
`TFTACTION_BUFFER_SIZE` (256) allows in one pass. Keep the existing chunked
state machine:

As implemented, `refreshSequencerByStep()` splits into a shared header (status
20..17) and the page body (16..7). For the STEPS page:

| `refreshStatus` | Work |
|---|---|
| 20 | full clear, header bar, page frame |
| 19 | clock (`Int/Ext` + tempo) |
| 18 | memory % |
| 17 | `displayBeat()` (beat bar + `m:b`) |
| 16 | clear body, row baselines, beat ticks |
| 15 | row label (`T<n>`, timbre name, `Seq <n>`), readout labels |
| 14 | `refreshSequence()` in chunks (≤ 10 blocks per pass) |
| 13 | `Note:` value |
| 12 | `Velo:` + `Gate:` values |
| 9 | (unused: end line removed) |
| 8 | cursor |
| 7 | playhead init + draw |
| 6..1 | page tabs (`TRACK`, `STEPS`, `GROOVE`, `SEQ`, `PATT`, `HELP`), active highlighted |

The playhead (7) and cursor (8) are also refreshed alone, outside the full
sequence, on their own small `refresh(a, b)` calls while the grid is unchanged
(cursor move = `refresh(13, 8)`, so the readout and cursor update together;
statuses 11/10 are unused gaps).

**Partial redraw for step edits.** Editing a step's note/velocity/probability
redraws only the affected block(s) via `refreshStepBlock()`, gate redraws only
its 1 px line via `refreshStepGate()`, and micro-timing/ratchet update only the
readout via `refreshStepReadout()`. All three use a **guarded direct draw**
(`canDirectDraw()`): they draw directly only when no state-machine refresh is in
flight (`refreshStatus_ == 0`) and the TFT action ring is not busy
(`pending <= 100`); otherwise they fall back to `refresh(16, 7)`. The guard is
essential — the 256-entry ring has no overflow check, so interleaving a direct
draw with an in-flight refresh can corrupt a `fillArea`'s size (a block drawn at
the wrong size). Sequence/length/resolution changes, clear and paste still use
the full refresh.

### GROOVE page (button 3)

One page, two parameter blocks. **Btn5** switches which block the encoders edit;
the focused block's header and labels are yellow, the other block's are dimmed
(same convention as the Patterns page).

```
┌────────────────────────────────────────┐
│ SEQ Seq 03     ▶ Int 120     42%       │
├────────────────────────────────────────┤
│ ● ● ○ ○                                │
│                                        │
│              Clock & Groove            │
│  Clock    Tempo    Swing               │
│   Int      120      0%                 │
│  Precount Resolution                   │
│   0       16/bar                       │
│                                        │
│              Metronome                 │
│  Metro    Volume   Instr               │
│   Off      100      1                  │
│  Note bar Note beat                    │
│   36       42                          │
│                                        │
│ [ TRACK  ] [ SEQ    ] [ Edit   ]       │
│ [ Play   ] [ icon ] [ Help   ]         │
└────────────────────────────────────────┘
```

- Top block: E1 clock int/ext, E2 tempo, E3 swing 0..66 %, E4 precount
  (0/1/2/4 bars), E5 resolution 16/32.
- Bottom block: E1 metronome on/off, E2 volume 0..127, E3 instrument 1..6,
  E4 note on the bar, E5 note on the other beats (0..127).
- Btn5 (char 132) switches the focus: white when the top block is active,
  yellow when the bottom one is. Btn6 stays the Help page.
- The live-take length is not here: it is set on the [Track page](#track-page-button-1)
  in `LIVE` state (1/2/4 bars per instrument).

#### Metronome

- Defaults: off, volume 100, instrument 1, note 36 on the bar, note 42 on the
  other beats — the General MIDI bass drum and closed hat, i.e. the
  [909 engine](../firmware/src/app/engine/drum909/Drum909Engine.cpp) voices.
- The click is a 30 ms note sent straight to the engine, so it never feeds the
  arpeggiator of the target instrument and note 0 / 127 are not filtered out.
- It also ticks during the precount, so a count-in is audible: one click per
  beat, with the bar note on the first beat of each count-in bar.
- Saved with the sequence (state version 4).

### SEQ page (button 4)

```
┌────────────────────────────────────────┐
│ SEQ Seq 03     ▶ Int 120     42%       │
├────────────────────────────────────────┤
│ ● ● ○ ○                                │
│                                        │
│                Sequence                │
│  Number   Length    Resolution         │
│   03      4 bars    16/bar             │
│  Copy     Paste                        │
│  Turn     Turn                         │
│                                        │
│ [ TRACK  ] [ SEQ    ] [ Edit   ]       │
│ [ Play   ] [        ] [ Help   ]       │
└────────────────────────────────────────┘
```

- E1 sequence number (1..20, free assignment), E2 length in bars (1/2/4), E3
  resolution (16/32), **E4 copy, E5 paste**. There is no Clear and **no
  per-sequence name** (the old `Name` field was the single bank-level name and
  was removed as misleading).
- Copy/paste is also available as **long press `Prev` / `Next instrument`**
  (whole sequence), and on the STEPS page that gesture copies only the notes
  under the cursor.

### PATTERN page (button 5)

A **pattern** holds the whole assignment: which sequence each of the 6
instruments plays. There are `NUMBER_OF_PATTERNS` slots (16). The **live**
`instrumentStepSeq_[6]` is always the **current** pattern (`currentPattern_`).

**No Save / no Clear.** Selecting a pattern loads its assignment into the live
state, and every change made elsewhere updates the current pattern
automatically:

- changing an instrument's sequence on the [SEQ page](#seq-page-button-4) writes
  through to `patterns_[currentPattern_]` (`setInstrumentStepSeq()`);
- editing the name on the pattern page edits the current pattern in place.

Default: pattern **1**, name **"Main"**; all patterns start with the identity
mapping (instrument *n* → sequence *n*).

Patterns use a **predefined, non-editable name list** instead of free text
(there is no inline text editor), so a name **index** is simpler and needs no
keyboard.

```cpp
struct SeqPattern {
    uint8_t assignment[NUMBER_OF_TIMBRES]; // sequence index per instrument (0..19)
    uint8_t nameIndex;                     // index into kPatternNames
};

static const char* const kPatternNames[] = {
    "Main",   "Verse1", "Verse2", "Verse3", "Chorus1", "Chorus2",
    "Bridge", "Break",  "Fill",   "Drop",   "Alt",     "Outro",
    "End",    "Var",    "Spare",  "Empty",
};
```

```
┌────────────────────────────────────────┐
│ SEQ Seq 03     ▶ Int 120     42%       │
├────────────────────────────────────────┤
│ ● ● ○ ○                                │
│                                        │
│                Pattern                 │
│  Number   Name                         │
│   03      Verse2                       │
│  Copy     Paste                        │
│  Turn     Turn                         │
│                                        │
│               Inst:Seq                 │
│  I1       I2       I3                  │
│  S05      S03      S08                 │
│  I4       I5       I6                  │
│  S01      S01      S12                 │
│                                        │
│ [ TRACK  ] [ SEQ    ] [ Edit   ]       │
│ [ Play   ] [ icon ] [ Help   ]         │
└────────────────────────────────────────┘
```

The page has **two sub-modes**, toggled by **button 5** (big-font char 132,
white in normal mode, yellow in association mode). The header of the active
block is yellow, the other one is dimmed:

- **Normal mode** (default): the top block is active — `Pattern`, `Name`, `Copy`,
  `Paste` and the `Pattern` header are drawn **yellow**. Encoders: **E1 select**
  (`+`/`-`, wraps 1..16) **recalls immediately** (loads the slot's
  instrument→sequence mapping into the live state); **E2 name** cycles the
  predefined list; **E4 copy** / **E5 paste** the current pattern's mapping.
  E3/E6 unused.
- **Association mode**: the top controls turn **gray** (inactive) and the bottom
  block becomes active — its `Inst:Seq` header and the `I<n>` labels turn
  **yellow**. Encoders **E1..E6** set the sequence of **instruments 1..6**
  (turn right/left), writing through to the current pattern.
- In both modes **long press `Prev` / `Next instrument`** copies / pastes the
  whole pattern (popup `Copy Patt` / `Paste Patt`, `Cannot` when nothing was
  copied).

The bottom block shows the **current pattern's** instrument→sequence mapping:
header `Inst:Seq`, then **2 lines of 3 cells**, each `I<n>` (instrument) above
its `S<nn>` value (sequence).
- Long press `Prev` / `Next instrument` still copies/pastes the **sequence**
  (not the pattern); pattern copy/paste is E5/E6.
- Recall is instant: it loads `instrumentStepSeq_` for the 6 instruments and
  retriggers playback at the next step boundary.
- `currentPattern_` is persisted in the state blob; older files default to 0.
  On load, out-of-range assignments/names are sanitised to identity / slot index.

### HELP page (button 6)

Full-page help for the **current page**: the encoder map plus the key map
(transport, copy/paste, delete). Replaces the transient popup
([ScreenSequencer.cpp:376](../firmware/src/app/ui/ScreenSequencer.cpp#L376)).
This is always visible and needs no dismiss; switching tab changes the text.

## Transport and keys

| Input | Action |
|---|---|
| Play button (4) short press | play / stop toggle |
| `SEQUENCER` long press | stop + rewind |
| `SEQUENCER` + `1`..`4` | jump the playhead to bar 1..4 |
| `SEQUENCER` + `E1` | scrub the playhead, one beat (256 ticks) per detent |
| `SEQUENCER` + `E2` | scrub the playhead, 1/16 bar (64 ticks) per detent |
| `MENU` | back to the menu (then Mixer/Editor) |
| `Prev` / `Next instrument` long press | `-` copies the cursor selection, `+` pastes it at the cursor |
| `Prev` / `Next instrument` long press | `-` copies the whole sequence, `+` pastes at the cursor (popup) |
| SEQ page button 5 | delete step(s) under cursor |
| SEQ page button 5 long press | clear the whole sequence |

### Transport and position

Two combos move the **playback position** without leaving the sequencer; both
work while running or stopped:

- **`SEQUENCER` + `1`..`4`** — jump to the start of bar 1..4 on the 4-bar master
  timeline (`Sequencer::goToBar()`, i.e. tick `(bar-1)*1024`). Bars beyond the
  displayed sequence's length simply land on the same loop point.
- **`SEQUENCER` + `E1`** — scrub the playhead by **one beat (256 ticks)** per
  detent, wrapping inside the **displayed sequence's** length
  (`bars * 1024`), not the full 4 bars (`Sequencer::movePosition()`).
- **`SEQUENCER` + `E2`** — same but finer: **1/16 bar (64 ticks)** per detent.

Both go through `Sequencer::setPosition()`: it rewrites the tick counter (and
`millisTimer_` / `midiClockTimer_` for the internal / external clock), cuts any
held notes, re-syncs the per-instrument step index and live-take cursor so the
skipped range is not replayed, and is a no-op during precount.

These combos are detected by the encoder driver
([Encoders.cpp:205](../preen_lib/src/input/Encoders.cpp#L205)): the two-button
path emits `ENCODER_TWO_BUTTON_PRESSED` (`SynthState::twoButtonsPressed()`), the
encoder-while-held path emits `ENCODER_TURNED_WHILE_BUTTON_PRESSED`
(`SynthState::encoderTurnedWhileButtonPressed()`). Both are marked "used" so the
`SEQUENCER` key does not also toggle play/stop.

On the STEPS page the playhead is a **live** 2 px red vertical line that follows
playback and jumps (`ScreenSequencer::sequencerStepTic()` / `refreshPlayhead()`),
redrawn alone on each step change (restore the old column, draw the new one).

A tab long press is **context-dependent**: on the `TRACK` page it toggles solo
for track N (see [Solo](#solo)); on the `SEQ` page the `SEQ` tab clears the
sequence. Deleting the cursor steps is done with button 5 on the SEQ page.

Long press is detected by the encoder driver at 350 ms
([Encoders.cpp:205](../preen_lib/src/input/Encoders.cpp#L205)) and is available
on **all** buttons, including `Prev`/`Next` (buttons 7/8) and the bottom
buttons 1–6. Encoder **push** is not used anywhere (some units lack it).

### Solo

Solo has no free encoder and no free bottom button (they are page tabs). Use
**long press of a tab on the TRACK page**:

- On the `TRACK` page, **long press tab N** toggles solo for track N.
- Encoders E1–E6 on the TRACK page toggle mute for track 1–6.
- Solo is exclusive-ish: any soloed track mutes the others (visual `S` marker);
  clearing all solos restores the mute states.

This keeps the six-tab layout and needs no extra button.

## RAM budget

Two arrays live in `.ram_d3`
([Sequencer.cpp:22-23](../firmware/src/app/midi/Sequencer.cpp#L22)):

```cpp
__attribute__((section(".ram_d3"))) SeqMidiAction actions[SEQ_ACTION_SIZE];
__attribute__((section(".ram_d3"))) StepSeqValue stepNotes[NUMBER_OF_STEP_SEQUENCES][MAX_STEPS];
```

### What dropping 64/bar frees

`stepNotes` is sized by the finest resolution. With 64/bar, 4 bars = 256 steps;
with 32/bar, 4 bars = 128 steps. So the step array can shrink from `[12][256]`
to `[20][128]` **and still gain 8 sequences**:

| | steps/seq | sequences | `stepNotes` |
|---|---|---|---|
| today | 256 | 12 | 24 576 B |
| new | **128** | **20** | **20 480 B** |

### Allocation

| Symbol | Today | New |
|---|---|---|
| `stepNotes` | 24 576 | **20 480** (`20 × 128 × 8`) |
| `actions` | 16 384 (2048 ev.) | **24 576** (3072 ev.) |
| `pfm3Presets_` | 6 288 | 6 288 |
| `backupTimbre_` | 1 032 | 1 032 |
| **RAM_D3 total** | **48 280 (73 %)** | **52 376 (80 %)** |

So: **20 sequences** (up from 12) **and** a live-recording pool 50 % larger
(2048 → 3072 events), with RAM_D3 still at ~80 %, i.e. the same headroom
philosophy as today.

`actions` is 8 B/event, so each 1024 extra events costs 8 192 B:

| Events | `actions` | RAM_D3 | Verdict |
|---|---|---|---|
| 2048 | 16 384 | 45 176 (69 %) | conservative |
| **3072** | **24 576** | **52 376 (80 %)** | **chosen** |
| 3584 | 28 672 | 56 472 (86 %) | tighter |
| 4096 | 32 768 | 60 568 (92 %) | ceiling; little headroom |

The budget check fails above 95 %, so 4096 is the hard maximum. 3072 was chosen
to keep ~20 % free for future features.

### Where 20 sequences come from

Six instruments with 20 sequences is ~3 per instrument, which is why the
[PATTERN](#pattern-page-button-5) layer becomes optional rather than essential:
most arrangements fit in the sequence bank itself.

### State blob

The 1024 B state block currently uses ~80 B. The new fields add:

| Field | Size |
|---|---|
| `sequenceBars_[20]` | 20 B |
| `sequenceResolution_[20]` | 20 B |
| `actionsBars_[6]` | 6 B |
| `patterns_[16]` | 112 B |
| **total v3** | **~238 B** |

v4 appends the metronome settings (on, volume, instrument, note bar, note beat)
for 5 B more, so **~243 B**. The 1 024 B state block is unchanged, which is why
v4 needs no bank version bump: `loadSequenceDataVersion3()` still reads the same
1 024 B and `setFullState()` dispatches on the inner state version.

Still well inside 1024 B.

## Storage

Dropping 64/bar and growing the pool changes the **record size**, so the bank
file format breaks. We handle that with a new **bank version** and a converter
for old files, instead of making old banks unreadable.

### Bank file layout

A bank is `0:/pfm3/<name>.seq` (`SequenceBank.cpp`), a 4-byte version followed by
32 records of fixed stride.

| | Old (bank v1/v2) | New (bank v3) |
|---|---|---|
| state block | 1 024 B | 1 024 B |
| `actions` | 16 384 (2048 ev.) | **24 576** (3072 ev.) |
| `stepNotes` | 24 576 (`[12][256]`) | **20 480** (`[20][128]`) |
| **record stride** | **41 984 B** | **46 080 B** |

`4 + stride * patchNumber` is the seek offset
([SequenceBank.cpp:262](../firmware/src/app/storage/SequenceBank.cpp#L262)).

### Version detection

`SEQUENCE_BANK_VERSION3` is added to the enum
([SequenceBank.h:26](../firmware/src/app/storage/SequenceBank.h#L26)) and becomes
`SEQUENCE_BANK_CURRENT_VERSION`. The first 4 bytes of the file are already read
into `bankVersion` on open
([SequenceBank.cpp:117](../firmware/src/app/storage/SequenceBank.cpp#L117)), so
detection is free:

```cpp
switch (bankVersion) {
case SEQUENCE_BANK_VERSION1: loadSequenceDataVersion1(...); break;  // 6 seq  x 256
case SEQUENCE_BANK_VERSION2: loadSequenceDataVersion2(...); break;  // 12 seq x 256
case SEQUENCE_BANK_VERSION3: loadSequenceDataVersion3(...); break;  // 20 seq x 128
}
```

`isReadOnly()` compares against `SEQUENCE_BANK_CURRENT_VERSION`, so old banks
become read-only: they load (via the converter) but cannot be overwritten in
place. Saving always writes the current version, and `createSequenceFile()`
writes the new stride.

### Converting old data (64/bar → 32/bar)

Old records hold 12 sequences × 256 steps at 64/bar. New records hold 20 × 128
at 32/bar. The mapping keeps the **musical duration** (bars) identical:

- old step `2n` and `2n+1` cover the same time as new step `n`;
- take the **even** old step (`new[n] = old[2n]`), so a note that started on an
  even step is preserved;
- bars are unchanged, so a 1-bar old pattern stays 1 bar.

`loadSequenceDataVersion2()` therefore reads into a temporary 256-step buffer,
compacts it to 128, and fills the remaining 8 sequences with empty steps. The
converter lives in `SequenceBank`, next to the existing
`loadSequenceDataVersion1()`:

```cpp
// after reading the old stepNotes blob (24576 B) into a scratch buffer
for (int s = 0; s < 12; s++)
    for (int n = 0; n < 128; n++)
        stepNotes[s][n] = oldSteps[s][2 * n];
for (int s = 12; s < 20; s++)
    for (int n = 0; n < 128; n++)
        stepNotes[s][n].full = 0;
```

**Scratch buffer problem.** The old blob is 24 576 B but `storageBuffer` is only
8 192 B, and RAM_D3 has no room for a second 24 KB array. So the converter reads
the old blob in **chunks**, striding directly into `stepNotes`:

```cpp
// read the old blob one sequence at a time (2048 B each), compacting as we go.
// old seq s occupies bytes [s*2048, (s+1)*2048); new seq s needs bytes
// [s*1024, (s+1)*1024) - always a lower address, so compacting in place is safe.
for (int s = 0; s < 12; s++) {
    f_lseek(file, recordStart + 1024 + 16384 + s * 2048);
    f_read(file, chunk, 2048, &byteRead);            // chunk: 2 KB on the stack/static
    for (int n = 0; n < 128; n++)
        stepNotes[s][n] = ((StepSeqValue*)chunk)[2 * n];
}
```

Because destination `s*1024 < source s*2048` for every `s`, an in-place
compaction is also possible; chunked reading avoids a second large buffer
either way.

### State blob

Bump the **inner** state version too (`SEQ_VERSION3`), because the state layout
grows. Append in `getFullState()` / read in `loadStateVersion3()`:

```cpp
for (int s = 0; s < NUMBER_OF_STEP_SEQUENCES; s++) {   // 20 + 20 bytes
    buffer[index++] = sequenceBars_[s];
    buffer[index++] = sequenceResolution_[s];
}
for (int t = 0; t < NUMBER_OF_TIMBRES; t++)            // 6 bytes
    buffer[index++] = actionsBars_[t];
for (int p = 0; p < NUMBER_OF_PATTERNS; p++) {         // 112 bytes
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++)
        buffer[index++] = patterns_[p].assignment[t];
    buffer[index++] = patterns_[p].nameIndex;
}
```

Total v3 state ≈ 238 B of the 1 024 B block.

### Migration defaults (v1/v2 → v3)

- For each instrument `t`, copy its old per-instrument bars into
  `sequenceBars_[instrumentStepSeq_[t]]` **and** into `actionsBars_[t]` (both
  layers shared one length before, so both keep it).
- Every other sequence: 4 bars, resolution **32**.
- `recomputeInstrumentTimers()`.
- Zero `values[6]`/`values[7]` of every step (old notes 4–5) so they are not
  misread as micro-timing/ratchet. `values[0]`/`[1]` stay as-is (0 → gate full,
  probability 100 %).
- Unused sequences (12–19) start empty.

## File-level changes

| File | Change |
|---|---|
| [Sequencer.h](../firmware/src/app/midi/Sequencer.h) | `NUMBER_OF_STEP_SEQUENCES` 12→20, `MAX_STEPS` 128, `SEQ_ACTION_SIZE` 2048→3072, `sequenceBars_`, `sequenceResolution_`, `instrumentShift_`, `actionsBars_`, `actionsTimerMask_`, `SeqPattern patterns_[]`, gate/probability accessors, version 3 |
| [Sequencer.cpp](../firmware/src/app/midi/Sequencer.cpp) | `recomputeInstrumentTimers()`, shift-based step index, separate `actions` mask, gate/probability, sequence + pattern copy/paste, v3 load |
| [ScreenSequencer.h](../firmware/src/app/ui/ScreenSequencer.h) | page enum replaces mode enum, per-page state, long-press handlers |
| [ScreenSequencer.cpp](../firmware/src/app/ui/ScreenSequencer.cpp) | page tabs, per-page refresh cases, adaptive grid, help page |
| [SynthState.cpp](../firmware/src/app/synth/SynthState.cpp) | route `SEQUENCER` key short/long press, `Prev/Next` long press |
| [SequenceBank.h](../firmware/src/app/storage/SequenceBank.h) | `SEQUENCE_BANK_VERSION3`, current version bump |
| [SequenceBank.cpp](../firmware/src/app/storage/SequenceBank.cpp) | new record stride (46 080 B), `loadSequenceDataVersion3()`, v1/v2 converter (64→32 compaction, zero `values[6]`/`[7]`), `createSequenceFile()` writes the new size |

## Phases

Each phase is independently buildable and testable on hardware. The order keeps
the firmware working between phases: Phase 1 changes structure only (no audible
difference on existing patterns), later phases add behaviour.

### Phase 1 — Structure (page tabs, resize, per-sequence length/resolution, 3 notes)

Goal: the new screen, the new memory layout (20 sequences × 128 steps, 3072
actions) and the bank v3 format with an old-file converter. Playback of old
data is **approximated**, not identical: old 64/bar patterns are compacted to
32/bar, which keeps their musical length but drops sub-32nd detail.

**Constants (`Sequencer.h`)**
1. Add `#define SEQ_VERSION3` and extend `enum SEQ_VERSION`.
2. `NUMBER_OF_STEP_SEQUENCES` 12 → **20**.
3. Add `#define MAX_STEPS 128` and change the array declaration to
   `stepNotes[NUMBER_OF_STEP_SEQUENCES][MAX_STEPS]`.
4. `SEQ_ACTION_SIZE` 2048 → **3072**.
5. Add the per-sequence arrays:
   ```cpp
   uint8_t sequenceBars_[NUMBER_OF_STEP_SEQUENCES];        // 0 = default 4
   uint8_t sequenceResolution_[NUMBER_OF_STEP_SEQUENCES];  // 0 = default 16
   uint8_t instrumentShift_[NUMBER_OF_TIMBRES];            // 6 or 5
   ```
6. Add accessors: `getSequenceBars/setSequenceBars`,
   `getSequenceResolution/setSequenceResolution`, `getInstrumentShift`.
7. Reduce notes to 3: keep `StepSeqValue` size, document the new layout
   (`values[0..1]` free, `[3..5]` notes, `[6..7]` reserved).
8. Declare `void recomputeInstrumentTimers();`.

**`Sequencer.cpp`**
9. Replace every hard-coded `256` step bound with `MAX_STEPS`
   (`stepClearAll`, `stepClearPart`, `changeCurrentNote/Velocity`, cursor wrap
   in the UI) and every `12` sequence bound with `NUMBER_OF_STEP_SEQUENCES`.
10. Implement `recomputeInstrumentTimers()`: for each instrument derive
    `instrumentTimerMask_` from its sequence's bars, and `instrumentShift_` from
    its resolution.
11. Call it from `setInstrumentStepSeq()`, `setSequenceBars()`,
    `setSequenceResolution()`, and after loading a state.
12. In `processActionBetwen()`, replace `>> 4` with
    `>> instrumentShift_[instrument]` for `currentIndex` and `previousIndex`.
13. Cap the note loops at 3 (`n < 3` instead of `n < 6`) and
    `stepNumberOfNotesOn_ < 3` in `insertNote()`.
14. `getFullState()`: append `sequenceBars_[]` and `sequenceResolution_[]`.
15. Add `loadStateVersion3()`; in it, read the new arrays and call
    `recomputeInstrumentTimers()`. `setFullState()` dispatches on version.
16. Migration in `loadStateVersion2()` path: after reading a v2 state, set
    `sequenceBars_[instrumentStepSeq_[t]] = old bars of t` for each instrument,
    every other sequence to 4 bars / resolution 32, then
    `recomputeInstrumentTimers()`.

**`SequenceBank.h` / `SequenceBank.cpp`**
17. Add `SEQUENCE_BANK_VERSION3` and make it `SEQUENCE_BANK_CURRENT_VERSION`.
18. Update the stride constant to `1024 + SEQ_ACTION_SIZE*8 +
    NUMBER_OF_STEP_SEQUENCES*MAX_STEPS*8` = **46 080 B**, and use it in
    `saveSequence()`, `loadSequenceDataVersion*()` and `createSequenceFile()`
    instead of the literal `1024 + 16384 + 24576`.
19. Add `loadSequenceDataVersion3()` reading the new layout directly.
20. Add the **v1/v2 converter**: read the old 256-step blob in 2 KB chunks and
    compact `new[n] = old[2n]` for `n < 128`, sequence by sequence (in-place is
    safe because the destination offset is always lower), fill sequences 12–19
    with zeros, and zero `values[6]`/`values[7]` (old notes 4–5).
21. `createSequenceFile()` must write the new stride (it currently hard-codes
    1024 and `sizeof(actions) + sizeof(stepNotes)`; the latter adapts, the
    literal 1024 stays).

**`ScreenSequencer.h`**
23. Replace `enum SequencerButtonMode` with a page enum:
    ```cpp
    enum SeqPage { SEQ_PAGE_TRACK = 0, SEQ_PAGE_STEPS, SEQ_PAGE_GROOVE,
                   SEQ_PAGE_SEQ, SEQ_PAGE_PATTERN, SEQ_PAGE_HELP,
                   SEQ_PAGE_COUNT };
    ```
24. Replace `seqMode_` with `seqPage_`; keep `stepSize_`, `stepCursor_`,
    `stepCurrentInstrument_`. **Delete** the popup machinery now that HELP is a
    page: `helpVisible_`, `showHelp()`, `hideHelp()`, and the three
    `helpVisible_` guards in `refreshSequencerByStep`, `sequencerWasUpdated` and
    `getMeterGeometry`.

**`ScreenSequencer.cpp`**
25. `buttonPressed`: bottom buttons 1–6 select `seqPage_` and trigger a full
    redraw (`refresh(21, 0)`); the `SEQUENCER` key short press toggles
    play/stop.
26. `buttonLongPressed`: `SEQUENCER` long press = stop + rewind.
27. `refreshSequencerByStep`: dispatch on `seqPage_`; implement the TRACK page
    (instrument list + mute on encoders), the STEPS page (adaptive grid, red end
    line, cursor), the GROOVE page (clock/tempo/resolution), the SEQ page
    (number/length/clear), and the HELP page (encoder map text).
28. Adaptive STEPS geometry: `rowH = GRID_H / bars`, `barH = rowH - GAP`,
    `cellW = 194 / resolution`; use them in the grid, cursor, playhead and
    end-line drawing.
29. `encoderTurned`: dispatch on `seqPage_` and `encoder` per the tables in the
    page sections (STEPS: cursor/size/seq/note/velocity/gate).
30. Draw page tabs in the bottom button area (reuse `drawButton` with the page
    enum), STEPS highlighted when active.
31. `getNumberOfBars` calls: replace with the per-sequence value everywhere
    (lines that use `sequencer_->getNumberOfBars(...)`).
32. `getMeterGeometry`: return the meter rect only on the **TRACK** page (today
    it is shown in every non-step mode); other pages return `false`.

**`SynthState.cpp`**
33. Encoder 3 instrument interception: only when
    `seqPage_ != SEQ_PAGE_STEPS`.
34. `switchToMenuIfBackButtonPressed` check: replace the `seqMode_` test with
    `seqPage_`.
35. Transport needs **no routing change**: `SynthState::buttonPressed` and
    `buttonLongPressed` already forward `BUTTON_SWITCH_SEQUENCER` to
    `ScreenSequencer`, so the short/long press handlers live there.

**Live-take length (decouple the two layers)**

36. `Sequencer.h`: add `uint8_t actionsBars_[NUMBER_OF_TIMBRES];` (0 = default
    4) and `uint16_t actionsTimerMask_[NUMBER_OF_TIMBRES];`.
37. `recomputeInstrumentTimers()` also derives `actionsTimerMask_[t]` from
    `actionsBars_[t]`.
38. Split the two timers in `mainSequencerTic()`. Today one value serves both
    layers (`instrument16bitTimer = current16bitTimer_ & instrumentTimerMask_[i]`,
    [Sequencer.cpp:316](../firmware/src/app/midi/Sequencer.cpp#L316)). Compute a
    second one, `actionsTimer = current16bitTimer_ & actionsTimerMask_[i]`, and:
    - `processActionBetwen()` gets **both** ranges (step range from the
      instrument mask, actions range from `actionsTimerMask_`), or is split into
      `processStepsBetween()` and `processActionsBetween()`.
    - the wrap detection (`lastInstrument16bitTimer_[i] > …`) becomes two
      comparisons, one per layer, with separate `last…` variables.
    - the actions loop limit at
      [Sequencer.cpp:419](../firmware/src/app/midi/Sequencer.cpp#L419) and the
      `when` stamp in `insertNote()` at
      [Sequencer.cpp:545](../firmware/src/app/midi/Sequencer.cpp#L545) use
      `actionsTimerMask_[instrument]`.
    - `resyncNextAction()` uses `actionsTimerMask_[instrument]`.
39. `getFullState()` / `loadStateVersion3()`: persist `actionsBars_[6]`
    (6 bytes). Migration default: 4 bars.
40. Track page `LIVE` state sets `actionsBars_` per instrument (1/2/4 bars);
    changing it calls `recomputeInstrumentTimers()`.
41. TRACK page rows: show `R/M/S/L` plus `S<n>` / `L<n>` lengths as in the
    [TRACK page](#track-page-button-1) sketch, so both layers are visible.

**Verify:** build; flash; an old bank still loads (compacted to 32/bar, same
length); switch each
page; STEPS grid shows the right number of rows for 1/2/4 bars; the playhead
follows the playing bar's row; MIDI step recording still works; a 1-bar sequence
under a 4-bar live take on the same instrument loops independently.

### Phase 2 — Expression (gate + probability)

Goal: per-step gate and probability, using `values[0]` / `values[1]`.

**`Sequencer.h/.cpp`**
1. Accessors `stepGate/setStepGate`, `stepProbability/setStepProbability`.
2. Gate: add `instrumentGateOffTimer_[NUMBER_OF_TIMBRES]` and
   `instrumentGatePending_[NUMBER_OF_TIMBRES]`. When a step triggers a note,
   compute `gateTicks` from `values[0]` and arm the pending off; in
   `mainSequencerTic()` send the note-offs when the tick is reached.
3. Probability: a small `hash32(seq*256 + step, passCounter)`; skip the
   note-on when the hash fails. Track `instrumentStepSounded_[]` so a skipped
   step does not send a stray note-off.
4. `changeCurrentGate(instrument, cursor, size, ticks)` mirroring
   `changeCurrentVelocity`.

**`ScreenSequencer.cpp`**
5. STEPS page E6 → gate; bottom readout shows `G:` (state 1).
6. STEPS rendering: gate underline (width = sounding length, gate 0 = full so no
   cut); grey block when probability < 100 %.
7. Probability is edited on the STEPS page **state 2** (E4), together with
   micro-timing (E5) and ratchet (E6); press the active Steps tab to switch
   between state 1 (note/velocity/gate) and state 2.

**Implementation notes**

- Probability is stored in `values[1]` as a percentage **0..100** where **0 means
  100 %** (old files are all 0, so they play every time); values `1..99` are the
  chance, `100` also means always.
- The pass counter (`instrumentStepPass_`) increments on each loop wrap; the hash
  is `stepHash32(sequence*MAX_STEPS + step, pass)`, so the same step varies per
  pass and two instruments on the same step do not drop together.
- `instrumentStepSounded_[i]` gates the note-off so a step skipped by probability
  never sends a stray note-off, and the gate release clears it too.
- Gate release is checked per tick with a modular range test (handles the loop
  wrap) before the step logic in `processStepsBetween()`.

**Verify:** gate 0 ties, short gate cuts the note; probability 0 % never plays,
100 % always plays, intermediate values vary between passes; two instruments on
the same step do not drop together.

### Phase 3 — Groove (swing, precount)

**`Sequencer.h/.cpp`**
1. Add `swing_` (0..66) and apply it when computing the step boundary for odd
   steps in `mainSequencerTic()`/`processActionBetwen()` (bias the tick at which
   an odd step starts, keep the loop length unchanged).
2. Expose `getSwing/setSwing`; persist it in the v3 state (add a byte).

**`ScreenSequencer.cpp`**
3. GROOVE page: E3 = swing, E4 = precount (precount already exists, just move
   its control), E1/E2 = clock/tempo.

**Verify:** swing 0 = straight; 50–66 % audibly shuffles; loop length and
pattern alignment unchanged; precount still counts in.

**Implementation notes**

- `swing_` is **0..66** and delays the start of **odd steps** by
  `swing_ * ticksPerStep / 100` ticks (so ~33 gives a triplet feel, ~50–66 a
  strong shuffle). Even steps absorb the delay; the loop length is unchanged.
  The step index is derived from the tick with the swing bias applied, and the
  gate start of an odd step is shifted by the same amount.
- `precountBars_` is **0/1/2/4** bars; `start()` arms `precount_ =
  precountBars_*1024 - 1` (0 = start immediately, sending `midiClockStart` at
  once). The beat bar sweeps one cell per beat inside each count-in bar.
- Both are persisted in the v3 state (2 bytes after `actionsBars_`; older v3
  files read 0 → swing 0 / precount 1 bar).
- GROOVE encoders: E1 clock, E2 tempo, **E3 swing**, **E4 precount**, E5
  resolution (16/32), E6 live len.

### Phase 4 — Micro-timing & ratchet

**`Sequencer.h/.cpp`**
1. Micro-timing: `values[6]` as a biased signed offset; add it to the trigger
   tick of the step (clamped inside the step).
2. Ratchet: `values[7]` = number of sub-hits (1 = off); when > 1, schedule that
   many note-on/off pairs evenly across the step.
3. `changeCurrentMicroTiming` / `changeCurrentRatchet`.

**`ScreenSequencer.cpp`**
4. Expose both on the STEPS page **state 2**: E5 = micro-timing, E6 = ratchet
   (E4 = probability). Press the active Steps tab to switch state. The HELP page
   documents it.

**Implementation notes**

- Playback was restructured into a **hit scheduler**. On a step change the
  instrument records its step start tick, a ratchet count (`values[7]`, 1..4),
  and whether the step plays (notes present + probability). Each tick, any
  pending hit whose offset is reached fires; a hit is a note-on + gate arm.
- **Micro-timing** (`values[6]`) is a delay in ticks added to the step's trigger,
  clamped inside the step (`< ticksPerStep`); it can only push later, never
  earlier. Hit offset = `micro + hit * (ticksPerStep / ratchet)`, clamped to the
  step.
- **Ratchet** (`values[7]`) splits the step into 1..4 equal slots; each slot
  retriggers the step's notes, with the gate fraction applied within the slot.
  A still-sounding hit is released before the next one fires.
- Ties (a step flagged as a continuation of the same note) suppress all hits so
  the held note sustains; gate > 0 still cuts a tied note.
- All hit state (`instrumentRatchet_`, `instrumentHitIndex_`,
  `instrumentStepPlay_`, `instrumentStepStartTimer_`) is cleared wherever the
  step/gate state is cleared (reset, rewind, setPosition, mute, solo, sequence
  change, clear, paste).

**Verify:** micro-timing delays a step within its slot without changing the loop;
ratchet 2/3/4 retriggers evenly and stops cleanly on transport stop.

### Phase 5 — Editing (copy/paste sequence, clear, audition)

**`Sequencer.h/.cpp`**
1. `copySequence(instrument)` / `pasteSequence(instrument)` over
   `stepNotes[MAX_STEPS]` plus the per-sequence bars/resolution, into a
   `copyBuffer_[MAX_STEPS]` clipboard (`copyBars_`, `copyResolution_`,
   `copyValid_`). Paste re-syncs the step index, re-arms timers and sets
   `stepSeqActivated_` from the pasted content.
2. Clear is already `stepClearAll()`; exposed for the current sequence.

**`ScreenSequencer.cpp` / `SynthState.cpp`**
3. Long press `Prev`/`Next instrument` = copy / paste the current sequence.
4. SEQ page E4 copy / E5 paste / E6 clear (wired to the same functions); the
   Paste cell shows `(P)` once a sequence has been copied.
5. Step audition: when pressing a key while the cursor is on a step, play that
   step (reuse `noteOnFromSequencer` on the shown instrument). **Deferred.**

**Deferred:** SEQ E3 inline name editor (no inline text UI exists yet; the
save-name menu covers renaming for now).

**Verify:** copy/paste a sequence including its length/resolution; clear leaves
an empty but valid sequence; audition plays the cursor step.

### Phase 6 — Patterns

**`Sequencer.h/.cpp`**
1. Add `struct SeqPattern { uint8_t assignment[NUMBER_OF_TIMBRES]; uint8_t
   nameIndex; };` and `SeqPattern patterns_[NUMBER_OF_PATTERNS];`.
2. `savePattern(slot)` copies `instrumentStepSeq_` + name; `recallPattern(slot)`
   applies it through `setInstrumentStepSeq()` and calls
   `recomputeInstrumentTimers()`.
3. Add the pattern bank to the v3 state blob (already reserved: 112 B).
4. `kPatternNames[]` in flash (see PATTERN page).

**`ScreenSequencer.cpp`**
5. PATTERN page: E1 select + recall, E2 name cycle, E3 save, E4 clear, E5 copy,
   E6 paste; list of the first 8 patterns with names, `--` for empty slots.

**Implementation notes**

- An **empty** slot is `assignment` all `0xFF`; `recallPattern()` skips it,
  `savePattern()` snapshots the live `instrumentStepSeq_`, and the name defaults
  to the slot index when unset (`nameIndex == 0xFF`).
- `copyPattern`/`pastePattern` use a `SeqPattern` clipboard.
- The 112 B pattern bank is appended to the v3 state after the groove bytes.
  Older v3 files zero-fill there, so their slots read as "pattern with seq 0"
  rather than empty; a Clear fixes them.

**Verify:** save two patterns with different assignments; recall switches the
whole arrangement; names show the predefined labels; patterns survive a
save/load cycle.

### Phase 7 — Soloing and polish (optional)

1. Solo: long press a tab on the TRACK page toggles solo for that track; soloed
   tracks mute the others; clearing restores mute states.
2. HELP page: fill the encoder/key map for every page.
3. Audition trigger refinement and any open points from
   [Open points](#open-points).

**Implementation notes**

- `solo_[6]` is **transient** (never saved): cleared in `reset()` and on every
  `setFullState()`. `isInstrumentAudible(i) = !muted_[i] && (!anySoloed() ||
  solo_[i])` is used by both playback layers. `toggleSolo()` cuts notes on
  instruments that become inaudible.
- TRACK row flags are `R`(rec) `M`(mute) `S`(solo) `L`(live active) followed by
  the `S<n>`/`L<n>` lengths. Long press a bottom tab on the TRACK page toggles
  solo for that track number.
- HELP is a full page that shows the map for the **previously selected** page
  (`helpPage_`), so `PATT`/`HELP` themselves show their own map or the global
  transport keys.

## Resolved decisions

- Replace Seq/Step modes with **page tabs** on bottom buttons 1–6.
- Transport on the **`SEQUENCER` key** (short = play/stop, long = stop+rewind).
- Sequence **copy/paste = long press `Prev`/`Next instrument`**.
- Resolution **16/32** only, default **16** (64/bar dropped: 3 px cells, and
  ratchets cover fast rolls); length **1/2/4 bars**, default **4**.
- Notes reduced to **3**; gate + probability in the freed bytes.
- Maximum sequence length is **4 bars** (12-bit master timeline).
- **20 sequences** (`[20][128]` steps), **assignable to any instrument**
  (default `instrumentStepSeq_[t] = t`). **Patterns** save the whole assignment
  (16 slots by default) with **predefined, non-editable names**.
- **`actions` pool grown to 3072 events**; RAM_D3 stays ~80 %.
- **Bank format v3** with a converter: old v1/v2 banks still load, 64/bar
  patterns compacted to 32/bar (same musical length, sub-32nd detail dropped).
- **Both sequencers are kept** (`stepNotes` grid + `actions` live take), with
  independent loop lengths and a unified UI (option A).

## Open points

- PATTERN count: **16 confirmed** (112 B with predefined names), implemented.
- Step audition trigger (Phase 5) — still deferred.
- SEQ E3 inline name editor — deferred (no inline text UI yet).
- Cursor size steps: 1/2/4/8/16/32 ladder (clamped to resolution; 64 no longer exists).
