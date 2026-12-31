// PreenWave: parameters by MIDI, envelopes, LFO, matrix, voice limits, presets.
#include "doctest.h"

#include <cmath>
#include <cstring>
#include <random>

#include "AudioAnalysis.h"
#include "Menu.h"
#include "MidiData.h"
#include "RingBuffer.h"
#include "SynthEngineFactory.h"
#include "SynthHarness.h"
#include "engine/preenwave/PreenWaveEngine.h"
#include "engine/preenwave/PreenWaveTables.h"

extern RingBuffer<uint8_t, 64> usartBufferOut;

static PreenWaveEngine* wave(int timbre = 0) {
    return (PreenWaveEngine*)SynthEngineFactory::get(SYNTH_ENGINE_PREENWAVE, timbre);
}

static float param(int id, int timbre = 0) {
    return ((const PreenWaveParams*)wave(timbre)->getPatchMemory())->value[id];
}

// As the encoders do.
static void turn(SynthHarness& h, int id, float value, int timbre = 0) {
    synthState.propagateNewEngineParamValue(timbre, id, 0, param(id, timbre), value);
    h.render(5);
}

static void connect(SynthHarness& h, int slot, int source, int target, float amount, float smooth = 0.0f) {
    turn(h, connectionParam(slot, PW_SOURCE), (float)source);
    turn(h, connectionParam(slot, PW_TARGET), (float)target);
    turn(h, connectionParam(slot, PW_AMOUNT), amount);
    turn(h, connectionParam(slot, PW_SMOOTH), smooth);
}

static void disconnectAll(SynthHarness& h) {
    for (int i = 0; i < PW_CONNECTIONS; i++) {
        connect(h, i, PW_SRC_NONE, PW_DST_NONE, 0.0f);
    }
}

static void nrpn(SynthHarness& h, int number, int value) {
    h.cc(99, number >> 7);
    h.cc(98, number & 0x7f);
    h.cc(6, value >> 7);
    h.cc(38, value & 0x7f);
    h.render(2);
}

// What the main loop sends to the MIDI output. The harness empties it at each
// block: do not render between the change and this.
static std::vector<int> sentBytes() {
    midiDecoder.processAsyncActions();
    std::vector<int> bytes;
    while (usartBufferOut.getCount() > 0) {
        bytes.push_back(usartBufferOut.remove());
    }
    return bytes;
}

// The table of doc/preenwave_engine.md.
static const struct {
    int cc;
    int param;
} controls[] = {
    {5, PW_GLIDE},
    {43, PW_MODE},
    {16, PW_MACRO},
    {17, PW_MACRO + 1},
    {18, PW_MACRO + 2},
    {19, PW_MACRO + 3},
    {20, PW_MACRO + 4},
    {21, PW_MACRO + 5},
    {22, PW_POSITION},
    {23, PW_LEVEL},
    {24, PW_WARP_AMOUNT},
    {25, PW_PAN},
    {26, PW_DETUNE},
    {27, PW_WIDTH},
    {50, PW_OSC_PARAM_COUNT + PW_POSITION},
    {51, PW_OSC_PARAM_COUNT + PW_LEVEL},
    {52, PW_OSC_PARAM_COUNT + PW_WARP_AMOUNT},
    {53, PW_OSC_PARAM_COUNT + PW_PAN},
    {54, PW_OSC_PARAM_COUNT + PW_DETUNE},
    {55, PW_OSC_PARAM_COUNT + PW_WIDTH},
    {56, PW_CUTOFF},
    {57, PW_RESO},
    {58, PW_DRIVE},
    {59, PW_KEY_TRACK},
    {60, PW_FILTER_MIX},
    {61, PW_SUB},
    {62, PW_NOISE},
    {63, PW_VOLUME},
    {75, PW_ENVS + PW_ATTACK},
    {76, PW_ENVS + PW_DECAY},
    {77, PW_ENVS + PW_SUSTAIN},
    {78, PW_ENVS + PW_RELEASE},
    {80, PW_ENVS + PW_ENV_PARAM_COUNT + PW_ATTACK},
    {81, PW_ENVS + PW_ENV_PARAM_COUNT + PW_DECAY},
    {82, PW_ENVS + PW_ENV_PARAM_COUNT + PW_SUSTAIN},
    {83, PW_ENVS + PW_ENV_PARAM_COUNT + PW_RELEASE},
    {84, PW_ENVS + 2 * PW_ENV_PARAM_COUNT + PW_ATTACK},
    {85, PW_ENVS + 2 * PW_ENV_PARAM_COUNT + PW_DECAY},
    {86, PW_ENVS + 2 * PW_ENV_PARAM_COUNT + PW_SUSTAIN},
    {87, PW_ENVS + 2 * PW_ENV_PARAM_COUNT + PW_RELEASE},
    {89, PW_LFOS + PW_LFO_RATE},
    {90, PW_LFOS + PW_LFO_PARAM_COUNT + PW_LFO_RATE},
    {91, PW_LFOS + 2 * PW_LFO_PARAM_COUNT + PW_LFO_RATE},
};

TEST_CASE("PreenWave: each CC moves its parameter over the whole range") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    for (const auto& control : controls) {
        CAPTURE(control.cc);
        const PreenWaveParamInfo& info = preenWaveParamInfo[control.param];
        PreenWaveParams before = *(const PreenWaveParams*)wave()->getPatchMemory();
        h.cc(control.cc, 127);
        h.render(2);
        CHECK(param(control.param) == info.max);
        h.cc(control.cc, 0);
        h.render(2);
        CHECK(param(control.param) == info.min);
        // 64 is just above the middle, and the exact centre of a pan.
        h.cc(control.cc, 64);
        h.render(2);
        CHECK(std::fabs(param(control.param) - (info.min + info.max) * 0.5f) <= info.step * 1.01f);
        if (info.min < 0.0f) {
            CHECK(std::fabs(param(control.param)) < 1e-6f);
        }
        // And nothing else.
        before.value[control.param] = param(control.param);
        CHECK(memcmp(&before, wave()->getPatchMemory(), sizeof(before)) == 0);
    }
}

TEST_CASE("PreenWave: the other CCs do not change the sound") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    const PreenWaveParams before = *(const PreenWaveParams*)wave()->getPatchMemory();
    for (int cc = 0; cc < 128; cc++) {
        bool used = cc == 6 || cc == 38 || cc >= 96;
        for (const auto& control : controls) {
            used = used || control.cc == cc;
        }
        for (int i = 0; i < 4; i++) {
            used = used || synthState.mixerState_.userCC_[i] == cc;
        }
        if (!used) {
            h.cc(cc, 99);
            h.render(2);
        }
    }
    CHECK(memcmp(&before, wave()->getPatchMemory(), sizeof(before)) == 0);
}

