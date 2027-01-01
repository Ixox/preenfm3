// What every engine must do, whatever it sounds like. A new line in
// EngineList_host.def is enough to run these on a new engine.
#include "doctest.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <random>
#include <string>

#include "AudioAnalysis.h"
#include "FminiParams.h"
#include "InstrumentColors.h"
#include "ScreenMixer.h"
#include "Jp8000ParamTable.h"
#include "Pfm3DspTables.h"
#include "Pfm3Param.h"
#include "Pfm3UserTables.h"
#include "Pfm3Waves.h"
#include "Synth.h"
#include "SynthEngineFactory.h"
#include "SynthHarness.h"
#include "UserWaveform.h"
#include "engine/drum909/Drum909Params.h"
#include "engine/pfm3/Preenfm3Engine.h"
#include "engine/preensamp/PreenSampAnalysis.h"
#include "engine/preensamp/PreenSampDefaultSample.h"
#include "engine/preensamp/PreenSampParams.h"
#include "engine/preensamp/PreenSampRecorder.h"
#include "engine/preensamp/PreenSampSample.h"
#include "engine/preenwave/PreenWaveParams.h"
#include "engine/tb303/Tb303Params.h"
#include "usb_audio.h"
#include "record_input.h"

extern Synth synth;
extern ScreenMixer displayMixer;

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
    if (engine == SYNTH_ENGINE_PREENWAVE) {
        // Oscillator A alone, without unison nor modulation.
        float* value = ((PreenWaveParams*)patch)->value;
        value[oscParam(0, PW_UNISON)] = 1;
        value[oscParam(1, PW_LEVEL)] = 0;
        value[PW_SUB] = 0;
        for (int i = 0; i < PW_CONNECTIONS; i++) {
            value[connectionParam(i, PW_AMOUNT)] = 0;
        }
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
TEST_CASE("pitch: PREENWAVE") {
    checkPitch(SYNTH_ENGINE_PREENWAVE);
}

// Loudest frequency below the note, in dB below the note. A saw has nothing there:
// it can only be aliasing.
static double aliasingBelowNote(const std::vector<float>& audio, double noteHz) {
    const size_t size = audio.size();
    auto levelAt = [&](double hz) {
        double re = 0, im = 0;
        for (size_t i = 0; i < size; i++) {
            const double window = 0.5 - 0.5 * std::cos(2 * M_PI * i / size);
            re += audio[i] * window * std::cos(2 * M_PI * hz * i / kSampleRate);
            im += audio[i] * window * std::sin(2 * M_PI * hz * i / kSampleRate);
        }
        return std::sqrt(re * re + im * im);
    };
    double loudest = 0;
    for (double hz = 200; hz < noteHz * 0.9; hz += 4) {
        loudest = std::max(loudest, levelAt(hz));
    }
    return 20 * std::log10(loudest / levelAt(noteHz));
}

TEST_CASE("engine TB303: high notes do not alias") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_TB303);
    SynthEngine* engine = SynthEngineFactory::get(SYNTH_ENGINE_TB303, 0);
    Tb303Params* params = (Tb303Params*)engine->getPatchMemory();
    params->cutoff = 1.0f;
    params->resonance = 0.0f;
    params->envMod = 0.0f;
    params->decay = 1.0f;
    params->waveform = 0.0f;
    params->driveMix = 0.0f;
    for (int oversampling = 0; oversampling < 3; oversampling++) {
        params->oversampling = (float)oversampling;
        engine->patchMemoryChanged();
        h.noteOn(82);
        h.render(200);
        h.clearAudio();
        h.render(300);
        const double noise = aliasingBelowNote(h.mono(), 440.0 * std::pow(2.0, 13 / 12.0));
        CAPTURE(oversampling);
        CHECK(noise < -70);
        h.noteOff(82);
        h.render(500);
    }
}

TEST_CASE("engine PFM3: the parameter tables are valid") {
    SynthHarness h;
    CHECK(pfm3ValidateTables());
}

// Level of one frequency, in dB.
static double toneDb(const std::vector<float>& audio, double hz) {
    double re = 0.0;
    double im = 0.0;
    double sum = 0.0;
    for (size_t i = 0; i < audio.size(); i++) {
        const double window = 0.5 - 0.5 * std::cos(2.0 * M_PI * i / audio.size());
        const double angle = 2.0 * M_PI * hz * i / kSampleRate;
        re += audio[i] * window * std::cos(angle);
        im += audio[i] * window * std::sin(angle);
        sum += window;
    }
    return 20.0 * std::log10(2.0 * std::sqrt(re * re + im * im) / sum + 1e-9);
}

TEST_CASE("engine PFM3: a high saw does not alias") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3);
    Preenfm3Engine* engine = SynthEngineFactory::getPfm3(0);
    REQUIRE(engine != nullptr);
    // Operator 1 alone, no modulation.
    Pfm3Preset preset = *engine->getPfm3Preset();
    preset.engine1.algo = ALGO1;
    memset(&preset.engineIm1, 0, sizeof(preset.engineIm1));
    memset(&preset.engineIm2, 0, sizeof(preset.engineIm2));
    memset(&preset.engineIm3, 0, sizeof(preset.engineIm3));
    preset.osc1.shape = OSC_SHAPE_SAW;
    preset.osc1.frequencyType = OSC_FT_KEYBOARD;
    preset.osc1.frequencyMul = 1.0f;
    preset.osc1.detune = 0.0f;
    engine->applyPfm3Preset(preset);
    engine->afterNewParamsLoad();

    const int note = 108;
    const double hz = 440.0 * std::pow(2.0, (note - 69) / 12.0);
    h.noteOn(note);
    h.render(100);
    h.clearAudio();
    h.render(200);
    const std::vector<float> audio = h.mono();
    const double fundamental = toneDb(audio, hz);
    REQUIRE(fundamental > -60.0);
    CHECK(toneDb(audio, 3.0 * hz) > fundamental - 12.0);
    for (int harmonic = 6; harmonic <= 11; harmonic++) {
        const double alias = kSampleRate - harmonic * hz;
        const double level = toneDb(audio, alias) - fundamental;
        CHECK_MESSAGE(level < -50.0, "harmonic " << harmonic << " is heard at " << alias << " Hz, " << level << " dB");
    }
}

// Times the sound jumps between the side and the center.
static int panJumps(SynthHarness& h, double ms) {
    h.clearAudio();
    h.render(ms);
    const size_t count = h.output(0).size();
    const size_t window = 480;
    int jumps = 0;
    bool wasPanned = false;
    for (size_t start = 0; start + window <= count; start += window) {
        const float difference = rmsDb(h.output(0).data() + start, window) - rmsDb(h.output(1).data() + start, window);
        const bool panned = std::fabs(difference) > 10.0f;
        if (start > 0 && panned != wasPanned) {
            jumps++;
        }
        wasPanned = panned;
    }
    return jumps;
}

TEST_CASE("engine PFM3: the step sequencer follows a new BPM") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3);
    Preenfm3Engine* engine = SynthEngineFactory::getPfm3(0);
    REQUIRE(engine != nullptr);
    Pfm3Preset preset = *engine->getPfm3Preset();
    MatrixRowParams* rows = &preset.matrixRowState1;
    memset(rows, 0, MATRIX_SIZE * sizeof(MatrixRowParams));
    preset.matrixRowState1.source = MATRIX_SOURCE_LFOSEQ1;
    preset.matrixRowState1.mul = 6.0f;
    preset.matrixRowState1.dest1 = ALL_PAN;
    preset.lfoSeq1.bpm = 60;
    preset.lfoSeq1.gate = 1.0f;
    for (int s = 0; s < 16; s++) {
        preset.lfoSteps1.steps[s] = (s & 1) ? 15 : 0;
    }
    engine->applyPfm3Preset(preset);
    synth.afterNewParamsLoad(0);
    h.noteOn(60);
    h.render(200);
    const int slow = panJumps(h, 2000);
    REQUIRE(slow > 2);

    // The same write as the encoder.
    const int bpm = pfm3FlatIndex(pfm3Param(Pfm3Block::LfoSeq, 0, 0));
    synth.getTimbre(0)->setParamValue(bpm, 60.0f, 200.0f);
    h.render(200);
    CHECK(panJumps(h, 2000) > slow * 2);
}

TEST_CASE("engine PFM3: a voice forgets the modulation of the previous preset") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3);
    Preenfm3Engine* engine = SynthEngineFactory::getPfm3(0);
    REQUIRE(engine != nullptr);
    Pfm3Preset plain = *engine->getPfm3Preset();
    MatrixRowParams* rows = &plain.matrixRowState1;
    memset(rows, 0, MATRIX_SIZE * sizeof(MatrixRowParams));
    Pfm3Preset panned = plain;
    panned.matrixRowState1.source = MATRIX_SOURCE_VELOCITY;
    panned.matrixRowState1.mul = 6.0f;
    panned.matrixRowState1.dest1 = ALL_PAN;

    engine->applyPfm3Preset(panned);
    engine->afterNewParamsLoad();
    h.noteOn(60);
    h.render(300);
    h.clearAudio();
    h.render(100);
    const size_t count = h.output(0).size();
    REQUIRE(std::fabs(rmsDb(h.output(0).data(), count) - rmsDb(h.output(1).data(), count)) > 20.0f);
    h.noteOff(60);
    h.render(3000);

    // The voice is back in the pool when the next preset is loaded.
    h.setMixerValue(0, MIXER_VALUE_NUMBER_OF_VOICES, 0);
    h.render(50);
    engine->applyPfm3Preset(plain);
    engine->afterNewParamsLoad();
    h.setMixerValue(0, MIXER_VALUE_NUMBER_OF_VOICES, 8);
    h.noteOn(60);
    h.render(300);
    h.clearAudio();
    h.render(100);
    const float left = rmsDb(h.output(0).data(), h.output(0).size());
    const float right = rmsDb(h.output(1).data(), h.output(1).size());
    CHECK(left > -50.0f);
    CHECK(std::fabs(left - right) < 0.1f);
}

// Amplitude of a harmonic in one period.
static double harmonicOf(const float* table, int size, int harmonic) {
    double re = 0.0;
    double im = 0.0;
    for (int i = 0; i < size; i++) {
        re += table[i] * std::cos(2.0 * M_PI * harmonic * i / size);
        im += table[i] * std::sin(2.0 * M_PI * harmonic * i / size);
    }
    return 2.0 * std::sqrt(re * re + im * im) / size;
}

// Every level has the harmonics of the first one, up to its own limit.
static void checkWaveLevels(int shape) {
    const WaveLevels& levels = waveLevels[shape];
    REQUIRE(levels.count > 0);
    int kept = levels.harmonics;
    for (int l = 0; l < levels.count; l++) {
        const WaveTable& level = levels.tables[l];
        const int size = level.max + 1;
        for (int harmonic = 1; harmonic < size / 2; harmonic++) {
            const double expected = harmonic <= kept ? harmonicOf(waveTables[shape].table, WAVE_SAMPLES, harmonic) : 0.0;
            const double found = harmonicOf(level.table, size, harmonic);
            CHECK_MESSAGE(std::fabs(found - expected) < 0.001, "shape " << shape << " level " << l << " harmonic " << harmonic);
        }
        kept /= 2;
    }
}

TEST_CASE("engine PFM3: the levels of the built-in shapes") {
    SynthHarness h;
    const int shapes[] = {OSC_SHAPE_SAW, OSC_SHAPE_SQUARE, OSC_SHAPE_SIN_ZERO, OSC_SHAPE_SIN_POS};
    for (int shape : shapes) {
        checkWaveLevels(shape);
    }
}

TEST_CASE("engine PFM3: user waveforms of any size become 512 samples") {
    SynthHarness h;
    // Short: every sample is repeated.
    for (int i = 0; i < 32; i++) {
        userWaveform[0][i] = (i * 7 % 32) / 16.0f - 1.0f;
    }
    convertUserWaveform(0, 32);
    for (int i = 0; i < WAVE_SAMPLES; i++) {
        REQUIRE(userWaveform[0][i] == (i / 16 * 7 % 32) / 16.0f - 1.0f);
    }
    checkWaveLevels(OSC_SHAPE_USER1);

    // Long: same shape with half of the samples.
    for (int i = 0; i < 1024; i++) {
        const double angle = 2.0 * M_PI * i / 1024;
        userWaveform[1][i] = (float)(0.1 + 0.5 * std::sin(angle) + 0.3 * std::cos(100.0 * angle));
    }
    convertUserWaveform(1, 1024);
    for (int i = 0; i < WAVE_SAMPLES; i++) {
        const double angle = 2.0 * M_PI * i / WAVE_SAMPLES;
        REQUIRE(std::fabs(userWaveform[1][i] - (0.1 + 0.5 * std::sin(angle) + 0.3 * std::cos(100.0 * angle))) < 0.001);
    }
    checkWaveLevels(OSC_SHAPE_USER2);
}

TEST_CASE("engine PFM3: a pushed waveform gets new levels") {
    SynthHarness h;
    UserWaveform* user = pfm3UserWaveform();
    for (int push = 0; push < 2; push++) {
        for (int i = 0; i < WAVE_SAMPLES; i++) {
            const float saw = 2.0f * i / WAVE_SAMPLES - 1.0f;
            user->setUserWaveformSample(2, i, push == 0 ? saw : fabsf(saw));
        }
        user->finalizeUserWaveform(2, "Test");
        checkWaveLevels(OSC_SHAPE_USER3);
    }
}

TEST_CASE("engine PFM3: gives the step of the step sequencer played now") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3);
    Preenfm3Engine* engine = SynthEngineFactory::getPfm3(0);
    REQUIRE(engine != nullptr);
    Pfm3Preset preset = *engine->getPfm3Preset();
    preset.lfoSeq1.bpm = 120.0f;
    preset.matrixRowState1.source = MATRIX_SOURCE_LFOSEQ1;
    preset.matrixRowState1.mul = 1.0f;
    preset.matrixRowState1.dest1 = PAN_OSC1;
    engine->applyPfm3Preset(preset);
    engine->afterNewParamsLoad();
    h.render(50);
    engine->verifyLfoUsed(0, 0.0f, 1.0f);
    CHECK(engine->getSeqStepPlayed(0) == -1);

    h.noteOn(60);
    int previous = -1;
    int changes = 0;
    for (int i = 0; i < 1000; i++) {
        h.render(4);
        const int step = engine->getSeqStepPlayed(0);
        REQUIRE(step >= 0);
        REQUIRE(step < 16);
        if (previous >= 0 && step != previous) {
            CHECK(step == (previous + 1) % 16);
            changes++;
        }
        previous = step;
    }
    // 4 seconds, 125 ms by step.
    CHECK(changes >= 30);
    CHECK(changes <= 33);

    preset.matrixRowState1.mul = 0.0f;
    engine->applyPfm3Preset(preset);
    engine->verifyLfoUsed(0, 0.0f, 1.0f);
    CHECK(engine->getSeqStepPlayed(0) == -1);
}

// ---------------------------------------------------------------------------
// PreenSamp: velocity and FX1 modulation
// ---------------------------------------------------------------------------

static SynthEngine* preenSamp() {
    return SynthEngineFactory::get(SYNTH_ENGINE_PREENSAMP, 0);
}

static const PreenSampModParams& preenSampMod() {
    return ((const PreenSampPatch*)preenSamp()->getPatchMemory())->mod;
}

static void setSamp(int id, int value) {
    preenSamp()->engineParamChanged(id, 0, 0, (float)value);
}

// A steady tone: a very short loop.
static void steadyTone(SynthHarness& h) {
    h.setEngine(0, SYNTH_ENGINE_PREENSAMP);
    setSamp(5, 4507); // start, in a loud part
    setSamp(6, 4564); // end
    h.render(500);    // the new start is loaded 300 ms later
}

// Without the constant part: a closed low-pass keeps its last value.
static double rms(const std::vector<float>& audio) {
    double sum = 0.0;
    double square = 0.0;
    for (float s : audio) {
        sum += s;
        square += (double)s * s;
    }
    const double mean = sum / (double)audio.size();
    return std::sqrt(square / (double)audio.size() - mean * mean);
}

static double levelOver(SynthHarness& h, double ms) {
    h.clearAudio();
    h.render(ms);
    return rms(h.mono());
}

static double levelAtVelocity(SynthHarness& h, int velocity) {
    h.noteOn(69, velocity);
    h.render(50);
    const double level = levelOver(h, 200);
    h.noteOff(69);
    h.render(500);
    return level;
}

TEST_CASE("PreenSamp: velocity") {
    SynthHarness h;
    steadyTone(h);
    CHECK(levelAtVelocity(h, 32) == doctest::Approx(levelAtVelocity(h, 127)).epsilon(0.01));
    setSamp(PREENSAMP_PARAM_VELO, 127);
    CHECK(levelAtVelocity(h, 32) / levelAtVelocity(h, 127) == doctest::Approx(32.0 / 127.0).epsilon(0.03));
}

// A closed low-pass lets the tone through only when a modulation opens it.
static void closedFilter(float cutoff) {
    EffectRowParams& fx1 = synth.getTimbre(0)->sharedParams().effect1;
    fx1.type = FILTER_LP;
    fx1.param1 = cutoff;
    fx1.param2 = 0.0f;
    fx1.param3 = 1.0f;
}

TEST_CASE("PreenSamp: env 2 opens and closes the filter") {
    SynthHarness h;
    steadyTone(h);
    closedFilter(0.0f);
    h.noteOn(69);
    h.render(100);
    const double closed = levelOver(h, 100);

    // Attack about 1.6 s, then full sustain.
    setSamp(PREENSAMP_PARAM_ENV2_ATTACK, 50);
    setSamp(PREENSAMP_PARAM_ENV2_SUSTAIN, 127);
    setSamp(PREENSAMP_PARAM_ENV2_AMOUNT, 100);
    h.noteOff(69);
    h.render(500);
    h.noteOn(69);
    h.render(100);
    const double early = levelOver(h, 100);
    h.render(1700);
    const double open = levelOver(h, 100);
    CHECK(open > 0.01);
    CHECK(early < open * 0.5);
    CHECK(closed < open * 0.05);
    CHECK(h.allFinite());

    // A negative amount closes an open filter and keeps it closed.
    closedFilter(0.5f);
    setSamp(PREENSAMP_PARAM_ENV2_AMOUNT, -100);
    h.render(200);
    CHECK(levelOver(h, 100) < open * 0.05);
}

