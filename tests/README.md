# preenFM3 host tests

These tests run the synth on your computer. The code under test is the real
firmware code: MIDI bytes go in, audio comes out, and the tests check the
result. You do not need a preenFM3.

They answer two questions after a change:

- Does the synth still behave correctly?
- Did a sound change that should not have?

## Run the tests

From the root of the repository, with `build/` already configured
([how to build](../doc/compilation.md)):

```sh
cmake --build build --target test                 # all the tests, a few seconds
cmake --build build --target test-asan            # same, and looks for memory errors
cmake --build build --target test-update-golden   # accept the current sounds as the reference
```

The synth is built in 32 bits, like the device, so your compiler needs its
32-bit libraries:

| System | Packages |
|---|---|
| Debian, Ubuntu | `gcc-multilib g++-multilib` |
| Arch | `lib32-gcc-libs lib32-glibc` |

To run only some tests, build them once with `test`, then give a part of their
name:

```sh
ctest --test-dir build/host-tests --output-on-failure -R "TB303"
```

`ctest` does not rebuild: use `cmake --build build/host-tests` after a change.

## What is tested

### Behaviour ([behaviour/](behaviour/))

What must be true whatever the synth sounds like.

| File | Checks |
|---|---|
| `engines_test.cpp` | On every engine: a note starts and stops, no stuck note after random playing, the output stays under the limiter ceiling, All Sound Off works. Also the pitch of the pitched engines, PreenWave included, within 3 cents |
| `preenwave_test.cpp` | PreenWave: each CC and NRPN moves the right parameter and nothing else, what the encoders send, envelope times, LFO tempo, every source and target of the matrix, MPE, voice limits, random playing, presets |
| `voices_test.cpp` | Number of voices, two timbres sharing the 20 voices, engine change. Voice stealing: which voice is taken, every engine from every other, MIDI received while the stolen voice fades, random playing on six timbres |
| `midi_test.cpp` | Channels, running status, sustain pedal, pitch bend, All Notes Off |
| `arp_test.cpp` | Note order and timing, latch, external clock |
| `sequencer_test.cpp` | Step timing, stop, mute and solo, external clock, song position |

### Sound ([sound/](sound/))

Three short phrases per engine: a note, a chord, and a series of notes while a
parameter moves. Each one is compared with a reference.

### PFM3 preset storage ([pfm3_preset_storage/](pfm3_preset_storage/))

Save and load without loss, and loading of presets from older versions. These
tests use the storage code alone, not the whole synth.

### What is not tested

- CPU load, interrupts, DMA and stack use
- USB, the SD card and what the screen shows
- Bugs of the ARM compiler: the tests use the compiler of your computer

A sound test shows that a sound changed. It does not prove that the device
produces exactly the same samples. Passing tests do not replace a try on the
device.

## When a test fails

**A behaviour test** prints the line of the check, the expected value and the
value it got.

**A sound test** prints where the sound differs:

```
the sound changed: 5 values differ. First at 480 ms, left level: -46.8 dB
instead of -47 dB. Largest at 560 ms, band around 3075 Hz: ...
Listen to build/host-tests/out/fmini_chord.wav
```

The WAV file contains the new sound. Then:

- You did not want this change: it is a regression, fix the code.
- You wanted it: run `test-update-golden`. Check with `git diff --stat` that only
  the engines you worked on moved, and commit the references with your change.

## How it works

```
 test             MIDI bytes            real firmware code             audio
+--------+      +-------------+      +-----------------------+      +--------+
| noteOn | ---> | MidiDecoder | ---> | Synth, Timbre, engine | ---> | checks |
+--------+      +-------------+      | effects, limiter      |      +--------+
                                     +-----------------------+
                                       fakes: HAL, display, USB, SD card
```

**The firmware sources are compiled unchanged.** [CMakeLists.txt](CMakeLists.txt)
puts them in a library named `preenfm3_firmware`, like the firmware target. The
`CMakeLists.txt` of each engine adds its files to a target of that name, so it is
used as it is.

**The hardware is replaced** by small files in [fakes/](fakes/):

| File | Replaces |
|---|---|
| `stm32h7xx_hal.h`, `fake_hal.cpp` | The STM32 HAL: clock, random generator (same sequence on every run) |
| `fake_leds.cpp` | The LEDs |
| `dwt.h` | The CPU cycle counter: always 0 |
| `fake_display.cpp` | The screen driver. The code of the screens runs, but draws nothing |
| `fake_usb.cpp` | USB: nothing is connected |
| `fake_fatfs.cpp` | The SD card: no file is found, so the synth starts on its defaults |

This folder comes first in the include path, so its headers win over the real
ones.

**[SynthHarness](harness/SynthHarness.h#L29) drives the synth.** It
connects the objects as the firmware does at startup. Then, for each block of 32
samples, it does what the device does: decode the MIDI, compute the audio, run the
1 ms timer and the main loop. Time is virtual and only moves with the audio:
`render(1000)` gives one second of sound in a few milliseconds.

**[AudioAnalysis](harness/AudioAnalysis.h) measures the audio:** level, pitch, and
the table used by the sound tests.

**The sound references** are text files in [sound/golden/](sound/golden/), one per
phrase. Each row covers 20 ms: the level of both channels, then the energy in 24
frequency bands, in dB. Comparing these instead of the samples ignores the tiny
rounding differences between compilers. The margins are
[0.2 dB on the level](sound/golden_test.cpp#L12) and
[0.5 dB per band](sound/golden_test.cpp#L13). Builds from `-O0` to
`-Ofast` differ by 0.1 dB at most.

**Every test runs in its own process.** The synth is made of global objects, so
this is how each test starts from a clean state. CTest does it, and runs them in
parallel. If you start `behaviour_tests` or `sound_tests` yourself, for example in
a debugger, always choose one test with `--test-case="..."`: with several in the
same process, the program can hang. Write a comma of the name as `\,`: alone, it
separates two names, and no test runs.

The tests are written with [doctest](../third_party/doctest/).

## Add a test

Add a `TEST_CASE` to a file of [behaviour/](behaviour/). It is found
automatically. Do not put a comma in its name.

```cpp
TEST_CASE("midi: sustain pedal") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3);  // timbre 0, on MIDI channel 1
    h.cc(64, 127);                      // pedal down
    h.noteOn(60);
    h.render(50);                       // milliseconds
    h.noteOff(60);
    h.render(500);
    CHECK(h.isNoteHeld(0, 60));
}
```

A new file must also be added to `add_synth_tests()` at the end of
[CMakeLists.txt](CMakeLists.txt).

When you fix a bug, write the test first and see it fail: this proves that it
catches the bug.

## Add an engine

1. Add its line to [EngineList_host.def](EngineList_host.def). This list is separate
   from the one of the firmware, so all the engines are always tested. The common
   tests of `engines_test.cpp` now run on it.
2. Choose the parameter that moves in the third phrase, in
   [moveMainParameter()](sound/golden_test.cpp#L45).
3. If it has a pitch, add a `pitch:` test at the end of `engines_test.cpp`.
4. Run `test-update-golden` and commit the three new references.

## Folders

```
tests/
  CMakeLists.txt         builds the synth and the tests
  EngineList_host.def    engines to test
  test_main.cpp          entry point of the test programs
  behaviour/             behaviour tests
  sound/                 sound tests, references in golden/
  pfm3_preset_storage/   preset tests, old presets in fixtures/
  harness/               SynthHarness and AudioAnalysis
  fakes/                 replacements of the hardware
```