TEST_CASE("PreenWave: the user CCs of the mixer are the first macros") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    for (int i = 0; i < 4; i++) {
        h.cc(synthState.mixerState_.userCC_[i], 127);
        h.render(2);
        CHECK(param(PW_MACRO + i) == 1.0f);
    }
    CHECK(param(PW_MACRO + 4) == 0.0f);
}

TEST_CASE("PreenWave: each NRPN sets its parameter") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    for (int id = 0; id < PW_PARAM_COUNT; id++) {
        CAPTURE(id);
        const PreenWaveParamInfo& info = preenWaveParamInfo[id];
        const int last = info.step >= 1.0f ? (int)(info.max - info.min) : 16383;
        nrpn(h, id, last);
        CHECK(param(id) == doctest::Approx(info.max));
        nrpn(h, id, 0);
        CHECK(param(id) == info.min);
        if (info.step >= 1.0f) {
            nrpn(h, id, 1);
            CHECK(param(id) == info.min + 1.0f);
            nrpn(h, id, 16383);
            CHECK(param(id) == info.max);
        } else {
            nrpn(h, id, 8192);
            CHECK(std::fabs(param(id) - (info.min + info.max) * 0.5f) < 0.001f);
        }
    }
    // Not a parameter
    const PreenWaveParams before = *(const PreenWaveParams*)wave()->getPatchMemory();
    nrpn(h, PW_PARAM_COUNT, 1000);
    nrpn(h, 120 * 128 + 5, 1000);
    CHECK(memcmp(&before, wave()->getPatchMemory(), sizeof(before)) == 0);
}

TEST_CASE("PreenWave: a received CC or NRPN is not sent back") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    h.render(20);
    for (int sends = 1; sends <= 2; sends++) {
        synthState.fullState_.midiConfigValue[MIDICONFIG_SENDS] = (uint8_t)sends;
        for (int byte : {0xB0, 56, sends, 0xB0, 99, 0, 0xB0, 98, (int)PW_RESO, 0xB0, 6, sends, 0xB0, 38, 0}) {
            midiDecoder.newByte((unsigned char)byte);
        }
        CHECK(sentBytes().empty());
    }
    CHECK(param(PW_CUTOFF) == doctest::Approx(0.015f));
    CHECK(param(PW_RESO) == doctest::Approx(256 / 16383.0f));
}

TEST_CASE("PreenWave: the encoders send the CC or the NRPN that gives the same value") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    PreenWaveEngine* e = wave();
    MidiParamMessage message;
    uint8_t& sends = synthState.fullState_.midiConfigValue[MIDICONFIG_SENDS];

    for (int mode = 0; mode <= 2; mode++) {
        sends = (uint8_t)mode;
        for (int id = 0; id < PW_PARAM_COUNT; id++) {
            CAPTURE(mode);
            CAPTURE(id);
            int cc = -1;
            for (const auto& control : controls) {
                cc = control.param == id ? control.cc : cc;
            }
            const PreenWaveParamInfo& info = preenWaveParamInfo[id];
            const float value = info.min + std::round(0.37f * (info.max - info.min) / info.step) * info.step;
            const bool expected = mode == 2 || (mode == 1 && cc != -1);
            REQUIRE(e->midiParamFeedback(id, 0, value, message) == expected);
            if (!expected) {
                continue;
            }
            CHECK(message.isNrpn == (mode == 2));
            if (mode == 1) {
                CHECK(message.cc == cc);
                h.cc(message.cc, message.ccValue);
                h.render(2);
                CHECK(std::fabs(param(id) - value) <= (info.max - info.min) / 127.0f);
            } else {
                CHECK(message.nrpn == id);
                nrpn(h, message.nrpn, message.nrpnValue);
                CHECK(std::fabs(param(id) - value) < 0.0002f);
            }
        }
        // Arp and effects have the same numbers in another context.
        CHECK(!e->midiParamFeedback(0, 1, 1.0f, message));
    }

    // To the MIDI output
    sends = 1;
    h.render(20);
    synthState.propagateNewEngineParamValue(0, PW_CUTOFF, 0, 0.0f, 1.0f);
    CHECK(sentBytes() == std::vector<int>({0xB0, 56, 127}));
    sends = 2;
    synthState.propagateNewEngineParamValue(0, connectionParam(15, PW_SMOOTH), 0, 0.0f, 1.0f);
    CHECK(sentBytes() == std::vector<int>({0xB0, 99, 1, 0xB0, 98, 29, 0xB0, 6, 127, 0xB0, 38, 127}));
}

TEST_CASE("PreenWave: a cutoff sweep by MIDI is heard") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    disconnectAll(h);
    // Only through the filter, and no resonance.
    h.cc(60, 127);
    h.cc(57, 0);
    auto brightness = [&]() {
        h.render(300);
        h.clearAudio();
        h.render(200);
        const std::vector<float> x = h.mono();
        double change = 0, level = 1e-12;
        for (size_t i = 1; i < x.size(); i++) {
            change += (x[i] - x[i - 1]) * (x[i] - x[i - 1]);
            level += x[i] * x[i];
        }
        return change / level;
    };
    h.noteOn(45);
    h.cc(56, 40);
    const double dark = brightness();
    h.cc(56, 127);
    CHECK(brightness() > dark * 4);
}

TEST_CASE("PreenWave: the envelope times are right for every curve") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    turn(h, envParam(0, PW_ATTACK), 0.3f);  // 216 ms
    turn(h, envParam(0, PW_DECAY), 0.4f);   // 512 ms
    turn(h, envParam(0, PW_SUSTAIN), 0.5f);
    turn(h, envParam(0, PW_RELEASE), 0.5f); // 1000 ms
    for (float curve : {-1.0f, -0.5f, 0.0f, 0.5f, 1.0f}) {
        CAPTURE(curve);
        turn(h, envParam(0, PW_ENV_CURVE), curve);
        h.noteOn(60);
        h.render(1);
        int attack = 0, decay = 0;
        for (int ms = 1; ms < 1500 && decay == 0; ms++) {
            h.render(1);
            const int stage = wave()->lastVoice()->envStage[0];
            if (attack == 0 && stage > PW_ENV_ATTACK) {
                attack = ms;
            }
            if (stage == PW_ENV_SUSTAIN) {
                decay = ms - attack;
            }
        }
        h.noteOff(60);
        int release = 0;
        while (h.playingVoices() > 0 && release < 3000) {
            h.render(1);
            release++;
        }
        CHECK(std::abs(attack - 216) < 10);
        CHECK(std::abs(decay - 512) < 25);
        CHECK(std::abs(release - 1000) < 25);
    }
}