TEST_CASE("PreenSamp: LFO moves the filter at its speed") {
    SynthHarness h;
    steadyTone(h);
    closedFilter(0.1f);
    setSamp(PREENSAMP_PARAM_LFO_SHAPE, PREENSAMP_LFO_SQUARE);
    setSamp(PREENSAMP_PARAM_LFO_SYNC, 1);
    setSamp(PREENSAMP_PARAM_LFO_SPEED, sampLfoSpeedForDivision(4)); // a quarter note
    setSamp(PREENSAMP_PARAM_LFO_RESTART, 1);
    setSamp(PREENSAMP_PARAM_LFO_AMOUNT, 80);
    // No clock received: 120 BPM, so 250 ms open then 250 ms closed.
    h.noteOn(69);
    h.render(100);
    for (int cycle = 0; cycle < 4; cycle++) {
        const double open = levelOver(h, 50);
        h.render(200);
        const double closed = levelOver(h, 50);
        h.render(200);
        CHECK(open > 0.01);
        CHECK(closed < open * 0.1);
    }

    // With a clock at 60 BPM a quarter note lasts one second.
    h.noteOff(69);
    h.midi({0xFA});
    for (int tick = 0; tick < 96; tick++) {
        h.midi({0xF8});
        h.render(1000.0 / 24.0);
    }
    h.noteOn(69);
    h.render(350);
    CHECK(levelOver(h, 50) > 0.01); // would be closed at 120 BPM
    h.render(300);
    CHECK(levelOver(h, 50) < 0.005);
}

TEST_CASE("PreenSamp: the modulation is saved and absent from older presets") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENSAMP);
    for (int id = PREENSAMP_PARAM_VELO; id < PREENSAMP_PARAM_LAST; id++) {
        setSamp(id, sampModMax(id));
    }
    setSamp(PREENSAMP_PARAM_LFO_AMOUNT, -42);
    TimbreSharedParams shared;
    memset(&shared, 0, sizeof(shared));
    uint8_t blob[1019];
    memset(blob, 0, sizeof(blob));
    const uint32_t magic = preenSamp()->getStorageMagic();
    const uint32_t size = preenSamp()->getStorageBlob(blob, sizeof(blob), shared);
    REQUIRE(size > sizeof(PreenSampModParams));

    preenSamp()->initNewPreset();
    REQUIRE(preenSamp()->loadStorageBlob(blob, sizeof(blob), magic));
    CHECK(preenSampMod().lfoAmount == -42);
    CHECK(preenSampMod().env2Amount == 100);
    CHECK(preenSampMod().velo == 127);
    CHECK(preenSampMod().lfoShape == PREENSAMP_LFO_RANDOM);

    // An older preset ends before the block; the slot holds anything after it.
    memset(blob + size - sizeof(PreenSampTuning) - sizeof(PreenSampPositions) - sizeof(PreenSampModParams), 0x5A, sizeof(PreenSampModParams));
    REQUIRE(preenSamp()->loadStorageBlob(blob, sizeof(blob), magic));
    CHECK(preenSampMod().lfoAmount == 0);
    CHECK(preenSampMod().env2Amount == 0);
    CHECK(preenSampMod().velo == 0);
}

TEST_CASE("PreenSamp: the loop crossfade is saved") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENSAMP);
    TimbreSharedParams shared;
    memset(&shared, 0, sizeof(shared));
    uint8_t blob[1019];
    const uint32_t magic = preenSamp()->getStorageMagic();
    const PreenSampParams* params = (const PreenSampParams*)preenSamp()->getPatchMemory();

    setSamp(7, 0);
    memset(blob, 0, sizeof(blob));
    const uint32_t size = preenSamp()->getStorageBlob(blob, sizeof(blob), shared);
    preenSamp()->initNewPreset();
    CHECK(params->xfade == 1);
    REQUIRE(preenSamp()->loadStorageBlob(blob, sizeof(blob), magic));
    CHECK(params->xfade == 0);

    // Every length is saved. The older firmwares only knew 0 and 1.
    for (int xfade = 0; xfade < PREENSAMP_XFADE_COUNT; xfade++) {
        setSamp(7, xfade);
        REQUIRE(preenSamp()->getStorageBlob(blob, sizeof(blob), shared) == size);
        preenSamp()->initNewPreset();
        REQUIRE(preenSamp()->loadStorageBlob(blob, sizeof(blob), magic));
        CHECK(params->xfade == xfade);
    }
    CHECK(sampXfadeFrames(1) == 256);

    // An older preset did not save it: always on.
    memset(blob + size - sizeof(PreenSampTuning) - sizeof(PreenSampPositions) - sizeof(PreenSampModParams), 0, sizeof(PreenSampModParams));
    REQUIRE(preenSamp()->loadStorageBlob(blob, sizeof(blob), magic));
    CHECK(params->xfade == 1);
}

// Plays one voice from `start` to `end` then from `loopStart`, and reads the card
// every `framesPerPass`. Returns the frames that were not there when needed. With
// `edits`, the loop is moved now and then, and has 6000 frames to recover.
static int missingFrames(uint32_t start, uint32_t loopStart, uint32_t end, uint32_t framesPerPass,
                         std::mt19937* edits = nullptr, int xfade = PREENSAMP_XFADE_256) {
    uint32_t applied = 0;
    sampMarkPreloadDirty(0, start, 0);
    sampMaintenanceTask(0, 1000, applied);
    const int v = sampVoiceAcquire(0);
    REQUIRE(v >= 0);
    sampVoiceReset(v, start);
    PreenSampVoiceState& voice = sampVoice(v);

    const uint32_t frames = preensampDefaultSample_Frames;
    const uint32_t first = sampData(0).streaming ? 0 : sampData(0).preloadStart;
    PreenSampLoop loop = sampPlayedLoop(loopStart, end, first, frames, xfade, PREENSAMP_STREAM_HALF);
    int missing = 0;
    uint32_t recovering = 0;
    auto read = [&](uint32_t frame) {
        int16_t value = 0;
        int16_t right = 0;
        if (!sampReadFrame(v, frame, value, right) || right != value ||
            value != preensampDefaultSample_Table[preensampDefaultSample_Data[frame]]) {
            missing += recovering == 0 ? 1 : 0;
        }
    };
    uint32_t head = start;
    for (uint32_t n = 0; n < 60000; n++) {
        read(head);
        if (head >= loop.end - loop.fade) {
            // The other side of the crossfade. What is before the start is not there
            // until the first read of the card.
            const uint32_t frame = loop.start + head - (loop.end - loop.fade);
            if (frame >= start || n >= framesPerPass) {
                read(frame);
            }
        }
        head++;
        recovering -= recovering > 0 ? 1 : 0;
        if (edits != nullptr && n % 14000 == 13999) {
            loopStart = start + (*edits)() % (preensampDefaultSample_Frames - 1 - start);
            end = loopStart + 1 + (*edits)() % (preensampDefaultSample_Frames - 1 - loopStart);
            loop = sampPlayedLoop(loopStart, end, first, frames, xfade, PREENSAMP_STREAM_HALF);
            recovering = 6000;
            if (head >= loop.end) {
                head = loopStart;
            }
        } else if (head >= loop.end) {
            head -= loop.end - loop.start - loop.fade;
        }
        voice.playFrame = head;
        voice.loopStart = loop.start;
        voice.loopEnd = loop.end;
        voice.loopActive = true;
        if (n % framesPerPass == framesPerPass - 1) {
            sampStreamTask();
        }
    }
    sampVoiceRelease(v);
    return missing;
}

TEST_CASE("PreenSamp: the loop start is always read in time") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENSAMP);
    const uint32_t frames = preensampDefaultSample_Frames;

    // Around the sizes of the buffers.
    const uint32_t sizes[] = {1, 2, 255, 1025, 2047, 2048, 2049, 4095, 4096, 4097, 4100, 6145, 8193};
    for (uint32_t attack : sizes) {
        for (uint32_t loop : sizes) {
            CAPTURE(attack);
            CAPTURE(loop);
            for (int xfade = 0; xfade < PREENSAMP_XFADE_COUNT; xfade++) {
                CAPTURE(xfade);
                CHECK(missingFrames(100, 100 + attack, 100 + attack + loop, 400, nullptr, xfade) == 0);
            }
        }
    }
    std::mt19937 random(1);
    for (int i = 0; i < 200; i++) {
        const uint32_t start = random() % (frames - 2);
        const uint32_t loopStart = start + random() % (frames - 1 - start);
        const uint32_t end = loopStart + 1 + random() % (frames - 1 - loopStart);
        CAPTURE(start);
        CAPTURE(loopStart);
        CAPTURE(end);
        CHECK(missingFrames(start, loopStart, end, 32 + random() % 400, nullptr, i % PREENSAMP_XFADE_COUNT) == 0);
        CHECK(missingFrames(start, loopStart, end, 32 + random() % 400, &random, i % PREENSAMP_XFADE_COUNT) == 0);
    }
}

TEST_CASE("PreenSamp: the loop repeats from the loop start") {
    const uint32_t loopStart = 9000;
    const uint32_t loopLen = 112;
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENSAMP);
    setSamp(3, 0);
    setSamp(6, loopStart + loopLen);
    setSamp(PREENSAMP_PARAM_LOOP_START, loopStart);
    h.noteOn(69, 100);
    h.render(20);
    CHECK(levelOver(h, 300) > 0.01); // the attack
    h.render(500);

    // The crossfade does not make the loop shorter.
    const double period = loopLen * 47916.0 / preensampDefaultSample_Rate;
    h.clearAudio();
    h.render(300);
    const std::vector<float> audio = h.mono();
    double difference = 0.0;
    double sum = 0.0;
    for (size_t i = 0; i + 1 + (size_t)period < audio.size(); i++) {
        const size_t j = i + (size_t)period;
        const double f = period - (double)(size_t)period;
        difference += std::fabs(audio[j] * (1.0 - f) + audio[j + 1] * f - audio[i]);
        sum += std::fabs(audio[i]);
    }
    CHECK(sum > 0.0);
    CHECK(difference < 0.05 * sum);
}

TEST_CASE("PreenSamp: the crossfade keeps the length of the loop") {
    const uint32_t frames = 20000;
    std::mt19937 random(3);
    for (int i = 0; i < 20000; i++) {
        const uint32_t start = random() % (i % 2 ? frames - 1 : 1500);
        const uint32_t end = i % 3 ? start + 1 + random() % (frames - start) : frames;
        const int xfade = (int)(random() % PREENSAMP_XFADE_COUNT);
        const PreenSampLoop loop = sampPlayedLoop(start, end, 0, frames, xfade, PREENSAMP_STREAM_HALF);
        CAPTURE(start);
        CAPTURE(end);
        CAPTURE(xfade);
        REQUIRE(loop.end <= frames);
        REQUIRE(loop.start <= start);
        REQUIRE(loop.end >= end);
        REQUIRE(loop.fade <= sampXfadeFrames(xfade));
        REQUIRE(2 * loop.fade <= loop.end - loop.start);
        // Only a loop of almost the whole file has nothing to take the fade from.
        if (start + (frames - end) >= PREENSAMP_XFADE_MIN_FRAMES) {
            REQUIRE(loop.end - loop.start - loop.fade == end - start);
        }
    }
    const PreenSampLoop whole = sampPlayedLoop(0, frames, 0, frames, PREENSAMP_XFADE_256, PREENSAMP_STREAM_HALF);
    CHECK(whole.start == 0);
    CHECK(whole.end == frames);
    CHECK(whole.fade == 256);
    const PreenSampLoop longest = sampPlayedLoop(5000, 5000 + 4 * 2048 - 1024, 0, frames, PREENSAMP_XFADE_1024,
                                                  PREENSAMP_STREAM_HALF);
    CHECK(longest.fade == 1024);
}

// Lowest and highest level, over 5 ms, of a note held for a second.
static void levelRange(SynthHarness& h, double& low, double& high) {
    h.noteOn(69, 100);
    h.render(700);
    h.clearAudio();
    h.render(1500);
    const std::vector<float> audio = h.mono();
    low = 1e9;
    high = 0.0;
    const size_t window = 240;
    for (size_t i = 0; i + window <= audio.size(); i += window) {
        double sum = 0.0;
        for (size_t k = 0; k < window; k++) {
            sum += audio[i + k] * audio[i + k];
        }
        low = std::min(low, std::sqrt(sum / window));
        high = std::max(high, std::sqrt(sum / window));
    }
    h.noteOff(69);
}

TEST_CASE("PreenSamp: the crossfade does not change the level of a steady sound") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENSAMP);
    setSamp(3, 0);
    // The loop whose sides are the most alike.
    uint32_t loopStart = 0;
    uint32_t end = 0;
    float best = 0.0f;
    for (uint32_t e = 3000; e < 18000; e += 100) {
        uint32_t found = 0;
        if (sampFindLoopStart(0, 0, e - 800, e, found)) {
            const float correlation = sampFadeCorrelation(0, e - 256, found - 256, 256);
            if (correlation > best) {
                best = correlation;
                loopStart = found;
                end = e;
            }
        }
    }
    CHECK(best > 0.6f);
    CHECK_FALSE(sampInSamplerMode());
    setSamp(6, end);
    setSamp(PREENSAMP_PARAM_LOOP_START, loopStart);

    double low = 0.0;
    double high = 0.0;
    setSamp(7, PREENSAMP_XFADE_OFF);
    levelRange(h, low, high);
    const double plain = high;
    for (int xfade = 1; xfade < PREENSAMP_XFADE_COUNT; xfade++) {
        CAPTURE(xfade);
        setSamp(7, xfade);
        levelRange(h, low, high);
        CHECK(low > 0.01);
        MESSAGE("correlation " << best << ", dB above the loop without crossfade: " << 20.0 * std::log10(high / plain));
        CHECK(20.0 * std::log10(high / plain) < 0.5);
    }
}

TEST_CASE("PreenSamp: Snap finds the place in phase") {
    int16_t target[1024];
    int16_t data[3072];
    auto wave = [](double frame) {
        const double x = 2.0 * 3.14159265358979 * frame / 100.0;
        return (int16_t)(8000.0 * std::sin(x) + 4000.0 * std::sin(2.0 * x + 1.0));
    };
    for (int i = 0; i < 1024; i++) {
        target[i] = wave(i + 20);
    }
    for (int i = 0; i < 3072; i++) {
        data[i] = wave(i);
    }
    CHECK(sampFindMatch(target, data, 1024, 2049, 1024) == 1020); // the nearest
    CHECK(sampFindMatch(target, data, 1024, 2049, 1020) == 1020);
    CHECK(sampFindMatch(target, data, 1024, 2049, 0) == 20);
    CHECK(sampFindMatch(target, data + 65, 128, 10, 5) == -1); // out of reach

    std::mt19937 random(5);
    for (int i = 0; i < 3072; i++) {
        data[i] = (int16_t)(random() % 16000) - 8000;
    }
    CHECK(sampFindMatch(target, data, 1024, 2049, 1024) == -1);
    memset(target, 0, sizeof(target));
    memset(data, 0, sizeof(data));
    CHECK(sampFindMatch(target, data, 1024, 2049, 1024) == -1); // silence
}

TEST_CASE("PreenSamp: Snap stays between the markers") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENSAMP);
    const uint32_t frames = preensampDefaultSample_Frames;
    std::mt19937 random(6);
    int matches = 0;
    for (int i = 0; i < 300; i++) {
        const uint32_t start = random() % (frames - 2);
        const uint32_t loopStart = start + random() % (frames - 1 - start);
        const uint32_t end = i % 4 ? loopStart + 1 + random() % (frames - loopStart) : frames;
        uint32_t found = 0;
        if (sampFindLoopStart(0, start, loopStart, end, found)) {
            matches++;
            REQUIRE(found >= start);
            REQUIRE(found < end);
            REQUIRE(std::abs((int)found - (int)loopStart) <= 1024);
        }
        REQUIRE_FALSE(sampInSamplerMode());
    }
    CHECK(matches > 0);
}

static PreenSampPatch& sampPatch(int timbre) {
    return *(PreenSampPatch*)SynthEngineFactory::get(SYNTH_ENGINE_PREENSAMP, timbre)->getPatchMemory();
}

// Every timbre that can play has its preload buffers, two in stereo, and shares none.
static void checkPreloads() {
    std::vector<const int16_t*> used;
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        CAPTURE(t);
        if (!sampHasPlace(t)) {
            continue;
        }
        const PreenSampSample& sample = sampData(t);
        if (sampTimbreUsesEngine(t)) {
            const bool canPlay = synthState.mixerState_.instrumentState_[t].numberOfVoices > 0;
            const bool stereo = SynthEngineFactory::get(SYNTH_ENGINE_PREENSAMP, t)->placesPerVoice() == 2;
            REQUIRE((sample.preload != nullptr) == canPlay);
            REQUIRE((sample.preloadRight != nullptr) == (canPlay && stereo));
            REQUIRE((sample.preloadFrames > 0) == canPlay);
        }
        for (const int16_t* buffer : {sample.preload, sample.preloadRight}) {
            if (buffer != nullptr) {
                REQUIRE(std::find(used.begin(), used.end(), buffer) == used.end());
                used.push_back(buffer);
            }
        }
        for (uint32_t i = 0; sample.preload != nullptr && i < sample.preloadFrames; i++) {
            int16_t left = 0;
            int16_t right = 0;
            const uint32_t frame = sample.preloadStart + i;
            const bool stereo = sample.preloadRight != nullptr;
            // A few places only: each read is a seek.
            if (i % 97 == 0 && sampReadBlock(t, frame, &left, 1, stereo ? &right : nullptr) == 1) {
                REQUIRE(sample.preload[i] == left);
                REQUIRE((!stereo || sample.preloadRight[i] == right));
            }
        }
    }
    REQUIRE(used.size() <= PREENSAMP_MAX_VOICES);
}

