#include "doctest.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <random>

#include "SynthEngineFactory.h"
#include "SynthHarness.h"
#include "engine/pfm3/Preenfm3Engine.h"

static const int kPool = MAX_NUMBER_OF_VOICES;

TEST_CASE("voices: a timbre never uses more than its voices") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3, 4);
    for (int i = 0; i < 10; i++) {
        h.noteOn(48 + i);
        h.render(20);
        CHECK(h.heldVoices(0) <= 4);
    }
    h.render(50);
    CHECK(h.heldVoices(0) == 4);
}

TEST_CASE("voices: stealing keeps the last note") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3, 3);
    for (int note = 60; note < 66; note++) {
        h.noteOn(note);
        h.render(30);
        CHECK(h.isNoteHeld(0, note));
    }
    // The oldest ones went first.
    CHECK(!h.isNoteHeld(0, 60));
    CHECK(!h.isNoteHeld(0, 61));
    CHECK(!h.isNoteHeld(0, 62));
    for (int note = 60; note < 66; note++) {
        h.noteOff(note);
    }
    h.render(50);
    CHECK(h.heldVoices(0) == 0);
}

TEST_CASE("voices: PreenSamp steals the oldest note") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENSAMP, 3);
    for (int note = 60; note < 68; note++) {
        h.noteOn(note);
        h.render(30);
        // Always the last three.
        for (int n = 60; n <= note; n++) {
            CHECK(h.isNoteHeld(0, n) == (n > note - 3));
        }
    }
}

TEST_CASE("voices: two timbres share the pool") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3, MAX_NUMBER_OF_VOICES);
    h.setEngine(1, SYNTH_ENGINE_DX7, MAX_NUMBER_OF_VOICES);
    for (int i = 0; i < MAX_NUMBER_OF_VOICES; i++) {
        h.noteOn(40 + i, 100, 1);
    }
    h.render(50);
    CHECK(h.heldVoices(0) == MAX_NUMBER_OF_VOICES);

    // The second timbre takes voices from the first one.
    for (int i = 0; i < 5; i++) {
        h.noteOn(70 + i, 100, 2);
        h.render(30);
    }
    CHECK(h.heldVoices(1) == 5);
    CHECK(h.heldVoices(0) + h.heldVoices(1) <= MAX_NUMBER_OF_VOICES);
    CHECK(h.playingVoices() <= MAX_NUMBER_OF_VOICES);

    for (int i = 0; i < MAX_NUMBER_OF_VOICES; i++) {
        h.noteOff(40 + i, 1);
    }
    for (int i = 0; i < 5; i++) {
        h.noteOff(70 + i, 2);
    }
    h.render(6000);
    CHECK(h.playingVoices() == 0);
}

TEST_CASE("voices: changing the engine stops its notes") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3);
    h.noteOn(60);
    h.render(100);
    h.setEngine(0, SYNTH_ENGINE_DX7);
    h.render(100);
    CHECK(h.heldVoices(0) == 0);
    h.noteOn(64);
    h.render(100);
    CHECK(h.isNoteHeld(0, 64));
}

// ---------------------------------------------------------------------------
// Stealing from another timbre
// ---------------------------------------------------------------------------

// Timbre 0 (PFM3) holds the notes 40 to 59: all the voices, 40 is the oldest.
static void fillPool(SynthHarness& h, SynthEngineType taker) {
    h.setEngine(0, SYNTH_ENGINE_PFM3, kPool);
    h.setEngine(1, taker, kPool);
    for (int i = 0; i < kPool; i++) {
        h.noteOn(40 + i);
        h.render(5);
    }
    h.render(30);
    REQUIRE(h.heldVoices(0) == kPool);
}

static void checkReleasedFirst(SynthEngineType taker) {
    SynthHarness h;
    fillPool(h, taker);
    h.noteOff(50);
    h.render(2);
    REQUIRE(h.playingVoices() == kPool);  // still fading
    h.noteOn(80, 100, 2);
    h.render(50);
    CHECK(h.isNoteHeld(1, 80));
    CHECK(h.heldVoices(0) == kPool - 1);
}