// Cycles of the first LFO, the one common to all the notes.
static float lfoCycles(SynthHarness& h, int ms) {
    float phase = wave()->lfoPhase(0);
    float cycles = 0.0f;
    for (int i = 0; i < ms; i++) {
        h.render(1);
        const float now = wave()->lfoPhase(0);
        cycles += now < phase ? now - phase + 1.0f : now - phase;
        phase = now;
    }
    return cycles;
}

TEST_CASE("PreenWave: the LFO follows the tempo") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    turn(h, lfoParam(0, PW_LFO_MODE), PW_LFO_FREE);
    // 120 BPM without a clock: from 4 bars to 1/32 in 8 seconds.
    for (int rate = 0; rate < 8; rate++) {
        CAPTURE(rate);
        turn(h, lfoParam(0, PW_LFO_RATE), (float)rate);
        const float expected = (float)(1 << rate);
        CHECK(std::fabs(lfoCycles(h, 8000) - expected) < 0.02f * expected);
    }
    // 90 BPM, one step every 1/16.
    turn(h, lfoParam(0, PW_LFO_RATE), 4.0f);
    PreenWaveEngine* e = wave();
    e->midiClockStart();
    double sent = 0;
    for (int step = 0; step < 40; step++) {
        const double next = sent + 60000.0 / 90 / 4;
        h.render((int)next - (int)sent);
        sent = next;
        e->midiClockSongPositionStep(step);
    }
    CHECK(std::fabs(lfoCycles(h, 4000) - 6.0f) < 0.1f);
    // The tempo stays after a stop.
    e->midiClockStop();
    CHECK(std::fabs(lfoCycles(h, 4000) - 6.0f) < 0.1f);
}

TEST_CASE("PreenWave: each source of the matrix moves its target") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    disconnectAll(h);
    for (int i = 0; i < 3; i++) {
        turn(h, lfoParam(i, PW_LFO_RATE), 5.0f);
    }
    for (int source = PW_SRC_ENV1; source < PW_SRC_COUNT; source++) {
        CAPTURE(source);
        connect(h, 3, source, PW_DST_CUTOFF, 0.5f);
        if (source >= PW_SRC_MACRO1 && source < PW_SRC_VELOCITY) {
            h.cc(16 + source - PW_SRC_MACRO1, 127);
        }
        switch (source) {
        case PW_SRC_WHEEL:
            h.cc(1, 127);
            break;
        case PW_SRC_PRESSURE:
            h.midi({0xD0, 127});
            break;
        case PW_SRC_BEND:
            h.midi({0xE0, 127, 127});
            break;
        case PW_SRC_SLIDE:
            h.cc(74, 127);
            break;
        }
        h.noteOn(90, 127);
        float highest = -9.0f;
        for (int ms = 0; ms < 1000; ms++) {
            h.render(1);
            highest = std::max(highest, wave()->lastVoice()->mod[PW_DST_CUTOFF]);
        }
        CHECK(highest > 0.2f);
        CHECK(highest < 0.501f);
        h.noteOff(90);
        h.render(1500);
    }
}

TEST_CASE("PreenWave: each target of the matrix changes the sound") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    disconnectAll(h);
    turn(h, PW_MACRO, 1.0f);
    turn(h, PW_FILTER_MIX, 0.6f);
    for (int osc = 0; osc < 2; osc++) {
        turn(h, oscParam(osc, PW_LEVEL), 0.5f);
        turn(h, oscParam(osc, PW_WARP), PW_WARP_BEND);
    }
    auto play = [&]() {
        h.clearAudio();
        h.noteOn(57);
        h.render(300);
        const std::vector<float> left = h.output(0), right = h.output(1);
        h.noteOff(57);
        h.render(1500);
        CHECK(h.allFinite());
        // The phases are free: compare levels and brightness of both sides.
        std::vector<double> marks;
        for (const std::vector<float>* x : {&left, &right}) {
            double level = 0, change = 0;
            for (size_t i = 1; i < x->size(); i++) {
                level += (*x)[i] * (*x)[i];
                change += ((*x)[i] - (*x)[i - 1]) * ((*x)[i] - (*x)[i - 1]);
            }
            marks.push_back(level);
            marks.push_back(change);
        }
        return marks;
    };
    for (int target = PW_DST_POSITION; target < PW_DST_COUNT; target++) {
        CAPTURE(target);
        connect(h, 7, PW_SRC_MACRO1, target, 0.0f);
        CHECK(wave()->lastVoice() == nullptr);
        play();
        connect(h, 7, PW_SRC_MACRO1, target, 0.4f);
        h.noteOn(57);
        h.render(100);
        CHECK(wave()->lastVoice()->mod[target] == doctest::Approx(0.4f));
        h.noteOff(57);
        h.render(1500);
        // Fine and detune change the pitch, not the level: seen in mod[] only.
        const int inOsc = (target - PW_DST_POSITION) % 7 + PW_DST_POSITION;
        if (target < PW_DST_CUTOFF && (inOsc == PW_DST_FINE || inOsc == PW_DST_DETUNE || inOsc == PW_DST_WIDTH)) {
            continue;
        }
        const std::vector<double> up = play();
        connect(h, 7, PW_SRC_MACRO1, target, -0.4f);
        const std::vector<double> down = play();
        double largest = 0;
        for (size_t i = 0; i < up.size(); i++) {
            largest = std::max(largest, std::fabs(std::log(up[i] / down[i])));
        }
        CHECK(largest > 0.05);
    }
}

TEST_CASE("PreenWave: MPE controls one note") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    PreenWaveEngine* e = wave();
    e->setMatrixSourceMPE(3, MATRIX_SOURCE_PITCHBEND_MPE, 0.25f);
    e->noteOnMpe(3, 60, 100);
    h.render(20);
    const PreenWaveVoice* first = e->lastVoice();
    CHECK(first->bend == 0.25f);
    e->noteOnMpe(4, 60, 100);
    h.render(20);
    const PreenWaveVoice* second = e->lastVoice();
    REQUIRE(first != second);
    CHECK(second->bend == 0.0f);
    e->setMatrixSourceMPE(4, MATRIX_SOURCE_AFTERTOUCH_MPE, 0.7f);
    CHECK(second->pressure == 0.7f);
    CHECK(first->pressure == 0.0f);
    e->noteOffMpe(3, 60, 0);
    h.render(5);
    CHECK(h.heldVoices(0) == 1);
    CHECK(second->envStage[0] != PW_ENV_RELEASE);
    e->noteOffMpe(4, 60, 0);
    h.render(3000);
    CHECK(h.playingVoices() == 0);
}