// Every timbre that uses PreenSamp holds its own loaded sample, ready at its start marker.
static void checkPlaces() {
    int places = 0;
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        CAPTURE(t);
        places += sampHasPlace(t) ? 1 : 0;
        if (!sampTimbreUsesEngine(t)) {
            continue;
        }
        const PreenSampSample& sample = sampData(t);
        REQUIRE(sampHasPlace(t));
        REQUIRE(sample.loaded);
        REQUIRE(sample.preloadStart == sampPatch(t).pos.start);
    }
    REQUIRE(places <= PREENSAMP_PLACES);
    checkPreloads();
}

static double levelOfNote(SynthHarness& h, int timbre) {
    h.noteOn(69, 100, timbre + 1);
    h.render(50);
    const double level = levelOver(h, 200);
    h.noteOff(69, timbre + 1);
    h.render(500);
    return level;
}

TEST_CASE("PreenSamp: the samples follow the engines") {
    SynthHarness h;
    // No more PreenSamp than places.
    CHECK(SynthEngineFactory::maxInstances(SYNTH_ENGINE_PREENSAMP) == PREENSAMP_PLACES);

    // The two last timbres, which had no place at boot, with two others.
    const int first[] = {0, 1, 4, 5};
    for (int t : first) {
        h.setEngine(t, SYNTH_ENGINE_PREENSAMP);
        SynthEngineFactory::get(SYNTH_ENGINE_PREENSAMP, t)->engineParamChanged(5, 0, 0, 4000.0f + 100.0f * t);
    }
    h.render(500);
    checkPlaces();
    for (int t : first) {
        CAPTURE(t);
        CHECK(levelOfNote(h, t) > 0.01);
    }

    // One goes to another engine, and its place to another timbre.
    h.setEngine(0, SYNTH_ENGINE_PFM3);
    h.render(20);
    CHECK(sampHasPlace(0)); // not needed yet
    h.setEngine(2, SYNTH_ENGINE_PREENSAMP);
    h.render(500);
    checkPlaces();
    CHECK_FALSE(sampHasPlace(0));
    CHECK(levelOfNote(h, 2) > 0.01);

    h.setEngine(2, SYNTH_ENGINE_PFM3);
    h.setEngine(0, SYNTH_ENGINE_PREENSAMP);
    h.render(500);
    checkPlaces();
    CHECK(levelOfNote(h, 0) > 0.01);

    // A timbre without a voice keeps its place.
    h.setMixerValue(5, MIXER_VALUE_NUMBER_OF_VOICES, 0);
    h.render(500);
    checkPlaces();
    CHECK(sampPatch(5).pos.start == 4500);
}

TEST_CASE("PreenSamp: a timbre without a place keeps the name of its sample") {
    SynthHarness h;
    for (int t = 0; t < 4; t++) {
        h.setEngine(t, SYNTH_ENGINE_PREENSAMP);
    }
    h.render(500);
    REQUIRE_FALSE(sampHasPlace(5));
    CHECK(sampLoadWav(5, "0:/samples/KICK.WAV"));
    CHECK(std::string(sampLoadedSampleName(5)) == "KICK.WAV");
    CHECK_FALSE(sampData(5).loaded);

    TimbreSharedParams shared;
    memset(&shared, 0, sizeof(shared));
    uint8_t blob[1019];
    memset(blob, 0, sizeof(blob));
    const uint32_t size = SynthEngineFactory::get(SYNTH_ENGINE_PREENSAMP, 5)->getStorageBlob(blob, sizeof(blob), shared);
    CHECK(std::string((const char*)blob, size).find("KICK.WAV") != std::string::npos);

    // There is no such file on the card: the built-in sample instead.
    synthState.mixerState_.instrumentState_[0].engine = SYNTH_ENGINE_PFM3;
    synth.getTimbre(0)->setEngine(SYNTH_ENGINE_PFM3);
    synthState.mixerState_.instrumentState_[5].engine = SYNTH_ENGINE_PREENSAMP;
    synth.getTimbre(5)->setEngine(SYNTH_ENGINE_PREENSAMP);
    h.setMixerValue(5, MIXER_VALUE_NUMBER_OF_VOICES, 1);
    h.render(500);
    checkPlaces();
    CHECK(levelOfNote(h, 5) > 0.01);
}

TEST_CASE("PreenSamp: voices and engines changed at random") {
    SynthHarness h;
    std::mt19937 random(7);
    for (int i = 0; i < 400; i++) {
        const int t = random() % NUMBER_OF_TIMBRES;
        CAPTURE(i);
        int users = 0;
        for (int k = 0; k < NUMBER_OF_TIMBRES; k++) {
            users += sampTimbreUsesEngine(k) ? 1 : 0;
        }
        switch (random() % 5) {
        case 0:
            h.setEngine(t, SYNTH_ENGINE_PFM3);
            break;
        case 1:
        case 2:
            if (users < PREENSAMP_PLACES) {
                h.setEngine(t, SYNTH_ENGINE_PREENSAMP);
            }
            break;
        case 3:
            SynthEngineFactory::get(SYNTH_ENGINE_PREENSAMP, t)->engineParamChanged(5, 0, 0, (float)(random() % 15000));
            break;
        default:
            h.setMixerValue(t, MIXER_VALUE_NUMBER_OF_VOICES,
                            (float)(random() % (synth.getTimbre(t)->getEngineMaxVoices() + 1)));
            break;
        }
        // Notes during the changes.
        for (int n = 0; n < 4; n++) {
            h.noteOn(60 + random() % 20, 100, 1 + random() % NUMBER_OF_TIMBRES);
        }
        h.render(random() % 30);
        if (i % 5 == 0) {
            h.render(400);
            checkPlaces();
        }
        REQUIRE(h.allFinite());
        h.clearAudio();
    }
}

// In fake_fatfs.cpp.
void fakeCardSetSample(const std::string& name, const std::vector<uint8_t>& data);
extern "C" volatile uint32_t audioStreamMissCount;

// A 16-bit 32 kHz file. `value` gives the sample of a channel at a frame.
template <typename Value>
static std::vector<uint8_t> wavFile(int channels, uint32_t frames, Value value) {
    std::vector<uint8_t> wav;
    auto put = [&](uint32_t v, int bytes) {
        for (int i = 0; i < bytes; i++) {
            wav.push_back((uint8_t)(v >> (8 * i)));
        }
    };
    const uint32_t size = frames * channels * 2;
    put(0x46464952, 4); // RIFF
    put(36 + size, 4);
    put(0x45564157, 4); // WAVE
    put(0x20746D66, 4); // fmt
    put(16, 4);
    put(1, 2);
    put(channels, 2);
    put(32000, 4);
    put(32000 * channels * 2, 4);
    put(channels * 2, 2);
    put(16, 2);
    put(0x61746164, 4); // data
    put(size, 4);
    for (uint32_t i = 0; i < frames; i++) {
        for (int c = 0; c < channels; c++) {
            put((uint16_t)(int16_t)value(i, c), 2);
        }
    }
    return wav;
}

static SynthEngine* sampEngine(int timbre) {
    return SynthEngineFactory::get(SYNTH_ENGINE_PREENSAMP, timbre);
}

static void setStereo(int timbre, bool on) {
    sampEngine(timbre)->engineParamChanged(PREENSAMP_PARAM_STEREO, 0, 0.0f, on ? 1.0f : 0.0f);
}

static int voicesOf(int timbre) {
    return synthState.mixerState_.instrumentState_[timbre].numberOfVoices;
}

// Loads the file of the card, as the browser does.
static void loadCardSample(int timbre) {
    REQUIRE(sampLoadSample(timbre, 1));
    sampEngine(timbre)->afterNewParamsLoad();
}

static double toneLevel(const std::vector<float>& audio, double frequency) {
    double re = 0.0;
    double im = 0.0;
    for (size_t i = 0; i < audio.size(); i++) {
        const double x = 2.0 * 3.14159265358979 * frequency * (double)i / kSampleRate;
        re += audio[i] * std::cos(x);
        im += audio[i] * std::sin(x);
    }
    return 2.0 * std::sqrt(re * re + im * im) / (double)audio.size();
}

// 400 Hz on the left, 800 Hz and louder on the right.
static double twoTones(uint32_t frame, int channel) {
    const double x = 2.0 * 3.14159265358979 * (double)frame / 32000.0;
    return channel == 0 ? 8000.0 * std::sin(400.0 * x) : 16000.0 * std::sin(800.0 * x);
}

TEST_CASE("PreenSamp: a stereo file is played in stereo or mixed") {
    fakeCardSetSample("STEREO.WAV", wavFile(2, 40000, twoTones));
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENSAMP);
    loadCardSample(0);
    setSamp(PREENSAMP_PARAM_LOOP_START, 4000);
    h.render(500);
    CHECK(sampPatch(0).tuning.stereo == 0);

    for (int stereo = 0; stereo < 2; stereo++) {
        CAPTURE(stereo);
        setStereo(0, stereo != 0);
        h.render(50);
        h.noteOn(69, 100);
        h.render(200);
        h.clearAudio();
        const uint32_t missing = audioStreamMissCount;
        h.render(3000); // several turns of the loop
        CHECK(audioStreamMissCount == missing);
        // In the DAC buffers, the right channel is first.
        const std::vector<float> left = h.output(1);
        const std::vector<float> right = h.output(0);
        const double left400 = toneLevel(left, 400.0);
        const double left800 = toneLevel(left, 800.0);
        const double right400 = toneLevel(right, 400.0);
        const double right800 = toneLevel(right, 800.0);
        CHECK(left400 > 0.001);
        if (stereo) {
            CHECK(right800 > 0.001);
            CHECK(left800 < 0.02 * right800);
            CHECK(right400 < 0.02 * right800);
        } else {
            CHECK(left400 == doctest::Approx(right400).epsilon(0.001));
            CHECK(left800 == doctest::Approx(right800).epsilon(0.001));
            CHECK(left800 == doctest::Approx(2.0 * left400).epsilon(0.05));
        }

        // Changed under the note.
        setStereo(0, stereo == 0);
        h.render(200);
        h.clearAudio();
        h.render(500);
        const double other = toneLevel(h.output(1), 800.0) / toneLevel(h.output(0), 800.0);
        CHECK((stereo ? other > 0.99 : other < 0.02));
        h.noteOff(69);
        h.render(500);
    }
}

// The two channels of every frame, with the loop and a start in the middle.
TEST_CASE("PreenSamp: the two channels are read in time") {
    auto value = [](uint32_t frame, int channel) {
        return (double)(int16_t)(channel == 0 ? frame * 7 : frame * 13 + 5);
    };
    const uint32_t frames = 30000;
    fakeCardSetSample("STEREO.WAV", wavFile(2, frames, value));
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENSAMP);
    loadCardSample(0);
    std::mt19937 random(8);
    for (int i = 0; i < 100; i++) {
        const bool stereo = i % 3 != 0;
        const uint32_t start = random() % (frames - 2);
        const uint32_t end = start + 1 + random() % (frames - start - 1);
        CAPTURE(start);
        CAPTURE(end);
        CAPTURE(stereo);
        uint32_t applied = 0;
        sampMarkPreloadDirty(0, start, 0);
        sampMaintenanceTask(0, 1000, applied);
        sampSetPreloads(0, stereo ? 2 : 1); // as the engine does
        const int v = sampVoiceAcquire(0, stereo);
        REQUIRE(v >= 0);
        REQUIRE((sampVoice(v).rightSlot >= 0) == stereo);
        sampVoiceReset(v, start);
        sampVoice(v).loopStart = start;
        sampVoice(v).loopEnd = end;
        sampVoice(v).loopActive = true;
        uint32_t head = start;
        for (int n = 0; n < 20000; n++) {
            int16_t left = 0;
            int16_t right = 0;
            REQUIRE(sampReadFrame(v, head, left, right));
            const int16_t l = (int16_t)value(head, 0);
            const int16_t r = (int16_t)value(head, 1);
            REQUIRE(left == (stereo ? l : (int16_t)((l + r) / 2)));
            REQUIRE(right == (stereo ? r : left));
            head = head + 1 < end ? head + 1 : start;
            sampVoice(v).playFrame = head;
            if (n % 300 == 299) {
                sampStreamTask();
            }
        }
        sampVoiceRelease(v);
        for (int k = 0; k < PREENSAMP_MAX_VOICES; k++) {
            REQUIRE_FALSE(sampVoice(k).active);
        }
    }
}

TEST_CASE("PreenSamp: a stereo voice counts for two") {
    fakeCardSetSample("STEREO.WAV", wavFile(2, 40000, twoTones));
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENSAMP);
    h.setMixerValue(0, MIXER_VALUE_NUMBER_OF_VOICES, 4);
    CHECK(voicesOf(0) == 4);
    setStereo(0, true);
    CHECK(sampPatch(0).tuning.stereo == 0); // the built-in sample is mono

    loadCardSample(0);
    setStereo(0, true);
    h.render(50);
    CHECK(voicesOf(0) == 2);
    CHECK(synth.getTimbre(0)->getEngineMaxVoices() == 2);
    setStereo(0, false);
    h.render(50);
    CHECK(voicesOf(0) == 4); // as before the stereo sample
    h.setMixerValue(0, MIXER_VALUE_NUMBER_OF_VOICES, 3);

    // One place left: the other timbres do not lose anything.
    h.setEngine(1, SYNTH_ENGINE_PREENSAMP);
    h.setMixerValue(1, MIXER_VALUE_NUMBER_OF_VOICES, 1);
    loadCardSample(1);
    setStereo(1, true);
    h.render(50);
    CHECK(sampPatch(1).tuning.stereo == 0);

    // The same with a preset: in mono until there is some place.
    sampPatch(1).tuning.stereo = 1;
    h.render(50);
    CHECK(voicesOf(0) == 3);
    CHECK(voicesOf(1) == 1);
    CHECK(sampEngine(1)->placesPerVoice() == 1);
    h.setMixerValue(0, MIXER_VALUE_NUMBER_OF_VOICES, 2);
    h.render(50);
    CHECK(sampEngine(1)->placesPerVoice() == 2);
    CHECK(synth.getTimbre(0)->getEngineMaxVoices() == 2);
    CHECK(voicesOf(0) == 2);
}

TEST_CASE("PreenSamp: the voices come back after a stereo sample") {
    fakeCardSetSample("STEREO.WAV", wavFile(2, 40000, twoTones));
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENSAMP);
    h.setEngine(1, SYNTH_ENGINE_PREENSAMP);
    h.setMixerValue(1, MIXER_VALUE_NUMBER_OF_VOICES, 1);
    h.setMixerValue(0, MIXER_VALUE_NUMBER_OF_VOICES, 3);
    loadCardSample(0);
    for (int k = 0; k < 3; k++) {
        setStereo(0, true);
        h.render(50);
        CHECK(voicesOf(0) == 1);
        setStereo(0, false);
        h.render(50);
        CHECK(voicesOf(0) == 3);
    }

    // The other timbre took a voice meanwhile.
    setStereo(0, true);
    h.render(50);
    h.setMixerValue(1, MIXER_VALUE_NUMBER_OF_VOICES, 2);
    setStereo(0, false);
    h.render(50);
    CHECK(voicesOf(0) == 2);
    CHECK(voicesOf(1) == 2);
    // A voice given back later is not taken.
    h.setMixerValue(1, MIXER_VALUE_NUMBER_OF_VOICES, 1);
    h.render(50);
    CHECK(voicesOf(0) == 2);

    // Changed by hand with a stereo sample: kept.
    h.setMixerValue(1, MIXER_VALUE_NUMBER_OF_VOICES, 0);
    h.setMixerValue(0, MIXER_VALUE_NUMBER_OF_VOICES, 4);
    setStereo(0, true);
    h.render(50);
    CHECK(voicesOf(0) == 2);
    h.setMixerValue(0, MIXER_VALUE_NUMBER_OF_VOICES, 1);
    h.render(50);
    setStereo(0, false);
    h.render(50);
    CHECK(voicesOf(0) == 1);
}

TEST_CASE("PreenSamp: loading a sample under a held note") {
    fakeCardSetSample("STEREO.WAV", wavFile(2, 40000, twoTones));
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENSAMP, 2);
    h.setEngine(1, SYNTH_ENGINE_PREENSAMP, 1);
    auto activeSlots = [] {
        int count = 0;
        for (int v = 0; v < PREENSAMP_MAX_VOICES; v++) {
            count += sampVoice(v).active ? 1 : 0;
        }
        return count;
    };

    for (int other = 0; other < 2; other++) {
        CAPTURE(other); // timbre of the second note
        loadCardSample(0);
        h.render(300);
        h.noteOn(60, 100);
        h.render(100);
        REQUIRE(activeSlots() == 1);

        // Loaded so fast that no audio block sees it. The second note may take the slot
        // before the engine knows that the first one lost it.
        REQUIRE(sampLoadDefault(0));
        sampEngine(0)->afterNewParamsLoad();
        h.noteOn(64, 100, other + 1);
        h.render(200);
        CHECK(activeSlots() == 1);

        h.noteOff(60);
        h.render(1000);
        CHECK(activeSlots() == 1); // still held
        h.noteOff(64, other + 1);
        h.render(1000);
        CHECK(activeSlots() == 0);
    }
}

