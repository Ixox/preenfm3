# PreenWave engine

PreenWave is a wavetable synth: two oscillators read tables of 24 waveforms, and
the position in the table can move while a note plays. It was written for the
preenFM3.

Code: [firmware/src/app/engine/preenwave/](../firmware/src/app/engine/preenwave/)

| File | Contents |
|---|---|
| `PreenWaveParams.h` | Parameters, sources and targets of the matrix, CC numbers |
| `PreenWaveEngine.*` | Notes, voice budget, MIDI, presets |
| `PreenWaveDsp.*` | Sound of one voice, envelopes, LFOs, matrix |
| `PreenWaveTables.*` | Factory tables, and loading of the .wav files |
| `EditorPreenWave.*` | Screens, see the [navigation map](navigation_page_tree.md#7-preenwave) |
| `tools/gen_wavetables.py` | Computes the factory tables, during the build |

Contents: [how the code works](#how-the-code-works),
[where to change what](#where-to-change-what), [rules](#rules), then the reference of the
[sound](#sound), the [effects](#arpeggiator-and-effects), the
[WAV files](#wavetables-on-the-sd-card), the [voices](#number-of-voices), [MIDI](#midi),
the [presets](#presets), the [bank](#preset-bank) and the [tests](#tests).

## How the code works

There is one `PreenWaveEngine` per instrument. The states of the voices
(`PreenWaveVoice`) are shared, one for each voice of the synth, in the memory that all
the engines use for their voices
([VoiceMemory.h](../firmware/src/app/engine/common/VoiceMemory.h)): `voiceState()` is only
valid for a voice that PreenWave has.

A value goes through three structures:

1. `PreenWaveParams`: the knobs, as they are saved in a preset.
2. `PreenWavePatch`: what the sound needs, computed from the knobs for all the voices.
3. `PreenWaveVoice`: the state of one note, with `mod`, the sum of the matrix for each
   target.

**In the audio interrupt**, for each block of `BLOCK_SIZE` samples:

- `PreenWaveEngine::prepareBlock()`: calls `updatePatch()` if a parameter has changed,
  moves Pos and Amount towards their knobs, and moves the Free LFOs.
- `PreenWaveEngine::voicesNextBlock()`: `keepBudget()`, then `preenWaveRender()` for each
  voice that plays.
- `preenWaveRender()`: `modulate()` (envelopes, LFOs, matrix), `renderOscillator()` for B
  then for A, `mixSourcesOf()`, then `renderFilter()`.

The notes and the MIDI messages come here too: `playNote()` and `playMono()` choose the
voice, `startVoice()` starts it.

**In the main loop:**

- `preenWaveTablesTask()`: reads the .wav files, one frame at a time.
- `EditorPreenWave::mainLoopTask()`: draws what has changed.
- `PreenWaveEngine::engineParamChanged()`, for the encoders: writes the parameter and sets
  `patchChanged_`. A CC or an NRPN reaches the same method, in the audio interrupt.

### Tables in memory

A table has 24 frames. Each frame is stored in 8 levels, with half the harmonics of the
previous one: 256, 128, 64... down to 2. `renderOscillator()` chooses the level from the
pitch and from the warp, reads two frames and mixes them.

| Data | Size | Place |
|---|---|---|
| Levels 1 to 7 of a table | 54 KB | Flash, 8 tables (2 in the small and prod firmwares) |
| Level 0, 256 harmonics (`lowTable`) | 48 KB | Flash, only for Analog, Growl and Sync saw |
| A .wav file, levels 1 to 7 | 54 KB | RAM, 2 files: one in RAM_D1, one in RAM_D2. In the small and prod firmwares, one file, in RAM_D1 |

`lowTable` is `nullptr` for the others: the oscillator then uses level 1. The factory
tables are read directly from the flash.

`LEVELS` in `gen_wavetables.py`, `PW_FRAME_SIZE` and `PW_LOW_FRAME_SIZE` in `PreenWaveDsp.h`,
and `levelOffset` in `PreenWaveDsp.cpp` describe the same layout: change them together.

### Screen

The editor draws the whole screen itself, with a
[Canvas](../firmware/src/app/ui/Canvas.h): one picture, six knobs, six tabs.

`mainLoopTask()` runs every 50 ms:

1. `readShown()` copies all that the screen shows into `shown_`.
2. The `...Moved()` methods compare it with the previous copy.
3. Only the zones that changed are drawn, by `paintCanvas()`.

So a change that comes from MIDI or from the console is also shown. When a picture shows
something new, add it to `Shown`, to `readShown()` and to the `...Moved()` method of this
picture. If not, the picture stays still when only this value changes.

## Where to change what

| Change | Where |
|---|---|
| New parameter | At the end of the enum, before `PW_PARAM_COUNT`, and its row at the end of `preenWaveParamInfo`. Then `PreenWavePatch` and `updatePatch()`, the DSP, `paramOf()` in the editor, and the bank script. It is saved without more code. After `PW_VOICE`, it also appears by itself on the VOICE page |
| New CC | `PreenWaveControlChange` and `ccGroups`. The NRPN is automatic |
| New warp | `PreenWaveWarp`, `warpNames` and the maximum of both `Warp` rows of `preenWaveParamInfo`, then `setupWarp()`, `warpPhase()`, `renderOscillator()`, `preenWaveShapeIndex()` for the picture, and `warpCost` |
| New target or source of the matrix | At the end of `PreenWaveDest` or `PreenWaveSource`, and in `targetNames` or `sourceNames`. Then `preenWaveRender()` and `destOf()` for a target, `modulate()` and `colorOfSource()` for a source |
| Sound of a factory table | Its function in `gen_wavetables.py`. Add it to `BRIGHT` if it needs more than 128 harmonics |
| New factory table | Not simple: see the rules |
| New page | The ten places of the two rows are taken: add a view to a page (`tabViews`), or a row. `rowTabs`, `tabNames`, `tabViews`, `tabColors`, `paramOf()`, `paintPicture()`, `pictureMoved()`, and [navigation_page_tree.md](navigation_page_tree.md#7-preenwave) |
| Preset of the bank | `SOUNDS` in the [bank script](#preset-bank) |

## Rules

- **Numbers of the parameters:** they are the NRPN numbers and the places in the presets.
  Never move one. A new one goes at the end, and 0 must be the value that changes nothing.
- **Numbers in the presets:** warps, targets, sources, tables and LFO shapes are saved
  by number. Add at the end, do not change the order.
- **`PW_FACTORY_TABLES` (8) also means "a .wav file"** in the presets. With a 9th factory
  table, the older presets that use a file would play this table. Convert them when they
  are loaded. It is the same for a new LFO shape: `PW_LFO_USER` is the last one.
- **No steps:** a value that jumps between two blocks clicks. Make it move sample by sample
  from its value in the previous block, kept in `PreenWaveVoice`. Pos and Amount also need
  about 20 ms to follow their knobs (`towardsKnob()`).
- **Pos moves by one frame per block at most**, in `renderOscillator()`: only two frames are
  read in a block.
- **SD card:** only in the main loop. Its DMA writes in RAM_D2, or in RAM_D2B with
  `PREENWAVE_LITE`, not in the default memory.
- **`storageBuffer`** is shared with the loads and saves of the presets. The FFT of the .wav
  files uses it: nothing may stay in it from one frame to the next.
- **CPU:** the cost is in the loops for each sample and each copy of the unison. They
  use integers for the phase, because conversions to float are slow there.
- **After a change that costs CPU**, measure again: see [Number of voices](#number-of-voices).

## Sound

```
osc A ─┐
osc B ─┼─ mix ─ drive ─ stereo filter ─┬─ volume, envelope 1 ─ Fx2 ─ reverb
sub   ─┤        └───────── dry ────────┘
noise ─┘
```

### Oscillators A and B

| Parameter | What it does |
|---|---|
| Table | One of the 8 factory tables, or a .wav file |
| Pos | Position in the table |
| Level | 0: the oscillator is not computed, unless a connection moves its Level or it modulates the other one (FM) |
| Warp, Amount | Deforms the waveform, see below |
| Pan | |
| Unison | 1 to 7 copies of the oscillator |
| Detune, Width | Pitch and stereo spread of the copies |
| Octave, Semi, Fine | Tuning, Fine in cents |

Factory tables: Analog, Vowels, Harmonics, Glass, Growl, Sync saw, Organ,
Bells.

`Vowels` goes through A, E, I, O and U: Pos at 0, 25, 50, 75 and 100 %. Its
resonances are at their place on C3 and move with the note, so it sounds most like
a voice between A2 and E3. The filter can hide the vowels, which need the sound up to
3 kHz: use a cutoff of 6 kHz or more with little resonance, LP 12, or a filter Mix of
50 %.

`Growl` is a mouth that opens and closes, with distortion. It is tuned for C2 and made
for basses, with an LFO on Pos.

Each table is stored with fewer and fewer harmonics, for higher and higher notes. The
low notes (below about G2) of Analog, Growl and Sync saw have 256 harmonics. The other factory
tables, which have next to nothing above, and the .wav files have 128 at most: it saves
240 KB of flash and 96 KB of RAM. On a very bright .wav file with the filter open, a
note below C2 has less treble: a C1 has nothing above 4.2 kHz.

The small and prod firmwares (`cmake --build build --target small`, or `prod`) only have
Analog and Vowels, to save 422 KB of flash, and room for one .wav file instead of two. A
preset that uses another table plays Analog there: 13 of the 37 factory presets. It keeps
its own table: its name is still shown, and a normal build plays it. The lite
[preset bank](#preset-bank) has no such preset. When a second .wav file is needed at the
same time, the editor shows `no room`.

With `PREENWAVE_LITE`, the Mixer writes LITE over the logo (`drawLiteTag()` in
[EditorEngine.cpp](../firmware/src/app/ui/EditorEngine.cpp)).

Both use the define `PREENWAVE_LITE`, set in the
[CMakeLists.txt](../firmware/src/app/engine/preenwave/CMakeLists.txt) of the engine. In the prod
firmware, PreenWave takes 265 KB of flash, 55 KB of RAM_D1, 14 KB of DTCM and 2 KB of RAM_D2B.

#### Warp

The waveform is like a drawing that the oscillator reads from left to right, once per
cycle. Pos chooses the drawing. Warp changes how it is read: faster, slower, in jumps
or in another order. Amount sets how much. The note stays the same, but the uneven
reading adds harmonics.

| Warp | How the drawing is read | What you hear |
|---|---|---|
| Sync | Up to 4 times too fast: it starts again before the end of the cycle | Tearing, screaming lead |
| Bend | One half fast, the other half slow | Brighter, a bit nasal |
| PWM | Squeezed into the start of the cycle, then it waits for the next one | Thin and hollow, like a narrow pulse |
| Mirror | Forwards, then backwards. Below 100 % it only comes part of the way back, then jumps to the start | Bright edge, softer at 100 % |
| Quant | In jumps, from 64 steps down to 4 | Digital, lo-fi |
| FM | The other oscillator shakes the reading back and forth, even with its Level at 0 | Metal, bells, growl |

To hear it clearly: Analog with Pos at 0 % (a sine), Unison 1, the Level of the other
oscillator at 0, the filter open. Choose a Warp and turn Amount slowly. Then move
Amount with an envelope or an LFO.

FM costs the most CPU, Bend and Mirror a little, the others almost nothing. The cost
is for each copy of the unison.

### Filter and mix

| Parameter | What it does |
|---|---|
| Type | LP 12, LP 24, Band, High, Notch |
| Cutoff | 20 Hz to 20 kHz |
| Reso, Drive | |
| Key trk | The cutoff follows the note |
| Mix | Filtered sound against dry sound |
| Sub, Sub wave | Sine, triangle or square one octave lower |
| Noise, Volume | |

The output gain of the engine is 0.25, `voiceSumGain()` in
[PreenWaveEngine.h](../firmware/src/app/engine/preenwave/PreenWaveEngine.h).
It is 2 dB above the standard 0.2, because a wavetable has less energy than most
PFM3 sounds for the same peak. With more gain, 6-note chords often reach the
output limiter.

### Voice

| Parameter | What it does |
|---|---|
| Mode | Poly, Mono or Legato |
| Glide | Time to go to the pitch of the new note, 0 to 8 seconds: `8 * value³` |
| Glide on | Always, or Tied: only when another key is down |

Mono and Legato play one voice. The last key has priority, and the sound goes back
to a key still down when the last one is released. 16 keys are remembered. Mono
restarts the envelopes and the Retrig and Once LFOs at each note, Legato only when
no other key is down.

The glide takes the same time for all the intervals. It starts from the pitch heard
in Mono and Legato, and from the last note played in Poly. The sub, `Key trk` and the
`Note` source of the matrix follow it.

A change of Mode releases the notes.

### Envelopes

Three envelopes. The first one is also the volume of the note. Times go from 0
to 8 seconds: `8 * value³`. Curve bends the segments, Velocity makes the envelope
follow the velocity of the note.

### LFOs

Three LFOs with a shape of 8 points. Moving a point gives the shape `User`. Curve
bends the lines between the points; at its maximum the shape is made of steps.

The rate goes from 4 bars to 1/32, at the tempo of the sequencer or of the MIDI
clock, 120 BPM before the first one.

| Mode | |
|---|---|
| Free | One LFO for all the notes, which never stops |
| Retrig | Starts again with each note |
| Once | Plays once for each note, then stays on the last point |

### Matrix

16 connections: Source, Target, Amount, Smooth.

- Sources: envelopes 1 to 3, LFOs 1 to 3, macros 1 to 6, velocity, note, wheel,
  pressure, bend, slide (CC 74 or MPE).
- Targets: Pos, Level, Warp amount, Pan, Detune, Width and Fine of each
  oscillator, Cutoff, Reso, Drive, filter Mix, Sub, Noise, Volume.

An amount of 100 % moves the target over the whole range of its knob, and one
octave for Fine. Smooth slows the movement, up to about 4 seconds.

A macro does nothing until a connection uses it. In a new preset, macros 1 to 4
are connected to the cutoff, the position of A, the position of B and the drive.

On the screen, a parameter has up to three lines under its bar: how far the strongest
connections can move it, in the colour of their source. The other connections are
dots beside the value, five at most. The white dot is the value heard now, with all the
connections.

The quick way: hold the ENV or LFO button and turn an encoder. This creates the
connection or changes its amount. While the button is held, buttons 1, 2 and 3 choose
which envelope or LFO. The last button changes them into the pages that can be
modulated, to connect several of them without releasing ENV or LFO.

## Arpeggiator and effects

The ARP and FX pages change the settings shared by all the engines: arpeggiator,
Fx2 and reverb send. PreenWave only has its own screens for them. The settings of
the reverb itself are in the mixer.

Fx1 is not used: the filter of PreenWave replaces it. Its values stay in the preset
and do nothing.

ARP shows the steps of the pattern: high for an accent, with a cap of the colour of
the mode. On the first view, the bright step is the one played now
(`Timbre::getArpeggiatorStep()`).

| Cap | Mode |
|---|---|
| None | Normal |
| Cyan | Tie |
| Blue | Octave up |
| White | Ratchet |
| Amber | Chord |
| Red | Slap |
| Pink | Dyad |
| Purple | Octave down |

FX shows the way of the sound. The line over the effect is the dry sound. Over
100 %, Mix makes the effect louder.

## Random sounds

`Menu > Preset > Random > Preset`. Each field has 4 values, and `--` keeps this part of
the preset. `PreenWaveEngine::randomizePreset()` in
[PreenWaveEngine.cpp](../firmware/src/app/engine/preenwave/PreenWaveEngine.cpp).

| Field | What it changes |
|---|---|
| Oscs | Tables (the factory ones only), Pos, Level, Warp, Unison, tuning of B, Sub, Noise |
| Envelope | The three envelopes: short, long or anything |
| Filter | Type, Cutoff, Reso, Drive, Key trk |
| Modul | The LFOs, and the connections from the LFOs and the envelopes |
| Effects | Fx1, Fx2 and reverb send, the same for all the engines. Soft turns Fx1 off |

The connections of the macros, the velocity and the controllers stay, and so does Volume.
The cutoff has a minimum, to always hear something.

## Wavetables on the SD card

Put .wav files in `/pfm3/wavetbl`. They follow the factory tables in the list.

- 64 files at most, in alphabetical order.
- Name: 8 letters at most.
- Frames of 2048 samples, the format of Serum. Up to 256 frames are read, and
  spread over 24. A shorter file is one single cycle.
- 16, 24 or 32 bits, or 32-bit float. Only the left channel of a stereo file is
  read.

Two different files can be used at the same time, over all the instruments. The
editor shows `loading`, `not found` or `no room`.

The preset keeps the name of the file, not its contents.

## Number of voices

16 voices at most over all the instruments that use PreenWave. A heavy sound has
fewer: each voice has a cost, measured on the device, and the total has a limit
(`kBudget` in
[PreenWaveEngine.cpp](../firmware/src/app/engine/preenwave/PreenWaveEngine.cpp)).
When the limit is reached, the oldest notes fade out and the new one plays.
Unison, some warps and the effects of the FX page cost the most.

The other engines are not counted.

The costs are above `kBudget`, in 1/100 % of the CPU. To measure one, use the device: the
PC tests say nothing about its speed. Hold notes, and read the CPU and the number of voices
with the command `stats` of the USB console. Compare with and without what you measure, for
the same notes.

## MIDI

In the `Config` menu, `Midi in` and `Midi out` choose between CC and NRPN. The
encoders send the CC or the NRPN of the parameter. A received message is not sent
back.

These numbers are published: do not change them.

### CC

0 to 127 is the whole range of the parameter. For Pan, 64 is the centre.

| CC | Parameters, in order |
|---|---|
| 5 | Glide |
| 16 to 21 | Macro 1 to 6 |
| 22 to 27 | Oscillator A: Pos, Level, Warp amount, Pan, Detune, Width |
| 43 | Mode: 0 to 31 Poly, 32 to 95 Mono, 96 to 127 Legato |
| 50 to 55 | Oscillator B: the same ones |
| 56 to 60 | Filter: Cutoff, Reso, Drive, Key trk, Mix |
| 61 to 63 | Sub, Noise, Volume |
| 75 to 78 | Envelope 1: Attack, Decay, Sustain, Release |
| 80 to 83 | Envelope 2: the same ones |
| 84 to 87 | Envelope 3: the same ones |
| 89 to 91 | Rate of LFO 1 to 3 |

The four User CCs of the mixer, 34 to 37 by default, also move macros 1 to 4. They
have priority: a User CC with a number of this table no longer moves the parameter
of the table.

CC 1 (wheel) and CC 74 (slide) are sources of the matrix.

### NRPN

All the parameters, with the number of `PreenWaveParamId`:

| NRPN | Parameters, in order |
|---|---|
| 0 to 11 | Oscillator A: Table, Pos, Level, Warp, Amount, Pan, Unison, Detune, Width, Octave, Semi, Fine |
| 12 to 23 | Oscillator B: the same ones |
| 24 to 33 | Filter type, Cutoff, Reso, Drive, Key trk, Mix, Sub, Noise, Sub wave, Volume |
| 34 to 39 | Envelope 1: Attack, Decay, Sustain, Release, Curve, Velocity |
| 40 to 45, 46 to 51 | Envelopes 2 and 3 |
| 52 to 63 | LFO 1: Shape, Rate, Mode, Curve, points 1 to 8 |
| 64 to 75, 76 to 87 | LFOs 2 and 3 |
| 88 to 93 | Macros 1 to 6 |
| 94 to 157 | Connections 1 to 16: Source, Target, Amount, Smooth |
| 158 to 160 | Mode, Glide, Glide on |

NRPN 0 to 127 have an MSB (CC 99) of 0. From 128, the MSB is 1 and the LSB
(CC 98) is the number minus 128.

The value (CC 6 then CC 38) has 14 bits:

| Parameter | Value |
|---|---|
| Lists and whole numbers | Position from the minimum: 0, 1, 2... |
| 0 to 100 % | 0 to 16383 |
| -100 to 100 % | 1 to 16383, with 0 % at 8192 |

Examples: Octave goes from -4 to 4, so the value 4 is octave 0. Unison starts at 1,
so the value 0 is one copy.

Not possible by MIDI: choosing a .wav file, and asking for the whole patch.

## Presets

`PWV1`: the first 158 values, the names of the two files, the name of the preset, the
settings of the Arp/Fx pages, then the three values of Voice. `PWT2`, without the
files, is still read. New parameters go at the end: the older presets have 0 there, so
0 must be the value that changes nothing.

## Preset bank

[gen_preenwave_bank.py](../scripts/gen_preenwave_bank.py) makes the bank of sounds. The
presets are in `SOUNDS`, their volumes in `VOLUMES`, and the layout of a slot is at the top
of the file.

```sh
python3 scripts/gen_preenwave_bank.py           # writes build/PreenWav.bnk
python3 scripts/gen_preenwave_bank.py --lite    # writes build/PW_LITE.BNK
```

`--lite` makes the bank for a firmware that only has Analog and Vowels: the 24 sounds of
`SOUNDS` that use no other table, and the 8 of `LITE_SOUNDS`, which are only in this bank.
It stops with an error if a sound of `LITE_SOUNDS` uses another table. The bank also plays
on a normal build.

- On the card, they are `/pfm3/PREENWAV.BNK` and `/pfm3/PW_LITE.BNK`. For the simulator,
  copy them to `simulator/sdcard/pfm3/`.
- The script has its own copy of the names and of the order of the parameters: change it
  with the firmware.
- `COMMON` has the connections added to every sound. `velocity_cutoff` changes the amount of
  Velocity > Cutoff.
- A preset changed on the synth is only on its card. Read the bank of the card and compare
  it with the script before a new upload, then copy the changes into the script.
- An upload goes through the USB console (`push`). Read the file back (`pull`) and compare.

## Tests

```sh
cmake --build build --target test                                       # all of them
cmake --build build/host-tests                                          # ctest does not build
ctest --test-dir build/host-tests --output-on-failure -R "PreenWave"
```

- [preenwave_test.cpp](../tests/behaviour/preenwave_test.cpp): MIDI, envelopes, LFO, matrix,
  MPE, voices, Mono and glide, presets, the pages of the editor and the held buttons, no
  click when Pos or Amount turns quickly, and the harmonics of the low notes.
- [engines_test.cpp](../tests/behaviour/engines_test.cpp): the tuning, and what every engine
  must do.
- [golden_test.cpp](../tests/sound/golden_test.cpp): the reference sounds. They change with
  the sound: update them only when the change is wanted, see the
  [tests guide](../tests/README.md).

PreenWave must be in [EngineList_host.def](../tests/EngineList_host.def) for the tests and the
simulator, and in [EngineList.def](../firmware/src/app/engine/EngineList.def) for the firmware. To look at a page without the device, use the
[simulator](../simulator/README.md).