TEST_CASE("PreenWave: a heavy sound has fewer voices, and the last note plays") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    const struct {
        int unison;
        int warp;
        int voices;
    } sounds[] = {{3, PW_WARP_OFF, 16}, {6, PW_WARP_OFF, 13}, {7, PW_WARP_OFF, 11}, {7, PW_WARP_FM, 8}};
    disconnectAll(h);
    for (const auto& sound : sounds) {
        CAPTURE(sound.unison);
        CAPTURE(sound.warp);
        for (int osc = 0; osc < 2; osc++) {
            turn(h, oscParam(osc, PW_UNISON), (float)sound.unison);
            turn(h, oscParam(osc, PW_WARP), (float)sound.warp);
        }
        for (int n = 0; n < 18; n++) {
            h.noteOn(40 + n);
        }
        h.render(60);
        CHECK(h.heldVoices(0) == sound.voices);
        CHECK(h.isNoteHeld(0, 57));
        for (int n = 0; n < 18; n++) {
            h.noteOff(40 + n);
        }
        h.render(2000);
        CHECK(h.playingVoices() == 0);
    }
}

TEST_CASE("PreenWave: random notes, CCs and NRPNs on two instruments") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    h.setEngine(1, SYNTH_ENGINE_PREENWAVE);
    std::mt19937 random(7);
    for (int i = 0; i < 1500; i++) {
        const int channel = 1 + random() % 2;
        const int note = 30 + random() % 50;
        switch (random() % 6) {
        case 0:
        case 1:
            h.noteOn(note, 1 + random() % 127, channel);
            break;
        case 2:
        case 3:
            h.noteOff(note, channel);
            break;
        case 4:
            h.cc(controls[random() % (sizeof(controls) / sizeof(controls[0]))].cc, random() % 128, channel);
            break;
        default: {
            const int id = random() % PW_PARAM_COUNT;
            const int value = random() % 16384;
            h.cc(99, id >> 7, channel);
            h.cc(98, id & 0x7f, channel);
            h.cc(6, preenWaveParamInfo[id].step >= 1.0f ? 0 : value >> 7, channel);
            h.cc(38, value & 0x7f, channel);
        }
        }
        h.render(random() % 12);
    }
    CHECK(h.allFinite());
    CHECK(h.peak() <= 1.0f);
    for (int t = 0; t < 2; t++) {
        for (int n = 0; n < 128; n++) {
            h.noteOff(n, t + 1);
        }
        turn(h, envParam(0, PW_RELEASE), 0.2f, t);
    }
    h.render(3000);
    CHECK(h.playingVoices() == 0);
}

TEST_CASE("PreenWave: a preset is saved and loaded without loss") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    h.setEngine(1, SYNTH_ENGINE_PREENWAVE);
    std::mt19937 random(3);
    for (int id = 0; id < PW_PARAM_COUNT; id++) {
        const PreenWaveParamInfo& info = preenWaveParamInfo[id];
        const int steps = (int)std::round((info.max - info.min) / info.step);
        turn(h, id, info.min + (float)(random() % (steps + 1)) * info.step);
    }
    wave()->setFile(1, "MYWAVE12");
    static uint8_t blob[2048];
    const uint32_t size = wave(0)->getStorageBlob(blob, sizeof(blob), synth.getTimbre(0)->sharedParams());
    REQUIRE(size > 0);
    REQUIRE(wave(1)->loadStorageBlob(blob, size, PREENWAVE_PRESET_MAGIC));
    CHECK(memcmp(wave(0)->getPatchMemory(), wave(1)->getPatchMemory(), sizeof(PreenWaveParams)) == 0);

    CHECK(!wave(1)->loadStorageBlob(blob, 100, PREENWAVE_PRESET_MAGIC));
    // Values out of range
    for (int id = 0; id < PW_PARAM_COUNT; id++) {
        const float bad = 1e9f;
        // The voice ones are at the end.
        const int offset = id < PW_VOICE ? id * sizeof(float) : size - (PW_PARAM_COUNT - id) * sizeof(float);
        memcpy(blob + offset, &bad, sizeof(bad));
    }
    REQUIRE(wave(1)->loadStorageBlob(blob, size, PREENWAVE_PRESET_MAGIC));
    for (int id = 0; id < PW_PARAM_COUNT; id++) {
        CHECK(param(id, 1) == (id < PW_VOICE ? preenWaveParamInfo[id].max : preenWaveParamInfo[id].init));
    }
    h.noteOn(60, 100, 2);
    h.render(100);
    CHECK(h.allFinite());
}

TEST_CASE("PreenWave: a preset without the voice parameters is Poly") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    turn(h, PW_MODE, PW_LEGATO);
    turn(h, PW_GLIDE, 0.5f);
    turn(h, PW_GLIDE_ON, PW_GLIDE_TIED);
    turn(h, PW_CUTOFF, 0.25f);
    static uint8_t slot[1019];
    const uint32_t size = wave()->getStorageBlob(slot, sizeof(slot), synth.getTimbre(0)->sharedParams());
    REQUIRE(size > 0);
    // The place of the values that all the presets have: name, then reverb send.
    CHECK(wave()->getStorageNameOffset(PREENWAVE_PRESET_MAGIC) == 656);
    REQUIRE(size == 824);
    memset(slot + 812, 0, sizeof(slot) - 812);
    turn(h, PW_CUTOFF, 0.75f);
    REQUIRE(synth.getTimbre(0)->loadStorageBlob(slot, sizeof(slot), PREENWAVE_PRESET_MAGIC));
    CHECK(param(PW_CUTOFF) == 0.25f);
    CHECK(param(PW_MODE) == PW_POLY);
    CHECK(param(PW_GLIDE) == 0.0f);
    CHECK(param(PW_GLIDE_ON) == PW_GLIDE_ALWAYS);
}

// Pitch heard now, in notes.
static float pitchNow() {
    const PreenWaveVoice* voice = wave()->lastVoice();
    return 69.0f + 12.0f * (std::log2(voice->frequency * (float)kSampleRate / 440.0f) + voice->glide);
}

static void setMode(SynthHarness& h, int mode, float glide = 0.0f, int glideOn = PW_GLIDE_ALWAYS) {
    turn(h, PW_MODE, (float)mode);
    turn(h, PW_GLIDE, glide);
    turn(h, PW_GLIDE_ON, (float)glideOn);
}

