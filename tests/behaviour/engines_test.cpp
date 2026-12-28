// What every engine must do, whatever it sounds like. A new line in
// EngineList_host.def is enough to run these on a new engine.
#include "doctest.h"

#include <cmath>
#include <cstring>
#include <random>

#include "AudioAnalysis.h"
#include "FminiParams.h"
#include "Jp8000ParamTable.h"
#include "Pfm3Param.h"
#include "SynthEngineFactory.h"
#include "SynthHarness.h"

// The bass drum of the 909, a plain note for the others.
static int testNote(SynthEngineType engine) {
    return engine == SYNTH_ENGINE_DRUM909 ? 36 : 60;
}

static void checkNoteOnOff(SynthEngineType engine) {
    SynthHarness h;
    const int note = testNote(engine);
    h.setEngine(0, engine);
    h.render(100);
    h.clearAudio();
    h.render(100);
    CHECK_MESSAGE(h.peak() < 0.0005f, "noise before the first note");

    h.noteOn(note);
    h.render(300);
    CHECK(h.isNoteHeld(0, note));
    CHECK(h.peak() > 0.01f);
    CHECK(h.allFinite());

    h.noteOff(note);
    h.render(6000);
    CHECK(h.heldVoices(0) == 0);
    CHECK(h.playingVoices() == 0);
    h.clearAudio();
    h.render(200);
    CHECK_MESSAGE(h.peak() < 0.0005f, "still sounding 6 s after the release");
}

// Lets go of every key and of the pedal, then no voice may stay held.
static bool everythingReleased(SynthHarness& h, SynthEngineType engine, bool* down) {
    h.cc(64, 0);
    for (int n = 0; n < 128; n++) {
        if (down[n]) {
            h.noteOff(n);
            down[n] = false;
        }
    }
    // The drums ignore the note off, and the TB-303 does not flag its voice as
    // released: wait for the end of the sound.
    const bool untilSilence = engine == SYNTH_ENGINE_DRUM909 || engine == SYNTH_ENGINE_TB303;
    const int limitMs = untilSilence ? 6000 : 50;
    h.render(10);
    for (int ms = 10; ms < limitMs && h.heldVoices(0) > 0; ms += 10) {
        h.render(10);
    }
    return h.heldVoices(0) == 0;
}

// Any note, bend, wheel, pressure and pedal, at any time. As on a keyboard, a
// key is released before it is played again.
static void checkRandomPlaying(SynthEngineType engine) {
    SynthHarness h;
    h.setEngine(0, engine);
    std::mt19937 random(1234);
    bool down[128] = {false};
    bool finite = true;
    for (int i = 0; i < 1000; i++) {
        const int note = 24 + random() % 72;
        const int value = random() % 128;
        switch (random() % 8) {
        case 0:
            h.midi({0xE0, (uint8_t)(random() % 128), (uint8_t)value});
            break;
        case 1:
            h.cc(1, value);
            break;
        case 2:
            h.midi({0xD0, (uint8_t)value});
            break;
        case 3:
            h.cc(64, value);
            break;
        case 4:
        case 5:
            h.noteOff(note);
            down[note] = false;
            break;
        default:
            if (!down[note]) {
                h.noteOn(note, 1 + random() % 127);
                down[note] = true;
            }
            break;
        }
        h.render(random() % 12);
        finite = finite && h.allFinite();
        // Often, or the stealing of voices would hide a stuck note.
        if (i % 25 == 24) {
            REQUIRE_MESSAGE(everythingReleased(h, engine, down), "stuck notes after event " << i);
        }
    }
    CHECK(finite);
    // The limiter ceiling is -0.5 dBFS.
    CHECK(h.peak() <= 0.9441f);
}

// Two controllers, or a sequencer and a keyboard, can play the same key twice.
static void checkSameNoteTwice(SynthEngineType engine) {
    SynthHarness h;
    const int note = testNote(engine);
    h.setEngine(0, engine);
    h.noteOn(note);
    h.render(100);
    h.noteOn(note);
    h.render(100);
    h.noteOff(note);
    h.render(6000);
    CHECK_MESSAGE(h.heldVoices(0) == 0, "stuck after one note off");
}

// The full chord at full velocity and volume on every voice.
static void checkLoudChord(SynthEngineType engine) {
    SynthHarness h;
    h.setEngine(0, engine);
    h.setMixerValue(0, MIXER_VALUE_VOLUME, MIXER_VOLUME_MAX_DB);
    for (int i = 0; i < 20; i++) {
        h.noteOn(36 + i * 3, 127);
    }
    h.render(1000);
    CHECK(h.allFinite());
    CHECK(h.peak() <= 0.9441f);
    CHECK(h.peak() > 0.05f);
}

static void checkAllSoundOff(SynthEngineType engine) {
    SynthHarness h;
    h.setEngine(0, engine);
    h.noteOn(testNote(engine));
    h.render(200);
    h.cc(120, 0);
    h.render(200);
    CHECK(h.heldVoices(0) == 0);
    CHECK(h.playingVoices() == 0);
}