TEST_CASE("steal: a released voice goes first - DX7 takes from PFM3") {
    checkReleasedFirst(SYNTH_ENGINE_DX7);
}

TEST_CASE("steal: a released voice goes first - PFM3 takes from PFM3") {
    checkReleasedFirst(SYNTH_ENGINE_PFM3);
}

static void checkOldestFirst(SynthEngineType taker) {
    SynthHarness h;
    fillPool(h, taker);
    for (int i = 0; i < 3; i++) {
        h.noteOn(80 + i, 100, 2);
        h.render(50);
        CHECK(h.isNoteHeld(1, 80 + i));
        for (int n = 0; n < kPool; n++) {
            CHECK_MESSAGE(h.isNoteHeld(0, 40 + n) == (n > i), "note " << 40 + n << " after steal " << i + 1);
        }
    }
}

TEST_CASE("steal: then the oldest note - DX7 takes from PFM3") {
    checkOldestFirst(SYNTH_ENGINE_DX7);
}

TEST_CASE("steal: then the oldest note - PFM3 takes from PFM3") {
    checkOldestFirst(SYNTH_ENGINE_PFM3);
}

// Between two PFM3 notes the old one fades for about 4 ms before the new one
// starts. The tests below send MIDI during this time.

static void checkEarlyNoteOff(int blocks) {
    SynthHarness h;
    fillPool(h, SYNTH_ENGINE_PFM3);
    h.noteOn(80, 100, 2);
    for (int b = 0; b < blocks; b++) {
        h.renderBlock();
    }
    h.noteOff(80, 2);
    h.render(1000);
    CHECK(h.heldVoices(1) == 0);
    CHECK(h.heldVoices(0) == kPool - 1);
}

#define EARLY_NOTE_OFF(blocks)                                     \
    TEST_CASE("steal: note off " #blocks " blocks after note on") { \
        checkEarlyNoteOff(blocks);                                 \
    }
EARLY_NOTE_OFF(0)
EARLY_NOTE_OFF(1)
EARLY_NOTE_OFF(2)
EARLY_NOTE_OFF(3)
EARLY_NOTE_OFF(4)
EARLY_NOTE_OFF(5)
EARLY_NOTE_OFF(6)
EARLY_NOTE_OFF(8)

// timbre 0: the note takes a voice of its own timbre. timbre 1: of the other one.
static void checkPedal(int timbre) {
    const int channel = timbre + 1;
    SynthHarness h;
    fillPool(h, SYNTH_ENGINE_PFM3);
    h.cc(64, 127, channel);
    h.noteOn(80, 100, channel);
    h.renderBlock();
    h.noteOff(80, channel);
    h.render(500);
    CHECK(h.isNoteHeld(timbre, 80));
    h.cc(64, 0, channel);
    h.render(50);
    CHECK(!h.isNoteHeld(timbre, 80));
    CHECK(h.heldVoices(0) == kPool - 1);
}

TEST_CASE("steal: pedal holds then releases the note - same timbre") {
    checkPedal(0);
}

TEST_CASE("steal: pedal holds then releases the note - other timbre") {
    checkPedal(1);
}

TEST_CASE("steal: pedal released before the note starts") {
    SynthHarness h;
    fillPool(h, SYNTH_ENGINE_PFM3);
    h.cc(64, 127, 2);
    h.noteOn(80, 100, 2);
    h.renderBlock();
    h.noteOff(80, 2);
    h.renderBlock();
    h.cc(64, 0, 2);
    h.render(500);
    CHECK(h.heldVoices(1) == 0);
}

static void checkPanic(int ccNumber, int timbre) {
    const int channel = timbre + 1;
    SynthHarness h;
    fillPool(h, SYNTH_ENGINE_PFM3);
    h.noteOn(80, 100, channel);
    h.renderBlock();
    h.cc(ccNumber, 0, channel);
    h.render(500);
    CHECK(h.heldVoices(timbre) == 0);
}