TEST_CASE("PreenWave: Mono and Legato play one note, and go back to the key still down") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    for (int mode : {PW_MONO, PW_LEGATO}) {
        CAPTURE(mode);
        setMode(h, mode);
        for (int note : {60, 64, 67}) {
            h.noteOn(note);
            h.render(30);
            CHECK(h.playingVoices() == 1);
            CHECK(h.isNoteHeld(0, note));
            CHECK(pitchNow() == doctest::Approx(note).epsilon(0.001));
        }
        h.noteOff(64); // not the one heard
        h.render(30);
        CHECK(h.isNoteHeld(0, 67));
        h.noteOff(67);
        h.render(30);
        CHECK(h.playingVoices() == 1);
        CHECK(h.isNoteHeld(0, 60));
        CHECK(pitchNow() == doctest::Approx(60).epsilon(0.001));
        h.noteOff(60);
        h.render(30);
        CHECK(h.heldVoices(0) == 0);
        h.render(3000);
        CHECK(h.playingVoices() == 0);
        CHECK(h.allFinite());
    }
}

TEST_CASE("PreenWave: more keys than the engine remembers in Mono") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    setMode(h, PW_MONO);
    for (int n = 0; n < 24; n++) {
        h.noteOn(40 + n);
        h.render(5);
    }
    for (int n = 23; n > 0; n--) {
        h.noteOff(40 + n);
        h.render(5);
        CHECK(h.heldVoices(0) == (n > 8 ? 1 : 0));
    }
    h.noteOff(40);
    h.render(3000);
    CHECK(h.playingVoices() == 0);
}

TEST_CASE("PreenWave: Mono restarts the envelopes, Legato does not") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    for (int mode : {PW_MONO, PW_LEGATO}) {
        CAPTURE(mode);
        setMode(h, mode);
        turn(h, envParam(0, PW_ATTACK), 0.3f); // 216 ms
        turn(h, envParam(0, PW_SUSTAIN), 1.0f);
        h.noteOn(60);
        h.render(600);
        CHECK(wave()->lastVoice()->envStage[0] != PW_ENV_ATTACK);
        h.noteOn(64);
        h.render(20);
        CHECK((wave()->lastVoice()->envStage[0] == PW_ENV_ATTACK) == (mode == PW_MONO));
        // Without a key down, both restart.
        h.noteOff(64);
        h.noteOff(60);
        h.render(20);
        h.noteOn(62);
        h.render(20);
        CHECK(wave()->lastVoice()->envStage[0] == PW_ENV_ATTACK);
        h.noteOff(62);
        h.render(3000);
    }
}

TEST_CASE("PreenWave: the glide arrives in its time") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    for (int mode : {PW_POLY, PW_MONO, PW_LEGATO}) {
        CAPTURE(mode);
        setMode(h, mode, 0.0f);
        h.noteOn(48);
        h.render(50);
        CHECK(pitchNow() == doctest::Approx(48).epsilon(0.001));
        setMode(h, mode, 0.5f); // 1000 ms
        h.noteOn(72);
        h.render(500);
        CHECK(std::fabs(pitchNow() - 60.0f) < 0.1f);
        h.render(480);
        CHECK(pitchNow() < 71.9f);
        h.render(40);
        CHECK(pitchNow() == doctest::Approx(72).epsilon(0.001));
        if (mode != PW_POLY) {
            // From the pitch heard, even in the middle of a glide.
            h.noteOff(72);
            h.render(500);
            h.noteOn(72);
            h.render(2);
            CHECK(std::fabs(pitchNow() - 60.0f) < 0.2f);
        }
        h.noteOff(72);
        h.noteOff(48);
        h.render(3000);
        CHECK(h.playingVoices() == 0);
    }
}

TEST_CASE("PreenWave: Tied only glides when a key is down") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    for (int mode : {PW_POLY, PW_MONO, PW_LEGATO}) {
        CAPTURE(mode);
        setMode(h, mode, 0.5f, PW_GLIDE_TIED);
        h.noteOn(48);
        h.render(50);
        h.noteOff(48);
        h.render(10);
        h.noteOn(60);
        h.render(10);
        CHECK(pitchNow() == doctest::Approx(60).epsilon(0.001));
        h.noteOn(72);
        h.render(10);
        CHECK(pitchNow() < 61.0f);
        h.noteOff(72);
        h.noteOff(60);
        h.render(3000);
        CHECK(h.playingVoices() == 0);
    }
}

TEST_CASE("PreenWave: Mono with the hold pedal, all notes off, and a change of mode") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    setMode(h, PW_MONO);
    h.cc(64, 127);
    h.noteOn(60);
    h.render(20);
    h.noteOff(60);
    h.render(20);
    CHECK(h.isNoteHeld(0, 60));
    h.cc(64, 0);
    h.render(20);
    CHECK(h.heldVoices(0) == 0);

    // The keys are forgotten: no old note comes back.
    h.noteOn(60);
    h.noteOn(64);
    h.render(20);
    synth.getTimbre(0)->allNoteOff();
    h.render(20);
    CHECK(h.heldVoices(0) == 0);
    h.noteOn(67);
    h.render(20);
    h.noteOff(67);
    h.render(20);
    CHECK(h.heldVoices(0) == 0);

    turn(h, PW_MODE, PW_POLY);
    for (int note : {60, 64, 67}) {
        h.noteOn(note);
    }
    h.render(20);
    CHECK(h.heldVoices(0) == 3);
    turn(h, PW_MODE, PW_LEGATO);
    h.render(20);
    CHECK(h.heldVoices(0) == 0);
    h.render(3000);
    CHECK(h.playingVoices() == 0);
}

TEST_CASE("PreenWave: Fx1 is not used") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    // Silent on the other engines.
    h.setCommonParam(0, SHARED_PARAM_EFFECT1_TYPE, FILTER_LP);
    h.setCommonParam(0, SHARED_PARAM_EFFECT1_PARAM1, 0.0f);
    h.setCommonParam(0, SHARED_PARAM_EFFECT1_PARAM3, 0.0f);
    h.noteOn(60);
    h.render(500);
    h.clearAudio();
    h.render(200);
    CHECK(h.peak() > 0.02f);
}

static float amountOf(int source, int dest) {
    for (int i = 0; i < PW_CONNECTIONS; i++) {
        if ((int)param(connectionParam(i, PW_SOURCE)) == source && (int)param(connectionParam(i, PW_TARGET)) == dest) {
            return param(connectionParam(i, PW_AMOUNT));
        }
    }
    return 0.0f;
}