TEST_CASE("PreenSamp: a preload buffer for each voice of the pool") {
    fakeCardSetSample("STEREO.WAV", wavFile(2, 40000, twoTones));
    SynthHarness h;
    for (int t = 0; t < 4; t++) {
        h.setEngine(t, SYNTH_ENGINE_PREENSAMP);
        h.setMixerValue(t, MIXER_VALUE_NUMBER_OF_VOICES, t < 2 ? 1 : 0);
        loadCardSample(t);
        sampEngine(t)->engineParamChanged(5, 0, 0.0f, 5000.0f + 1000.0f * t);
    }
    // Two in stereo use them all, then four in mono.
    setStereo(0, true);
    setStereo(1, true);
    h.render(500);
    checkPreloads();
    CHECK(sampData(0).preloadRight != nullptr);
    CHECK(sampData(1).preloadRight != nullptr);
    CHECK(sampData(2).preload == nullptr);
    setStereo(0, false);
    setStereo(1, false);
    h.render(50);
    h.setMixerValue(2, MIXER_VALUE_NUMBER_OF_VOICES, 1);
    h.setMixerValue(3, MIXER_VALUE_NUMBER_OF_VOICES, 1);
    h.render(50);
    checkPreloads();
    for (int t = 0; t < 4; t++) {
        CAPTURE(t);
        CHECK(sampData(t).preload != nullptr);
        CHECK(sampData(t).preloadStart == 5000u + 1000u * t);
        CHECK(levelOfNote(h, t) > 0.005);
    }
    // A timbre that has another engine gives its own back.
    h.setMixerValue(3, MIXER_VALUE_NUMBER_OF_VOICES, 0);
    h.setEngine(2, SYNTH_ENGINE_PFM3);
    h.render(50);
    setStereo(0, true);
    setStereo(1, true);
    h.render(50);
    checkPreloads();
    CHECK(sampEngine(0)->placesPerVoice() == 2);
    CHECK(sampEngine(1)->placesPerVoice() == 2);
}

TEST_CASE("PreenSamp: the stereo setting is saved") {
    fakeCardSetSample("STEREO.WAV", wavFile(2, 40000, twoTones));
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENSAMP);
    loadCardSample(0);
    setStereo(0, true);
    h.render(20);
    TimbreSharedParams shared;
    memset(&shared, 0, sizeof(shared));
    uint8_t blob[1019];
    const uint32_t magic = preenSamp()->getStorageMagic();
    for (int stereo = 1; stereo >= 0; stereo--) {
        setStereo(0, stereo != 0);
        memset(blob, 0, sizeof(blob));
        REQUIRE(preenSamp()->getStorageBlob(blob, sizeof(blob), shared) > 0);
        preenSamp()->initNewPreset();
        CHECK(sampPatch(0).tuning.stereo == 0);
        REQUIRE(preenSamp()->loadStorageBlob(blob, sizeof(blob), magic));
        h.render(20);
        CHECK(std::string(sampLoadedSampleName(0)) == "STEREO.WAV");
        CHECK(sampPatch(0).tuning.stereo == stereo);
        CHECK(preenSamp()->placesPerVoice() == 1 + stereo);
    }
}

TEST_CASE("PreenSamp: Norm uses the louder side in stereo") {
    fakeCardSetSample("STEREO.WAV", wavFile(2, 20000, [](uint32_t frame, int channel) {
        return channel == 0 ? 1000.0 : (frame == 15000 ? -20000.0 : 0.0);
    }));
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENSAMP);
    loadCardSample(0);
    for (int stereo = 0; stereo < 2; stereo++) {
        PreenSampPeakSearch search;
        sampPeakSearchStart(search, 0, 0, 20000, stereo != 0);
        while (search.running) {
            sampPeakSearchTask(search);
        }
        CHECK_FALSE(search.failed);
        CHECK(search.peak == (stereo ? 20000 : 9500));
    }
}

TEST_CASE("PreenSamp: stereo and voices changed at random") {
    fakeCardSetSample("STEREO.WAV", wavFile(2, 40000, twoTones));
    SynthHarness h;
    for (int t = 0; t < 4; t++) {
        h.setEngine(t, SYNTH_ENGINE_PREENSAMP);
    }
    std::mt19937 random(9);
    for (int i = 0; i < 600; i++) {
        CAPTURE(i);
        const int t = random() % 4;
        int before[4];
        for (int k = 0; k < 4; k++) {
            before[k] = voicesOf(k);
        }
        switch (random() % 5) {
        case 0:
            loadCardSample(t);
            break;
        case 1:
            REQUIRE(sampLoadSample(t, 0));
            sampEngine(t)->afterNewParamsLoad();
            break;
        case 2:
            setStereo(t, random() % 2 != 0);
            break;
        case 3:
            sampPatch(t).tuning.stereo = 1;
            break;
        default:
            h.setMixerValue(t, MIXER_VALUE_NUMBER_OF_VOICES,
                            (float)(random() % (synth.getTimbre(t)->getEngineMaxVoices() + 1)));
            break;
        }
        for (int n = 0; n < 4; n++) {
            h.noteOn(60 + random() % 20, 100, 1 + random() % 4);
        }
        h.render(5 + random() % 30);
        int places = 0;
        for (int k = 0; k < 4; k++) {
            CAPTURE(k);
            places += voicesOf(k) * sampEngine(k)->placesPerVoice();
            if (k != t) {
                REQUIRE(voicesOf(k) == before[k]);
            }
        }
        REQUIRE(places <= PREENSAMP_MAX_VOICES);
        checkPreloads();
        REQUIRE(h.allFinite());
        h.clearAudio();
    }
    // No slot is lost.
    for (int t = 0; t < 4; t++) {
        for (int note = 0; note < 128; note++) {
            h.noteOff(note, t + 1);
        }
    }
    h.render(6000);
    for (int k = 0; k < PREENSAMP_MAX_VOICES; k++) {
        CHECK_FALSE(sampVoice(k).active);
    }
}

TEST_CASE("PreenSamp: loop start setting") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENSAMP);
    const PreenSampPatch& patch = *(const PreenSampPatch*)preenSamp()->getPatchMemory();
    CHECK(sampLoopStart(patch) == 0);
    setSamp(5, 1000);
    CHECK(sampLoopStart(patch) == 1000); // follows start

    setSamp(PREENSAMP_PARAM_LOOP_START, 5000);
    CHECK(sampLoopStart(patch) == 5000);
    setSamp(5, 6000);
    CHECK(sampLoopStart(patch) == 6000);
    setSamp(5, 1000);
    CHECK(sampLoopStart(patch) == 5000);

    TimbreSharedParams shared;
    memset(&shared, 0, sizeof(shared));
    uint8_t blob[1019];
    memset(blob, 0, sizeof(blob));
    REQUIRE(preenSamp()->getStorageBlob(blob, sizeof(blob), shared) > 0);
    preenSamp()->initNewPreset();
    CHECK(sampLoopStart(patch) == 0);
    REQUIRE(preenSamp()->loadStorageBlob(blob, sizeof(blob), preenSamp()->getStorageMagic()));
    CHECK(sampLoopStart(patch) == 5000);

    setSamp(6, 3000);
    CHECK(sampLoopStart(patch) == 2999); // before the end
    setSamp(PREENSAMP_PARAM_LOOP_START, 9000);
    CHECK(sampLoopStart(patch) == 2999);
    setSamp(PREENSAMP_PARAM_LOOP_START, 1000);
    CHECK(patch.pos.loopStart == 0); // on start: follows it again
}

TEST_CASE("PreenSamp: the frames after the start are in memory") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENSAMP);
    const PreenSampSample& sample = sampData(0);

    // Away and back before the reload.
    setSamp(5, 4000);
    h.render(20);
    setSamp(5, 1000);
    h.render(20);
    setSamp(5, 0);
    h.render(500);
    CHECK(sample.preloadStart == 0);

    // A small move: the whole window follows.
    setSamp(5, 1500);
    h.render(500);
    CHECK(sample.preloadStart == 1500);

    // The end pushes the start.
    setSamp(5, 9000);
    h.render(500);
    setSamp(6, 5000);
    h.render(500);
    CHECK(sample.preloadStart == 4999);
}

static double pitchOf(SynthHarness& h) {
    h.clearAudio();
    h.render(300);
    return measurePitch(h.mono(), kSampleRate, 16000.0 / 56.0);
}

TEST_CASE("PreenSamp: pitch detection") {
    const float rate = 32000.0f;
    int16_t data[4096];
    std::mt19937 random(1);
    std::uniform_real_distribution<float> noise(-1.0f, 1.0f);

    // Notes from A0 to C8 minus some cents, with several spectrums, a noise at -40 dB
    // and a slow decay.
    for (int note = 21; note <= 105; note += 3) {
        // A weak fundamental above 2.5 kHz can be found one octave too high.
        for (int spectrum = 0; spectrum < (note < 100 ? 4 : 3); spectrum++) {
            const double cents = (note * 7) % 90 - 45;
            const double f = 440.0 * std::pow(2.0, (note - 69 + cents / 100.0) / 12.0);
            for (int i = 0; i < 4096; i++) {
                double v = 0.0;
                for (int h = 1; h <= 12 && h * f < 15000.0; h++) {
                    // Sine, saw, odd harmonics, weak fundamental
                    const double a = spectrum == 0   ? (h == 1)
                                     : spectrum == 1 ? 1.0 / h
                                     : spectrum == 2 ? (h % 2) / (double)h
                                                     : (h == 1 ? 0.2 : 1.0 / h);
                    v += a * std::sin(2.0 * 3.14159265358979 * h * f * i / rate + h);
                }
                data[i] = (int16_t)(5000.0 * v * std::exp(-i / 8000.0) + 50.0 * noise(random));
            }
            CAPTURE(note);
            CAPTURE(spectrum);
            const float found = sampDetectPitch(data, 4096, rate);
            REQUIRE(found > 0.0f);
            CHECK(std::fabs(1200.0 * std::log2(found / f)) < 5.0);
        }
    }

    for (int i = 0; i < 4096; i++) {
        data[i] = (int16_t)(8000.0f * noise(random));
    }
    CHECK(sampDetectPitch(data, 4096, rate) == 0.0f); // noise
    memset(data, 0, sizeof(data));
    CHECK(sampDetectPitch(data, 4096, rate) == 0.0f);
}

TEST_CASE("PreenSamp: fine tuning") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENSAMP);
    const PreenSampPatch& patch = *(const PreenSampPatch*)preenSamp()->getPatchMemory();
    CHECK(patch.tuning.fine == 0);
    setSamp(6, 56); // a steady tone, see the pitch bend test
    h.noteOn(69);
    h.render(200);
    const double plain = pitchOf(h);
    setSamp(PREENSAMP_PARAM_FINE, -40);
    CHECK(std::fabs(1200.0 * std::log2(pitchOf(h) / plain) + 40.0) < 3.0);

    TimbreSharedParams shared;
    memset(&shared, 0, sizeof(shared));
    uint8_t blob[1019];
    memset(blob, 0, sizeof(blob));
    REQUIRE(preenSamp()->getStorageBlob(blob, sizeof(blob), shared) > 0);
    preenSamp()->initNewPreset();
    CHECK(patch.tuning.fine == 0);
    REQUIRE(preenSamp()->loadStorageBlob(blob, sizeof(blob), preenSamp()->getStorageMagic()));
    CHECK(patch.tuning.fine == -40);
}

TEST_CASE("PreenSamp: gain and normalize") {
    SynthHarness h;
    steadyTone(h);
    const PreenSampPatch& patch = *(const PreenSampPatch*)preenSamp()->getPatchMemory();
    const double plain = levelAtVelocity(h, 100);
    setSamp(PREENSAMP_PARAM_GAIN, -60);
    CHECK(levelAtVelocity(h, 100) / plain == doctest::Approx(0.501).epsilon(0.01));
    setSamp(PREENSAMP_PARAM_GAIN, PREENSAMP_GAIN_OFF);
    CHECK(levelAtVelocity(h, 100) == doctest::Approx(0.0));

    // The level of an older preset
    TimbreSharedParams shared;
    memset(&shared, 0, sizeof(shared));
    uint8_t blob[1019];
    memset(blob, 0, sizeof(blob));
    const uint32_t magic = preenSamp()->getStorageMagic();
    setSamp(PREENSAMP_PARAM_GAIN, 142);
    const uint32_t size = preenSamp()->getStorageBlob(blob, sizeof(blob), shared);
    preenSamp()->initNewPreset();
    CHECK(patch.tuning.gain == 0);
    REQUIRE(preenSamp()->loadStorageBlob(blob, sizeof(blob), magic));
    CHECK(patch.tuning.gain == 142);
    memset(blob + size - sizeof(PreenSampTuning), 0, sizeof(PreenSampTuning));
    int wrong = 0;
    for (int level = 1; level <= 200; level++) {
        PreenSampParams params;
        memcpy(&params, blob, sizeof(params));
        params.oldLevel = (uint8_t)level;
        memcpy(blob, &params, sizeof(params));
        REQUIRE(preenSamp()->loadStorageBlob(blob, sizeof(blob), magic));
        const double error = 20.0 * std::log10(sampGainFactor(patch.tuning.gain) / (level / 100.0));
        wrong += std::fabs(error) > 0.051;
        wrong += std::abs(sampOldLevel(patch.tuning.gain) - level) > 1;
    }
    CHECK(wrong == 0);

    // The loudest point between two frames
    int peak = 0;
    for (int i = 3000; i < 12001; i++) {
        peak = std::max(peak, std::abs((int)preensampDefaultSample_Table[preensampDefaultSample_Data[i]]));
    }
    PreenSampPeakSearch search;
    sampPeakSearchStart(search, 0, 3000, 12001);
    int calls = 0;
    while (search.running && calls++ < 1000) {
        sampPeakSearchTask(search);
    }
    CHECK_FALSE(search.failed);
    CHECK(search.peak == peak);
    for (int p : {40, 1000, 12345, 32767, 32768}) {
        const double out = p * sampGainFactor(sampGainForPeak(p));
        CHECK(out <= 32768.5);
        CHECK((out > 32300 || sampGainForPeak(p) == PREENSAMP_GAIN_MAX));
    }
}

TEST_CASE("PreenSamp: markers on the exact frame") {
    const int frames = (int)preensampDefaultSample_Frames;
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENSAMP);
    const PreenSampPositions& pos = ((const PreenSampPatch*)preenSamp()->getPatchMemory())->pos;
    CHECK(pos.start == 0);
    CHECK(pos.end == frames);

    int wrong = 0;
    for (int frame = 1; frame < frames; frame++) {
        setSamp(6, frame);
        wrong += pos.end != (uint32_t)frame;
    }
    CHECK(wrong == 0);
    setSamp(6, frames + 1000);
    CHECK(pos.end == frames);
    setSamp(5, frames + 1000);
    CHECK(pos.start == frames - 1);
    CHECK(pos.end == frames);

    // Saved and loaded
    setSamp(5, 1235);
    setSamp(6, 15677);
    setSamp(PREENSAMP_PARAM_LOOP_START, 8001);
    TimbreSharedParams shared;
    memset(&shared, 0, sizeof(shared));
    uint8_t blob[1019];
    memset(blob, 0, sizeof(blob));
    const uint32_t magic = preenSamp()->getStorageMagic();
    const uint32_t size = preenSamp()->getStorageBlob(blob, sizeof(blob), shared);
    uint8_t* stored = blob + size - sizeof(PreenSampTuning) - sizeof(PreenSampPositions);
    preenSamp()->initNewPreset();
    REQUIRE(preenSamp()->loadStorageBlob(blob, sizeof(blob), magic));
    CHECK(pos.start == 1235);
    CHECK(pos.end == 15677);
    CHECK(pos.loopStart == 8001);

    // An older preset: the fractions of the file, as the older firmware computed them.
    uint8_t old[1019];
    memcpy(old, blob, sizeof(old));
    memset(old + size - sizeof(PreenSampTuning) - sizeof(PreenSampPositions), 0, sizeof(PreenSampPositions));
    PreenSampParams params;
    memcpy(&params, old, sizeof(params));
    CHECK(std::abs((int)((uint64_t)params.oldStart * frames / 16384) - 1235) <= 1);
    params.oldStart = 5000;
    params.oldEnd = 12345;
    memcpy(old, &params, sizeof(params));
    REQUIRE(preenSamp()->loadStorageBlob(old, sizeof(old), magic));
    CHECK(pos.start == (uint64_t)5000 * frames / 16384);
    CHECK(pos.end == (uint64_t)12345 * frames / 16384);
    params.oldEnd = PREENSAMP_POS_MAX;
    memcpy(old, &params, sizeof(params));
    REQUIRE(preenSamp()->loadStorageBlob(old, sizeof(old), magic));
    CHECK(pos.end == frames);

    // Saved again by an older firmware, which left the exact markers behind.
    memcpy(old + size - sizeof(PreenSampTuning) - sizeof(PreenSampPositions), stored, sizeof(PreenSampPositions));
    REQUIRE(preenSamp()->loadStorageBlob(old, sizeof(old), magic));
    CHECK(pos.start == (uint64_t)5000 * frames / 16384);

    // The file is twice as long as when the preset was saved.
    PreenSampPositions half = {PREENSAMP_POSITIONS_TAG, 1000, (uint32_t)frames / 2, 3000, (uint32_t)frames / 2};
    memcpy(&params, blob, sizeof(params));
    params.oldStart = sampOldPosition(half.start, half.frames);
    params.oldEnd = sampOldPosition(half.end, half.frames);
    memcpy(blob, &params, sizeof(params));
    PreenSampModParams mod;
    memcpy(&mod, stored - sizeof(mod), sizeof(mod));
    mod.oldLoopStart = sampOldPosition(half.loopStart, half.frames);
    memcpy(stored - sizeof(mod), &mod, sizeof(mod));
    memcpy(stored, &half, sizeof(half));
    REQUIRE(preenSamp()->loadStorageBlob(blob, sizeof(blob), magic));
    CHECK(pos.start == 2000);
    CHECK(pos.loopStart == 6000);
    CHECK(pos.end == frames);
}