TEST_CASE("steal: All Notes Off before the note starts - same timbre") {
    checkPanic(123, 0);
}

TEST_CASE("steal: All Notes Off before the note starts - other timbre") {
    checkPanic(123, 1);
}

TEST_CASE("steal: All Sound Off before the note starts - same timbre") {
    checkPanic(120, 0);
}

TEST_CASE("steal: All Sound Off before the note starts - other timbre") {
    checkPanic(120, 1);
}

// 40 is the stolen note.
static void checkOldTimbreNoteOff(int newNote) {
    SynthHarness h;
    fillPool(h, SYNTH_ENGINE_PFM3);
    h.noteOn(newNote, 100, 2);
    h.renderBlock();
    h.noteOff(40, 1);
    h.render(500);
    CHECK(h.isNoteHeld(1, newNote));
    CHECK(h.heldVoices(0) == kPool - 1);
}

TEST_CASE("steal: the old timbre releases the stolen note") {
    checkOldTimbreNoteOff(80);
}

TEST_CASE("steal: the old timbre releases the stolen note - same note number") {
    checkOldTimbreNoteOff(40);
}

TEST_CASE("steal: a chord takes several voices at once") {
    SynthHarness h;
    fillPool(h, SYNTH_ENGINE_PFM3);
    for (int i = 0; i < 6; i++) {
        h.noteOn(80 + i, 100, 2);
    }
    h.render(50);
    CHECK(h.heldVoices(1) == 6);
    CHECK(h.heldVoices(0) == kPool - 6);
    for (int i = 0; i < 6; i++) {
        h.noteOff(80 + i, 2);
    }
    h.render(1000);
    CHECK(h.heldVoices(1) == 0);
}

TEST_CASE("steal: a looped envelope of the taker does not keep the stolen note") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3, kPool);
    h.setEngine(1, SYNTH_ENGINE_PFM3, kPool);
    // Operator 2 is a carrier in the first timbre, a looped modulator in the second.
    Pfm3TimbreParams& loser = SynthEngineFactory::getPfm3(0)->pfm3Params();
    loser.engine1.algo = ALGO2;
    Pfm3TimbreParams& taker = SynthEngineFactory::getPfm3(1)->pfm3Params();
    taker.engine1.algo = ALGO1;
    taker.env2Time.releaseTime = 0.0f;
    taker.env2Level.releaseLevel = 1.0f;
    synth.afterNewParamsLoad(0);
    synth.afterNewParamsLoad(1);
    for (int i = 0; i < kPool; i++) {
        h.noteOn(40 + i);
        h.render(5);
    }
    REQUIRE(h.heldVoices(0) == kPool);

    h.noteOn(80, 100, 2);
    h.render(50);
    CHECK(h.isNoteHeld(1, 80));
    CHECK(h.heldVoices(0) == kPool - 1);

    h.noteOff(80, 2);
    for (int i = 0; i < kPool; i++) {
        h.noteOff(40 + i);
    }
    h.render(6000);
    CHECK(h.playingVoices() == 0);
}

TEST_CASE("steal: two timbres take voices at the same time") {
    SynthHarness h;
    h.setEngine(2, SYNTH_ENGINE_DX7, kPool);
    fillPool(h, SYNTH_ENGINE_PFM3);
    h.noteOn(80, 100, 2);
    h.noteOn(90, 100, 3);
    h.render(50);
    CHECK(h.isNoteHeld(1, 80));
    CHECK(h.isNoteHeld(2, 90));
    CHECK(h.heldVoices(0) == kPool - 2);
}