TEST_CASE("PreenWave: while ENV or LFO is held, the first three buttons choose which one") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    disconnectAll(h);
    synthState.buttonPressed(BUTTON_SWITCH_EDIT);
    synthState.buttonPressed(BUTTON_SWITCH_1);
    const int8_t& page = synthState.fullState_.mainPage;
    const int level = 2;

    CHECK(synthState.buttonHeld(BUTTON_SWITCH_5));
    synthState.encoderTurnedWhileButtonPressed(level, 5, BUTTON_SWITCH_5);
    synthState.twoButtonsPressed(BUTTON_SWITCH_5, BUTTON_SWITCH_2);
    synthState.encoderTurnedWhileButtonPressed(level, 10, BUTTON_SWITCH_5);
    synthState.twoButtonsPressed(BUTTON_SWITCH_5, BUTTON_SWITCH_4); // does nothing
    synthState.encoderTurnedWhileButtonPressed(level, 10, BUTTON_SWITCH_5);
    synthState.buttonReleased(BUTTON_SWITCH_5);
    const float one = amountOf(PW_SRC_LFO1, PW_DST_LEVEL);
    CHECK(one > 0.0f);
    CHECK(amountOf(PW_SRC_LFO1 + 1, PW_DST_LEVEL) == doctest::Approx(4.0f * one));
    CHECK(amountOf(PW_SRC_LFO1 + 2, PW_DST_LEVEL) == 0.0f);
    CHECK(page == 0);

    // The number is kept, and ENV has its own.
    synthState.encoderTurnedWhileButtonPressed(level, -5, BUTTON_SWITCH_5);
    synthState.buttonReleased(BUTTON_SWITCH_5);
    CHECK(amountOf(PW_SRC_LFO1 + 1, PW_DST_LEVEL) == doctest::Approx(3.0f * one));
    synthState.twoButtonsPressed(BUTTON_SWITCH_4, BUTTON_SWITCH_3);
    synthState.encoderTurnedWhileButtonPressed(level, 5, BUTTON_SWITCH_4);
    synthState.buttonReleased(BUTTON_SWITCH_4);
    CHECK(amountOf(PW_SRC_ENV1 + 2, PW_DST_LEVEL) == doctest::Approx(one));

    // Two other buttons do nothing.
    synthState.twoButtonsPressed(BUTTON_SWITCH_1, BUTTON_SWITCH_2);
    CHECK(page == 0);
}

TEST_CASE("PreenWave: while ENV or LFO is held, the last button gives the pages") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    disconnectAll(h);
    synthState.buttonPressed(BUTTON_SWITCH_EDIT);
    synthState.buttonPressed(BUTTON_SWITCH_1);
    const int8_t& page = synthState.fullState_.mainPage;

    // LFO 2, then the cutoff and the level of A in one go.
    CHECK(synthState.buttonHeld(BUTTON_SWITCH_5));
    synthState.twoButtonsPressed(BUTTON_SWITCH_5, BUTTON_SWITCH_2);
    synthState.twoButtonsPressed(BUTTON_SWITCH_5, BUTTON_SWITCH_6);
    CHECK(page == 0);
    synthState.twoButtonsPressed(BUTTON_SWITCH_5, BUTTON_SWITCH_3);
    CHECK(page == 2);
    synthState.encoderTurnedWhileButtonPressed(1, 10, BUTTON_SWITCH_5);
    synthState.twoButtonsPressed(BUTTON_SWITCH_5, BUTTON_SWITCH_4);
    CHECK(page == 9);
    synthState.encoderTurnedWhileButtonPressed(0, 10, BUTTON_SWITCH_5);
    // The second view of OSC A: Detune
    synthState.twoButtonsPressed(BUTTON_SWITCH_5, BUTTON_SWITCH_1);
    synthState.twoButtonsPressed(BUTTON_SWITCH_5, BUTTON_SWITCH_1);
    CHECK(page == 0);
    synthState.encoderTurnedWhileButtonPressed(1, 10, BUTTON_SWITCH_5);
    // Left at 0: removed.
    synthState.twoButtonsPressed(BUTTON_SWITCH_5, BUTTON_SWITCH_2);
    CHECK(page == 1);
    synthState.encoderTurnedWhileButtonPressed(1, 10, BUTTON_SWITCH_5);
    synthState.encoderTurnedWhileButtonPressed(1, -10, BUTTON_SWITCH_5);
    synthState.buttonReleased(BUTTON_SWITCH_5);
    CHECK(page == 1);
    CHECK(amountOf(PW_SRC_LFO1 + 1, PW_DST_CUTOFF) > 0.0f);
    CHECK(amountOf(PW_SRC_LFO1 + 1, PW_DST_LEVEL) > 0.0f);
    CHECK(amountOf(PW_SRC_LFO1 + 1, PW_DST_DETUNE) > 0.0f);
    int used = 0;
    for (int i = 0; i < PW_CONNECTIONS; i++) {
        used += param(connectionParam(i, PW_SOURCE)) != PW_SRC_NONE;
    }
    CHECK(used == 3);

    // Every hold starts with the numbers. ENV: MIX is on the button of LFO.
    CHECK(synthState.buttonHeld(BUTTON_SWITCH_4));
    synthState.twoButtonsPressed(BUTTON_SWITCH_4, BUTTON_SWITCH_3);
    CHECK(page == 1);
    synthState.twoButtonsPressed(BUTTON_SWITCH_4, BUTTON_SWITCH_5); // does nothing
    CHECK(page == 1);
    synthState.twoButtonsPressed(BUTTON_SWITCH_4, BUTTON_SWITCH_6);
    synthState.twoButtonsPressed(BUTTON_SWITCH_4, BUTTON_SWITCH_5);
    CHECK(page == 9);
    synthState.encoderTurnedWhileButtonPressed(5, 10, BUTTON_SWITCH_4);
    // Back to the numbers, without a change of page.
    synthState.twoButtonsPressed(BUTTON_SWITCH_4, BUTTON_SWITCH_6);
    synthState.twoButtonsPressed(BUTTON_SWITCH_4, BUTTON_SWITCH_1);
    CHECK(page == 9);
    synthState.encoderTurnedWhileButtonPressed(5, 10, BUTTON_SWITCH_4);
    synthState.buttonReleased(BUTTON_SWITCH_4);
    CHECK(amountOf(PW_SRC_ENV1 + 2, PW_DST_VOLUME) > 0.0f);
    CHECK(amountOf(PW_SRC_ENV1, PW_DST_VOLUME) > 0.0f);

    // The first row is back.
    synthState.buttonPressed(BUTTON_SWITCH_5);
    CHECK(page == 4);
}