// ---------------------------------------------------------------------------
// The tap that the recorder of PreenSamp reads
// ---------------------------------------------------------------------------

// Bars marked by the sequencer: when they start, and which ones.
TEST_CASE("audio tap: the sequencer marks its bars") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENSAMP); // its descriptor gives the ring
    recordInputAttach(RECORD_INPUT_CONSUMER_RECORDER);
    recordInputSetSource(RECORD_INPUT_SOURCE_MIX);
    sequencer.setExternalClock(false);
    static int16_t frames[2 * 4096];

    const int tempos[] = {60, 97, 120, 133, 240};
    for (int precount = 0; precount < 2; precount++) {
        for (int tempo : tempos) {
            CAPTURE(tempo);
            CAPTURE(precount);
            sequencer.setPrecountBars((uint8_t)precount);
            sequencer.setTempo((float)tempo);
            sequencer.rewind();
            const RecordInputBar before = recordInputLastBar();
            while (recordInputRead(RECORD_INPUT_CONSUMER_RECORDER, frames, 4096) > 0) {
            }
            const uint32_t start = recordInputReadPosition(RECORD_INPUT_CONSUMER_RECORDER);
            sequencer.start();
            const double barFrames = sequencer.getBarMillis() * kSampleRate / 1000.0;
            CHECK(std::fabs(sequencer.getBarMillis() - 240000.0 / tempo) < 1.0);
            uint32_t count = before.count;
            uint32_t first = 0;
            for (int bar = 0; bar < 6;) {
                h.renderBlock();
                const RecordInputBar last = recordInputLastBar();
                if (last.count == count) {
                    REQUIRE(h.output(0).size() < 40 * kSampleRate);
                    continue;
                }
                CHECK(last.count == count + 1);
                count = last.count;
                CHECK(last.bar == (uint32_t)(bar % 4));
                if (bar == 0) {
                    first = last.position;
                    CHECK(std::fabs((double)(first - start) - precount * 240.0 / tempo * kSampleRate) < 300.0);
                } else {
                    CHECK(std::fabs((double)(last.position - first) - bar * barFrames) < 2.0 * BLOCK_SIZE + 48.0);
                }
                bar++;
            }
            sequencer.stop();
            h.clearAudio();
        }
    }
    sequencer.rewind();

    // MIDI clock: 24 per beat, a bar is 96.
    sequencer.setExternalClock(true);
    sequencer.start();
    const uint32_t count = recordInputLastBar().count;
    h.midi({0xFA});
    for (int clock = 0; clock < 96 * 2 + 1; clock++) {
        CAPTURE(clock);
        h.midi({0xF8});
        h.render(20);
        CHECK(recordInputLastBar().count == count + 1 + clock / 96);
    }
    CHECK(recordInputLastBar().bar == 2);
    sequencer.stop();
    sequencer.setExternalClock(false);
    recordInputSetSource(RECORD_INPUT_SOURCE_USB);
    recordInputDetach(RECORD_INPUT_CONSUMER_RECORDER);
}

// ---------------------------------------------------------------------------
// Recordings in bars
// ---------------------------------------------------------------------------

// In fake_fatfs.cpp.
void fakeCardSetWritable(bool writable);
const std::string& fakeCardFile();
const std::vector<uint8_t>& fakeCardData();

// PreenSamp on the timbre 0 records a note on each beat of the timbre 1.
static void setupBarTakes(SynthHarness& h) {
    h.setEngine(0, SYNTH_ENGINE_PREENSAMP);
    h.setEngine(1, SYNTH_ENGINE_PFM3);
    static uint8_t steps[MAX_STEPS][8];
    memset(steps, 0, sizeof(steps));
    for (int s = 0; s < 64; s += 4) {
        steps[s][0] = 50; // gate %
        steps[s][2] = 100;
        steps[s][3] = 60;
    }
    const uint8_t assignment[NUMBER_OF_TIMBRES] = {0, 1, 2, 3, 4, 5};
    sequencer.setPatternAssignment(0, assignment);
    sequencer.selectPattern(0);
    sequencer.setExternalClock(false);
    sequencer.setPrecountBars(0);
    sequencer.setTempo(120);
    sequencer.writeSequence(1, &steps[0][0]);
    fakeCardSetWritable(true);
}

static void openRecordPage(int bars, bool stereo) {
    sampEnterSamplerMode();
    sampRecorderSetSource(RECORD_INPUT_SOURCE_MIX);
    sampRecorderSetStereo(stereo);
    sampRecorderSetBars(bars);
    sampRecorderMonitor(true);
}

static void closeRecordPage() {
    sampRecorderShutdown();
    sampRecorderMonitor(false);
    sampExitSamplerMode();
}

// Until the take ends by itself. A MIDI clock comes every `clockMs`, if not 0.
static double waitTake(SynthHarness& h, double clockMs = 0.0) {
    double nextClock = 0.0;
    for (int ms = 1; ms < 30000; ms++) {
        if (clockMs > 0.0 && ms > nextClock) {
            h.midi({0xF8});
            nextClock += clockMs;
        }
        h.render(1);
        if (ms > 5 && sampRecorderState() == PREENSAMP_REC_IDLE) {
            return ms;
        }
    }
    FAIL("the take does not end");
    return 0;
}

static uint32_t takeFrames(int channels) {
    const size_t size = fakeCardData().size();
    return size < 512 ? 0 : (uint32_t)((size - 512) / (2 * channels));
}

static int takePeak(int channels, uint32_t from, uint32_t to) {
    const int16_t* data = (const int16_t*)(fakeCardData().data() + 512);
    int peak = 0;
    for (uint32_t i = from * channels; i < to * channels; i++) {
        peak = std::max(peak, std::abs((int)data[i]));
    }
    return peak;
}

// A note at the beginning, and nothing of the next bar at the end.
static void checkTake(int channels, uint32_t length) {
    REQUIRE(takeFrames(channels) == length);
    CHECK(takePeak(channels, 0, 640) > 300);
    CHECK(takePeak(channels, length - 200, length) < 60);
}

TEST_CASE("PreenSamp: a take in bars has the length of the bars") {
    SynthHarness h;
    setupBarTakes(h);
    const int tempos[] = {90, 120, 133};
    for (int tempo : tempos) {
        for (int bars = 1; bars <= 8; bars *= 2) {
            CAPTURE(tempo);
            CAPTURE(bars);
            const bool stereo = bars == 2;
            const int precount = bars == 1 ? 1 : 0;
            sequencer.setTempo((float)tempo);
            sequencer.setPrecountBars((uint8_t)precount);
            openRecordPage(bars, stereo);
            REQUIRE(sampRecorderStart(0));
            const double ms = waitTake(h);
            CHECK(std::fabs(ms - (bars + precount) * 240000.0 / tempo) < 20.0);
            CHECK_FALSE(sequencer.isRunning());
            checkTake(stereo ? 2 : 1, (uint32_t)std::lround(bars * sequencer.getBarMillis() * 32.0));
            CHECK(sampRecorderTakeKept());
            CHECK(sampRecorderIsLoop(0));
            CHECK_FALSE(sampRecorderIsLoop(1));

            sampPatch(0).loopMode = PREENSAMP_LOOP_ONESHOT;
            sampPatch(0).xfade = PREENSAMP_XFADE_512;
            closeRecordPage();
            h.render(1000);
            CHECK(sampPatch(0).loopMode == PREENSAMP_LOOP_FORWARD);
            CHECK(sampPatch(0).xfade == PREENSAMP_XFADE_OFF);
            CHECK(sampPatch(0).pos.loopStart == 0);
            CHECK(sampPatch(0).pos.end == takeFrames(stereo ? 2 : 1));
        }
    }
}

TEST_CASE("PreenSamp: a take in bars waits for its bar") {
    SynthHarness h;
    setupBarTakes(h);
    for (int bars = 1; bars <= 4; bars *= 2) {
        CAPTURE(bars);
        openRecordPage(bars, false);
        sequencer.rewind();
        sequencer.start();
        h.render(2300); // in the bar 2, the bars last 2 s
        REQUIRE(sampRecorderStart(0));
        const double ms = waitTake(h);
        const double wait = bars == 4 ? 5700.0 : 1700.0; // the bar 1 or 3
        CHECK(std::fabs(ms - wait - bars * 2000.0) < 20.0);
        CHECK(sequencer.isRunning());
        checkTake(1, (uint32_t)bars * 64000);
        sequencer.stop();
        closeRecordPage();
        h.render(1000);
    }
}

// The sequencer was stopped on its first tick by the take before.
TEST_CASE("PreenSamp: the same take in bars again and again") {
    SynthHarness h;
    setupBarTakes(h);
    openRecordPage(4, false);
    for (int i = 0; i < 12; i++) {
        CAPTURE(i);
        sequencer.setTempo((float)(100 + 13 * (i / 3)));
        REQUIRE(sampRecorderStart(0));
        waitTake(h);
        checkTake(1, (uint32_t)std::lround(4 * sequencer.getBarMillis() * 32.0));
        h.render(1000);
    }
    closeRecordPage();
}

TEST_CASE("PreenSamp: a take in bars follows the MIDI clock") {
    SynthHarness h;
    setupBarTakes(h);
    sequencer.setExternalClock(true);
    for (int bars = 1; bars <= 4; bars *= 2) {
        CAPTURE(bars);
        openRecordPage(bars, false);
        REQUIRE(sampRecorderStart(0));
        h.render(500);
        CHECK(sampRecorderState() == PREENSAMP_REC_WAITING);
        h.midi({0xFA});
        waitTake(h, 500.0 / 24.0);
        CHECK(std::abs((int)takeFrames(1) - bars * 64000) < 80);
        CHECK(sampRecorderIsLoop(0));
        h.midi({0xFC});
        closeRecordPage();
        h.render(1000);
    }
    sequencer.setExternalClock(false);
}

TEST_CASE("PreenSamp: a take in bars is cancelled or stopped by hand") {
    SynthHarness h;
    setupBarTakes(h);
    openRecordPage(2, false);
    sequencer.setPrecountBars(2);
    REQUIRE(sampRecorderStart(0));
    h.render(300);
    CHECK(sampRecorderState() == PREENSAMP_REC_WAITING);
    CHECK(sequencer.isRunning());
    sampRecorderSetBars(8); // ignored
    CHECK(sampRecorderBars() == 2);
    sampRecorderCancel();
    sampRecorderShutdown();
    CHECK(sampRecorderState() == PREENSAMP_REC_IDLE);
    CHECK_FALSE(sequencer.isRunning());
    CHECK(fakeCardFile().empty());

    // The count-in that was cancelled is forgotten.
    sequencer.setPrecountBars(0);
    REQUIRE(sampRecorderStart(0));
    h.render(1000);
    CHECK(sampRecorderState() == PREENSAMP_REC_RECORDING);
    sampRecorderShutdown();
    CHECK_FALSE(sequencer.isRunning());
    CHECK(sampRecorderTakeKept());
    CHECK_FALSE(sampRecorderIsLoop(0));
    CHECK(std::abs((int)takeFrames(1) - 32000) < 500);
    closeRecordPage();
}

TEST_CASE("audio tap: records the mix of the three outputs") {
    CHECK(RECORD_INPUT_SOURCE_MIX == NUMBER_OF_TIMBRES + 1);
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENSAMP); // its descriptor gives the ring
    h.setEngine(1, SYNTH_ENGINE_PFM3);
    h.setEngine(2, SYNTH_ENGINE_PFM3);
    h.setMixerValue(1, MIXER_VALUE_OUT, 1); // outputs 1-2
    h.setMixerValue(2, MIXER_VALUE_OUT, 7); // outputs 5-6
    synthState.mixerState_.instrumentState_[1].pan = -63;
    synthState.mixerState_.instrumentState_[2].pan = 63;
    const int reader = RECORD_INPUT_CONSUMER_RECORDER;
    static int16_t frames[2 * 4096];
    recordInputAttach(reader);
    h.noteOn(60, 100, 2);
    h.noteOn(67, 100, 3);
    h.render(200);
    CHECK(recordInputAvailable(reader) == 0); // the source is still USB

    recordInputSetSource(RECORD_INPUT_SOURCE_MIX);
    CHECK_FALSE(recordInputWantsUsb());
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        CHECK_FALSE(recordInputWantsInstrument(t));
    }
    h.clearAudio();
    h.render(50);
    REQUIRE(h.peak() < 0.5f); // the output limiter does nothing
    const uint32_t count = recordInputRead(reader, frames, 4096);
    REQUIRE(count == h.output(0).size());
    int peak[2] = {0, 0};
    for (uint32_t i = 0; i < count; i++) {
        for (int side = 0; side < 2; side++) { // left is output 1
            const int o = 1 - side;
            const float sum = h.output(o)[i] + h.output(o + 2)[i] + h.output(o + 4)[i];
            REQUIRE(std::fabs((float)frames[2 * i + side] - sum * 32768.0f) < 2.0f);
            peak[side] = std::max(peak[side], std::abs((int)frames[2 * i + side]));
        }
    }
    CHECK(peak[0] > 1000);
    CHECK(peak[1] > 1000);
    CHECK(recordInputPeak(true) == std::max(peak[0], peak[1]));

    // Too loud together: clipped, not wrapped.
    const int32_t loud[4] = {-0x7FFFFF00, 0x7FFFFF00, 0x100000, -0x200000};
    const int32_t quiet[4] = {0, 0, 0, 0};
    recordInputPushMix(loud, loud, loud, 1);
    recordInputPushMix(loud + 2, quiet, quiet, 1);
    CHECK(recordInputRead(reader, frames, 4096) == 2);
    CHECK(frames[0] == 32767);
    CHECK(frames[1] == -32767);
    CHECK(frames[2] == -0x20);
    CHECK(frames[3] == 0x10);
    recordInputSetSource(RECORD_INPUT_SOURCE_USB);
    recordInputDetach(reader);
}

TEST_CASE("audio tap: records the selected instrument only") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENSAMP); // its descriptor gives the ring
    h.setEngine(1, SYNTH_ENGINE_PFM3);
    const int reader = RECORD_INPUT_CONSUMER_RECORDER;
    static int16_t frames[2 * 4096];
    const int16_t usb[8] = {1000, -200, 1000, -200, 1000, -200, 1000, -200};

    recordInputAttach(reader);
    CHECK(recordInputWantsUsb());
    h.noteOn(69, 100, 2);
    h.render(50);
    CHECK(recordInputAvailable(reader) == 0); // the source is still USB

    recordInputSetSource(2);
    CHECK_FALSE(recordInputWantsUsb());
    recordInputPushUsb(usb, 4); // ignored
    CHECK(recordInputAvailable(reader) == 0);
    h.clearAudio();
    h.render(50);
    const uint32_t count = recordInputRead(reader, frames, 4096);
    CHECK(count == h.output(0).size());
    int peak = 0;
    for (uint32_t i = 0; i < count; i++) {
        peak = std::max(peak, std::max(std::abs((int)frames[2 * i]), std::abs((int)frames[2 * i + 1])));
    }
    CHECK(peak > 1000);
    CHECK(recordInputPeak(true) == peak);
    CHECK(recordInputPeak(true) == 0);
    h.render(50);
    const uint32_t more = recordInputRead(reader, frames, 4096);
    int peakMono = 0;
    for (uint32_t i = 0; i < more; i++) {
        peakMono = std::max(peakMono, std::abs((frames[2 * i] + frames[2 * i + 1]) / 2));
    }
    CHECK(recordInputPeak(false) == peakMono);

    recordInputSetSource(3); // silent
    h.render(50);
    CHECK(recordInputPeak(true) == 0);

    recordInputSetSource(RECORD_INPUT_SOURCE_USB);
    recordInputPushUsb(usb, 4);
    recordInputRead(reader, frames, 4096);
    recordInputPeak(true);
    recordInputPushUsb(usb, 4);
    CHECK(recordInputPeak(false) == 400);
    recordInputPushUsb(usb, 4);
    CHECK(recordInputPeak(true) == 1000);
    CHECK(recordInputRead(reader, frames, 4096) == 8);
    for (int i = 0; i < 16; i++) {
        CHECK(frames[i] == usb[i % 8]);
    }

    // The packets of the USB host, in 24 bits.
    usbAudioSetMode(1);
    const uint8_t packet[12] = {0, 0x34, 0x12, 0xFF, 0xFE, 0xFF, 0, 0x35, 0x12, 0, 0, 0x80};
    usbAudioPlaybackPush(packet, 2);
    CHECK(recordInputRead(reader, frames, 4096) == 2);
    CHECK(frames[0] == 0x1234);
    CHECK(frames[1] == -2);
    CHECK(frames[2] == 0x1235);
    CHECK(frames[3] == -32768);

    // More than the ring holds: the last frames stay, left and right in order.
    for (int i = 0; i < 1100; i++) {
        int16_t numbered[8];
        for (int k = 0; k < 4; k++) {
            numbered[2 * k] = (int16_t)(4 * i + k);
            numbered[2 * k + 1] = (int16_t)-(4 * i + k);
        }
        recordInputPushUsb(numbered, 4);
    }
    REQUIRE(recordInputRead(reader, frames, 4096) == 4096);
    CHECK(recordInputDropped(reader) == 4400 - 4096);
    for (int i = 0; i < 4096; i++) {
        REQUIRE(frames[2 * i] == 4400 - 4096 + i);
        REQUIRE(frames[2 * i + 1] == -(4400 - 4096 + i));
    }
    recordInputDetach(reader);
}

static SynthEngine* jt8000() {
    return SynthEngineFactory::get(SYNTH_ENGINE_JT8000, 0);
}

static void setJt(int id, float value) {
    synthState.propagateNewEngineParamValueFromExternal(0, id, 0, 0.0f, value);
}