static void checkTakesFrom(SynthHarness& h, SynthEngineType taker, SynthEngineType victim) {
    INFO("from " << engineName(victim));
    // Frees the engines first: some have few instances.
    h.setEngine(0, SYNTH_ENGINE_PFM3, 1);
    h.setEngine(1, SYNTH_ENGINE_PFM3, 1);
    h.setEngine(2, SYNTH_ENGINE_PFM3, kPool);
    h.render(50);
    h.setEngine(0, victim);
    h.setEngine(1, taker);
    h.render(50);
    CHECK(h.playingVoices() == 0);

    // The note of the victim is the oldest, timbre 2 takes all the other voices.
    const int oldNote = victim == SYNTH_ENGINE_DRUM909 ? 36 : 60;
    const int newNote = taker == SYNTH_ENGINE_DRUM909 ? 36 : 60;
    h.noteOn(oldNote, 100, 1);
    h.render(5);
    CHECK(h.isNoteHeld(0, oldNote));
    for (int i = 0; i < kPool - 1; i++) {
        h.noteOn(40 + i, 100, 3);
        h.render(1);
    }
    h.render(5);
    CHECK(h.playingVoices() == kPool);

    h.noteOn(newNote, 100, 2);
    h.render(15);
    CHECK(h.isNoteHeld(1, newNote));
    CHECK(!h.isNoteHeld(0, oldNote));
    CHECK(h.heldVoices(2) == kPool - 1);

    for (int i = 0; i < kPool - 1; i++) {
        h.noteOff(40 + i, 3);
    }
    h.noteOff(newNote, 2);
    h.noteOff(oldNote, 1);
    h.render(6000);
    CHECK(h.playingVoices() == 0);

    // The victim still works.
    h.clearAudio();
    h.noteOn(oldNote, 100, 1);
    h.render(100);
    CHECK(h.isNoteHeld(0, oldNote));
    CHECK(h.peak() > 0.005f);
    h.noteOff(oldNote, 1);
    h.render(6000);
    CHECK(h.playingVoices() == 0);
}

static void checkTakesFromAll(SynthEngineType taker) {
    SynthHarness h;
#define X(ENUM, prefix, ClassName, id, folder)                                                   \
    /* Only one JT-8000 at a time. */                                                            \
    if (!(taker == SYNTH_ENGINE_JT8000 && SYNTH_ENGINE_##ENUM == SYNTH_ENGINE_JT8000)) {         \
        checkTakesFrom(h, taker, SYNTH_ENGINE_##ENUM);                                           \
    }
#include PFM3_ENGINE_LIST_FILE
#undef X
}

#define X(ENUM, prefix, ClassName, id, folder)              \
    TEST_CASE("steal: from every engine - " #ENUM) {        \
        checkTakesFromAll(SYNTH_ENGINE_##ENUM);             \
    }
#include PFM3_ENGINE_LIST_FILE
#undef X

static void playRandomly(const SynthEngineType (&engines)[NUMBER_OF_TIMBRES]) {
    SynthHarness h;
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        h.setEngine(t, engines[t], kPool);
    }
    std::mt19937 random(99);
    bool down[NUMBER_OF_TIMBRES][128] = {};
    int mostVoices = 0;
    for (int i = 1; i <= 3000; i++) {
        const int t = random() % NUMBER_OF_TIMBRES;
        const int note = 36 + random() % 48;
        if (down[t][note]) {
            h.noteOff(note, t + 1);
            down[t][note] = false;
        } else if (random() % 3 != 0) {
            h.noteOn(note, 1 + random() % 127, t + 1);
            down[t][note] = true;
        }
        h.render(random() % 6);
        if (h.playingVoices() > mostVoices) {
            mostVoices = h.playingVoices();
        }
        if (i % 100 != 0) {
            continue;
        }
        // Often, because a later steal can hide a stuck note.
        for (int u = 0; u < NUMBER_OF_TIMBRES; u++) {
            for (int n = 0; n < 128; n++) {
                if (down[u][n]) {
                    h.noteOff(n, u + 1);
                    down[u][n] = false;
                }
            }
        }
        // The drums ignore the note off: leave them time to end.
        int held = 1;
        for (int ms = 0; ms < 6000 && held > 0; ms += 10) {
            h.render(10);
            held = 0;
            for (int u = 0; u < NUMBER_OF_TIMBRES; u++) {
                held += h.heldVoices(u);
            }
        }
        REQUIRE_MESSAGE(held == 0, "stuck note after event " << i);
        REQUIRE(h.allFinite());
        h.clearAudio();
    }
    // Can be more: a voice that changes timbre is counted twice in that block.
    CHECK(mostVoices >= kPool);
    h.render(6000);
    CHECK(h.playingVoices() == 0);
}

TEST_CASE("steal: PreenSamp fades the note it cuts") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENSAMP, 1);
    SynthEngine* engine = SynthEngineFactory::get(SYNTH_ENGINE_PREENSAMP, 0);
    engine->engineParamChanged(2, 0, 0, 127); // attack: the new note starts from 0
    float loudest = 0.0f; // step between two samples when a note is cut
    float level = 0.0f;
    for (int i = 0; i < 20; i++) {
        engine->engineParamChanged(2, 0, 0, 0);
        h.noteOn(57);
        h.render(200 + 10 * i);
        engine->engineParamChanged(2, 0, 0, 127);
        h.clearAudio();
        h.renderBlock(); // the end of the old note
        h.noteOn(58);
        h.render(5);
        const std::vector<float> audio = h.mono();
        for (size_t k = 1; k < audio.size(); k++) {
            loudest = std::max(loudest, std::fabs(audio[k] - audio[k - 1]));
        }
        level = std::max(level, h.peak());
    }
    CHECK(loudest < level * 0.3f);
}

