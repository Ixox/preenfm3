# New sequencer — design

Redesign of the preenFM3 sequencer: replace the **Seq / Step** modes with a
page-tab screen, fix the grid resolution, move the sequence length to the
**sequence** (not the instrument), and add per-step **gate** and **probability**.

The sequencer is implemented. This document is its design record: target
behaviour, data model, the playback algorithm, the UI layout and the file-level
changes.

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
  ([Sequencer.cpp:317](../firmware/src/app/midi/Sequencer.cpp#L317)) is shared by
  the live-recorded sequencer and the step sequencer. It belongs to the
  **sequence** (12 of them, [Sequencer.h:27](../firmware/src/app/midi/Sequencer.h#L27)).

## Hard constraint: the 4-bar master timeline

The master timeline is a **12-bit counter**: `0..4095` ticks, where
`256` ticks = 1 beat and `1024` ticks = 1 bar
([Sequencer.cpp:206](../firmware/src/app/midi/Sequencer.cpp#L206),
[Sequencer.cpp:221](../firmware/src/app/midi/Sequencer.cpp#L221)). It wraps
every **4 bars**, for both the internal and the external clock.

Consequences:

- A sequence can be at most **4 bars** long. This is fine: a 16-step/bar,
  4-bar pattern = 64 steps, the classic groovebox length.
- Because the loop is done with `timer & mask`, the loop length must be a power
  of two, i.e. **1, 2 or 4 bars** (1024 / 2048 / 4096 ticks). 3 bars is not
  supported (already the case today, see
  [Sequencer.cpp:89](../firmware/src/app/midi/Sequencer.cpp#L89)).

Arbitrary step lengths (polymeters) are a later phase and need per-instrument
running counters; they are **out of scope** for Phase 1.

## One sequencer: the step grid

The firmware used to keep **two** note stores per instrument: the step grid and
a tick-accurate "live take" action pool (`SeqMidiAction actions[3072]`, 24 576 B
in `.ram_d3`, plus its own loop length and a second playback layer). The live
take is **gone**: it doubled the data model, the playback path, the UI and the
bank size, and its 24 KB now hold more sequences.

### `stepNotes` — the step grid

`StepSeqValue stepNotes[32][128]` (32 768 B, `.ram_d3`), defined at
[Sequencer.h:56](../firmware/src/app/midi/Sequencer.h#L56):

| byte | meaning |
|---|---|
| `values[0]` | gate 1..100 (% of one step, length) + bit 7 = tie continuation (`STEP_TIE_BIT`) |
| `values[1]` | probability 0..100 (0 = 100 %) |
| `values[2]` | velocity |
| `values[3..5]` | up to 3 notes |

- Quantised to steps, supports **chords** and **ties**.
- 32 sequences; each instrument picks one via `instrumentStepSeq_[t]`.
- Filled either by **step recording** (stopped) or **live recording** (running),
  both on the STEPS page, or edited there with the encoders.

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

### Sequence slots

There are **32 sequences**, and **any sequence can be assigned to any
instrument**. `instrumentStepSeq_[t]` holds the sequence index (`0..19`) used by
instrument `t`; nothing ties sequence numbers to instruments.

- The STEPS and Pattern pages choose it freely; the SEQ page only browses the
  sequences.
- `setInstrumentStepSeq()` accepts `0..19`.
- The default mapping is `instrumentStepSeq_[t] = t` (instrument 1 → sequence 1,
  instrument 2 → sequence 2, …), and the remaining sequences (7–20) start
  unused. Two instruments may even share one sequence (a "unison" pattern),
  which is harmless and sometimes useful.
- Copy/paste operates on the instrument's current sequence.
- `stepSeqActivated_[32]` grows with the count; it is 1 byte per sequence.

Because the assignment is free, a **pattern** is a saved copy of the whole
6-instrument assignment (see [PATTERN page](#pattern-page-button-5)).

### Per-step data

`StepSeqValue` ([Sequencer.h:56](../firmware/src/app/midi/Sequencer.h#L56)) is
8 bytes. Reduce the note slots from **5 to 3** (3 simultaneous notes per step is
enough) to free bytes for expression:

```
values[0]  gate         1..100 % of one step (bit 7 = tie continuation, STEP_TIE_BIT)
values[1]  probability  0..127   (0 = 100%, otherwise 1..100 scaled)
values[2]  velocity     1..127
values[3]  note 1
values[4]  note 2
values[5]  note 3
values[6]  micro-timing 0..99 % of one step
values[7]  ratchet      (reserved, later phase)
```

The step size is unchanged (8 bytes). Reducing to 3 notes also fixes a latent
out-of-bounds read: the playback loops test `values[3 + n]` with `n < 6`, i.e.
up to `values[8]` past the 8-byte union
([Sequencer.cpp:359](../firmware/src/app/midi/Sequencer.cpp#L359)).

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
([Sequencer.cpp:524](../firmware/src/app/midi/Sequencer.cpp#L524)) becomes `< 3`.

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
([Sequencer.cpp:786](../firmware/src/app/midi/Sequencer.cpp#L786)),
`setSequenceBars()`, `setSequenceResolution()` and after loading a state.

### Step index and loop

In [`mainSequencerTic()`](../firmware/src/app/midi/Sequencer.cpp#L258) the
loop math is unchanged (`current16bitTimer_ & instrumentTimerMask_[i]`), only
the mask now comes from the sequence. The step index in
[`processActionBetwen()`](../firmware/src/app/midi/Sequencer.cpp#L359) uses the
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
`gateTicks = gate * ticksPerStep / 100` (gate = sounding length in % of a step;
a stored 0 means "no early off", i.e. full) and set
`instrumentGateOffTimer_[i] = stepStartTick + gateTicks`.
In the tick loop, before processing the next step, if
`currentTick >= instrumentGateOffTimer_[i] && instrumentGatePending_[i]`, send
the note-offs and clear the flag.

### Ties

A step is a **tie continuation** when bit 7 of `values[0]` is set *and* its
`values[3..5]` are the same as the previous step's: the note keeps sounding
instead of being retriggered. `stepRecordNotes()` sets the bit on every step of
a multi-step entry except the first; editing a step (`changeCurrentNote()`)
clears it so the edited note attacks. Gate is independent of the tie: the gate
byte's low 7 bits carry the length, so gate 0 with no tie bit is a full-step
note. The gate belongs to the **last** step of the run (the release is armed
there, from that step's start); the previous steps keep gate 0 so they never
cut the held note, and `changeCurrentGate()` enforces that.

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
│ Tempo: 124                   Swing: 16 │  header line 1 (y=26)
│ P04 Verse3 (1/2)                 > P05 │  header line 2 (y=41)
│ ▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐ │  beat bar (y=61)
│                                        │
│            PAGE CONTENT                │  y=72..262
│                                        │
├────────────────────────────────────────┤ y=266
│ [ TRACK  ] [ STEPS  ] [ GROOVE ]       │  tabs row 1 (y=270)
│ [ SEQ    ] [ PATT   ] [ HELP   ]       │  tabs row 2 (y=299)
└────────────────────────────────────────┘ y=320
```

- Sections written before the rename call the Pattern page "Track" and the Steps
  page "SEQ".
- Header: `SEQ`, sequence name, memory %.
- Two lines above the beat bar, the same on every sequencer page:
  - tempo (`Tempo: 124` / `Tempo: Ext`), swing (`Swing: 16`, aligned to the right);
  - the current pattern. `(1/2)` is the play count and loop count, shown when the
    pattern chains to another. `> P05` is that pattern, or in red the one
    waiting to start.
- There is no bar:beat text: the beat bar shows the position, including the
  count-in. On the Pattern page it sits above the strips, with the same width and
  bar marks, and its cursor moves one column (1/8) at a time.
- On the Steps page the beat bar is 7 px high, and green borders show where the bars of
  the grid play ([beatBlocks()](../firmware/src/app/ui/ScreenSequencer.cpp#L2342),
  [drawBeatBlocks()](../firmware/src/app/ui/ScreenSequencer.cpp#L2363)). One border per pass:
  4 for a sequence of 1 bar, 2 for 2 bars, 1 for 4 bars. The bar marks are dark green inside
  a border, cyan elsewhere. Drums show one bar at a time: bar 2 of 2 has a border on the
  bars 2 and 4.
- The active tab is drawn highlighted (yellow background); the others dark.
- A **short press of the `SEQUENCER` key** toggles play/stop; a **long press**
  stops and rewinds.

### Navigation: pages and the bottom bar

There is no separate HOME level: the sequencer always shows one page. The six
bottom buttons are:

| Button | Content |
|---|---|
| 1 | **Pattern** — multi-state `INST / SOLO / MUTE` (indicator below) |
| 2 | **Steps** — sequence editor, multi-state `N/V/G` ↔ `P/M/R` (indicator below) |
| 3 | **Edit** — multi-state `Groove / Patt / Seq` (indicator below) |
| 4 | **Play** — bordered button, big-font char 129 (green when running / grey when stopped); when the current instrument is armed it also shows char 130, 4 px to the right, grey when idle and **red** while recording and playing ("green play + red record"); short press = play/stop, long press = stop + rewind (on the STEPS page the cursor goes back to step 1 with it) |
| 5 | dynamic bordered button: **REC toggle** on the Pattern page (char 130, red when armed / grey off), **delete** on the Steps page (char 131, red), **mode switch** on the Pattern and Groove pages (char 132, white when the top block is active, yellow when the bottom block is active) |
| 6 | **Help** — bordered button |

Pressing a page tab selects that page; pressing the **already-active** Pattern,
Steps or Edit tab **cycles its state** (editor style). The Edit tab selects one
of the three edit pages (`Groove`, `Patt`, `Seq`) via its state. Each of those
pages has the same shape: a **top block** and a **bottom block**, each with a
header line, and two rows of `label` + `value` cells.

Turning an encoder redraws **only the value line it changes** (direct draw via
`redrawCellValue()` / `redrawCellInt()`), not the page: `drawGrooveValue()`,
`drawSeqValue()`, `drawPatternNameValue()` and `drawPatternMappingValue()`.
`canDirectDraw()` guards the direct draw; the full `refresh(16, 7)` is only used
when a refresh is already in flight, and when the whole page content changes
(pattern select/paste). Copy actions redraw nothing — their cells always read
`Turn`.

`MENU` goes to the synth menu (there is no intermediate level).

The multi-state tabs use a small indicator below the button: **yellow** for the
active state segment, **dark yellow** for the others. Adding states to another
tab is a per-tab change in `drawBottomButton()` plus its encoder handler.

### Pattern page (button 1) — multi-state tab

Overview of the current pattern, one row per instrument. The Pattern tab is a
**3-state button** with an indicator below it: `Main / Solo / Mute` (default
`Main`). Pressing the Pattern tab while it is already active cycles the state.

| State | E1 | E2 | E3 | E4 | E5 | E6 |
|---|---|---|---|---|---|---|
| `Main` | Tempo (internal clock) | Swing | Pattern | Sequence | Solo | Mute |
| `Solo` | Solo of instrument 1..6, one per encoder ||||||
| `Mute` | Mute of instrument 1..6, one per encoder ||||||

In `Main`, E4 to E6 act on the current instrument. Several instruments can be
soloed: only those play, muted or not. With no solo, the mutes apply again.
Solo is not saved and a load clears it. The sequence of each instrument is set
on the Edit pages.

A dark blue box marks what an encoder changes, in the position of the encoder:
top for E1 to E3, bottom for E4 to E6. In `Main`, tempo, swing and pattern have
a blue background in the header, and three boxes at the bottom show `Seq`,
`Solo` and `Mute` of the current instrument. In `Solo` and `Mute` the boxes are
replaced by `SOLO` or `MUTE` in large yellow letters. Each row has a blue box on
`S02` (`Main`) or on its `Off` / `On` value (`Solo`, `Mute`).

```
┌────────────────────────────────────────┐
│ Tempo: 124                   Swing: 16 │
│ P04 Verse3 (1/2)                 > P05 │
│ ▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐▐ │
│ 1 S03 │▂ ▂  ▅ ▂  ▂ ▂  ▅ ▂  ▂ ▂  ▅│ ▐ │
│ 2 S12 │█   █   █   █   █   █   █   │ ▐ │
│ ...                                    │
└────────────────────────────────────────┘
```

Each instrument is one line: number, sequence, strip and meter.

- **Strip:** in a grey frame, always 4 bars, one 5 px column per 1/8 note, bar
  height = velocity of the loudest step in the column. A tied note has no gap.
  A 1 or 2 bar sequence is repeated in a darker blue.
- **Silenced** rows (muted, or left out of a solo) are greyed and hide their
  meter; the instrument number turns dark gray.
- **Recording** is not shown on the rows: only the bottom buttons show it.
  Button 5 or Steps + Play toggles it. It is **exclusive** and follows the current
  instrument.
- **Solo and mute** are the per-track play controls.

### Undo / redo

**Steps + button 5**, or **MENU/BACK + button 5**, on any sequencer page. The same
combination again redoes.

- One level. One step is: a delete, a clear, a paste, a keyboard step entry, the
  turns of one encoder on the same cursor position, or a live take (Play to Stop).
- It restores the steps of the edited sequence, even if another one is shown.
  Length, resolution, patterns, tempo and mutes are not covered.
- Loading a song or writing steps over USB forgets it.

### Steps page (button 2)

Three boxes above the grid belong to E1 to E3: `Step` (cursor position, from 1),
`Size` (steps under the cursor) and `Inst 1` (its sequence, `S02`). The three
boxes below it belong to E4 to E6.

This is the main editing page. We **do not copy the current page verbatim**: the
visual language stays (velocity blocks, yellow cursor, `Note/Velo` readout at the
bottom), but the grid geometry is redesigned because the resolution is now
variable (16/32/64 steps per bar) instead of hard-coded to 64.

What the current page does
([ScreenSequencer.cpp:244](../firmware/src/app/ui/ScreenSequencer.cpp#L248)):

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
| `GRID_TOP` | 108 | top of the first row |
| `GRID_BOTTOM` | 228 | bottom of the last row |
| `GRID_H` | 120 | `GRID_BOTTOM - GRID_TOP` |
| `CURSOR_H` | 4 | cursor bar height |
| `GAP` | 10 | vertical room for cursor + gap per row |

Grey vertical lines mark the start, beats 2 to 4 and the end of the bar.
They are drawn in the gap before the step and run through all the rows.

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

Recording only happens while the STEPS page is active. The transport state picks
the mode:

| transport | mode | target |
|---|---|---|
| running | **live** | the step under the playhead |
| stopped | **step** | the step(s) under the cursor |

**Live recording** (`Sequencer::liveNoteOn/liveNoteOff/closeLiveChord`) is a
monophonic-to-3-note chord recorder that writes when the **last key is
released**:

- Note-ons only build the chord in memory (start step, start offset, velocity,
  up to 3 notes). Nothing appears on the grid while the keys are held.
- A note-on in a later step closes the previous chord at the start of that step
  and opens a new one; notes in the same step are added to the chord (max 3).
- Releasing a note clears its bit in the chord; when the last one is released the
  chord is written: the **attack step** (velocity, chord notes, `values[6]` =
  start offset in % of a step, gate 0 = full), then a **tie run** up to the
  release step with `STEP_TIE_BIT`, and the **gate** on the last step — the
  sounding length in % of one step (the held duration `endOffset - startOffset`
  when the release is inside the attack step), so the note stops exactly where
  the key was released.
- Playback honours a gate on a **tie** step, so a multi-step chord stops where
  the keys were released.
- The armed instrument (REC on the Track page) is required; the chord is
  recorded into the current instrument's sequence.
- A **muted** instrument still records (live and step), but the incoming note is
  not played: `newMidiNote()` skips `noteOnFromSequencer()` when `isMuted()`, so
  you can write a part silently.

**Step recording** (`newMidiNote` → `tmpStepValue_` →
`ScreenSequencer::newNoteEntered()` → `stepRecordNotes()`):

- Up to 3 notes are accumulated and written when the last one is released.
- The velocity is the played one unless `Velo K` is not `Keyb` (SEQ page); the
  ratchet, start, gate and probability come from the SEQ page defaults.
- `stepRecordNotes()` writes the same value into every step covered by the
  cursor, so a cursor of 4 records a 4-step-long note (tie). The cursor never
  crosses a bar, so a recorded note always fits in its bar. The gate sits on the
  last step of the run (the attack holds).

**Encoder edit** — E4 transposes the note of the cursor step(s)
(`changeCurrentNote`). On an empty step it creates a note, so a sequence can be
built entirely without a keyboard. All six note parameters (E4/E5/E6 in the two
Steps states) are only editable on the **first step of a run**: a tie step does
nothing. On an empty step only E4 (state 1) works, and it creates a note there
using the [SEQ page](#seq-page-button-4) defaults (`Velo M` + the four
expression defaults).

When the cursor covers **several blocks** the encoders switch to the
[multi-block relative edit](#multi-block-relative-edit): E4/E5/E6 then move every
block under the cursor by the same relative amount.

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
- **Gate**: a **1 px `COLOR_ORANGE` line 3 px above the top of the block**, at
  **all resolutions**, from the **note start to the release** (`gateLineRect()`):
  it starts at `x + M%·cellW` (the `M` micro-timing offset) and ends `G%` of a
  step later, in the last step of the run for a tied run. `G` is the **sounding
  length in percent of one step** (1..100, 100 = the whole step); a stored 0
  (data written before the unit change) is drawn as 100. Editing the gate
  repaints the step's run (block + gate).

#### Row vertical layout (per bar row)

Blocks grow up from the baseline; the gate line sits above the block:

```
 gate line .......... blockTop - 3     (1 px orange, width = sounding length)
 gap ................ 2 px
 block top .......... baseline - blockH
 block bottom ....... baseline - 1     (flush on the baseline)
 baseline ........... baseline         (1 px white)
 beat ticks ......... baseline - 3 .. -1   (1 px wide, at each beat)
 cursor / playhead .. baseline + 1 .. +4   (CURSOR_H = 4, same rect)
```

Block height reserves 3 px at the top of the row so the gate line always fits,
and a quarter of the height is fixed so a very low velocity stays visible
(`maxH = barH - 3`, `blockH = maxH/4 + velocity * (maxH - maxH/4) / 127`,
i.e. 26 / 11 / 4 px minimum for 1 / 2 / 4 bars).

Keeping ticks and the markers at fixed offsets is what stops the tick size from
changing as notes are edited or the markers move.

#### Playhead and edit cursor

The STEPS page has **two independent position markers**. They share the **same
rect**: the 4 px band in the gap below each row's baseline (`baseline + 1`,
`CURSOR_H`), i.e. the note-block footprint.

- **Edit cursor** (`stepCursor_`, gray `SEQ_COLOR_TEXT_DIM`): the only thing
  E1/E2 move. It is the target of the readout, of E4/E5/E6 (absolute or
  multi-block relative), of `Del`, of copy/paste and of step recording. It never
  moves on its own.
- **Playhead** (`playheadStep_`, yellow `SEQ_COLOR_ACCENT`): follows the
  transport, i.e. the same position as the yellow cell of the beat bar. It is
  always drawn, running or stopped, so scrubbing is visible; it is hidden during
  the precount.

Both are drawn in that order, so **when they collide (same step) the yellow
playhead covers the cursor**. The band of a row is always cleared and then
**both** markers are repainted (`redrawStepBand()`), so the cursor reappears as
soon as either of them leaves the shared step — including when the playhead moves
to another step **inside the same row**, which repaints the whole band once.

`sequencerStepTic()` calls `syncPlayhead()`, which repaints only the marker
bands whose row changed (never a full grid redraw). Play, stop, rewind, a bar
jump (`SEQ`+`1..4`) and a scrub (`SEQ`+`E1/E2`) move **only** the playhead: they
no longer touch the cursor or its size.

**The page stays editable while the transport runs.** The encoders, `Del`,
the clear long press and copy/paste act on the cursor at any time; only the
recording target depends on the transport: running records **live** into the
step grid at the playhead, stopped records **step by step** at the cursor.

#### Cursor

- **Cursor**: `CURSOR_H` (4 px) tall gray bar low in the gap **below each
  row's baseline** (`baseline + 1`, flush under the beat ticks), width
  `stepSize * cellW - 2` — the **same footprint as the note block**, so it sits
  exactly under it, starting at `x(stepCursor)`, on the cursor's own row. It sits
  in the gap under the bars so it never overlaps the velocity blocks. Moving the
  cursor redraws only the marker bands of the old and new rows. The yellow
  playhead uses the same rect (see
  [Playhead and edit cursor](#playhead-and-edit-cursor)).

  A block **never crosses a bar**: `stepCursor_ % resolution` is always a
  multiple of `stepSize_` (growing the size snaps the cursor down into the block
  that contains it), so `cursor + size <= resolution` and the drawn cursor is
  always the full selection. E1 moves by one block, so the cursor stays on the
  block grid; the whole selection is what E4/E5/E6, `Del`, copy and step
  recording act on.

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

- Header line above the grid: `T<instrument> <timbre name>` on the left and
  **`Seq-<nn>` in the large font** on the right.
- The current pattern is shown in the header, above the beat bar.
- Bottom readout: **one row, three compact fields** (labels abbreviated so they
  fit). The Steps tab has **two states**; the readout and the E4/E5/E6 meaning
  change with the state (the tab shows a 2-segment indicator below it; pressing
  the active Steps tab cycles the state).

  The readout is **two rows** in three columns: the parameter names in
  `COLOR_YELLOW` (y = 230) and their value in `COLOR_WHITE` (y = 242), both
  left-aligned on the same column x (22 / 82 / 158).

  **State 1** (default) — note, velocity, ratchet:
  ```
  Note  Velocity   Ratchet
  C-3   100        2
  ```

  **State 2** — micro-timing, gate, probability:
  ```
  Start  End      Proba
  12%    50%      50%
  ```

  - State 1 `Note`: note name + octave of the run's first note (`values[3]`),
    blank if empty.
  - State 1 `Velocity`: `values[2]` (run start).
  - State 1 `Ratchet`: `values[7]` (1 = off, run start).
  - State 2 `Start`: `values[6]` of the run start, **percent of one step**.
  - State 2 `End`: `values[0]` of the run's **last** step, **sounding length
    in percent of one step** (0 drawn as 100).
  - State 2 `Proba`: `values[1]` (stored 0..100, 0 = 100 %). Editing normalises
    the stored 0 to 100 first, so the top of the range blocks instead of
    wrapping to 1 %, and the value never goes back below 1 %.
  - Names are padded to the column width and values to 4 characters, so a state
    change or a shorter value leaves no stale glyph.
  - **Every field is a property of the run that starts on the cursor step.** On
    a tie step or an empty step the yellow names stay but all three values are
    `-` in a darker grey, and E4/E5/E6 do nothing.

  **Multi-block mode** — when the cursor covers **more than one block**, or a
  single block that does **not start on the cursor step**, the readout switches to
  a **relative** display: the names stay yellow, the values turn **green**
  (`SEQ_COLOR_ON`) and show the **pending change** of the current cursor window
  instead of an absolute value:

  ```
  Note  Velocity   Ratchet        Start  End      Proba
  +3    -12        -             0%     -50%     0%
  ```

  - The pending change is the accumulated encoder movement of the current window,
    clamped to its range (see [Multi-block relative edit](#multi-block-relative-edit)).
  - `Ratchet` has no multi-block meaning: it stays `-` in a darker grey and E6
    does nothing in state 1.
  - The pending change returns to `0` as soon as the cursor moves, changes size,
    or the instrument, the sequence or the Steps state changes.

#### Multi-block relative edit

A **block** is a tie run, so a cursor can cover 0, 1 or several of them. The
number of blocks under the cursor decides what E4/E5/E6 do:

| Blocks under the cursor | Behaviour |
|---|---|
| 0 | unchanged: readout `-`, nothing editable (E4 state 1 still creates a note on an empty step) |
| 1, starting on the cursor step | unchanged: absolute edit of that block |
| 1, starting before the cursor, or 2+ | **relative edit** of every block the cursor covers |

The relative edit (`Sequencer::changeWindowNotes/Velocity/MicroTiming/Gate/Probability`)
walks the runs that overlap `[stepCursor_, stepCursor_ + stepSize_)` and applies
the same change to all of them. A run that starts **before** the cursor is edited
**whole**, so a large cursor starting in empty steps still reaches the block it
touches.

| Encoder | Parameter | Range of the pending change |
|---|---|---|
| state 1 E4 | note (transpose) | **-24 .. +24** |
| state 1 E5 | velocity | **-100 .. +100** |
| state 1 E6 | ratchet | not available (`-`) |
| state 2 E4 | `Start` micro-timing | **-50 .. +50** |
| state 2 E5 | `End` gate | **-50 .. +50** |
| state 2 E6 | `Proba` | **-50 .. +50** |

- Each detent applies its `±1` to the data **and** to the pending change, so
  turning back by the same amount restores the original values.
- A note is never pushed out of `1..127`: if **any** note of a block would leave
  the range, that turn moves **nothing at all** (the whole window is left
  untouched, so chord intervals are preserved) and the pending change does not
  move either. Velocity clamps to `1..127`, the percentages to their own range.
- Only the affected blocks are repainted (`refreshStepBlock()`); the tie
  structure never changes, so no full refresh is needed.

#### Encoders and keys

The bottom buttons are **page tabs** (see [Page tabs](#page-tabs)), so they are
not step actions. Step actions use the encoders and long presses:

| Input | Action |
|---|---|
| E1 | move cursor by one block (`stepSize` steps per tick, wraps within the sequence) |
| E2 | cursor size (1, 2, 4, 8, 16, 32 — clamps to `resolution`, snaps the cursor into its block) |
| E3 | sequence number 1..20 |
| **state 1** E4 | note of the cursor step(s): absolute, or a relative transpose of **-24..+24** when several blocks are under the cursor |
| **state 1** E5 | velocity of the cursor step(s): absolute, or relative **-100..+100** |
| **state 1** E6 | ratchet of the cursor step(s) (1 = off, 2..4 hits); not available on several blocks |
| **state 2** E4 | micro-timing of the run (0..99 % of a step), relative **-50..+50** on several blocks |
| **state 2** E5 | gate of the run (1..100 % of a step, stored on its last step), relative **-50..+50** on several blocks |
| **state 2** E6 | probability of the cursor step(s) (0 = 100 %), relative **-50..+50** on several blocks |
| `SEQUENCER` + E1 | scrub the playhead, one beat per detent |
| `SEQUENCER` + E2 | scrub the playhead, 1/16 bar (64 ticks) per detent |
| **press active SEQ tab** | cycle state 1 ↔ state 2 |
| **button 5** | `Del` — delete the notes under the cursor step(s) (char 131); when there is nothing to delete the cursor moves forward one block (same as E1 turned right); **long press** clears the whole sequence |
| Play button (4) short press | play / stop |
| `SEQUENCER` long press | stop + rewind |
| `Prev` / `Next instrument` | select the instrument shown |
| Steps held + E3..E6 | Vary, Shift, Human, Fill: see [Step actions](#step-actions) |
| Edit (button 3) held + encoder | Bars, and the same actions on all the drums: see [Step actions](#step-actions) |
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
| 8 | marker bands: clear both, draw the edit cursor and the playhead |
| 7 | playhead init |
| 6..1 | page tabs (`TRACK`, `STEPS`, `GROOVE`, `SEQ`, `PATT`, `HELP`), active highlighted |

The marker bands (8) are also refreshed alone, outside the full sequence, on
their own small `refresh(a, b)` call while the grid is unchanged (cursor move =
`refresh(13, 8)`, so the readout and both markers update together; statuses
11/10 are unused gaps). While the transport runs, `syncPlayhead()` repaints only
the band of the rows whose playhead step changed, so the cursor is never
disturbed.

**Partial redraw for step edits.** Editing a step's note, velocity, probability,
gate or micro-timing redraws only the affected run via `refreshStepBlock()`
(block + gate line); the ratchet updates only the readout via
`refreshStepReadout()`. Both use a **guarded direct draw**
(`canDirectDraw()`): they draw directly only when no state-machine refresh is in
flight (`refreshStatus_ == 0`) and the TFT action ring is not busy
(`pending <= 100`); otherwise they fall back to `refresh(16, 7)`. The guard is
essential — the 256-entry ring has no overflow check, so interleaving a direct
draw with an in-flight refresh can corrupt a `fillArea`'s size (a block drawn at
the wrong size). Sequence/length/resolution changes, clear and paste still use
the full refresh.

### Steps page of a drum sequence

A sequence is a list of notes or a **drum sequence**. A drum sequence has its own
Steps page: one line per drum, one bar at a time
([ScreenSequencerDrum.cpp](../firmware/src/app/ui/ScreenSequencerDrum.cpp)). Editing a drum never changes the others.

**Data.** The 8 bytes of a step are packed another way
([DrumStep.h](../firmware/src/app/midi/DrumStep.h)):

| Bits | Content |
|---|---|
| 0..11 | one bit per drum that plays |
| 12..59 | one byte per hit, in the order of the drums, **6 hits at most** |
| 60..63 | free, 0 |

A hit has a level (16), a ratchet (1 to 4) and a probability (100, 75, 50, 25 %).
There is no gate, tie, slide or micro-timing: a drum is released at the end of its
step ([processDrumSteps()](../firmware/src/app/midi/Sequencer.cpp#L2438)). Swing
applies, the transposition does not.

**Which sequences.** One bit per sequence, `drumSequences_`, saved at the end of
the state blob: 0 in older files, so their sequences stay notes. An empty sequence
becomes a drum sequence at its first hit when the engine has drums. `Type` on the SEQ page
converts a sequence ([setDrumSequence()](../firmware/src/app/midi/Sequencer.cpp#L2676)):

- to `Drums`, notes that match no drum are lost, and so is what drums do not have;
- to `Notes`, 3 hits per step stay, with the highest velocity, ratchet and
  probability of the three.

Undo gives the sequence back.

**Which drums.** The engine tells its drums, 12 at most, with
[getDrumCount()](../firmware/src/app/synth/SynthEngine.h#L379),
[getDrum()](../firmware/src/app/synth/SynthEngine.h#L382) and
[getDrumOfNote()](../firmware/src/app/synth/SynthEngine.h#L387). On an engine without
drums, a drum sequence plays the General MIDI notes of
[kGmDrums](../firmware/src/app/midi/DrumStep.h#L107).

| Input | Action |
|---|---|
| E1 | cursor position; the grid follows on the next bar |
| E2 | cursor size: E5, E6 and button 5 act on all the steps under it, so size 1/1 and E5 turned right fill a bar |
| E3 | sequence of the instrument |
| E4 | drum |
| E5 | level; below 1 the hit is removed, turning right on an empty step adds one |
| E6, state 1 | probability |
| E6, state 2 | ratchet |
| Steps button | state 1 ↔ state 2 |
| button 5 | remove the hits of the drum under the cursor, or move forward by the cursor size when there is none; **long press** clears the drum in the whole sequence |
| Steps held + E3..E6 | Vary, Shift, Human, Fill: see [Step actions](#step-actions) |
| Edit (button 3) held + encoder | Bars, and the same actions on all the drums: see [Step actions](#step-actions) |
| `Prev` long press | copy the steps under the cursor. A popup asks what: button 1 the selected drum, button 2 `All`; any other button or an encoder cancels |
| `Next` long press | paste at the cursor: a single drum goes to the selected line, which can be another one, and the others stay; `All` pastes the whole steps. Empty steps erase nothing, and a step with 6 other drums is skipped: `6 max`. Notes and drums do not mix: `Cannot` |

New hits take `Velo M`, `Ratchet` and `Proba` of the default values.
**Recording** ([recordDrum()](../firmware/src/app/midi/Sequencer.cpp#L2629)) adds the
played drum to the step. Stopped, it goes to the first step under the cursor, which moves on
when the keys are released. Running, it goes to the closest step; when that step is
the next one, the sequencer does not play the drum a second time. A 7th drum is
refused, with the popup `6 max` when stopped.

### Step actions

Both Steps pages, notes and drums
([ScreenSequencerActions.cpp](../firmware/src/app/ui/ScreenSequencerActions.cpp),
[applyStepAction()](../firmware/src/app/midi/Sequencer.cpp#L2766)). Hold **Steps** to act on the
selected drum, **Edit** to act on all of them, and turn an encoder:

| Encoder | Steps held | Edit held |
|---|---|---|
| E1 | `Move`: the playhead, by 1/16 of a bar | `Bars`: the length, 1, 2 or 4 bars, with the content repeated ([repeatSequence()](../firmware/src/app/midi/Sequencer.cpp#L3046)). Never shorter than the original |
| E2 | `Move`: the playhead, by 1/4 of a bar | - |
| E3 `Vary` | 0..8 random changes: a hit removed, added or moved | the same on all the drums |
| E4 `Shift` | the steps earlier or later, wrapping around. A tied note that crosses an edge is cut there | the same on all the drums |
| E5 `Human` | 0..8: random levels, further from the original as it grows. Notes: velocity, and a slightly later start | the same on all the drums |
| E6 `Fill` | a hit every 1/4, off-beat (`offb`), 1/8 or 1/16, like the first one under the cursor. No hit: a drum uses the default values, notes do nothing | a beat: `Hous`, `Tech`, `Rock`, `Funk`, `Hip`, `Elec`, `DnB` or `Rand` |

- They act on the steps under the cursor, or on its whole bar when the size is one step.
- On notes, E3 to E6 do the same with both buttons. Vary only uses the notes already there.
- The amount counts from the steps saved by the undo when the turn began, so 0 gives them
  back. Leaving 0 again gives another random result.
- Fill replaces nothing. A drum step with 6 other drums is skipped: `6 max`.
- Steps + button 5 undoes and redoes the actions of both buttons, the length included.

**Beats** ([applyBeat()](../firmware/src/app/midi/Sequencer.cpp#L3138)). Six lines of 16 steps for
each style, in [kBeats](../firmware/src/app/midi/Sequencer.cpp#L3074): `X` always loud, `x` always,
`1` to `9` 10 to 90 % of the time, soft. The drums are found by their General MIDI note: one
that the kit does not have, or that already plays in the selection, is skipped.

**Boxes.** After 200 ms, or at the first turn, the encoder boxes show these actions and their
amount, with green labels for Steps and cyan ones for Edit
([drawActionBoxes()](../firmware/src/app/ui/ScreenSequencerActions.cpp#L133)). The usual boxes come
back at the release, which is then not a click. See
[buttonHeld()](../firmware/src/app/ui/ScreenSequencerActions.cpp#L61) and
[A button held with an encoder](add_new_engine.md#a-button-held-with-an-encoder).
The buttons change too
([drawHeldButton()](../firmware/src/app/ui/ScreenSequencer.cpp#L1524)): the one held has a yellow
border, the others show what they do then, and are empty when they do nothing.

| Button | Steps held | Edit held |
|---|---|---|
| 1 | `Bar -`: the playhead one bar back | - |
| 2 | held | - |
| 3 | `Bar +`: the playhead one bar forward | held |
| 4 | record icon: red to start recording, gray to stop it | - |
| 5 | `Undo`, or `Redo` after an undo. Gray: nothing to undo | - |
| 6 | - | - |

**Help.** The help of the Steps page has two pages: `?` shows the first, then the second,
then closes.

### New: clear everything

`Menu > Seq > New` asks, then calls
[newSequence()](../firmware/src/app/midi/Sequencer.cpp#L1634): the sequencer stops, and the 32
sequences, the 16 patterns, mute, solo, rec, the name and the undo are reset. The tempo,
clock, swing, precount, metronome, default values, transposition and copied steps stay.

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
│              Default values            │
│  Velo M   Velo K    Ratchet            │
│  100      Keyb      1                  │
│  Start    End       Proba              │
│  0%       100%      100%               │
│                                        │
│ [ TRACK  ] [ SEQ    ] [ Edit   ]       │
│ [ Play   ] [        ] [ Help   ]       │
└────────────────────────────────────────┘
```

**Two states, toggled by button 5** (char 132, same behaviour and colours as the
Groove and Pattern pages): the focused block is drawn in `COLOR_YELLOW`, the
other one dim.

**State 0 — Sequence**

- E1 sequence shown (1..32). It only browses: the instrument and the pattern keep
  their sequence, which is changed on the STEPS and Pattern pages. The page opens
  on the sequence of the instrument. E2 length in bars (1/2/4), E3
  resolution (16/32). There is no Clear and **no
  per-sequence name** (the old `Name` field was the single bank-level name and
  was removed as misleading).
- Copy/paste is a **long press on `Prev` / `Next instrument`** (whole sequence,
  the one shown on this page), and on the STEPS page that gesture copies only the notes
  under the cursor.

- **`Type`** (E4, second row): `Notes` or `Drums`, see
  [Steps page of a drum sequence](#steps-page-of-a-drum-sequence). An empty
  sequence of a drum engine always shows `Drums`.

**State 1 — Default values**

Used when a note is entered in the step grid (`SeqNoteDefaults`, one global set
saved with the sequence state):

| Input | Field | Range | Default |
|---|---|---|---|
| E1 | `Velo M` | 1..127 | 100 |
| E2 | `Velo K` | `Keyb` (= 0) or 1..127 | `Keyb` |
| E3 | `Ratchet` | 1..4 | 1 |
| E4 | `Start` (micro-timing) | 0..99 % | 0 % |
| E5 | `End` (gate length) | 1..100 % | 100 % |
| E6 | `Proba` | 1..100 % | 100 % |

- `Velo M`: velocity of a note created with the note encoder (E4 on an empty
  STEPS step).
- `Velo K`: keyboard entry. `Keyb` keeps the velocity that was played; 1..127
  ignores it and uses that value.
- The other four are the defaults for **both** entry paths.
- A multi-step creation puts the gate on the **last** step of the run and 0 on
  the attack/continuations, so the note holds for its whole length.
- **Live recording ignores all six**: it keeps the played velocity, the measured
  start offset and release position, and its own ratchet/probability.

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
    uint8_t next;                          // 0 = loop, else 1 + next pattern
    uint8_t loops;                         // plays before going to next, 0 = 1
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
│  Number   Name     Loop                │
│   03      Verse2   1                   │
│                    Next                │
│                    4                   │
│                                        │
│               Inst:Seq                 │
│  I1       I2       I3                  │
│  Seq-05   Seq-03   Seq-08              │
│  I4       I5       I6                  │
│  Seq-01   Seq-01   Seq-12              │
│                                        │
│ [ TRACK  ] [ SEQ    ] [ Edit   ]       │
│ [ Play   ] [ icon ] [ Help   ]         │
└────────────────────────────────────────┘
```

The page has **two sub-modes**, toggled by **button 5** (big-font char 132,
white in normal mode, yellow in association mode). The header of the active
block is yellow, the other one is dimmed:

- **Normal mode** (default): the top block is active — `Number`, `Name`, `Loop`,
  `Next` and the `Pattern` header are drawn **yellow**. Encoders: **E1 select**
  (`+`/`-`, wraps 1..16); **E2 name** cycles the predefined list; **E3 loop**
  (1..4); **E6 next** (wraps 1..16). E4/E5 unused. See
  [Pattern chaining and change timing](#pattern-chaining-and-change-timing).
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
  (not the pattern) on the other pages.
- Recall loads `instrumentStepSeq_` for the 6 instruments. While playing, it
  happens when `Change` says (now, next bar or end of the pattern).
- `currentPattern_` is persisted in the state blob; older files default to 0.
  On load, out-of-range assignments/names are sanitised to identity / slot index.

### HELP page (button 6)

Full-page help for the **current page**: the encoder map plus the key map
(transport, copy/paste, delete). Replaces the transient popup
([ScreenSequencer.cpp:376](../firmware/src/app/ui/ScreenSequencer.cpp#L380)).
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
held notes, re-syncs the per-instrument step index so the
skipped range is not replayed, and is a no-op during precount.

`Sequencer::rewind()` arms `instrumentStepFirst_` so the step sitting on the
playhead (step 0) fires on the first processed tick — without it the index is
already 0 and the "index changed" test never triggers, which used to lose the
first step of the very first pass. `setPosition()` clears the flag: a deliberate
jump resumes without retriggering the step under the playhead.

These combos are detected by the encoder driver
([Encoders.cpp:205](../preen_lib/src/input/Encoders.cpp#L208)): the two-button
path emits `ENCODER_TWO_BUTTON_PRESSED` (`SynthState::twoButtonsPressed()`), the
encoder-while-held path emits `ENCODER_TURNED_WHILE_BUTTON_PRESSED`
(`SynthState::encoderTurnedWhileButtonPressed()`). Both are marked "used" so the
`SEQUENCER` key does not also toggle play/stop.

On the STEPS page these combos move the yellow playhead only (see
[Playhead and edit cursor](#playhead-and-edit-cursor)); the gray edit cursor
stays where it is, and `sequencerStepTic()` moves the playhead on each step
change.

A tab long press is **context-dependent**: on the `SEQ` page the `SEQ` tab stops
and rewinds, on the `STEPS` page the delete button clears the whole sequence.
Deleting the cursor steps is done with button 5 on the STEPS page.

Long press is detected by the encoder driver at 350 ms
([Encoders.cpp:205](../preen_lib/src/input/Encoders.cpp#L208)) and is available
on **all** buttons, including `Prev`/`Next` (buttons 7/8) and the bottom
buttons 1–6. Encoder **push** is not used anywhere (some units lack it).

## Pattern chaining and change timing

- **Next** (PATTERN page, E6): each pattern names the one played after it. The
  default is itself, so it loops. The jump is made at the end of the pattern,
  which is the end of its longest sequence that has notes.
- **Loop** (PATTERN page, E3): 1 to 4, default 1. The pattern is played that
  many times before going to Next. The count restarts when a pattern is entered
  and on rewind. A pattern selected by hand does not wait for the loops.
- **PATTERN page layout:** `Number`, `Name`, `Loop` on the first row and `Next`
  under `Loop` (E6). There are no copy/paste encoders: hold `Prev` to copy and
  `Next` to paste.
- **Change** (GROOVE page, E6): when a pattern selected while playing takes
  over. `Now` is immediate, `Bar` (default) waits for the next bar line, `Seq`
  waits for the end of the pattern. Only the pattern selected at that moment
  counts; its number is red while it waits. A selected pattern wins over Next.
  When stopped, the change is immediate.
- **Position:** `Bar` carries on from the same position. `Seq` and Next start
  the new pattern at bar 1, rewinding the timeline if a longer pattern would
  otherwise be entered half way.

All are saved with the sequence; older saves load as loop to itself, 1 play and `Bar`. See
[checkPatternChange()](../firmware/src/app/midi/Sequencer.cpp#L1133).

## USB console commands

The sequencer can be read and edited from a computer with the `seq` command of
the USB console, handled by
[cmdSeq()](../firmware/src/platform/usb/usb_console.cpp#L2769).
`n` is a sequence (`1..32`), `t` an instrument (`1..6`), `p` a pattern (`1..16`).

| Command | Effect |
|---|---|
| `seq dump song` | tempo, clock, swing, tracks and sequences |
| `seq dump pattern [p]` | one pattern, or all 16 |
| `seq dump steps <n>` | the steps of one sequence, binary |
| `seq push steps <n>` | replace the steps of one sequence, binary |
| `seq set tempo <10..255>` | tempo, refused with the external clock |
| `seq set clock int\|ext` | clock source |
| `seq set swing <0..66>` | swing |
| `seq set bars <n> <1\|2\|4>` | length of a sequence |
| `seq set res <n> <16\|32>` | steps per bar of a sequence |
| `seq set track <t> <n>` | sequence played by an instrument |
| `seq set mute <t> <0\|1>` | mute an instrument |
| `seq set pattern <p> <s1> .. <s6>` | the six sequences of a pattern |
| `seq set next <p> <n>` | pattern played after pattern `p` (`p` itself = loop) |
| `seq set loop <p> <1..4>` | plays of pattern `p` before going to its next one |
| `seq set change now\|bar\|seq` | when a selected pattern takes over while playing |
| `seq select <p>` | make a pattern current, following `change` |
| `seq clear <n>` | empty a sequence |
| `seq play` / `seq stop` | start, or stop without rewinding |

Edits are made in RAM: save the sequence from the device menu to keep them.

The reply formats and the step byte layout are in
[preenfm3_usb_console.md](preenfm3_usb_console.md#sequencer).
[seq.py](../scripts/seq.py) edits a sequence as readable text.

## RAM budget

One array lives in `.ram_d3`
([Sequencer.cpp:22](../firmware/src/app/midi/Sequencer.cpp#L22)):

```cpp
__attribute__((section(".ram_d3"))) StepSeqValue stepNotes[NUMBER_OF_STEP_SEQUENCES][MAX_STEPS];
```

The live-take pool (`SeqMidiAction actions[3072]`, 24 576 B) was removed.

### Allocation

| Symbol | Before | Now |
|---|---|---|
| `stepNotes` | 20 480 (`20 × 128 × 8`) | **32 768** (`32 × 128 × 8`) |
| `actions` | 24 576 (3072 ev.) | **0** |
| `pfm3Presets_` | 6 288 | 6 288 |
| `backupTimbre_` | 1 032 | 1 032 |
| **RAM_D3 total** | **52 376 (80 %)** | **40 088 (61 %)** |

One sequence costs 128 × 8 = 1 024 B, so the freed 24 576 B buy 12 more
sequences (20 → 32) and still leave ~24 KB free.

### State blob

The 1024 B state block uses ~250 B:

| Field | Size |
|---|---|
| `stepSeqActivated_[32]` | 32 B |
| `sequenceBars_[32]` | 32 B |
| `sequenceResolution_[32]` | 32 B |
| `patterns_[16]` | 112 B |
| metronome | 5 B |
| note defaults (`SeqNoteDefaults`) | 6 B |
| `drumSequences_` | 4 B |
| **total v5** | **~256 B** |

Still well inside 1024 B.

## Storage

### Bank file layout

A bank is `0:/pfm3/<name>.seq` (`SequenceBank.cpp`), a 4-byte version followed by
32 records of fixed stride.

| | Old (bank v1/v2) | Old dev (bank v3) | New (bank v4) |
|---|---|---|---|
| state block | 1 024 B | 1 024 B | 1 024 B |
| `actions` | 16 384 (2048 ev.) | 24 576 (3072 ev.) | — |
| `stepNotes` | 24 576 (`[12][256]`) | 20 480 (`[20][128]`) | **32 768** (`[32][128]`) |
| **record stride** | **41 984 B** | **46 080 B** | **33 792 B** |

A bank is therefore ~1.08 MB instead of ~1.47 MB.

### Version detection

`SEQUENCE_BANK_VERSION4` is the current version. The versions kept are the ones
that exist on `master` (v1/v2) plus the new v4; the dev-only v3 is dropped:

```cpp
switch (bankVersion) {
case SEQUENCE_BANK_VERSION1: loadSequenceDataVersion1(...); break;  // 6 seq  x 256
case SEQUENCE_BANK_VERSION2: loadSequenceDataVersion2(...); break;  // 12 seq x 256
case SEQUENCE_BANK_VERSION4: loadSequenceDataVersion4(...); break;  // 32 seq x 128
}
```

`isReadOnly()` compares against `SEQUENCE_BANK_CURRENT_VERSION`, so old banks
become read-only: they load (via the converter) but cannot be overwritten in
place. Saving always writes the current version, and `createSequenceFile()`
writes the new stride.

The inner **state version** is 5 (v1/v2 loaders kept for old banks, v3/v4
dropped).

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

### State blob (v5)

The state layout changed with the 32 sequences and the removed live take, so the
inner version is **5** (v1/v2 loaders kept for old banks, v3/v4 dropped):

```cpp
for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {   // 5 bytes each
    buffer[index++] = instrumentTimerMask_[t] ...;
    buffer[index++] = recording_[t];
    buffer[index++] = muted_[t];
    buffer[index++] = instrumentStepSeq_[t];
}
for (int s = 0; s < NUMBER_OF_STEP_SEQUENCES; s++) buffer[index++] = stepSeqActivated_[s];   // 32
for (int s = 0; s < NUMBER_OF_STEP_SEQUENCES; s++) buffer[index++] = sequenceBars_[s];        // 32
for (int s = 0; s < NUMBER_OF_STEP_SEQUENCES; s++) buffer[index++] = sequenceResolution_[s];  // 32
buffer[index++] = swing_;
buffer[index++] = precountBars_;
for (int p = 0; p < NUMBER_OF_PATTERNS; p++) { ... }                                           // 112
buffer[index++] = currentPattern_;
... metronome (5 bytes)
```

Total ≈ 250 B of the 1 024 B block.

### Migration defaults (v1/v2 → v5)

- For each instrument `t`, copy its old per-instrument bars into
  `sequenceBars_[instrumentStepSeq_[t]]`.
- Every other sequence: 4 bars, resolution **32**.
- `recomputeInstrumentTimers()`.
- Zero `values[6]`/`values[7]` of every step (old notes 4–5) so they are not
  misread as micro-timing/ratchet.
- Unused sequences (12–31) start empty; the old live take is dropped.

## File-level changes

| File | Change |
|---|---|
| [Sequencer.h](../firmware/src/app/midi/Sequencer.h) | `NUMBER_OF_STEP_SEQUENCES` 20→32, live-take pool and `actionsBars_` removed, live chord recorder, `STEP_TIE_BIT`, state v5 |
| [Sequencer.cpp](../firmware/src/app/midi/Sequencer.cpp) | live recording into the step grid, tie-step gate playback, v5 load, v3/v4 loaders dropped |
| [ScreenSequencer.h](../firmware/src/app/ui/ScreenSequencer.h) | Track tab 3 states, memory indicator and `refreshActivated` removed |
| [ScreenSequencer.cpp](../firmware/src/app/ui/ScreenSequencer.cpp) | Track page without the live column, live-record redraws, help text |
| [SequenceBank.h](../firmware/src/app/storage/SequenceBank.h) | `SEQUENCE_BANK_VERSION4`, current version bump |
| [SequenceBank.cpp](../firmware/src/app/storage/SequenceBank.cpp) | record stride 33 792 B, v4 loader, v1/v2 converter (skip the old actions), v3 dropped |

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
    [Sequencer.cpp:317](../firmware/src/app/midi/Sequencer.cpp#L317)). Compute a
    second one, `actionsTimer = current16bitTimer_ & actionsTimerMask_[i]`, and:
    - `processActionBetwen()` gets **both** ranges (step range from the
      instrument mask, actions range from `actionsTimerMask_`), or is split into
      `processStepsBetween()` and `processActionsBetween()`.
    - the wrap detection (`lastInstrument16bitTimer_[i] > …`) becomes two
      comparisons, one per layer, with separate `last…` variables.
    - the actions loop limit at
      [Sequencer.cpp:420](../firmware/src/app/midi/Sequencer.cpp#L420) and the
      `when` stamp in `insertNote()` at
      [Sequencer.cpp:551](../firmware/src/app/midi/Sequencer.cpp#L551) use
      `actionsTimerMask_[instrument]`.
    - `resyncNextAction()` uses `actionsTimerMask_[instrument]`.
39. `getFullState()` / `loadStateVersion3()`: persist `actionsBars_[6]`
    (6 bytes). Migration default: 4 bars.
40. Track page `LIVE` state sets `actionsBars_` per instrument (1/2/4 bars);
    changing it calls `recomputeInstrumentTimers()`.
41. TRACK page rows: show `R/M/S/L` plus `S<n>` / `L<n>` lengths as in the
    [Pattern page](#pattern-page-button-1) sketch, so both layers are visible.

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
5. STEPS page state 2 E5 → gate; bottom readout shows `End` (state 2).
6. STEPS rendering: gate underline (width = sounding length, gate 0 = full so no
   cut); grey block when probability < 100 %.
7. Probability is edited on the STEPS page **state 2** (E6), together with
   micro-timing (E5) and ratchet (E6); press the active Steps tab to switch
   between state 1 (note/velocity/ratchet) and state 2.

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
4. Expose both on the STEPS page: state 2 E4 = micro-timing, state 1 E6 = ratchet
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
  step/gate state is cleared (reset, rewind, setPosition, mute, sequence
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

### Phase 7 — Polish (optional)

1. HELP page: fill the encoder/key map for every page.
2. Audition trigger refinement and any open points from
   [Open points](#open-points).

**Implementation notes**

- With any solo on, only soloed instruments are audible; otherwise those not
  muted (`isInstrumentAudible()`).
- TRACK row flags are `R`(rec) and `M`(mute).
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
- **Large cursor = relative multi-block edit**: every block the cursor covers is
  moved by the same pending change (note ±24, velocity ±100, start/gate/proba
  ±50, ratchet unavailable), shown in green in the readout and reset to `0` when
  the window changes.

## Open points

- PATTERN count: **16 confirmed** (112 B with predefined names), implemented.
- Step audition trigger (Phase 5) — still deferred.
- SEQ E3 inline name editor — deferred (no inline text UI yet).
- Cursor size steps: 1/2/4/8/16/32 ladder (clamped to resolution; 64 no longer exists).