TEST_CASE("JT8000: the preset format is the one of 1.99d") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_JT8000);
    const uint8_t* patch = jt8000()->getPatchMemory();
    TimbreSharedParams shared;
    memset(&shared, 0, sizeof(shared));
    uint8_t blob[1019];
    memset(blob, 0x5A, sizeof(blob)); // the slot holds anything after the preset
    const uint32_t magic = jt8000()->getStorageMagic();
    CHECK(jt8000()->getStorageNameOffset(magic) == 191);

    setJt(JP8000_P100, 1.0f);
    CHECK(jt8000()->getStorageBlob(blob, sizeof(blob), shared) == 207 + sizeof(TimbreSharedParams));
    CHECK(blob[2] == 187); // parameters
    jt8000()->initNewPreset();
    CHECK(patch[JP8000_P100] != 255);
    REQUIRE(jt8000()->loadStorageBlob(blob, sizeof(blob), magic));
    CHECK(patch[JP8000_P100] == 255);
}

// Start of the first echo of a short note, in ms.
static double jtEchoMs(SynthHarness& h) {
    h.clearAudio();
    h.noteOn(69);
    h.render(60);
    h.noteOff(69);
    h.render(1800);
    const std::vector<float> audio = h.mono();
    for (size_t i = (size_t)(0.35 * kSampleRate); i < audio.size(); i++) {
        if (std::fabs(audio[i]) > 0.01f) {
            return i * 1000.0 / kSampleRate;
        }
    }
    return 0;
}

TEST_CASE("JT8000: the delay time is right, up to 1200 ms") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_JT8000);
    setJt(JP8000_P99, 0.2f); // mono
    setJt(JP8000_P101, 1.0f);
    setJt(JP8000_P102, 0.0f);

    setJt(JP8000_P100, 0.8f);
    CHECK(jtEchoMs(h) == doctest::Approx(476).epsilon(0.02));
    h.render(3000);
    setJt(JP8000_P100, 1.0f);
    CHECK(jtEchoMs(h) == doctest::Approx(1200).epsilon(0.01));
}

// Drums and 808 parameters by number, as in drum909.h and drum808.h.
enum { kBd = 0, kSd = 1, kLt = 2, kMt = 3, kHt = 4, kRs = 5, kCp = 6, kCh = 7, kOh = 8, kCr = 9, kRd = 10, kDrums = 11 };
enum { k808Tune = 0, k808Decay = 1, k808Noise = 2 };

static SynthEngine* drums() {
    return SynthEngineFactory::get(SYNTH_ENGINE_DRUM909, 0);
}

static const Drum909Params& drumParams() {
    return *(const Drum909Params*)drums()->getPatchMemory();
}

static void setDrum(int id, int context, int value) {
    synthState.propagateNewEngineParamValueFromExternal(0, id, context, 0.0f, (float)value);
}

static void setModel(int drum, int model) {
    setDrum(drum, DRUM909_CONTEXT_MODEL, model);
}

static std::vector<float> drumHit(SynthHarness& h, int note, double ms = 400, int velocity = 100) {
    h.render(4000);
    h.clearAudio();
    h.noteOn(note, velocity);
    h.render(ms);
    h.noteOff(note);
    return h.mono();
}

static float drumLevel(SynthHarness& h, int note, int velocity = 100) {
    const std::vector<float> audio = drumHit(h, note, 200, velocity);
    return rmsDb(audio.data(), audio.size());
}

static const int kDrumNotes[kDrums] = {36, 38, 41, 45, 48, 37, 39, 42, 46, 49, 51};

static bool hasThirdModel(int drum) {
    return drum >= kLt && drum <= kCp;
}

TEST_CASE("909/808: every 808 drum sounds, stops, and is as loud as the 909") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_DRUM909);
    for (int drum = 0; drum < kDrums; drum++) {
        const int note = kDrumNotes[drum];
        setModel(drum, 0);
        const float level909 = drumLevel(h, note);
        for (int model = 1; model <= (hasThirdModel(drum) ? 2 : 1); model++) {
            CAPTURE(drum);
            CAPTURE(model);
            setModel(drum, model);
            CHECK(drumParams().model[drum] == model);
            CHECK(drumLevel(h, note) == doctest::Approx(level909).epsilon(0.2));
            CHECK(drumLevel(h, note, 30) < drumLevel(h, note, 127) - 6.0f);
            CHECK(h.allFinite());

            h.render(4000);
            CHECK(h.playingVoices() == 0);
            h.clearAudio();
            h.render(100);
            CHECK(h.peak() == 0.0f);
        }
    }
}

TEST_CASE("909/808: going back to the 909 gives the same sound") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_DRUM909);
    setDrum(2, kBd, 40); // Decay of the 909
    setModel(kBd, 1);
    setDrum(k808Decay, DRUM909_CONTEXT_808 + kBd, 100);
    CHECK(drumParams().pots[kBd][2] == 40);
    CHECK(drumParams().pots808[kBd][k808Decay] == 100);
    const std::vector<float> long808 = drumHit(h, 36, 800);
    setModel(kBd, 0);
    CHECK(drumParams().pots[kBd][2] == 40);
    const std::vector<float> short909 = drumHit(h, 36, 800);
    const size_t half = long808.size() / 2;
    CHECK(rmsDb(&long808[half], half) > rmsDb(&short909[half], half) + 20.0f);
}

TEST_CASE("909/808: the pitch of the 808 bass drum, toms, congas and claves") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_DRUM909);
    setModel(kBd, 1);
    setDrum(k808Decay, DRUM909_CONTEXT_808 + kBd, 100);
    std::vector<float> audio = drumHit(h, 36, 900);
    audio.erase(audio.begin(), audio.begin() + audio.size() / 3);
    CHECK(measurePitch(audio, kSampleRate, 52.0) == doctest::Approx(52.0).epsilon(0.06));

    static const struct {
        int drum;
        int model;
        double hz;
    } sounds[] = {{kLt, 1, 90}, {kMt, 1, 135}, {kHt, 1, 190}, {kLt, 2, 190}, {kMt, 2, 280}, {kHt, 2, 410}, {kRs, 2, 2500}};
    for (const auto& sound : sounds) {
        CAPTURE(sound.drum);
        CAPTURE(sound.model);
        setModel(sound.drum, sound.model);
        setDrum(k808Decay, DRUM909_CONTEXT_808 + sound.drum, 127);
        setDrum(k808Noise, DRUM909_CONTEXT_808 + sound.drum, 0);
        audio = drumHit(h, kDrumNotes[sound.drum], 300);
        audio.erase(audio.begin(), audio.begin() + audio.size() / 3);
        CHECK(measurePitch(audio, kSampleRate, sound.hz) == doctest::Approx(sound.hz).epsilon(0.03));
    }
}

TEST_CASE("909/808: the model is set drum by drum") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_DRUM909);
    const Drum909Params& p = drumParams();
    for (int drum = 0; drum < kDrums; drum++) {
        CAPTURE(drum);
        setModel(drum, 9);
        CHECK(p.model[drum] == (hasThirdModel(drum) ? 2 : 1));
        for (int other = drum + 1; other < kDrums; other++) {
            CHECK(p.model[other] == 0);
        }
    }
    const Drum909Params before = p;
    setModel(kDrums, 0); // no such drum
    CHECK(memcmp(&p, &before, sizeof(before)) == 0);
}

TEST_CASE("909/808: the closed hat stops the open one, whatever their models") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_DRUM909);
    setDrum(k808Decay, DRUM909_CONTEXT_808 + kOh, 127);
    setDrum(k808Decay, DRUM909_CONTEXT_808 + kCh, 0);
    setDrum(0, kOh, 127); // Decay of the 909
    setDrum(0, kCh, 0);
    for (int models = 0; models < 4; models++) {
        CAPTURE(models);
        setModel(kOh, models & 1);
        setModel(kCh, models >> 1);
        const std::vector<float> open = drumHit(h, 46, 200);
        h.noteOn(42);
        h.render(100);
        h.clearAudio();
        h.render(50);
        const std::vector<float> choked = h.mono();
        CHECK(rmsDb(choked.data(), choked.size()) < rmsDb(open.data(), open.size()) - 30.0f);
    }
}

TEST_CASE("909/808: the notes of the 808 percussions, silent on another model") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_DRUM909);
    static const struct {
        int note;
        int drum;
        int model;
    } notes[] = {{56, kRd, 1}, {62, kHt, 2}, {63, kMt, 2}, {64, kLt, 2}, {70, kCp, 2}, {75, kRs, 2}};
    for (const auto& n : notes) {
        CAPTURE(n.note);
        for (int model = 0; model < n.model; model++) {
            setModel(n.drum, model);
            CHECK(drumLevel(h, n.note) <= kFloorDb);
        }
        setModel(n.drum, n.model);
        CHECK(drumLevel(h, n.note) > -50.0f);
        setModel(n.drum, 0);
    }
}

TEST_CASE("909/808: a preset from before the 808 still loads, a new one keeps everything") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_DRUM909);
    TimbreSharedParams shared = synth.getTimbre(0)->sharedParams();
    strcpy(shared.presetName, "Old kit");
    const Drum909Params defaults = drumParams();

    const uint32_t oldMagic = 0x44393039;
    REQUIRE(drums()->getStorageNameOffset(oldMagic) == 132);
    uint8_t blob[1019];
    memset(blob, 0x5A, sizeof(blob)); // the slot holds anything after the preset
    memcpy(blob, defaults.pots, 132);
    blob[2] = 33;
    memcpy(blob + 132, shared.presetName, 13);
    memcpy(blob + 148, &shared, sizeof(shared));
    for (int drum = 0; drum < kDrums; drum++) {
        setModel(drum, 1);
    }
    setDrum(k808Tune, DRUM909_CONTEXT_808 + kBd, 1);
    REQUIRE(drums()->loadStorageBlob(blob, sizeof(blob), oldMagic));
    CHECK(drumParams().pots[kBd][2] == 33);
    CHECK(memcmp(drumParams().model, defaults.model, sizeof(defaults.model)) == 0);
    CHECK(memcmp(drumParams().pots808, defaults.pots808, sizeof(defaults.pots808)) == 0);

    setModel(kSd, 1);
    setModel(kLt, 2);
    setDrum(k808Tune, DRUM909_CONTEXT_808 + kSd, 99);
    const Drum909Params saved = drumParams();
    const uint32_t magic = drums()->getStorageMagic();
    CHECK(magic != oldMagic);
    REQUIRE(drums()->getStorageBlob(blob, sizeof(blob), shared) > 0);
    CHECK(strcmp((const char*)blob + drums()->getStorageNameOffset(magic), "Old kit") == 0);
    drums()->initNewPreset();
    CHECK(drumParams().model[kSd] == 0);
    REQUIRE(drums()->loadStorageBlob(blob, sizeof(blob), magic));
    CHECK(memcmp(&drumParams(), &saved, sizeof(saved)) == 0);

    // Damaged values are brought back in range.
    memset(blob, 0xFF, sizeof(Drum909Params));
    REQUIRE(drums()->loadStorageBlob(blob, sizeof(blob), magic));
    CHECK(drumParams().model[kLt] == 2);
    CHECK(drumParams().model[kBd] == 1);
    CHECK(drumParams().pots808[kBd][k808Tune] == 127);
}

// Reverb send of each drum, by its 909 parameter number.
static const int kRevParam[kDrums] = {8, 7, 6, 6, 6, 4, 5, 5, 5, 5, 5};

// Level of what is heard after the drums have stopped.
static float reverbTail(SynthHarness& h, int note, double hitMs = 500) {
    drumHit(h, note, hitMs);
    h.clearAudio();
    h.render(200);
    const std::vector<float> tail = h.mono();
    return rmsDb(tail.data(), tail.size());
}

TEST_CASE("909/808: the reverb of one drum only") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_DRUM909);
    synthState.mixerState_.reverbLevel_ = 1.0f;
    // Extra large and bright: heard after the quiet drums too.
    synthState.mixerState_.reverbPreset_ = 14;
    synthState.mixerState_.fxBus_.presetChanged(14);
    // Decay of the long 909 drums: all have stopped before the tail is read.
    static const int decays[][2] = {{kBd, 2}, {kLt, 1}, {kMt, 1}, {kHt, 1}, {kCr, 2}, {kRd, 2}};
    for (const auto& decay : decays) {
        setDrum(decay[1], decay[0], 20);
    }
    for (int model = 0; model <= 2; model++) {
        for (int drum = 0; drum < kDrums; drum++) {
            if (model == 2 && !hasThirdModel(drum)) {
                continue;
            }
            CAPTURE(model);
            CAPTURE(drum);
            const int other = drum == kRs ? kCh : kRs;
            setModel(drum, model);
            setModel(other, 0);
            setDrum(k808Decay, DRUM909_CONTEXT_808 + drum, 30);
            CHECK(reverbTail(h, kDrumNotes[drum]) <= kFloorDb);
            setDrum(kRevParam[drum], drum, 127);
            CHECK(reverbTail(h, kDrumNotes[drum]) > kFloorDb + 2.0f);
            CHECK(reverbTail(h, kDrumNotes[other]) <= kFloorDb);
            CHECK(h.allFinite());

            // Asleep at once when the last send is back to 0.
            setDrum(kRevParam[drum], drum, 0);
            CHECK(reverbTail(h, kDrumNotes[drum]) <= kFloorDb);
            setModel(drum, 0);
        }
    }
}

TEST_CASE("909/808: the reverb send of a drum follows the volume, and is saved") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_DRUM909);
    synthState.mixerState_.reverbLevel_ = 1.0f;
    setDrum(kRevParam[kCp], kCp, 127);
    const float loud = reverbTail(h, 39);
    h.setMixerValue(0, MIXER_VALUE_VOLUME, synthState.mixerState_.instrumentState_[0].volume - 12.0f);
    CHECK(reverbTail(h, 39) == doctest::Approx(loud - 12.0f).epsilon(0.05));

    TimbreSharedParams shared = synth.getTimbre(0)->sharedParams();
    uint8_t blob[1019];
    REQUIRE(drums()->getStorageBlob(blob, sizeof(blob), shared) > 0);
    drums()->initNewPreset();
    h.render(10);
    CHECK(drums()->getReverbSendBlock() == nullptr);
    REQUIRE(drums()->loadStorageBlob(blob, sizeof(blob), drums()->getStorageMagic()));
    h.render(10);
    CHECK(drums()->getReverbSendBlock() != nullptr);
}

// As the Engine page of the Mixer does.
static void changeEngine(int timbre, SynthEngineType engine) {
    MixerInstrumentState& instrument = synthState.mixerState_.instrumentState_[timbre];
    const uint8_t old = instrument.engine;
    instrument.engine = (uint8_t)engine;
    synthState.propagateNewMixerValue(MIXER_VALUE_ENGINE, (uint8_t)timbre, old, (float)engine);
}

static std::string soundName(int timbre) {
    return synthState.getTimbreName(timbre);
}

// A named sound, with an arpeggiator and an effect.
static void prepareSound(SynthHarness& h, int timbre, SynthEngineType engine, const char* name) {
    h.setEngine(timbre, engine);
    synth.getTimbre(timbre)->setPresetName(name);
    h.setCommonParam(timbre, SHARED_PARAM_ARP_CLOCK, 1);
    h.setCommonParam(timbre, SHARED_PARAM_EFFECT1_PARAM1, 0.25f);
    synth.getTimbre(timbre)->sharedParams().reverbSend = 0.5f;
}

static bool hasSettings(int timbre) {
    const TimbreSharedParams& shared = synth.getTimbre(timbre)->sharedParams();
    return shared.engineArp1.clock == 1 && shared.effect1.param1 == 0.25f && shared.reverbSend == 0.5f;
}

TEST_CASE("engine change: the original engine gets its name and settings back") {
    SynthHarness h;
    prepareSound(h, 0, SYNTH_ENGINE_PFM3, "My sound");
    REQUIRE(hasSettings(0));
    changeEngine(0, SYNTH_ENGINE_DRUM909);
    CHECK(soundName(0) == "New R909");
    CHECK_FALSE(hasSettings(0));
    changeEngine(0, SYNTH_ENGINE_DX7);
    CHECK(soundName(0) == "New YDX7");
    changeEngine(0, SYNTH_ENGINE_PFM3);
    CHECK(soundName(0) == "My sound");
    CHECK(hasSettings(0));

    // Edited after coming back: the last version is remembered.
    synth.getTimbre(0)->setPresetName("Edited");
    changeEngine(0, SYNTH_ENGINE_DX7);
    changeEngine(0, SYNTH_ENGINE_PFM3);
    CHECK(soundName(0) == "Edited");
    CHECK(hasSettings(0));
    h.noteOn(60);
    h.render(200);
    CHECK(h.peak() > 0.01f);
    CHECK(h.allFinite());
}

TEST_CASE("engine change: only the last instrument is remembered") {
    SynthHarness h;
    prepareSound(h, 0, SYNTH_ENGINE_PFM3, "First");
    prepareSound(h, 1, SYNTH_ENGINE_PFM3, "Second");
    changeEngine(0, SYNTH_ENGINE_DRUM909);
    changeEngine(1, SYNTH_ENGINE_DRUM909);
    changeEngine(0, SYNTH_ENGINE_PFM3);
    CHECK(soundName(0) == "New PFM3");
    CHECK_FALSE(hasSettings(0));
    // The change above took the place of the instrument 2.
    changeEngine(1, SYNTH_ENGINE_PFM3);
    CHECK(soundName(1) == "New PFM3");
}

TEST_CASE("engine change: a loaded preset is the new original") {
    SynthHarness h;
    Timbre* timbre = synth.getTimbre(0);
    prepareSound(h, 0, SYNTH_ENGINE_DRUM909, "My kit");
    static uint8_t blob[4096];
    const uint32_t magic = timbre->getStorageMagic();
    const uint32_t size = timbre->getStorageBlob(blob, sizeof(blob));
    REQUIRE(size > 0);

    prepareSound(h, 0, SYNTH_ENGINE_PFM3, "My sound");
    changeEngine(0, SYNTH_ENGINE_DRUM909);
    REQUIRE(timbre->loadStorageBlob(blob, size, magic));
    CHECK(soundName(0) == "My kit");
    changeEngine(0, SYNTH_ENGINE_PFM3);
    CHECK(soundName(0) == "New PFM3");
    changeEngine(0, SYNTH_ENGINE_DRUM909);
    CHECK(soundName(0) == "My kit");
    CHECK(hasSettings(0));
}