TEST_CASE("steal: random playing on six engines") {
    playRandomly({SYNTH_ENGINE_PFM3, SYNTH_ENGINE_DX7, SYNTH_ENGINE_TB303, SYNTH_ENGINE_JT8000,
                  SYNTH_ENGINE_DRUM909, SYNTH_ENGINE_PREENSAMP});
}

TEST_CASE("steal: random playing with two PFM3 timbres") {
    playRandomly({SYNTH_ENGINE_PFM3, SYNTH_ENGINE_PFM3, SYNTH_ENGINE_FMINI, SYNTH_ENGINE_BYOS,
                  SYNTH_ENGINE_DX7, SYNTH_ENGINE_TB303});
}

TEST_CASE("steal: random playing with six PFM3 timbres") {
    playRandomly({SYNTH_ENGINE_PFM3, SYNTH_ENGINE_PFM3, SYNTH_ENGINE_PFM3, SYNTH_ENGINE_PFM3,
                  SYNTH_ENGINE_PFM3, SYNTH_ENGINE_PFM3});
}

// ---------------------------------------------------------------------------
// The engines share the memory of the voices.
// ---------------------------------------------------------------------------

static const SynthEngineType kSharedMemoryEngines[] = {SYNTH_ENGINE_PFM3, SYNTH_ENGINE_DX7, SYNTH_ENGINE_BYOS, SYNTH_ENGINE_PREENWAVE};

TEST_CASE("voice memory: the voices go from engine to engine") {
    SynthHarness h;
    // The volumes start with a ramp.
    h.setEngine(0, SYNTH_ENGINE_PFM3, kPool);
    h.noteOn(60);
    h.render(300);
    h.noteOff(60);
    h.render(3000);

    std::map<int, float> levels;
    for (int pass = 0; pass < 4; pass++) {
        // Another order each time, so that each engine follows all the other ones.
        for (int i = 0; i < 4; i++) {
            const SynthEngineType engine = kSharedMemoryEngines[pass % 2 == 0 ? i : (3 - i + pass) % 4];
            CAPTURE(pass);
            INFO(engineName(engine));
            h.setEngine(0, engine, kPool);
            h.render(20);
            CHECK(h.playingVoices() == 0);

            h.clearAudio();
            h.noteOn(60);
            h.render(200);
            const float level = h.peak();
            CHECK(level > 0.005f);
            if (levels.count(engine) == 0) {
                levels[engine] = level;
            }
            CHECK(level == doctest::Approx(levels[engine]).epsilon(0.05));

            // All the voices, for the next engine.
            for (int n = 0; n < kPool; n++) {
                h.noteOn(40 + n);
                h.render(1);
            }
            h.render(30);
            CHECK(h.allFinite());
        }
    }
}