#define X(ENUM, prefix, ClassName, id, folder)      \
    TEST_CASE("engine " #ENUM ": note on and off") { \
        checkNoteOnOff(SYNTH_ENGINE_##ENUM);         \
    }
#include PFM3_ENGINE_LIST_FILE
#undef X

#define X(ENUM, prefix, ClassName, id, folder)    \
    TEST_CASE("engine " #ENUM ": random playing") { \
        checkRandomPlaying(SYNTH_ENGINE_##ENUM);   \
    }
#include PFM3_ENGINE_LIST_FILE
#undef X

#define X(ENUM, prefix, ClassName, id, folder)          \
    TEST_CASE("engine " #ENUM ": same note twice") { \
        checkSameNoteTwice(SYNTH_ENGINE_##ENUM);      \
    }
#include PFM3_ENGINE_LIST_FILE
#undef X

#define X(ENUM, prefix, ClassName, id, folder)              \
    TEST_CASE("engine " #ENUM ": loud chord stays limited") { \
        checkLoudChord(SYNTH_ENGINE_##ENUM);                 \
    }
#include PFM3_ENGINE_LIST_FILE
#undef X

#define X(ENUM, prefix, ClassName, id, folder)   \
    TEST_CASE("engine " #ENUM ": all sound off") { \
        checkAllSoundOff(SYNTH_ENGINE_##ENUM);    \
    }
#include PFM3_ENGINE_LIST_FILE
#undef X

// Some default sounds are detuned on purpose: measure a plain one.
static void loadPlainSound(SynthEngineType engine) {
    SynthEngine* impl = SynthEngineFactory::get(engine, 0);
    uint8_t* patch = impl->getPatchMemory();
    if (engine == SYNTH_ENGINE_DX7) {
        // Algorithm 32 with operator 1 alone: a sine.
        for (int op = 0; op < 6; op++) {
            uint8_t* o = patch + (5 - op) * 21;
            memset(o, 0, 21);
            memset(o, 99, 7); // rates and levels, the last level is 0
            o[16] = op == 0 ? 99 : 0; // output level
            o[18] = 1;                // coarse
            o[20] = 7;                // detune, centred
        }
        uint8_t* global = patch + 126;
        memset(global, 99, 4);     // pitch envelope rates
        memset(global + 4, 50, 4); // and levels, centred
        global[8] = 31;            // algorithm
        global[9] = 0;             // feedback
        memset(global + 11, 0, 7); // LFO off
        global[18] = 24;           // transpose, centred
        impl->patchMemoryChanged();
    }
    if (engine == SYNTH_ENGINE_FMINI) {
        ((FminiParams*)patch)->dtn = 0;
        ((FminiParams*)patch)->mix = 0;
        impl->patchMemoryChanged();
    }
    if (engine == SYNTH_ENGINE_JT8000) {
        patch[JP8000_P0] = 0;  // osc1.wave: no supersaw
        patch[JP8000_P30] = 0; // mix.balance: oscillator 1 alone
        patch[JP8000_P76] = 0; // lfo1.pitch_depth
        impl->patchMemoryChanged();
    }
}

// PreenSamp plays a recording and the 909 drums: no pitch to measure.
static void checkPitch(SynthEngineType engine) {
    SynthHarness h;
    h.setEngine(0, engine);
    loadPlainSound(engine);
    const int notes[] = {45, 57, 69, 81};
    for (int n : notes) {
        h.noteOn(n);
        // The filter of the TB-303 shifts the phase while it closes.
        h.render(engine == SYNTH_ENGINE_TB303 ? 1000 : 150);
        h.clearAudio();
        h.render(300);
        const double expected = 440.0 * std::pow(2.0, (n - 69) / 12.0);
        const double error = cents(measurePitch(h.mono(), kSampleRate, expected), expected);
        CHECK_MESSAGE(std::fabs(error) < 3.0, "note " << n << " is off by " << error << " cents");
        h.noteOff(n);
        h.cc(120, 0);
        h.render(300);
    }
}

TEST_CASE("pitch: PFM3") {
    checkPitch(SYNTH_ENGINE_PFM3);
}
TEST_CASE("pitch: DX7") {
    checkPitch(SYNTH_ENGINE_DX7);
}
TEST_CASE("pitch: TB303") {
    checkPitch(SYNTH_ENGINE_TB303);
}
TEST_CASE("pitch: FMINI") {
    checkPitch(SYNTH_ENGINE_FMINI);
}
TEST_CASE("pitch: JT8000") {
    checkPitch(SYNTH_ENGINE_JT8000);
}
TEST_CASE("pitch: BYOS") {
    checkPitch(SYNTH_ENGINE_BYOS);
}

TEST_CASE("engine PFM3: the parameter tables are valid") {
    SynthHarness h;
    CHECK(pfm3ValidateTables());
}