TEST_CASE("Mixer: the logo of the engine covers the three rows next to the instrument") {
    SynthHarness h;
    synthState.buttonPressed(BUTTON_SWITCH_MIXER);
    synthState.buttonPressed(BUTTON_SWITCH_2);
    auto covered = [&]() {
        int rows = 0;
        for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
            rows |= displayMixer.isUnderLogo(t) ? 1 << t : 0;
        }
        return rows;
    };
    REQUIRE(displayMixer.isEnginePage());
    CHECK(covered() == 0);
    const int expected[NUMBER_OF_TIMBRES] = {0x0e, 0x1c, 0x38, 0x07, 0x0e, 0x1c};
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        CAPTURE(t);
        const uint8_t before = synthState.mixerState_.instrumentState_[t].engine;
        synthState.encoderTurned(t, 1);
        if (synthState.mixerState_.instrumentState_[t].engine == before) {
            synthState.encoderTurned(t, -1);
        }
        REQUIRE(synthState.mixerState_.instrumentState_[t].engine != before);
        CHECK(covered() == expected[t]);
        Rect rect;
        CHECK(displayMixer.getMeterGeometry(t, rect));
        CHECK_FALSE(displayMixer.getMeterGeometry(t < 3 ? t + 1 : t - 1, rect));
    }
    // About one second.
    for (int i = 0; i < 4; i++) {
        displayMixer.slowTick();
        CHECK(covered() != 0);
    }
    displayMixer.slowTick();
    CHECK(covered() == 0);

    // A button removes it.
    const uint8_t engine = synthState.mixerState_.instrumentState_[0].engine;
    synthState.encoderTurned(0, 1);
    if (synthState.mixerState_.instrumentState_[0].engine == engine) {
        synthState.encoderTurned(0, -1);
    }
    CHECK(covered() != 0);
    synthState.buttonPressed(BUTTON_SWITCH_2);
    CHECK(covered() == 0);
}

TEST_CASE("mixer: the meter is drawn again when the compressor changes, without a sound") {
    SynthHarness h;
    h.render(500);
    const float changes[][2] = {{MIXER_VALUE_COMPRESSOR, 0}, {MIXER_VALUE_COMPRESSOR, 2}, {MIXER_VALUE_THRESHOLD, -30}, {MIXER_VALUE_COMPRESSOR, 0}};
    for (const auto& change : changes) {
        for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
            synth.getCompInstrument(t).clearUiRedraw();
        }
        h.render(50);
        CHECK(!synth.getCompInstrument(1).needsUiRedraw());
        h.setMixerValue(1, (int)change[0], change[1]);
        for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
            CHECK(synth.getCompInstrument(t).needsUiRedraw() == (t == 1));
        }
    }
}

TEST_CASE("mixer: a default mixer has the default colours") {
    SynthHarness h;
    static char buffer[4096];
    // A valid colour, but not the right one.
    memset(buffer, 6, sizeof(buffer));
    uint32_t size = 0;
    synthState.mixerState_.getFullDefaultState(buffer, &size, 0);
    synthState.mixerState_.restoreFullState(buffer);
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        CHECK(synthState.mixerState_.instrumentState_[t].color == defaultInstrumentColor[t]);
    }
}

TEST_CASE("mixer: a default mixer has the reverb of its preset") {
    SynthHarness h;
    static char buffer[4096];
    uint32_t size = 0;
    MixerState& mixer = synthState.mixerState_;
    mixer.getFullDefaultState(buffer, &size, 0);
    mixer.restoreFullState(buffer);
    float loaded[GLOBALFX_PARAMS_SIZE];
    memcpy(loaded, mixer.fxBus_.masterfxConfig_, sizeof(loaded));
    mixer.fxBus_.presetChanged(mixer.reverbPreset_);
    for (int p = 0; p < GLOBALFX_PARAMS_SIZE; p++) {
        CAPTURE(p);
        // Stored as whole percents.
        CHECK(fabsf(loaded[p] - mixer.fxBus_.masterfxConfig_[p]) < 0.0101f);
    }
}

// The values of the reverb are those of its preset, as whole percents.
static bool hasReverbOfPreset(int preset) {
    FxBus& fxBus = synthState.mixerState_.fxBus_;
    float values[GLOBALFX_PARAMS_SIZE];
    memcpy(values, fxBus.masterfxConfig_, sizeof(values));
    fxBus.presetChanged(preset);
    bool same = true;
    for (int p = 0; p < GLOBALFX_PARAMS_SIZE; p++) {
        same = same && fabsf(values[p] - fxBus.masterfxConfig_[p]) < 0.0101f;
    }
    memcpy(fxBus.masterfxConfig_, values, sizeof(values));
    fxBus.paramChanged();
    return same;
}

TEST_CASE("mixer: the synth starts with the reverb of its preset") {
    SynthHarness h;
    CHECK(synthState.mixerState_.reverbPreset_ == 7);
    CHECK(hasReverbOfPreset(7));
}

TEST_CASE("mixer: the wrong MedWrm of older files is repaired and the own values are kept") {
    SynthHarness h;
    static char buffer[4096];
    uint32_t size = 0;
    MixerState& mixer = synthState.mixerState_;
    // Found in the files of a synth.
    const uint8_t files[][GLOBALFX_PARAMS_SIZE] = {{52, 74, 35, 41, 84, 63, 28, 69, 36, 45, 34, 50, 69},
                                                   {54, 35, 41, 84, 63, 74, 28, 69, 36, 46, 50, 69, 34}};
    for (const auto& file : files) {
        for (int p = 0; p < GLOBALFX_PARAMS_SIZE; p++) {
            mixer.fxBus_.masterfxConfig_[p] = file[p] * 0.01f;
        }
        mixer.reverbPreset_ = 7;
        mixer.getFullState(buffer, &size);
        mixer.restoreFullState(buffer);
        CHECK(hasReverbOfPreset(7));
        // The same values with another preset: not touched.
        for (int p = 0; p < GLOBALFX_PARAMS_SIZE; p++) {
            mixer.fxBus_.masterfxConfig_[p] = file[p] * 0.01f;
        }
        mixer.reverbPreset_ = 8;
        mixer.getFullState(buffer, &size);
        mixer.restoreFullState(buffer);
        CHECK(fabsf(mixer.fxBus_.masterfxConfig_[GLOBALFX_DECAY] - file[GLOBALFX_DECAY] * 0.01f) < 0.001f);
    }
    // MedWrm with a decay set by the user.
    mixer.reverbPreset_ = 7;
    mixer.fxBus_.presetChanged(7);
    mixer.fxBus_.masterfxConfig_[GLOBALFX_DECAY] = 0.74f;
    mixer.getFullState(buffer, &size);
    mixer.restoreFullState(buffer);
    CHECK(fabsf(mixer.fxBus_.masterfxConfig_[GLOBALFX_DECAY] - 0.74f) < 0.001f);
    CHECK(fabsf(mixer.fxBus_.masterfxConfig_[GLOBALFX_SIZE] - 0.465f) < 0.0101f);
}

TEST_CASE("mixer: the percents do not move when a mixer is saved again") {
    SynthHarness h;
    static char buffer[4096];
    uint32_t size = 0;
    MixerState& mixer = synthState.mixerState_;
    mixer.reverbPreset_ = 8;
    for (int percent = 0; percent <= 100; percent++) {
        CAPTURE(percent);
        for (int p = 0; p < GLOBALFX_PARAMS_SIZE; p++) {
            mixer.fxBus_.masterfxConfig_[p] = percent * 0.01f;
        }
        mixer.reverbLevel_ = percent * 0.01f;
        mixer.instrumentState_[2].send = percent * 0.01f;
        for (int i = 0; i < 3; i++) {
            mixer.getFullState(buffer, &size);
            mixer.restoreFullState(buffer);
        }
        for (int p = 0; p < GLOBALFX_PARAMS_SIZE; p++) {
            CHECK(fabsf(mixer.fxBus_.masterfxConfig_[p] - percent * 0.01f) < 0.001f);
        }
        CHECK(fabsf(mixer.reverbLevel_ - percent * 0.01f) < 0.001f);
        CHECK(fabsf(mixer.instrumentState_[2].send - percent * 0.01f) < 0.001f);
    }
}

// Level of the attack of a note, in dB.
static float attackLevel(SynthHarness& h, int timbre, int note) {
    h.clearAudio();
    h.noteOn(note, 100, timbre + 1);
    h.render(10);
    const std::vector<float> attack = h.mono();
    h.render(100);
    h.noteOff(note, timbre + 1);
    h.render(3000);
    return rmsDb(attack.data(), attack.size());
}

TEST_CASE("FX1: the first note is as loud as the next ones") {
    SynthHarness h;
    const SynthEngineType engines[] = {SYNTH_ENGINE_DX7, SYNTH_ENGINE_DRUM909, SYNTH_ENGINE_TB303, SYNTH_ENGINE_FMINI, SYNTH_ENGINE_BYOS};
    // One instrument each: the voices are new.
    for (int t = 0; t < 5; t++) {
        CAPTURE((int)engines[t]);
        h.setEngine(t, engines[t], 1);
    }
    h.render(100);
    for (int t = 0; t < 5; t++) {
        CAPTURE((int)engines[t]);
        const int note = engines[t] == SYNTH_ENGINE_DRUM909 ? 36 : 57;
        const float first = attackLevel(h, t, note);
        const float second = attackLevel(h, t, note);
        CHECK(first > -60.0f);
        CHECK(std::fabs(first - second) < 1.0f);
    }
}

TEST_CASE("FX1: a voice does not keep the gain of another instrument") {
    SynthHarness h;
    const int kNotes = 12;
    h.setEngine(0, SYNTH_ENGINE_DX7, kNotes);
    h.setEngine(1, SYNTH_ENGINE_DX7, kNotes);
    float level[2][kNotes];
    // More notes than free voices: the first instrument takes some of the second one,
    // whose gain is 4, then 1.
    for (int pass = 0; pass < 2; pass++) {
        h.setCommonParam(1, SHARED_PARAM_EFFECT1_PARAM3, pass == 0 ? 4.0f : 1.0f);
        for (int channel = 2; channel > 0; channel--) {
            for (int i = 0; i < kNotes; i++) {
                h.clearAudio();
                h.noteOn(40 + i, 100, channel);
                h.render(20);
                const std::vector<float> attack = h.mono();
                level[pass][i] = rmsDb(attack.data(), attack.size());
            }
            for (int i = 0; i < kNotes; i++) {
                h.noteOff(40 + i, channel);
            }
            h.render(3000);
        }
    }
    for (int i = 0; i < kNotes; i++) {
        CAPTURE(i);
        CHECK(std::fabs(level[0][i] - level[1][i]) < 1.0f);
    }
}

static std::vector<uint8_t> storedPreset(int timbre) {
    static uint8_t blob[8192];
    const uint32_t size = synth.getTimbre(timbre)->getStorageBlob(blob, sizeof(blob));
    return std::vector<uint8_t>(blob, blob + size);
}

// Every value of the fields, many times: the values stay in their range and the
// notes are heard.
static void checkRandomSounds(SynthEngineType engine) {
    SynthHarness h;
    h.setEngine(0, engine, 4);
    h.render(50);
    Timbre* timbre = synth.getTimbre(0);

    const std::vector<uint8_t> before = storedPreset(0);
    REQUIRE(before.size() > 0);
    timbre->randomizePreset(0, 0, 0, 0);
    timbre->randomizeEffects(0);
    CHECK(storedPreset(0) == before);

    float lowest = 100.0f;
    float highest = 0.0f;
    for (int i = 0; i < 160; i++) {
        // All the fields at the same value, then a mix of them.
        const int level = 1 + i % 3;
        const bool mixed = i >= 90;
        const int fields[5] = {mixed ? i % 4 : level, mixed ? (i / 4) % 4 : level, mixed ? (i / 16) % 4 : level, mixed ? (i / 7) % 4 : level,
                               mixed ? (i / 3) % 4 : level};
        CAPTURE(i);
        CAPTURE(fields[0]);
        CAPTURE(fields[1]);
        CAPTURE(fields[2]);
        CAPTURE(fields[3]);
        CAPTURE(fields[4]);
        synth.beforeNewParamsLoad(0);
        timbre->randomizePreset(fields[0], fields[1], fields[2], fields[3]);
        timbre->randomizeEffects(fields[4]);
        synth.afterNewParamsLoad(0);

        if (engine == SYNTH_ENGINE_PREENWAVE) {
            const float* values = (const float*)timbre->getPatchMemory();
            for (int p = 0; p < PW_PARAM_COUNT; p++) {
                CAPTURE(p);
                CHECK(values[p] >= preenWaveParamInfo[p].min);
                CHECK(values[p] <= preenWaveParamInfo[p].max);
            }
        } else if (engine == SYNTH_ENGINE_TB303) {
            const float* values = (const float*)timbre->getPatchMemory();
            for (int p = 0; p < 17; p++) {
                CAPTURE(p);
                CHECK(values[p] >= 0.0f);
                CHECK(values[p] <= 1.0f);
            }
        } else if (engine == SYNTH_ENGINE_DRUM909) {
            const Drum909Params& params = *(const Drum909Params*)timbre->getPatchMemory();
            for (int context = 0; context <= DRUM909_CONTEXT_MODEL; context++) {
                for (int p = 0; p < DRUM909_MAX_PARAMS; p++) {
                    const x0x_param_t* desc = drum909ParamDesc(p, context);
                    if (desc != nullptr) {
                        CHECK(drum909ParamValue(params, p, context) <= desc->max);
                    }
                }
            }
        } else if (engine == SYNTH_ENGINE_DX7) {
            const uint8_t* program = timbre->getPatchMemory();
            for (int op = 0; op < 6; op++) {
                static const uint8_t last[21] = {99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 3, 3, 7, 3, 7, 99, 1, 31, 99, 14};
                for (int p = 0; p < 21; p++) {
                    CHECK(program[op * 21 + p] <= last[p]);
                }
            }
            static const uint8_t last[11] = {31, 7, 1, 99, 99, 99, 99, 1, 5, 7, 48};
            for (int p = 0; p < 11; p++) {
                CHECK(program[134 + p] <= last[p]);
            }
        }

        h.clearAudio();
        const int note = testNote(engine);
        h.noteOn(note, 100);
        h.render(800);
        CHECK(h.allFinite());
        CHECK(h.peak() > 0.005f);
        lowest = std::min(lowest, h.peak());
        highest = std::max(highest, h.peak());
        h.noteOff(note);
        h.render(50);
    }
    MESSAGE("peak from " << lowest << " to " << highest);
}

TEST_CASE("random sounds: PreenWave") {
    checkRandomSounds(SYNTH_ENGINE_PREENWAVE);
}

TEST_CASE("random sounds: DX7") {
    checkRandomSounds(SYNTH_ENGINE_DX7);
}

TEST_CASE("random sounds: 909") {
    checkRandomSounds(SYNTH_ENGINE_DRUM909);
}

TEST_CASE("random sounds: 303") {
    checkRandomSounds(SYNTH_ENGINE_TB303);
}

TEST_CASE("random sounds: PFM3") {
    checkRandomSounds(SYNTH_ENGINE_PFM3);
}

TEST_CASE("random sounds: PFM3, soft is softer than medium and high") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3, 4);
    Pfm3Preset* preset = ((Preenfm3Engine*)SynthEngineFactory::get(SYNTH_ENGINE_PFM3, 0))->getPfm3Preset();
    MatrixRowParams* rows = &preset->matrixRowState1;
    static const float pitchMax[] = {0.3f, 0.8f, 2.5f};
    static const float otherMax[] = {1.0f, 2.0f, 4.0f};
    for (int i = 0; i < 300; i++) {
        const int level = i % 3;
        CAPTURE(i);
        // Left by the preset before.
        for (int r = 0; r < 9; r++) {
            rows[r].dest2 = ALL_OSC_FREQ;
        }
        synth.getTimbre(0)->randomizePreset(level + 1, 1, level + 1, level + 1);
        for (int r = 0; r < 9; r++) {
            CAPTURE(r);
            const int destination = (int)rows[r].dest1;
            const bool pitch = (destination >= OSC1_FREQ && destination <= ALL_OSC_FREQ) || destination == ALL_OSC_FREQ_HARM;
            CHECK(rows[r].dest2 == 0.0f);
            CHECK(std::fabs(rows[r].mul) <= (pitch ? pitchMax[level] : otherMax[level]));
        }
        // The modulation wheel keeps its connection.
        CHECK(rows[9].source == MATRIX_SOURCE_MODWHEEL);
        CHECK(rows[9].dest1 == INDEX_ALL_MODULATION);
    }
}

TEST_CASE("random sounds: soft effects turn the filter off") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3, 4);
    TimbreSharedParams& shared = synth.getTimbre(0)->sharedParams();
    shared.effect1.type = FILTER_LP;
    shared.effect1.param3 = 0.5f;
    synth.getTimbre(0)->randomizeEffects(1);
    CHECK(shared.effect1.type == FILTER_OFF);
    CHECK(shared.effect1.param3 == 1.0f);
}

TEST_CASE("PFM3: a converted DX7 sound keeps its name") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3, 4);
    Timbre* timbre = synth.getTimbre(0);
    timbre->setPresetName("# Unknown #");
    uint8_t packed[128] = {};
    packed[110] = 4; // algorithm 5
    memcpy(packed + 118, "E.PIANO 1 ", 10);
    timbre->loadDx7Patch(packed);
    CHECK(std::string(timbre->getPresetName()) == "E.PIANO 1");
}