TEST_CASE("voice memory: an instrument forgets the voice that it has lost") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3, 1);
    h.setEngine(1, SYNTH_ENGINE_DX7, kPool);
    SynthEngine* pfm3 = SynthEngineFactory::get(SYNTH_ENGINE_PFM3, 0);
    MatrixRowParams& row = static_cast<Preenfm3Engine*>(pfm3)->pfm3Params().matrixRowState12;
    row.source = MATRIX_SOURCE_MODWHEEL;
    row.dest1 = MAIN_GATE;
    row.mul = 1.0f;

    h.noteOn(60, 100, 1);
    h.render(5);
    pfm3->setMatrixSource(MATRIX_SOURCE_MODWHEEL, 0.5f);
    h.render(20);
    CHECK(pfm3->getMatrixDestination(MAIN_GATE) == doctest::Approx(0.5f));

    for (int n = 0; n < kPool; n++) {
        h.noteOn(40 + n, 100, 2);
        h.render(2);
    }
    CHECK(h.heldVoices(1) == kPool);
    CHECK(pfm3->getMatrixDestination(MAIN_GATE) == 0.0f);
    h.render(100);
    CHECK(h.allFinite());

    // The instrument takes a voice back.
    h.clearAudio();
    h.noteOn(62, 100, 1);
    h.render(5);
    pfm3->setMatrixSource(MATRIX_SOURCE_MODWHEEL, 0.25f);
    h.render(20);
    CHECK(h.isNoteHeld(0, 62));
    CHECK(pfm3->getMatrixDestination(MAIN_GATE) == doctest::Approx(0.25f));
}

TEST_CASE("voice memory: engines changed at random while notes play") {
    SynthHarness h;
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        h.setEngine(t, SYNTH_ENGINE_PFM3, kPool);
    }
    std::mt19937 random(5);
    for (int i = 0; i < 2500; i++) {
        CAPTURE(i);
        const int t = random() % NUMBER_OF_TIMBRES;
        switch (random() % 14) {
        case 0:
            // Without a pause: the voices may be waiting for another instrument.
            h.setEngine(t, kSharedMemoryEngines[random() % 4], 1 + random() % kPool);
            break;
        case 1:
            h.setMixerValue(t, MIXER_VALUE_NUMBER_OF_VOICES, (float)(random() % (synth.getTimbre(t)->getEngineMaxVoices() + 1)));
            break;
        case 2:
            synth.allNoteOff(t);
            break;
        case 3:
            synthState.initNewPreset(t);
            break;
        case 4: {
            // Poly, mono or unison
            Preenfm3Engine* pfm3 = static_cast<Preenfm3Engine*>(SynthEngineFactory::get(SYNTH_ENGINE_PFM3, t));
            pfm3->pfm3Params().engine1.playMode = (float)(random() % 3);
            pfm3->pfm3Params().engine1.glideSpeed = 5.0f;
            break;
        }
        default:
            h.noteOn(36 + random() % 48, 1 + random() % 127, t + 1);
            break;
        }
        h.render(random() % 4);
        if (i % 50 == 0) {
            REQUIRE(h.allFinite());
            h.clearAudio();
        }
    }
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        synth.allNoteOff(t);
    }
    h.render(6000);
    CHECK(h.playingVoices() == 0);
}

// ---------------------------------------------------------------------------
// CPU too high. The PC cannot measure it: the tests give the value.
// ---------------------------------------------------------------------------

static void cpuFor4Blocks(float percent) {
    for (int i = 0; i < 4; i++) {
        synth.protectCpu(percent);
    }
}

static void playNotes(SynthHarness& h, int firstNote, int count, int channel) {
    for (int i = 0; i < count; i++) {
        h.noteOn(firstNote + i, 100, channel);
        h.render(5);
    }
    h.render(20);
}

