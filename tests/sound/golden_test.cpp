// Compares short phrases with the references of tests/sound/golden. When a
// change of sound is wanted: make test-update-golden, then look at git diff.
#include "doctest.h"

#include <cstdlib>

#include "AudioAnalysis.h"
#include "SynthEngineFactory.h"
#include "SynthHarness.h"
#include "engine/preenwave/PreenWaveParams.h"

// Host builds from -O0 to -Ofast differ by 0.1 dB at most.
static const float kLevelToleranceDb = 0.2f;
static const float kBandToleranceDb = 0.5f;

// PreenSamp only plays within an octave of the root note of its sample.
static int transpose(SynthEngineType engine) {
    return engine == SYNTH_ENGINE_PREENSAMP ? 12 : 0;
}

static void playNote(SynthHarness& h, SynthEngineType engine) {
    const int note = engine == SYNTH_ENGINE_DRUM909 ? 36 : 57 + transpose(engine);
    h.noteOn(note, 100);
    h.render(600);
    h.noteOff(note);
    h.render(400);
}

static void playChord(SynthHarness& h, SynthEngineType engine) {
    const int chord[] = {48, 55, 64, 71};
    const int drums[] = {36, 38, 42, 49};
    int notes[4];
    for (int i = 0; i < 4; i++) {
        notes[i] = engine == SYNTH_ENGINE_DRUM909 ? drums[i] : chord[i] + transpose(engine);
        h.noteOn(notes[i], 60 + i * 20);
        h.render(100);
    }
    h.render(400);
    for (int i = 0; i < 4; i++) {
        h.noteOff(notes[i]);
    }
    h.render(400);
}

// position: 0 to 1.
static void moveMainParameter(SynthHarness& h, SynthEngineType engine, float position) {
    const int ccValue = (int)(position * 127.0f);
    SynthEngine* impl = SynthEngineFactory::get(engine, 0);
    switch (engine) {
    case SYNTH_ENGINE_PFM3:
        h.cc(17, ccValue); // IM1
        break;
    case SYNTH_ENGINE_DX7:
        // Output level of operator 2, a byte of the DX7 program.
        impl->getPatchMemory()[4 * 21 + 16] = (uint8_t)(position * 99.0f);
        impl->patchMemoryChanged();
        break;
    case SYNTH_ENGINE_TB303:
    case SYNTH_ENGINE_FMINI:
    case SYNTH_ENGINE_JT8000:
        h.cc(74, ccValue); // Filter cutoff
        break;
    case SYNTH_ENGINE_BYOS:
        h.cc(48, ccValue / 4); // Attack
        break;
    case SYNTH_ENGINE_DRUM909:
        impl->engineParamChanged(0, 0, 0, (float)ccValue); // First pot of the bass drum
        break;
    case SYNTH_ENGINE_PREENSAMP:
        impl->engineParamChanged(5, 0, 0, (float)(int)(position * 3380.5f)); // Start of the sample
        break;
    case SYNTH_ENGINE_PREENWAVE:
        impl->engineParamChanged(PW_CUTOFF, 0, 0, position); // Filter cutoff
        break;
    default:
        FAIL("choose a parameter to move for this engine");
    }
}

static void playSweep(SynthHarness& h, SynthEngineType engine) {
    const int note = engine == SYNTH_ENGINE_DRUM909 ? 36 : 45 + 2 * transpose(engine);
    for (int hit = 0; hit < 6; hit++) {
        moveMainParameter(h, engine, hit / 5.0f);
        h.render(10);
        h.noteOn(note, 100);
        h.render(180);
        h.noteOff(note);
        h.render(60);
    }
}

typedef void (*Phrase)(SynthHarness&, SynthEngineType);

static void checkSound(SynthEngineType engine, Phrase phrase, const std::string& name) {
    SynthHarness h;
    h.setEngine(0, engine);
    h.render(100);
    h.clearAudio();
    phrase(h, engine);
    REQUIRE_MESSAGE(h.peak() > 0.01f, "this phrase is silent");

    const std::string path = std::string(GOLDEN_DIR) + "/" + name + ".txt";
    const Fingerprint print = Fingerprint::of(h.output(0), h.output(1), kSampleRate);
    if (getenv("PFM3_UPDATE_GOLDEN") != nullptr) {
        REQUIRE(print.save(path));
        return;
    }
    Fingerprint reference;
    REQUIRE_MESSAGE(reference.load(path), "no reference " << path << ": run make test-update-golden");
    const std::string difference = print.compare(reference, kLevelToleranceDb, kBandToleranceDb);
    if (!difference.empty()) {
        const std::string wav = std::string(OUTPUT_DIR) + "/" + name + ".wav";
        h.writeWav(wav);
        FAIL("the sound changed: " << difference << ". Listen to " << wav);
    }
}

#define X(ENUM, prefix, ClassName, id, folder)                       \
    TEST_CASE("sound " #ENUM ": note") {                              \
        checkSound(SYNTH_ENGINE_##ENUM, playNote, #prefix "_note");   \
    }
#include PFM3_ENGINE_LIST_FILE
#undef X

#define X(ENUM, prefix, ClassName, id, folder)                       \
    TEST_CASE("sound " #ENUM ": chord") {                             \
        checkSound(SYNTH_ENGINE_##ENUM, playChord, #prefix "_chord"); \
    }
#include PFM3_ENGINE_LIST_FILE
#undef X

#define X(ENUM, prefix, ClassName, id, folder)                       \
    TEST_CASE("sound " #ENUM ": parameter sweep") {                   \
        checkSound(SYNTH_ENGINE_##ENUM, playSweep, #prefix "_sweep"); \
    }
#include PFM3_ENGINE_LIST_FILE
#undef X