// A DX7 sound in one algorithm, with all its operators silent.
static std::vector<uint8_t> makeDx7Sound(int algorithm) {
    std::vector<uint8_t> packed(128, 0);
    for (int op = 0; op < 6; op++) {
        uint8_t* p = &packed[op * 17];
        for (int k = 0; k < 4; k++) {
            p[k] = 99;
            p[4 + k] = k < 3 ? 99 : 0;
        }
        p[12] = 7 << 3; // no detune
        p[15] = 1 << 1; // ratio 1
    }
    for (int k = 0; k < 4; k++) {
        packed[102 + k] = 99; // flat pitch envelope
        packed[106 + k] = 50;
    }
    packed[110] = algorithm - 1;
    packed[117] = 24;
    return packed;
}

static uint8_t* dx7Operator(std::vector<uint8_t>& packed, int op) {
    return &packed[(6 - op) * 17];
}

static Pfm3TimbreParams& convertDx7Sound(const std::vector<uint8_t>& packed) {
    synth.getTimbre(0)->loadDx7Patch(packed.data());
    synth.afterNewParamsLoad(0);
    return SynthEngineFactory::getPfm3(0)->pfm3Params();
}

TEST_CASE("DX7 to PFM3: output levels are in dB") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3, 4);
    std::vector<uint8_t> packed = makeDx7Sound(5);
    dx7Operator(packed, 1)[14] = 99;
    dx7Operator(packed, 2)[14] = 99;
    dx7Operator(packed, 3)[14] = 91; // one octave of level = 8 steps
    dx7Operator(packed, 4)[14] = 83;
    const Pfm3TimbreParams& p = convertDx7Sound(packed);
    CHECK((int)p.engine1.algo == ALG12);
    CHECK(p.engineMix1.mixOsc1 == doctest::Approx(1.0f));
    CHECK(p.engineMix1.mixOsc2 == doctest::Approx(0.5f)); // the second carrier
    CHECK(p.engineIm1.modulationIndex1 == doctest::Approx(12.566f));
    CHECK(p.engineIm1.modulationIndex2 == doctest::Approx(12.566f / 4.0f));
    CHECK(p.engineIm1.modulationIndexVelo1 == 0.0f);
    CHECK(p.engineIm2.modulationIndex3 < 0.01f);
}

TEST_CASE("DX7 to PFM3: the velocity changes the modulation") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3, 4);
    // Octaves of level lost on the DX7 at velocity 75, sensitivity 4 to 7.
    const float lost[4] = {0.625f, 0.8125f, 0.9375f, 1.125f};
    float last = -1.0f;
    for (int sensitivity = 0; sensitivity < 8; sensitivity++) {
        CAPTURE(sensitivity);
        std::vector<uint8_t> packed = makeDx7Sound(5);
        dx7Operator(packed, 1)[14] = 99;
        dx7Operator(packed, 2)[14] = 80;
        dx7Operator(packed, 2)[13] = sensitivity << 2;
        const Pfm3TimbreParams& p = convertDx7Sound(packed);
        const float index = p.engineIm1.modulationIndex1;
        const float velocity = p.engineIm1.modulationIndexVelo1;
        CHECK(index >= 0.0f);
        const float full = 12.566f * powf(2.0f, -19 / 8.0f);
        if (sensitivity < 4) {
            // About the same sound at velocity 100
            CHECK(index + velocity * 100.0f / 128.0f == doctest::Approx(full).epsilon(0.05));
            CHECK(velocity > last);
            last = velocity;
        } else {
            CHECK(index + velocity * 75.0f / 128.0f == doctest::Approx(full * powf(2.0f, -lost[sensitivity - 4])).epsilon(0.01));
        }
    }
}

TEST_CASE("DX7 to PFM3: ratios, fixed frequencies and transpose") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3, 4);
    std::vector<uint8_t> packed = makeDx7Sound(32);
    dx7Operator(packed, 1)[15] = 0 << 1;
    dx7Operator(packed, 2)[15] = 14 << 1;
    dx7Operator(packed, 3)[15] = 3 << 1;
    dx7Operator(packed, 3)[16] = 46;
    dx7Operator(packed, 4)[15] = (2 << 1) | 1;
    dx7Operator(packed, 5)[15] = (3 << 1) | 1;
    dx7Operator(packed, 5)[16] = 50;
    {
        const Pfm3TimbreParams& p = convertDx7Sound(packed);
        CHECK(p.osc1.frequencyMul == doctest::Approx(0.5f));
        CHECK(p.osc2.frequencyMul == doctest::Approx(14.0f));
        CHECK(p.osc3.frequencyMul == doctest::Approx(4.38f));
        CHECK((int)p.osc3.frequencyType == OSC_FT_KEYBOARD);
        CHECK((int)p.osc4.frequencyType == OSC_FT_FIXE);
        CHECK(p.osc4.frequencyMul == doctest::Approx(0.1f)); // 100 Hz
        CHECK(p.osc5.frequencyMul == doctest::Approx(3.1623f).epsilon(0.001));
    }
    packed[117] = 24 + 7;
    {
        const Pfm3TimbreParams& p = convertDx7Sound(packed);
        CHECK(p.osc1.frequencyMul == doctest::Approx(0.5f * powf(2.0f, 7 / 12.0f)));
        CHECK(p.osc4.frequencyMul == doctest::Approx(0.1f));
    }
    packed[117] = 0;
    CHECK(convertDx7Sound(packed).osc2.frequencyMul == doctest::Approx(3.5f));
}

TEST_CASE("DX7 to PFM3: a decay lasts as long as on the DX7") {
    // Level reached after a while by the same sound on both engines.
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_DX7, 4);
    h.setEngine(1, SYNTH_ENGINE_PFM3, 4);
    const int rates[] = {30, 45, 60};
    const double times[] = {1200, 400, 80};
    for (int k = 0; k < 3; k++) {
        CAPTURE(rates[k]);
        std::vector<uint8_t> packed = makeDx7Sound(5);
        dx7Operator(packed, 1)[14] = 99;
        dx7Operator(packed, 1)[1] = rates[k];
        dx7Operator(packed, 1)[5] = 0;
        dx7Operator(packed, 1)[6] = 0;
        float drop[2];
        for (int t = 0; t < 2; t++) {
            synth.getTimbre(t)->loadDx7Patch(packed.data());
            synth.afterNewParamsLoad(t);
            h.noteOn(72, 100, t + 1);
            h.render(10);
            h.clearAudio();
            h.render(20);
            const float start = rmsDb(h.mono().data(), h.mono().size());
            h.render(times[k]);
            h.clearAudio();
            h.render(20);
            drop[t] = start - rmsDb(h.mono().data(), h.mono().size());
            h.noteOff(72, t + 1);
            h.render(500);
        }
        CAPTURE(drop[0]);
        CAPTURE(drop[1]);
        CHECK(drop[0] > 3.0f);
        CHECK(std::fabs(drop[0] - drop[1]) < 4.0f);
    }
}

TEST_CASE("DX7 to PFM3: feedback") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3, 4);
    std::vector<uint8_t> packed = makeDx7Sound(5);
    dx7Operator(packed, 5)[14] = 99;
    dx7Operator(packed, 6)[14] = 91;
    CHECK(convertDx7Sound(packed).engineIm3.modulationIndex6 == 0.0f);
    packed[111] = 4;
    CHECK(convertDx7Sound(packed).engineIm3.modulationIndex6 == doctest::Approx(0.125f));
    packed[111] = 7;
    CHECK(convertDx7Sound(packed).engineIm3.modulationIndex6 == doctest::Approx(1.0f));
    CHECK((int)convertDx7Sound(packed).osc6.shape == OSC_SHAPE_SIN);

    // PFM3 has the feedback of this one on another operator.
    packed[110] = 0;
    CHECK(convertDx7Sound(packed).engineIm3.modulationIndex6 == 0.0f);
    CHECK((int)convertDx7Sound(packed).osc6.shape == OSC_SHAPE_SAW);
    packed[111] = 2;
    CHECK((int)convertDx7Sound(packed).osc6.shape == OSC_SHAPE_SIN);
}

// Pitch of a pure sine, from the time between its rising edges.
static double sinePitch(const std::vector<float>& audio) {
    double first = -1, last = -1;
    int periods = -1;
    for (size_t i = 1; i < audio.size(); i++) {
        if (audio[i - 1] < 0 && audio[i] >= 0) {
            last = i - audio[i] / (audio[i] - audio[i - 1]);
            if (periods < 0) {
                first = last;
            }
            periods++;
        }
    }
    return periods > 0 ? periods * kSampleRate / (last - first) : 0;
}

TEST_CASE("DX7 to PFM3: the vibrato has the depth of the DX7") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_DX7, 4);
    h.setEngine(1, SYNTH_ENGINE_PFM3, 4);
    std::vector<uint8_t> packed = makeDx7Sound(5);
    dx7Operator(packed, 1)[14] = 99;
    packed[112] = 3;                       // about 0.4 Hz
    packed[114] = 99;                      // depth
    packed[116] = 1 | (3 << 1) | (5 << 4); // key sync, square, sensitivity 5
    double range[2];
    for (int t = 0; t < 2; t++) {
        synth.getTimbre(t)->loadDx7Patch(packed.data());
        synth.afterNewParamsLoad(t);
        h.noteOn(69, 100, t + 1);
        double low = 1e9, high = 0;
        for (int k = 0; k < 15; k++) {
            h.render(150);
            h.clearAudio();
            h.render(50);
            const double pitch = sinePitch(h.mono());
            low = std::min(low, pitch);
            high = std::max(high, pitch);
        }
        h.noteOff(69, t + 1);
        h.render(300);
        range[t] = cents(high, low);
    }
    CAPTURE(range[0]);
    CAPTURE(range[1]);
    CHECK(range[0] > 100.0);
    CHECK(std::fabs(range[0] - range[1]) < range[0] * 0.15);

    // Depth without sensitivity: no vibrato.
    packed[116] = 1 | (3 << 1);
    synth.getTimbre(1)->loadDx7Patch(packed.data());
    CHECK(SynthEngineFactory::getPfm3(1)->pfm3Params().matrixRowState1.mul == 0.0f);
}

TEST_CASE("PFM3: the LFO moves from the first note of a voice") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3, 4);
    std::vector<uint8_t> packed = makeDx7Sound(5);
    dx7Operator(packed, 1)[14] = 99;
    Pfm3TimbreParams& p = convertDx7Sound(packed);
    p.lfoOsc1.shape = LFO_SIN;
    p.lfoOsc1.freq = 2.0f;
    p.matrixRowState1.mul = 1.0f;
    synth.afterNewParamsLoad(0);
    h.noteOn(69);
    double low = 1e9, high = 0;
    for (int k = 0; k < 10; k++) {
        h.clearAudio();
        h.render(50);
        const double pitch = sinePitch(h.mono());
        low = std::min(low, pitch);
        high = std::max(high, pitch);
    }
    CHECK(cents(high, low) > 200.0);
}

TEST_CASE("DX7 to PFM3: every algorithm sounds and stops") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3, 4);
    for (int algorithm = 1; algorithm <= 32; algorithm++) {
        CAPTURE(algorithm);
        std::vector<uint8_t> packed = makeDx7Sound(algorithm);
        for (int op = 1; op <= 6; op++) {
            dx7Operator(packed, op)[14] = 85;
        }
        packed[111] = 7;
        convertDx7Sound(packed);
        h.clearAudio();
        h.noteOn(60);
        h.render(200);
        CHECK(h.allFinite());
        CHECK(h.peak() > 0.02f);
        CHECK(h.peak() < 1.0f);
        h.noteOff(60);
        h.render(300);
        CHECK(h.playingVoices() == 0);
    }
}

// ---------------------------------------------------------------------------
// Two instruments at most for the 909 and the 303, which have two kits and two synths.
// ---------------------------------------------------------------------------

static int instrumentsWith(SynthEngineType engine) {
    int count = 0;
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        count += synth.getTimbre(t)->getEngine() == engine ? 1 : 0;
    }
    return count;
}

static void loadMixerWith(SynthEngineType engine, std::initializer_list<int> instruments) {
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        const bool selected = std::find(instruments.begin(), instruments.end(), t) != instruments.end();
        MixerInstrumentState& instrument = synthState.mixerState_.instrumentState_[t];
        instrument.engine = (uint8_t)(selected ? engine : SYNTH_ENGINE_PFM3);
        instrument.numberOfVoices = selected ? 1 : 3;
    }
    synthState.enforceEngineInstances();
    synthState.propagateAfterNewMixerLoad();
}

static double levelOfHit(SynthHarness& h, int timbre) {
    h.render(1500);
    h.clearAudio();
    h.noteOn(36, 110, timbre + 1);
    h.render(200);
    h.noteOff(36, timbre + 1);
    CHECK(h.allFinite());
    return h.peak();
}

static void checkTwoInstruments(SynthEngineType engine) {
    SynthHarness h;
    CAPTURE((int)engine);
    CHECK(SynthEngineFactory::maxInstances(engine) == 2);

    loadMixerWith(engine, {2, 3});
    CHECK(levelOfHit(h, 2) > 0.02);
    CHECK(levelOfHit(h, 3) > 0.02);
    CHECK_FALSE(synthState.canSelectEngine(engine, 0));

    // The instrument 1 needs a place before the instrument 3 has left the engine.
    h.noteOn(36, 110, 3);
    h.noteOn(36, 110, 4);
    h.render(10);
    loadMixerWith(engine, {0, 1});
    CHECK(levelOfHit(h, 0) > 0.02);
    CHECK(levelOfHit(h, 1) > 0.02);

    // One stays, the other one moves.
    loadMixerWith(engine, {1, 5});
    CHECK(levelOfHit(h, 1) > 0.02);
    CHECK(levelOfHit(h, 5) > 0.02);

    // Too many: the first two keep the engine.
    loadMixerWith(engine, {0, 2, 3, 5});
    CHECK(instrumentsWith(engine) == 2);
    CHECK(synth.getTimbre(0)->getEngine() == engine);
    CHECK(synth.getTimbre(2)->getEngine() == engine);
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        CAPTURE(t);
        CHECK(levelOfHit(h, t) > 0.005);
    }

    // The limit is not checked here: no sound without a place, and no crash.
    h.setEngine(4, engine);
    SynthEngineFactory::get(engine, 4)->engineParamChanged(0, 0, 0, 1.0f);
    CHECK(levelOfHit(h, 4) == 0.0);
    CHECK(levelOfHit(h, 0) > 0.02);
}

TEST_CASE("two instruments at most: 909") {
    checkTwoInstruments(SYNTH_ENGINE_DRUM909);
}

TEST_CASE("two instruments at most: 303") {
    checkTwoInstruments(SYNTH_ENGINE_TB303);
}

static std::vector<float> firstHit(SynthHarness& h, SynthEngineType engine) {
    h.setEngine(0, engine);
    h.clearAudio();
    h.noteOn(36);
    h.render(100);
    h.noteOff(36);
    return h.mono();
}

static void checkCleanPlace(SynthEngineType engine) {
    SynthHarness h;
    // The volumes start with a ramp.
    h.setEngine(0, SYNTH_ENGINE_PFM3);
    h.noteOn(60);
    h.render(300);
    h.noteOff(60);
    h.render(1000);
    const std::vector<float> fresh = firstHit(h, engine);
    h.setEngine(0, SYNTH_ENGINE_PFM3);

    // Both places go to other instruments, with other settings and a note that still plays.
    for (int t : {4, 5}) {
        h.setEngine(t, engine);
        for (int p = 0; p < 6; p++) {
            SynthEngineFactory::get(engine, t)->engineParamChanged(p, 0, 0, 1.0f);
        }
        h.noteOn(36, 127, t + 1);
    }
    h.render(30);
    h.setEngine(4, SYNTH_ENGINE_PFM3);
    h.setEngine(5, SYNTH_ENGINE_PFM3);
    h.render(200);

    const std::vector<float> audio = firstHit(h, engine);
    REQUIRE(audio.size() == fresh.size());
    float difference = 0.0f;
    for (size_t i = 0; i < audio.size(); i++) {
        difference = std::max(difference, std::fabs(audio[i] - fresh[i]));
    }
    // The end of the volume ramp is still there, below 0.02 dB.
    CHECK(difference < 0.005f);
}

TEST_CASE("two instruments at most: a 909 does not depend on the previous user of its kit") {
    checkCleanPlace(SYNTH_ENGINE_DRUM909);
}

TEST_CASE("two instruments at most: a 303 does not depend on the previous user of its synth") {
    checkCleanPlace(SYNTH_ENGINE_TB303);
}

TEST_CASE("two instruments at most: engines changed at random while notes play") {
    SynthHarness h;
    std::mt19937 random(11);
    const SynthEngineType engines[] = {SYNTH_ENGINE_DRUM909, SYNTH_ENGINE_TB303, SYNTH_ENGINE_PFM3};
    for (int i = 0; i < 400; i++) {
        CAPTURE(i);
        const int t = random() % NUMBER_OF_TIMBRES;
        const SynthEngineType engine = engines[random() % 3];
        if (synthState.canSelectEngine(engine, t)) {
            changeEngine(t, engine);
        }
        for (int n = 0; n < 4; n++) {
            h.noteOn(35 + random() % 16, 100, 1 + random() % NUMBER_OF_TIMBRES);
        }
        h.render(random() % 20);
        REQUIRE(h.allFinite());
        REQUIRE(instrumentsWith(SYNTH_ENGINE_DRUM909) <= 2);
        REQUIRE(instrumentsWith(SYNTH_ENGINE_TB303) <= 2);
        h.clearAudio();
    }
    loadMixerWith(SYNTH_ENGINE_DRUM909, {3, 4});
    CHECK(levelOfHit(h, 3) > 0.02);
    CHECK(levelOfHit(h, 4) > 0.02);
}
