# Writing songs on the preenFM3 sequencer (for AI agents)

How to compose on a connected preenFM3 over USB. Everything here changes the
song in the synth's RAM, not the repository.

## Quick start

```sh
./scripts/seq.py song                    # tempo, swing, tracks, used sequences
./scripts/seq.py cmd seq dump pattern    # the 16 patterns and their chain
./scripts/seq.py cmd dump 10             # engine and preset of each instrument
./scripts/seq.py pull 1 backup_01.txt    # back up before overwriting
./scripts/seq.py push 1 drums.txt        # text file -> sequence 1
./scripts/seq.py cmd seq set pattern 1 1 2 3 4 5 6
./scripts/seq.py cmd seq set next 1 2
./scripts/seq.py cmd seq select 1
./scripts/seq.py cmd seq play
```

Keep work files in the session scratchpad.

## Before changing anything

- Read `song` and `dump pattern` first. A `used` flag of 0 marks a free
  sequence.
- A sequence can be used by several patterns: editing it changes all of them.
  Check the pattern list and tell the user which others are affected.
- Back up each sequence with `pull` before pushing over it.
- Nothing is persistent until the user saves from the device menu. Flashing or
  powering off loses unsaved work.
- A sequence file in an old format, or whose name starts with `_`, is
  read-only. The user then has to create a new one from the SD menu.
- Only one program can hold the USB console port. `Device or resource busy`
  usually means the web console is open: ask the user to close it.
- Tempo, clock, swing and `change` are shared by every song in the file.
- You cannot hear the result. Say so, and let the user judge.

## Structure

| Item | Count | Content |
|---|---|---|
| Instrument (track) | 6 | an engine and a preset |
| Sequence | 32 | up to 128 steps, 1, 2 or 4 bars, 16 or 32 steps per bar |
| Pattern | 16 | one sequence per instrument, plus `next` and `loops` |

- A step holds 1 to 3 notes with **one** velocity, gate, probability, ratchet
  and micro-timing for all of them.
- These commands write **notes** only. A drum sequence, made on the Steps page of
  a drum engine, has another step format
  ([DrumStep.h](../firmware/src/app/midi/DrumStep.h)): `seq dump steps` returns
  its raw bytes, and pushing them back does not restore it. `seq push steps` and
  `seq clear` turn a drum sequence into notes.
- A pattern always names 6 sequences. For a silent instrument, point it at an
  empty sequence.
- One sequence cannot hold a chord while other notes play over it.
- Mutes are per instrument, not per pattern.
- `seq set track` also writes into the current pattern.

## Chaining

- `next`: the pattern played after this one. Default: itself (loops forever).
- `loop`: 1 to 4 plays before moving to `next`.
- A pattern lasts as long as its longest sequence that has notes.
- One bar lasts `240 / tempo` seconds. Song duration is the sum of
  `bars x loops x 240 / tempo` along the chain.
- `change` (`bar`, `now`, `seq`) only affects a pattern selected while playing.
- Each pattern has a single `next`, so playing a section twice in different
  places needs two patterns. They can share sequences.
- To reorder a song, change the `next` values. No need to move patterns.