TEST_CASE("PreenWave: the VOICE and MIX pages") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    disconnectAll(h);
    synthState.buttonPressed(BUTTON_SWITCH_EDIT);
    const int8_t& page = synthState.fullState_.mainPage;
    synthState.buttonPressed(BUTTON_SWITCH_6);
    synthState.buttonPressed(BUTTON_SWITCH_2);
    CHECK(page == 8);
    synthState.encoderTurned(0, 1);
    synthState.encoderTurned(1, 10);
    synthState.encoderTurned(2, 1);
    synthState.encoderTurned(3, 1); // nothing there
    CHECK(param(PW_MODE) == PW_MONO);
    CHECK(param(PW_GLIDE) == doctest::Approx(0.1f));
    CHECK(param(PW_GLIDE_ON) == PW_GLIDE_TIED);

    synthState.buttonPressed(BUTTON_SWITCH_1);
    CHECK(page == 9);
    const float volume = param(PW_VOLUME);
    synthState.encoderTurned(5, -10);
    CHECK(param(PW_VOLUME) == doctest::Approx(volume - 0.1f));

    // ENV and LFO are held on the first row, which keeps the page.
    CHECK(!synthState.buttonHeld(BUTTON_SWITCH_5));
    synthState.buttonPressed(BUTTON_SWITCH_6);
    CHECK(page == 9);
    CHECK(synthState.buttonHeld(BUTTON_SWITCH_5));
    synthState.encoderTurnedWhileButtonPressed(0, 10, BUTTON_SWITCH_5);
    synthState.buttonReleased(BUTTON_SWITCH_5);
    CHECK(amountOf(PW_SRC_LFO1, PW_DST_LEVEL) > 0.0f);

    // FILTER has one view.
    synthState.buttonPressed(BUTTON_SWITCH_3);
    synthState.buttonPressed(BUTTON_SWITCH_3);
    CHECK(page == 2);
    synthState.encoderTurned(1, 1);
    CHECK(param(PW_CUTOFF) != preenWaveParamInfo[PW_CUTOFF].init);
}

TEST_CASE("PreenWave: the ARP and FX pages change the shared parameters") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    synthState.buttonPressed(BUTTON_SWITCH_EDIT);
    const TimbreSharedParams& shared = synth.getTimbre(0)->sharedParams();
    const int8_t& page = synthState.fullState_.mainPage;
    const int home = page;
    CHECK(home == -1);

    // The second row of tabs keeps the page.
    synthState.buttonPressed(BUTTON_SWITCH_1);
    CHECK(page == 0);
    synthState.buttonPressed(BUTTON_SWITCH_6);
    CHECK(page == 0);

    // FX
    synthState.buttonPressed(BUTTON_SWITCH_4);
    CHECK(page == 7);
    synthState.encoderTurned(1, 5);
    CHECK(shared.effect2.param1 == 0.5f); // no effect, no parameter
    synthState.encoderTurned(0, 1);
    synthState.encoderTurned(0, 1);
    CHECK((int)shared.effect2.type == FILTER2_DIMENSION);
    synthState.encoderTurned(1, 5);
    CHECK(shared.effect2.param1 == doctest::Approx(0.55f));
    synthState.encoderTurned(2, -5);
    CHECK(shared.effect2.param2 == doctest::Approx(0.45f));
    const float mix = shared.effect2.param3;
    synthState.encoderTurned(3, -10);
    CHECK(shared.effect2.param3 == doctest::Approx(mix - 0.1f));
    const float send = shared.reverbSend;
    synthState.encoderTurned(4, 10);
    CHECK(shared.reverbSend == doctest::Approx(send + 0.1f));

    // ARP, play
    synthState.buttonPressed(BUTTON_SWITCH_5);
    CHECK(page == 6);
    synthState.encoderTurned(0, 1);
    CHECK((int)shared.engineArp1.clock == CLOCK_INTERNAL);
    synthState.encoderTurned(1, 10);
    CHECK(shared.engineArp1.BPM == 100.0f);
    synthState.encoderTurned(2, 1);
    CHECK(shared.engineArp1.direction == 1.0f);
    synthState.encoderTurned(3, 1);
    CHECK(shared.engineArp1.octave == 2.0f);
    synthState.encoderTurned(4, 1);
    CHECK(shared.engineArp2.division == 13.0f);
    synthState.encoderTurned(5, -1);
    CHECK(shared.engineArp2.duration == 13.0f);

    // ARP, pattern. The steps of a factory pattern do not change.
    synthState.buttonPressed(BUTTON_SWITCH_5);
    synthState.encoderTurned(3, 1);
    synthState.encoderTurned(4, 1);
    synthState.encoderTurned(5, 3);
    CHECK(arpAdvancedGetEuclideanSeed(shared.arpAdvanced) == 1);
    CHECK(shared.engineArpUserPatterns.patterns[0] == 0);
    for (int i = 0; i < ARPEGGIATOR_PATTERN_COUNT; i++) {
        synthState.encoderTurned(0, 1);
    }
    for (int i = 0; i < 3; i++) {
        synthState.encoderTurned(0, -1);
    }
    CHECK((int)shared.engineArp2.pattern == ARPEGGIATOR_PRESET_PATTERN_COUNT);
    synthState.encoderTurned(1, 1);
    CHECK(shared.engineArp2.latche == 1.0f);
    synthState.encoderTurned(2, 1);
    synthState.encoderTurned(2, 1);
    synthState.encoderTurned(3, 1);
    synthState.encoderTurned(3, 1);
    CHECK(ARP_PATTERN_GETMASK(shared.engineArpUserPatterns.patterns[0]) == 1 << 2);
    CHECK(ARP_PATTERN_GETACCENT(shared.engineArpUserPatterns.patterns[0]) == 1 << 2);
    synthState.encoderTurned(4, 1);
    CHECK(arpAdvancedGetStepMode(shared.arpAdvanced, 0, 2) == ARP_STEP_MODE_TIE);
    synthState.encoderTurned(5, -1);
    CHECK(arpAdvancedGetUserLength(shared.arpAdvanced, 0) == 15);

    // Copied to the next user pattern
    synthState.buttonLongPressed(BUTTON_PREVIOUS_INSTRUMENT);
    synthState.encoderTurned(0, 1);
    synthState.buttonLongPressed(BUTTON_NEXT_INSTRUMENT);
    CHECK(shared.engineArpUserPatterns.patterns[1] == shared.engineArpUserPatterns.patterns[0]);
    CHECK(arpAdvancedGetStepMode(shared.arpAdvanced, 1, 2) == ARP_STEP_MODE_TIE);
    CHECK(arpAdvancedGetUserLength(shared.arpAdvanced, 1) == 15);

    // ARP, feel
    synthState.buttonPressed(BUTTON_SWITCH_5);
    synthState.encoderTurned(0, 1);
    synthState.encoderTurned(1, 1);
    synthState.encoderTurned(2, 1);
    synthState.encoderTurned(3, 1);
    CHECK(arpAdvancedGetSwing(shared.arpAdvanced) == 1);
    CHECK(arpAdvancedGetGroove(shared.arpAdvanced) == 1);
    CHECK(arpAdvancedGetHumanize(shared.arpAdvanced) == 1);

    // MATRIX
    synthState.buttonPressed(BUTTON_SWITCH_3);
    CHECK(page == 5);

    // The first row again, then the home page.
    synthState.buttonPressed(BUTTON_SWITCH_6);
    synthState.buttonPressed(BUTTON_SWITCH_3);
    CHECK(page == 2);
    synthState.buttonPressed(BUTTON_SWITCH_6);
    synthState.buttonPressed(BUTTON_SWITCH_EDIT);
    CHECK(page == -1);
    synthState.buttonPressed(BUTTON_SWITCH_1);
    CHECK(page == 0);
    synthState.buttonPressed(BUTTON_SWITCH_EDIT);
}