TEST_CASE("cpu: nothing stops at 90% or below") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3, 10);
    playNotes(h, 40, 10, 1);
    for (int i = 0; i < 20; i++) {
        cpuFor4Blocks(90.0f);
    }
    // One block above 90% is not enough.
    h.render(10);
    synth.protectCpu(99.0f);
    h.render(20);
    CHECK(h.heldVoices(0) == 10);
    CHECK(!synth.consumeNotesStopped());
}

TEST_CASE("cpu: the oldest notes stop") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3, 10);
    playNotes(h, 40, 10, 1);
    // 10% per note: two notes to come back under 85%.
    synth.protectCpu(100.1f);
    CHECK(synth.consumeNotesStopped());
    CHECK(!synth.consumeNotesStopped());
    CHECK(h.heldVoices(0) == 8);
    CHECK(!h.isNoteHeld(0, 40));
    CHECK(!h.isNoteHeld(0, 41));
    // They fade in a few ms.
    h.render(10);
    CHECK(h.playingVoices() == 8);
    CHECK(h.allFinite());
}

TEST_CASE("cpu: the average of 4 blocks counts") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3, 10);
    playNotes(h, 40, 10, 1);
    cpuFor4Blocks(0.0f);
    h.render(20);
    cpuFor4Blocks(95.0f);
    cpuFor4Blocks(95.0f);
    CHECK(h.heldVoices(0) < 10);
    CHECK(h.heldVoices(0) >= 8);
}

TEST_CASE("cpu: released notes stop first") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3, 10);
    playNotes(h, 40, 10, 1);
    h.noteOff(47);
    h.noteOff(48);
    h.render(2);
    REQUIRE(h.playingVoices() == 10);
    synth.protectCpu(101.0f);
    CHECK(h.heldVoices(0) == 8);
    h.render(10);
    CHECK(h.heldVoices(0) == 8);
    CHECK(h.playingVoices() == 8);
}

TEST_CASE("cpu: notes already fading are not counted twice") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3, 10);
    playNotes(h, 40, 10, 1);
    synth.protectCpu(101.0f);
    REQUIRE(h.heldVoices(0) == 8);
    synth.protectCpu(101.0f);
    synth.protectCpu(101.0f);
    CHECK(h.heldVoices(0) == 8);
}

TEST_CASE("cpu: an instrument keeps its last note") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3, 4);
    h.setEngine(1, SYNTH_ENGINE_PFM3, 10);
    h.noteOn(30, 100, 1); // the oldest
    h.render(5);
    playNotes(h, 40, 6, 2);
    for (int i = 0; i < 100; i++) {
        synth.protectCpu(150.0f);
        h.renderBlock();
    }
    CHECK(h.isNoteHeld(0, 30));
    CHECK(h.isNoteHeld(1, 45)); // the newest
    CHECK(h.heldVoices(1) == 1);
}

static void checkCpuMax(SynthEngineType type) {
    SynthHarness h;
    h.setEngine(0, type);
    const int firstNote = type == SYNTH_ENGINE_DRUM909 ? 36 : 60;
    for (int i = 0; i < 8; i++) {
        h.noteOn(firstNote + i);
        h.render(5);
    }
    h.render(20);
    for (int i = 0; i < 100; i++) {
        synth.protectCpu(150.0f);
        h.renderBlock();
    }
    CHECK(h.heldVoices(0) == 1);
    // The JT-8000 core ends its own release.
    if (type != SYNTH_ENGINE_JT8000) {
        CHECK(h.playingVoices() == 1);
    }
    CHECK(h.allFinite());
    for (int i = 0; i < 8; i++) {
        h.noteOff(firstNote + i);
    }
    h.render(6000);
    CHECK(h.playingVoices() == 0);
    // Still works.
    h.clearAudio();
    h.noteOn(firstNote);
    h.render(100);
    CHECK(h.isNoteHeld(0, firstNote));
}

#define X(ENUM, prefix, ClassName, id, folder)            \
    TEST_CASE("cpu: too high with every engine - " #ENUM) { \
        checkCpuMax(SYNTH_ENGINE_##ENUM);                 \
    }
#include PFM3_ENGINE_LIST_FILE
#undef X