See [checkPatternChange()](../firmware/src/app/midi/Sequencer.cpp#L1133).

## Commands

Send them with `./scripts/seq.py cmd <command>`. `t` is 1..6, `n` 1..32, `p`
1..16.

| Command | Effect |
|---|---|
| `dump 10` | `T <t> <engine> <preset>` per instrument |
| `seq dump song` | tempo, clock, swing, running, pattern, name, change, tracks, sequences |
| `seq dump pattern [p]` | `P <p> <s1..s6> <name index> <next> <loops>` |
| `seq set tempo <10..255>` | refused with external clock |
| `seq set clock int\|ext` | |
| `seq set swing <0..66>` | |
| `seq set bars <n> <1\|2\|4>` | done by `push` |
| `seq set res <n> <16\|32>` | done by `push` |
| `seq set track <t> <n>` | |
| `seq set mute <t> <0\|1>` | |
| `seq set pattern <p> <s1..s6>` | instruments 1 to 6 in order |
| `seq set next <p> <n>` | |
| `seq set loop <p> <1..4>` | |
| `seq set change now\|bar\|seq` | |
| `seq select <p>` | |
| `seq clear <n>` | empties a sequence |
| `seq play` / `seq stop` | to start from the top, the user long-presses `SEQUENCER` to rewind |

In `seq dump song`, `T <t> <sequence> <muted>` and
`S <n> <bars> <res> <used>`.

Pattern names cannot be set from the console. Sources:
[cmdSeq()](../firmware/src/platform/usb/usb_console.cpp#L2769),
[cmdSeqSet()](../firmware/src/platform/usb/usb_console.cpp#L2681),
[formatSeqPatternLine()](../firmware/src/platform/usb/usb_console.cpp#L3313).
The console reference is [preenfm3_usb_console.md](preenfm3_usb_console.md).

## Sequence text format

`./scripts/seq.py` has `song`, `pull <n> [file]`, `push <n> <file>` and `cmd`.
A push replaces the whole sequence. See
[parse_text()](../scripts/seq.py#L61).

```
bars 4
res 16
# step  notes      options
1       C3 E3 G3   vel=80
2       C3 E3 G3   vel=80 tie
9       D3         vel=90 gate=50 ratchet=2
12      D3         vel=40 proba=50
```

| Option | Range | Meaning |
|---|---|---|
| `vel` | 1..127 | velocity, default 100 |
| `gate` | 0..100 | % of the step before note off, 0 or omitted = full |
| `proba` | 0..100 | % chance to play, 0 or omitted = always |
| `ratchet` | 1..4 | retriggers inside the step |
| `micro` | 0..99 | delay, % of a step |
| `tie` | | holds the previous step's notes |

Steps are 1-based, up to `bars x res`. `C4` is MIDI 60.

At `res 16`, bar `b` (from 0) starts at step `16b + 1`; beats 1 to 4 are steps
1, 5, 9 and 13 of the bar.

### Held notes: the gate trap

A `gate` below 100 on the first step of a held note releases it inside that
step, and the following `tie` steps stay silent. For a note held over several
steps:

- no `gate` on the first step or on the middle ties;
- to shorten the end, put `gate` on the **last** tie step only;
- every tie step repeats exactly the same notes;
- a tie cannot cross the loop point (step 1 never ties).

```
# chord held for beats 1 and 2 (8 steps)
1  C4 E4 G4  vel=50
2  C4 E4 G4  vel=50 tie
...
8  C4 E4 G4  vel=50 tie gate=90
```

### Swing and micro-timing

Swing delays the even-numbered steps (2, 4, 6, ...). At `res 16`, a part using
only odd steps (8th notes) stays straight. `micro=66` on steps 3, 7, 11 and 15
gives triplet-swung 8ths. See
[processStepsBetween()](../firmware/src/app/midi/Sequencer.cpp#L490).

## Instruments

Always check with `dump 10`: the user changes presets between sessions. Engine
codes include `PFM3`, `YDX7` (DX7), `R909` (909), `B303` (303) and `SAMP`
(PreenSamp).

- Keep chords within the instrument's voice count (ask, or run
  `./scripts/read_state.sh` with an ST-Link).
- **303:** monophonic, one note per step. If it sticks or goes silent, send
  MIDI CC120 (All Sound Off) on its channel.
- **PreenSamp:** plays only 12 semitones around the sample's root note
  (default A4).

### 909 notes

| Note | Sound | Note | Sound |
|---|---|---|---|
| `C2` | kick | `G#2` | pedal hat |
| `C#2` | rim | `A2` | mid tom |
| `D2` | snare | `A#2` | open hat |
| `D#2` | clap | `C3` | high tom |
| `F2` | low tom | `C#3` | crash |
| `F#2` | closed hat | `D#3` | ride |

Up to 3 drum sounds per step. They share velocity, probability and ratchet, so
a ghost note or a random hat needs a step without the kick or snare.

## Composing: what the user liked and disliked

- Regular and simple beats random. Variation belongs in a few places per bar.
- Clear, standard chord progressions, with all parts on the same chords.
- Avoid a bouncy feel: swung off-beat bass, staccato arpeggios.
- A shared rhythm figure across drums, bass and keys worked well, for example
  beat 1, the "and" of 2 and beat 3 (steps 1, 7, 9), loosened differently in
  each bar.
- Pads do not follow the figure: one chord held 4 beats, or two held 2 beats.
- Drums: use `proba` for ghost notes and extra hats, `ratchet` for pickups and
  fills. Leave air around the ride.
- A break or pickup at the end of bar 4 helps the loop.
- Change one thing at a time and let the user listen.

A typical chain: intro, build, verse, chorus, break, verse, chorus, outro, back
to intro, with `loop 2` on the sections that should last.