// The loudest sample above 5 kHz.
static double highPeak(const SynthHarness& h) {
    std::vector<double> samples(h.output(0).begin(), h.output(0).end());
    const double w = 2.0 * M_PI * 5000.0 / kSampleRate;
    const double a = sin(w) / 1.414, c = cos(w);
    for (int pass = 0; pass < 3; pass++) {
        double x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0;
        for (double& s : samples) {
            const double y = ((1.0 + c) / 2.0 * (s - 2.0 * x1 + x2) + 2.0 * c * y1 - (1.0 - a) * y2) / (1.0 + a);
            x2 = x1;
            x1 = s;
            y2 = y1;
            y1 = y;
            s = y;
        }
    }
    double peak = 0.0;
    for (size_t i = 2000; i < samples.size(); i++) {
        peak = std::fmax(peak, std::fabs(samples[i]));
    }
    return peak;
}

TEST_CASE("PreenWave: turning Pos quickly does not click") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    disconnectAll(h);
    // Harmonics alone, below 1 kHz: anything above 5 kHz is a click.
    turn(h, PW_TABLE, 2);
    turn(h, PW_UNISON, 1);
    turn(h, oscParam(1, PW_LEVEL), 0.0f);
    turn(h, PW_SUB, 0.0f);
    turn(h, PW_DRIVE, 0.0f);
    turn(h, PW_RESO, 0.0f);
    turn(h, PW_CUTOFF, 1.0f);
    turn(h, PW_POSITION, 0.1f);
    h.render(300);
    h.noteOn(48);
    h.render(700);
    h.clearAudio();
    for (int i = 0; i < 100; i++) {
        turn(h, PW_POSITION, i % 4 < 2 ? 0.1f + 0.1f * (i % 4 + 1) : 0.3f - 0.1f * (i % 4 - 1));
        h.render(10);
    }
    CHECK(h.peak() > 0.02f);

    CHECK(highPeak(h) < 0.0003); // -70 dB

    turn(h, PW_POSITION, 0.9f);
    h.render(100);
    CHECK(wave()->lastVoice()->position[0] == 0.9f);
}

TEST_CASE("PreenWave: turning Amount quickly does not click") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    disconnectAll(h);
    // A sine alone. FM: by the sine of the other oscillator.
    for (int osc = 0; osc < 2; osc++) {
        turn(h, oscParam(osc, PW_TABLE), 0);
        turn(h, oscParam(osc, PW_POSITION), 0.0f);
        turn(h, oscParam(osc, PW_UNISON), 1);
    }
    turn(h, oscParam(1, PW_LEVEL), 0.0f);
    turn(h, PW_SUB, 0.0f);
    turn(h, PW_DRIVE, 0.0f);
    turn(h, PW_RESO, 0.0f);
    turn(h, PW_CUTOFF, 1.0f);
    h.noteOn(48);

    const struct {
        int warp;
        double limit;
    } cases[] = {{PW_WARP_PWM, 0.0014}, {PW_WARP_BEND, 0.0010}, {PW_WARP_FM, 0.0001}};
    for (const auto& c : cases) {
        CAPTURE(c.warp);
        turn(h, PW_WARP, (float)c.warp);
        turn(h, PW_WARP_AMOUNT, 0.1f);
        h.render(700);
        h.clearAudio();
        for (int i = 0; i < 100; i++) {
            turn(h, PW_WARP_AMOUNT, i % 14 < 7 ? 0.1f + 0.12f * (i % 14) : 0.94f - 0.12f * (i % 14 - 7));
            h.render(10);
        }
        CHECK(h.peak() > 0.02f);
        CHECK(highPeak(h) < c.limit);
    }
    h.render(100);
    CHECK(wave()->lastVoice()->warpAmount[0] == param(PW_WARP_AMOUNT));
}

TEST_CASE("PreenWave: the low notes of the bright tables keep their high harmonics") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    disconnectAll(h);
    turn(h, PW_UNISON, 1);
    turn(h, oscParam(1, PW_LEVEL), 0.0f);
    turn(h, PW_SUB, 0.0f);
    turn(h, PW_NOISE, 0.0f);
    turn(h, PW_DRIVE, 0.0f);
    turn(h, PW_RESO, 0.0f);
    turn(h, PW_CUTOFF, 1.0f);
    turn(h, PW_POSITION, 0.5f);
    // On C1, 128 harmonics stop at 4.2 kHz.
    for (int table = 0; table < PW_FACTORY_TABLES; table++) {
        const bool bright = table == 0 || table == 4 || table == 5;
        CAPTURE(table);
        CHECK((preenWaveFactoryLowTable(table) != nullptr) == bright);
        turn(h, PW_TABLE, (float)table);
        h.noteOn(24);
        h.render(300);
        h.clearAudio();
        h.render(700);
        CHECK(h.peak() > 0.02f);
        const double high = highPeak(h) / h.peak();
        CHECK((bright ? high > 0.01 : high < 0.002));
        CHECK(std::fabs(cents(measurePitch(h.output(0), kSampleRate, 32.703), 32.703)) < 5.0);
        h.noteOff(24);
        h.render(2000);
    }
}
