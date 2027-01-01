/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "PreenWaveEngine.h"

#include <math.h>
#include <string.h>

#include "MidiControlChange.h"
#include "MidiData.h"
#include "PersistenceMagic.h"
#include "PreenWaveTables.h"
#include "RandomTools.h"
#include "SynthState.h"
#include "Timbre.h"
#include "Voice.h"
#include "engine/common/VoiceMemory.h"

static inline PreenWaveVoice& voiceState(int slot) {
    return voiceMemory<PreenWaveVoice>(slot);
}

static const char* const tableNames[PW_FACTORY_TABLES + 1] = {"Analog",   "Vowels", "Harmonics", "Glass", "Growl",
                                                              "Sync saw", "Organ",  "Bells",     "File"};
static const char* const warpNames[] = {"Off", "Sync", "Bend", "PWM", "Mirror", "Quant", "FM"};
static const char* const filterNames[] = {"LP 12", "LP 24", "Band", "High", "Notch"};
static const char* const subNames[] = {"Sine", "Tri", "Square"};
static const char* const modeNames[] = {"Poly", "Mono", "Legato"};
static const char* const glideOnNames[] = {"Always", "Tied"};
static const char* const shapeNames[] = {"Sine", "Triangle", "Ramp", "Steps", "Pluck", "Pulse", "User"};
static const char* const lfoRateNames[] = {"4 bars", "2 bars", "1 bar", "1/2", "1/4", "1/8", "1/16", "1/32"};
static const char* const lfoModeNames[] = {"Free", "Retrig", "Once"};
static const char* const sourceNames[PW_SRC_COUNT] = {"None",    "Env 1",   "Env 2",    "Env 3",   "LFO 1",   "LFO 2",   "LFO 3",
                                                      "Macro 1", "Macro 2", "Macro 3",  "Macro 4", "Macro 5", "Macro 6", "Velocity",
                                                      "Note",    "Wheel",   "Pressure", "Bend",    "Slide"};
static const char* const targetNames[PW_DST_COUNT] = {
    "None",  "A Pos",    "A Level", "A Amount", "A Pan",  "A Detune", "A Width", "A Fine",  "B Pos", "B Level", "B Amount",
    "B Pan", "B Detune", "B Width", "B Fine",   "Cutoff", "Reso",     "Drive",   "Flt mix", "Sub",   "Noise",   "Volume"};

#define PW_ENV_ROWS(attack, decay, sustain, release, velocity)                                                                             \
    {"Attack", 0.0f, 1.0f, 0.01f, attack, PW_TIME, nullptr}, {"Decay", 0.0f, 1.0f, 0.01f, decay, PW_TIME, nullptr},                        \
        {"Sustain", 0.0f, 1.0f, 0.01f, sustain, PW_PERCENT, nullptr}, {"Release", 0.0f, 1.0f, 0.01f, release, PW_TIME, nullptr},           \
        {"Curve", -1.0f, 1.0f, 0.02f, 0.0f, PW_SIGNED_PERCENT, nullptr}, {                                                                 \
        "Velocity", 0.0f, 1.0f, 0.01f, velocity, PW_PERCENT, nullptr                                                                       \
    }
#define PW_POINT_ROW(level) {"Level", -1.0f, 1.0f, 0.02f, level, PW_SIGNED_PERCENT, nullptr}
#define PW_LFO_ROWS(shape, rate, curve, p1, p2, p3, p4, p5, p6, p7, p8)                                                                    \
    {"Shape", 0.0f, PW_LFO_USER, 1.0f, shape, PW_NAME, shapeNames}, {"Rate", 0.0f, 7.0f, 1.0f, rate, PW_NAME, lfoRateNames},               \
        {"Mode", 0.0f, 2.0f, 1.0f, PW_LFO_FREE, PW_NAME, lfoModeNames}, {"Curve", -1.0f, 1.0f, 0.02f, curve, PW_SIGNED_PERCENT, nullptr},  \
        PW_POINT_ROW(p1), PW_POINT_ROW(p2), PW_POINT_ROW(p3), PW_POINT_ROW(p4), PW_POINT_ROW(p5), PW_POINT_ROW(p6), PW_POINT_ROW(p7),      \
        PW_POINT_ROW(p8)
#define PW_MACRO_ROW(name) {name, 0.0f, 1.0f, 0.01f, 0.0f, PW_PERCENT, nullptr}
#define PW_CONNECTION_ROWS(source, target, amount)                                                                                         \
    {"Source", 0.0f, PW_SRC_COUNT - 1, 1.0f, (float)(source), PW_NAME, sourceNames},                                                       \
        {"Target", 0.0f, PW_DST_COUNT - 1, 1.0f, (float)(target), PW_NAME, targetNames},                                                   \
        {"Amount", -1.0f, 1.0f, 0.01f, amount, PW_SIGNED_PERCENT, nullptr}, {                                                              \
        "Smooth", 0.0f, 1.0f, 0.01f, 0.0f, PW_PERCENT, nullptr                                                                             \
    }

// clang-format off
const PreenWaveParamInfo preenWaveParamInfo[PW_PARAM_COUNT] = {
    {"Table",  0.0f, PW_FACTORY_TABLES, 1.0f, 0.0f, PW_NAME, tableNames},
    {"Pos",    0.0f, 1.0f, 0.005f, 0.4f, PW_PERCENT, nullptr},
    {"Level",  0.0f, 1.0f, 0.01f, 0.8f, PW_PERCENT, nullptr},
    {"Warp",   0.0f, 6.0f, 1.0f, 0.0f, PW_NAME, warpNames},
    {"Amount", 0.0f, 1.0f, 0.01f, 0.4f, PW_PERCENT, nullptr},
    {"Pan",    -1.0f, 1.0f, 0.02f, 0.0f, PW_BALANCE, nullptr},
    {"Unison", 1.0f, PW_UNISON_MAX, 1.0f, 3.0f, PW_NUMBER, nullptr},
    {"Detune", 0.0f, 1.0f, 0.01f, 0.2f, PW_PERCENT, nullptr},
    {"Width",  0.0f, 1.0f, 0.01f, 0.7f, PW_PERCENT, nullptr},
    {"Octave", -4.0f, 4.0f, 1.0f, 0.0f, PW_SIGNED, nullptr},
    {"Semi",   -12.0f, 12.0f, 1.0f, 0.0f, PW_SIGNED, nullptr},
    {"Fine",   -100.0f, 100.0f, 1.0f, 0.0f, PW_SIGNED, nullptr},
    {"Table",  0.0f, PW_FACTORY_TABLES, 1.0f, 1.0f, PW_NAME, tableNames},
    {"Pos",    0.0f, 1.0f, 0.005f, 0.4f, PW_PERCENT, nullptr},
    {"Level",  0.0f, 1.0f, 0.01f, 0.6f, PW_PERCENT, nullptr},
    {"Warp",   0.0f, 6.0f, 1.0f, 0.0f, PW_NAME, warpNames},
    {"Amount", 0.0f, 1.0f, 0.01f, 0.4f, PW_PERCENT, nullptr},
    {"Pan",    -1.0f, 1.0f, 0.02f, 0.0f, PW_BALANCE, nullptr},
    {"Unison", 1.0f, PW_UNISON_MAX, 1.0f, 3.0f, PW_NUMBER, nullptr},
    {"Detune", 0.0f, 1.0f, 0.01f, 0.2f, PW_PERCENT, nullptr},
    {"Width",  0.0f, 1.0f, 0.01f, 0.7f, PW_PERCENT, nullptr},
    {"Octave", -4.0f, 4.0f, 1.0f, 0.0f, PW_SIGNED, nullptr},
    {"Semi",   -12.0f, 12.0f, 1.0f, 0.0f, PW_SIGNED, nullptr},
    {"Fine",   -100.0f, 100.0f, 1.0f, 0.0f, PW_SIGNED, nullptr},
    {"Type",   0.0f, 4.0f, 1.0f, 1.0f, PW_NAME, filterNames},
    {"Cutoff", 0.0f, 1.0f, 0.005f, 0.6f, PW_HERTZ, nullptr},
    {"Reso",   0.0f, 1.0f, 0.01f, 0.3f, PW_PERCENT, nullptr},
    {"Drive",  0.0f, 1.0f, 0.01f, 0.2f, PW_PERCENT, nullptr},
    {"Key trk", 0.0f, 1.0f, 0.01f, 0.2f, PW_PERCENT, nullptr},
    {"Mix",    0.0f, 1.0f, 0.01f, 1.0f, PW_PERCENT, nullptr},
    {"Sub",    0.0f, 1.0f, 0.01f, 0.3f, PW_PERCENT, nullptr},
    {"Noise",  0.0f, 1.0f, 0.01f, 0.0f, PW_PERCENT, nullptr},
    {"Sub wave", 0.0f, 2.0f, 1.0f, 0.0f, PW_NAME, subNames},
    {"Volume", 0.0f, 1.0f, 0.01f, 0.8f, PW_PERCENT, nullptr},
    PW_ENV_ROWS(0.1f, 0.4f, 0.8f, 0.37f, 1.0f),
    PW_ENV_ROWS(0.0f, 0.4f, 0.2f, 0.37f, 0.0f),
    PW_ENV_ROWS(0.3f, 0.5f, 0.5f, 0.5f, 0.0f),
    PW_LFO_ROWS(PW_LFO_SINE, 1.0f, 0.0f, 0.0f, 0.7f, 1.0f, 0.7f, 0.0f, -0.7f, -1.0f, -0.7f),
    PW_LFO_ROWS(PW_LFO_TRIANGLE, 3.0f, 0.0f, -1.0f, -0.5f, 0.0f, 0.5f, 1.0f, 0.5f, 0.0f, -0.5f),
    PW_LFO_ROWS(PW_LFO_STEPS, 5.0f, 1.0f, -0.6f, 0.8f, -0.2f, 0.4f, -0.8f, 1.0f, 0.0f, -0.4f),
    PW_MACRO_ROW("Macro 1"), PW_MACRO_ROW("Macro 2"), PW_MACRO_ROW("Macro 3"),
    PW_MACRO_ROW("Macro 4"), PW_MACRO_ROW("Macro 5"), PW_MACRO_ROW("Macro 6"),
    PW_CONNECTION_ROWS(PW_SRC_ENV1 + 1, PW_DST_CUTOFF, 0.3f),
    PW_CONNECTION_ROWS(PW_SRC_LFO1 + 1, PW_DST_CUTOFF, 0.1f),
    PW_CONNECTION_ROWS(PW_SRC_LFO1, PW_DST_POSITION, 0.15f),
    PW_CONNECTION_ROWS(PW_SRC_LFO1 + 1, PW_DST_POSITION + 7, 0.15f),
    PW_CONNECTION_ROWS(PW_SRC_VELOCITY, PW_DST_CUTOFF, 0.05f),
    PW_CONNECTION_ROWS(PW_SRC_MACRO1, PW_DST_CUTOFF, 0.4f),
    PW_CONNECTION_ROWS(PW_SRC_MACRO1 + 1, PW_DST_POSITION, 0.5f),
    PW_CONNECTION_ROWS(PW_SRC_MACRO1 + 2, PW_DST_POSITION + 7, 0.5f),
    PW_CONNECTION_ROWS(PW_SRC_MACRO1 + 3, PW_DST_DRIVE, 0.6f),
    PW_CONNECTION_ROWS(PW_SRC_NONE, PW_DST_NONE, 0.0f),
    PW_CONNECTION_ROWS(PW_SRC_NONE, PW_DST_NONE, 0.0f),
    PW_CONNECTION_ROWS(PW_SRC_NONE, PW_DST_NONE, 0.0f),
    PW_CONNECTION_ROWS(PW_SRC_NONE, PW_DST_NONE, 0.0f),
    PW_CONNECTION_ROWS(PW_SRC_NONE, PW_DST_NONE, 0.0f),
    PW_CONNECTION_ROWS(PW_SRC_NONE, PW_DST_NONE, 0.0f),
    PW_CONNECTION_ROWS(PW_SRC_NONE, PW_DST_NONE, 0.0f),
    {"Mode",   0.0f, 2.0f, 1.0f, 0.0f, PW_NAME, modeNames},
    {"Glide",  0.0f, 1.0f, 0.01f, 0.0f, PW_TIME, nullptr},
    {"Glide on", 0.0f, 1.0f, 1.0f, 0.0f, PW_NAME, glideOnNames},
};
// clang-format on

// The points and the curve of each shape.
static const float lfoShapes[PW_LFO_USER][PW_LFO_POINTS + 1] = {
    {0.0f, 0.7f, 1.0f, 0.7f, 0.0f, -0.7f, -1.0f, -0.7f, 0.0f},         {-1.0f, -0.5f, 0.0f, 0.5f, 1.0f, 0.5f, 0.0f, -0.5f, 0.0f},
    {-1.0f, -0.72f, -0.42f, -0.14f, 0.14f, 0.42f, 0.72f, 1.0f, 0.0f},  {-0.6f, 0.8f, -0.2f, 0.4f, -0.8f, 1.0f, 0.0f, -0.4f, 1.0f},
    {1.0f, 0.2f, -0.28f, -0.56f, -0.74f, -0.86f, -0.94f, -1.0f, 0.0f}, {1.0f, 1.0f, 1.0f, 1.0f, -1.0f, -1.0f, -1.0f, -1.0f, 1.0f},
};

// Parameters with a CC, in the order of the numbers.
struct ControlChangeGroup {
    uint8_t cc;
    uint8_t count;
    uint8_t params[6];
};
#define PW_CC_OSC_PARAMS(osc)                                                                                                              \
    {osc * PW_OSC_PARAM_COUNT + PW_POSITION, osc * PW_OSC_PARAM_COUNT + PW_LEVEL,  osc * PW_OSC_PARAM_COUNT + PW_WARP_AMOUNT,               \
     osc * PW_OSC_PARAM_COUNT + PW_PAN,      osc * PW_OSC_PARAM_COUNT + PW_DETUNE, osc * PW_OSC_PARAM_COUNT + PW_WIDTH}
#define PW_CC_ENV_PARAMS(env)                                                                                                              \
    {PW_ENVS + env * PW_ENV_PARAM_COUNT + PW_ATTACK, PW_ENVS + env * PW_ENV_PARAM_COUNT + PW_DECAY,                                        \
     PW_ENVS + env * PW_ENV_PARAM_COUNT + PW_SUSTAIN, PW_ENVS + env * PW_ENV_PARAM_COUNT + PW_RELEASE}
static const ControlChangeGroup ccGroups[] = {
    {PW_CC_GLIDE, 1, {PW_GLIDE}},
    {PW_CC_MODE, 1, {PW_MODE}},
    {PW_CC_MACRO, 6, {PW_MACRO, PW_MACRO + 1, PW_MACRO + 2, PW_MACRO + 3, PW_MACRO + 4, PW_MACRO + 5}},
    {PW_CC_OSC_A, 6, PW_CC_OSC_PARAMS(0)},
    {PW_CC_OSC_B, 6, PW_CC_OSC_PARAMS(1)},
    {PW_CC_FILTER, 5, {PW_CUTOFF, PW_RESO, PW_DRIVE, PW_KEY_TRACK, PW_FILTER_MIX}},
    {PW_CC_MIX, 3, {PW_SUB, PW_NOISE, PW_VOLUME}},
    {PW_CC_ENV1, 4, PW_CC_ENV_PARAMS(0)},
    {PW_CC_ENV2, 4, PW_CC_ENV_PARAMS(1)},
    {PW_CC_ENV3, 4, PW_CC_ENV_PARAMS(2)},
    {PW_CC_LFO_RATE, 3, {PW_LFOS + PW_LFO_RATE, PW_LFOS + PW_LFO_PARAM_COUNT + PW_LFO_RATE, PW_LFOS + 2 * PW_LFO_PARAM_COUNT + PW_LFO_RATE}},
};

// -1 when the CC is not used.
static int paramOfCc(int cc) {
    for (const ControlChangeGroup& group : ccGroups) {
        if (cc >= group.cc && cc < group.cc + group.count) {
            return group.params[cc - group.cc];
        }
    }
    return -1;
}

static int ccOfParam(int paramId) {
    for (const ControlChangeGroup& group : ccGroups) {
        for (int i = 0; i < group.count; i++) {
            if (group.params[i] == paramId) {
                return group.cc + i;
            }
        }
    }
    return -1;
}

static constexpr float kPitchBendRange = 2.0f;
// For one beat per second.
static constexpr float kBeatsPerBlock = BLOCK_SIZE * PREENFM_FREQUENCY_INVERSED;

// CPU costs in 1/100 %, measured on the device with the console command "stats".
// The other engines are not counted.
static constexpr int kBudget = 8500;
static constexpr int kIdleCost = 480;
static constexpr int kReverbCost = 1000;
static constexpr int kVoiceCost = 150;
// Added when the filter mix is not 100 %.
static constexpr int kDryCost = 36;
// Added for each oscillator that is computed, then for each of its copies.
static constexpr int kOscCost = 14;
static constexpr int kCopyCost = 36;
// Added to each copy, by warp.
static const uint8_t warpCost[] = {0, 1, 7, 3, 7, 0, 15};
// By type of Fx2, for each instrument.
static const uint16_t fx2Cost[] = {0, 360, 240, 310, 300, 250, 220, 440, 140, 230, 270, 350, 340, 430};

PreenWaveEngine::VoiceUse PreenWaveEngine::use_[MAX_NUMBER_OF_VOICES];
uint32_t PreenWaveEngine::nextOrder_ = 0;
PreenWaveEngine::MpeChannel PreenWaveEngine::mpe_[16];
PreenWaveEngine* PreenWaveEngine::instances_[NUMBER_OF_TIMBRES];

// The highest cost for an unknown type.
template <int N> static int costOf(const uint16_t (&costs)[N], float type) {
    const int t = (int)type;
    if (t >= 0 && t < N) {
        return costs[t];
    }
    int highest = 0;
    for (int i = 0; i < N; i++) {
        highest = costs[i] > highest ? costs[i] : highest;
    }
    return highest;
}

static float clampf(float value, float minValue, float maxValue) {
    if (value < minValue) {
        return minValue;
    }
    if (value > maxValue) {
        return maxValue;
    }
    return value;
}

PreenWaveEngine::PreenWaveEngine()
    : timbre_(nullptr), synthState_(nullptr), timbreNumber_(0), targets_(0), blocksSinceStep_(0), clockRuns_(false), mode_(PW_POLY),
      lastFrequency_(0.0f), heldCount_(0) {
}

void PreenWaveEngine::init(Timbre* timbre, SynthState* synthState) {
    timbre_ = timbre;
    synthState_ = synthState;
    timbreNumber_ = timbre->getTimbreNumber();
    instances_[timbreNumber_] = this;
    memset(&patch_, 0, sizeof(patch_));
    patch_.beatsPerBlock = 2.0f * kBeatsPerBlock; // 120 BPM
    initNewPreset();
    updatePatch();
    memset(use_, 0, sizeof(use_));
    memset(mpe_, 0, sizeof(mpe_));
}

void PreenWaveEngine::initNewPreset() {
    for (int i = 0; i < PW_PARAM_COUNT; i++) {
        params_.value[i] = preenWaveParamInfo[i].init;
    }
    memset(params_.file, 0, sizeof(params_.file));
    afterNewParamsLoad();
}

const char* const* PreenWaveEngine::getRandomizerNames() const {
    static const char* const names[] = {"Oscs", "Envelope", "Filter", "Modul"};
    return names;
}

// Keeps the value in the range and on a step of the parameter.
void PreenWaveEngine::setRandomParam(int paramId, float value) {
    const PreenWaveParamInfo& info = preenWaveParamInfo[paramId];
    value = info.min + roundf((value - info.min) / info.step) * info.step;
    params_.value[paramId] = value < info.min ? info.min : (value > info.max ? info.max : value);
}

void PreenWaveEngine::randomizeOscillators(int amount) {
    static const int8_t semitones[] = {0, 0, 7, 5, -5, 3, 4, 10};
    for (int osc = 0; osc < 2; osc++) {
        setRandomParam(oscParam(osc, PW_TABLE), getRandomInt(PW_FACTORY_TABLES));
        setRandomParam(oscParam(osc, PW_POSITION), getRandomFloat(0.0f, 1.0f));
        setRandomParam(oscParam(osc, PW_LEVEL), osc == 0 ? getRandomFloat(0.5f, 0.8f) : getRandomFloat(0.2f, 0.6f));

        // FM costs the most: only at the highest amount.
        int warp = PW_WARP_OFF;
        if (getRandomInt(4) < amount) {
            warp = getRandomBetween(PW_WARP_SYNC, amount == 3 ? PW_WARP_FM : (amount == 2 ? PW_WARP_QUANT : PW_WARP_PWM));
        }
        setRandomParam(oscParam(osc, PW_WARP), warp);
        setRandomParam(oscParam(osc, PW_WARP_AMOUNT), getRandomFloat(0.1f, 0.3f + 0.2f * amount));

        setRandomParam(oscParam(osc, PW_PAN), getRandomFloat(-0.1f, 0.1f) * amount);
        setRandomParam(oscParam(osc, PW_UNISON), getRandomBetween(1, osc == 0 ? 2 + amount : 1 + amount));
        setRandomParam(oscParam(osc, PW_DETUNE), getRandomFloat(0.05f, 0.15f * amount));
        setRandomParam(oscParam(osc, PW_WIDTH), getRandomFloat(0.4f, 1.0f));

        // A gives the note.
        setRandomParam(oscParam(osc, PW_OCTAVE), osc == 0 ? 0 : getRandomBetween(-1, 1));
        setRandomParam(oscParam(osc, PW_SEMI), osc == 0 || amount == 1 ? 0 : semitones[getRandomInt(amount == 2 ? 4 : 8)]);
        setRandomParam(oscParam(osc, PW_FINE), osc == 0 ? 0 : getRandomBetween(-4, 4) * amount);
    }
    setRandomParam(PW_SUB, getRandomFloat(0.0f, 0.4f));
    setRandomParam(PW_SUB_WAVE, getRandomInt(3));
    setRandomParam(PW_NOISE, getRandomInt(3) == 0 ? getRandomFloat(0.0f, 0.08f * amount) : 0.0f);
}

void PreenWaveEngine::randomizeEnvelopes(int type) {
    // Low and high value of attack, decay, sustain, release and curve.
    static const float ranges[3][5][2] = {
        {{0.0f, 0.1f}, {0.25f, 0.5f}, {0.0f, 0.3f}, {0.15f, 0.4f}, {0.0f, 0.0f}},
        {{0.3f, 0.5f}, {0.4f, 0.7f}, {0.6f, 1.0f}, {0.45f, 0.7f}, {0.0f, 0.0f}},
        {{0.0f, 0.5f}, {0.2f, 0.7f}, {0.0f, 1.0f}, {0.1f, 0.6f}, {-0.5f, 0.5f}},
    };
    for (int env = 0; env < 3; env++) {
        for (int i = PW_ATTACK; i <= PW_ENV_CURVE; i++) {
            const float* range = ranges[type - 1][i];
            setRandomParam(envParam(env, i), getRandomFloat(range[0], range[1]));
        }
    }
}

void PreenWaveEngine::randomizeFilter(int amount) {
    int type = getRandomInt(2);
    if (amount >= 2 && getRandomInt(3) == 0) {
        type = getRandomBetween(PW_BAND, amount == 2 ? PW_BAND : PW_NOTCH);
    }
    // The low end keeps the sound audible, also the high end of High.
    float low = 0.6f - 0.08f * amount;
    float high = 0.75f + 0.08f * amount;
    if (type == PW_HIGH) {
        low = 0.1f;
        high = 0.45f;
    } else if (type == PW_BAND) {
        high = 0.7f;
    }
    setRandomParam(PW_FILTER_TYPE, type);
    setRandomParam(PW_CUTOFF, getRandomFloat(low, high));
    setRandomParam(PW_RESO, getRandomFloat(0.1f * (amount - 1), 0.25f * amount));
    setRandomParam(PW_DRIVE, getRandomFloat(0.1f * (amount - 1), 0.2f * amount));
    setRandomParam(PW_KEY_TRACK, getRandomFloat(0.0f, 0.5f));
    setRandomParam(PW_FILTER_MIX, 1.0f);
}

void PreenWaveEngine::randomizeModulation(int amount) {
    for (int i = 0; i < 3; i++) {
        const int shape = getRandomInt(amount == 1 ? PW_LFO_RAMP + 1 : PW_LFO_USER);
        setRandomParam(lfoParam(i, PW_LFO_SHAPE), shape);
        for (int p = 0; p < PW_LFO_POINTS; p++) {
            params_.value[lfoParam(i, PW_LFO_POINT + p)] = lfoShapes[shape][p];
        }
        params_.value[lfoParam(i, PW_LFO_CURVE)] = lfoShapes[shape][PW_LFO_POINTS];
        setRandomParam(lfoParam(i, PW_LFO_RATE), getRandomInt(5 + amount));
        setRandomParam(lfoParam(i, PW_LFO_MODE), getRandomInt(4) == 0 ? PW_LFO_RETRIG : PW_LFO_FREE);
    }

    // The connections of the macros, the velocity and the controllers stay.
    int free[PW_CONNECTIONS];
    int freeCount = 0;
    for (int slot = 0; slot < PW_CONNECTIONS; slot++) {
        const int source = (int)params_.value[connectionParam(slot, PW_SOURCE)];
        if (source < PW_SRC_MACRO1) {
            for (int i = 0; i < PW_CONNECTION_PARAM_COUNT; i++) {
                params_.value[connectionParam(slot, i)] = 0.0f;
            }
            free[freeCount++] = slot;
        }
    }

    // The levels and the volume are not moved.
    static const uint8_t targets[] = {
        PW_DST_POSITION, PW_DST_POSITION + 7, PW_DST_CUTOFF, PW_DST_WARP, PW_DST_WARP + 7,
        PW_DST_PAN,      PW_DST_PAN + 7,      PW_DST_DETUNE, PW_DST_RESO, PW_DST_DRIVE,
    };
    const int count = freeCount < 1 + 2 * amount ? freeCount : 1 + 2 * amount;
    for (int i = 0; i < count; i++) {
        // First the envelope of the filter, then the LFOs and the envelopes 2 and 3.
        int source = PW_SRC_ENV1 + 1;
        int target = PW_DST_CUTOFF;
        float value = getRandomFloat(0.1f, 0.15f + 0.15f * amount);
        if (i > 0) {
            source = PW_SRC_ENV1 + 1 + getRandomInt(5);
            target = targets[getRandomInt(amount == 1 ? 3 : sizeof(targets))];
            value = getRandomFloat(0.05f, 0.15f + 0.15f * amount);
            // Downwards, the cutoff could close the filter.
            if (target != PW_DST_CUTOFF && getRandomInt(2) == 0) {
                value = -value;
            } else if (target == PW_DST_CUTOFF) {
                value *= 0.4f;
            }
        }
        setRandomParam(connectionParam(free[i], PW_SOURCE), source);
        setRandomParam(connectionParam(free[i], PW_TARGET), target);
        setRandomParam(connectionParam(free[i], PW_AMOUNT), value);
    }
}

void PreenWaveEngine::randomizePreset(int operatorRandom, int envelopeTypeRandom, int imRandom, int modulationRandom) {
    if (operatorRandom > 0) {
        randomizeOscillators(operatorRandom);
    }
    if (envelopeTypeRandom > 0) {
        randomizeEnvelopes(envelopeTypeRandom);
    }
    if (imRandom > 0) {
        randomizeFilter(imRandom);
    }
    if (modulationRandom > 0) {
        randomizeModulation(modulationRandom);
    }
    patchMemoryChanged();
}

void PreenWaveEngine::afterNewParamsLoad() {
    patchMemoryChanged();
}

void PreenWaveEngine::patchMemoryChanged() {
    findTable(0);
    findTable(1);
    patchChanged_ = true;
}

const char* PreenWaveEngine::wantedFile(int timbre, int osc) {
    const PreenWaveEngine* e = instances_[timbre];
    if (e == nullptr || e->synthState_->mixerState_.instrumentState_[timbre].engine != SYNTH_ENGINE_PREENWAVE ||
        (int)e->params_.value[oscParam(osc, PW_TABLE)] != PW_FACTORY_TABLES || e->params_.file[osc][0] == 0) {
        return nullptr;
    }
    return e->params_.file[osc];
}

// From the main loop, and from the audio interrupt when the table is chosen by
// MIDI: the state and the table must match.
void PreenWaveEngine::findTable(int osc) {
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    const int16_t* table = nullptr;
    PreenWaveFileState state = PW_FILE_READY;
    if ((int)params_.value[oscParam(osc, PW_TABLE)] == PW_FACTORY_TABLES) {
        state = preenWaveFindFile(params_.file[osc], &table);
    }
    if (state != fileState_[osc] || table != fileTable_[osc]) {
        fileTable_[osc] = table;
        fileState_[osc] = state;
        patchChanged_ = true;
    }
    __set_PRIMASK(primask);
}

void PreenWaveEngine::findTables() {
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        for (int o = 0; o < 2; o++) {
            if (wantedFile(t, o) != nullptr) {
                instances_[t]->findTable(o);
            }
        }
    }
}

void PreenWaveEngine::setFile(int osc, const char* name) {
    char file[PW_FILE_NAME_SIZE] = {0};
    strncpy(file, name, PW_FILE_NAME_LENGTH);
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    memcpy(params_.file[osc], file, sizeof(file));
    __set_PRIMASK(primask);
    findTable(osc);
}

uint8_t* PreenWaveEngine::getPatchMemory() {
    return (uint8_t*)&params_;
}

void PreenWaveEngine::updatePatch() {
    patchChanged_ = false;
    const float* v = params_.value;

    int connections = 0;
    uint32_t targets = 0;
    for (int i = 0; i < PW_CONNECTIONS; i++) {
        const float* p = v + connectionParam(i, 0);
        if ((int)p[PW_SOURCE] == PW_SRC_NONE || (int)p[PW_TARGET] == PW_DST_NONE || p[PW_AMOUNT] == 0.0f) {
            continue;
        }
        PreenWaveConnection& c = patch_.connection[connections++];
        c.slot = (uint8_t)i;
        c.source = (uint8_t)p[PW_SOURCE];
        c.dest = (uint8_t)p[PW_TARGET];
        c.amount = p[PW_AMOUNT];
        c.smooth = preenWaveBlockCoef(4.0f * p[PW_SMOOTH] * p[PW_SMOOTH]);
        targets |= 1u << c.dest;
    }
    patch_.connections = connections;
    targets_ = targets;

    for (int o = 0; o < 2; o++) {
        const float* p = v + oscParam(o, 0);
        PreenWaveOscPatch& osc = patch_.osc[o];
        const int table = (int)p[PW_TABLE];
        const PreenWaveFileState state = table < PW_FACTORY_TABLES ? PW_FILE_READY : fileState_[o];
        const int factory = table < PW_FACTORY_TABLES ? table : 0;
        const int16_t* wanted = preenWaveFactoryTable(factory);
        const int16_t* wantedLow = preenWaveFactoryLowTable(factory);
        if (table == PW_FACTORY_TABLES && state == PW_FILE_READY && fileTable_[o] != nullptr) {
            wanted = fileTable_[o];
            wantedLow = nullptr;
        }
        // The old table fades in one block, then the new one starts.
        if (osc.table != nullptr && !osc.silent && (osc.table != wanted || state == PW_FILE_LOADING)) {
            osc.silent = true;
            patchChanged_ = true;
        } else {
            osc.table = wanted;
            osc.lowTable = wantedLow;
            osc.silent = state == PW_FILE_LOADING;
        }
        osc.active = isActive(o);
        osc.positionKnob = p[PW_POSITION];
        osc.level = p[PW_LEVEL];
        osc.warp = (int)p[PW_WARP];
        osc.warpKnob = p[PW_WARP_AMOUNT];
        osc.pan = p[PW_PAN];
        osc.detune = p[PW_DETUNE];
        osc.width = p[PW_WIDTH];
        osc.widthMoves = isTarget(oscDest(o, PW_DST_WIDTH));
        osc.ratio = powf(2.0f, p[PW_OCTAVE] + (p[PW_SEMI] + p[PW_FINE] * 0.01f) * (1.0f / 12.0f));
    }
    patch_.sub = v[PW_SUB];
    patch_.subWave = (int)v[PW_SUB_WAVE];
    patch_.noise = v[PW_NOISE];
    patch_.filterType = (int)v[PW_FILTER_TYPE];
    patch_.cutoff = v[PW_CUTOFF];
    patch_.reso = v[PW_RESO];
    patch_.drive = v[PW_DRIVE];
    patch_.keyTrack = v[PW_KEY_TRACK];
    patch_.filterMix = v[PW_FILTER_MIX];
    patch_.volume = v[PW_VOLUME];

    for (int i = 0; i < 3; i++) {
        preenWaveSetEnvelope(patch_.env[i], v + envParam(i, 0));
        preenWaveSetLfo(patch_.lfo[i], v + lfoParam(i, 0));
    }
    memcpy(patch_.macro, v + PW_MACRO, sizeof(patch_.macro));
}

void PreenWaveEngine::bindVoice(Voice* voice) {
    voice->bindTimbre(timbre_);
    takeVoiceMemory(voice->slot(), SYNTH_ENGINE_PREENWAVE);
    memset(&voiceState(voice->slot()), 0, sizeof(PreenWaveVoice));
    use_[voice->slot()].owner = nullptr;
}

// An oscillator with no level is not computed, except to modulate the other one.
bool PreenWaveEngine::isActive(int osc) const {
    return params_.value[oscParam(osc, PW_LEVEL)] > 0.0f || isTarget(oscDest(osc, PW_DST_LEVEL)) ||
           (int)params_.value[oscParam(1 - osc, PW_WARP)] == PW_WARP_FM;
}

int PreenWaveEngine::voiceCost(int copiesA, int copiesB) const {
    int cost = kVoiceCost;
    if (params_.value[PW_FILTER_MIX] < 1.0f || isTarget(PW_DST_MIX)) {
        cost += kDryCost;
    }
    if (isActive(0)) {
        cost += kOscCost + copiesA * (kCopyCost + warpCost[(int)params_.value[oscParam(0, PW_WARP)]]);
    }
    if (isActive(1)) {
        cost += kOscCost + copiesB * (kCopyCost + warpCost[(int)params_.value[oscParam(1, PW_WARP)]]);
    }
    return cost;
}

// What does not depend on the voices.
int PreenWaveEngine::fixedCost() const {
    int cost = kIdleCost;
    bool reverb = false;
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        const Timbre* timbre = synthState_->getTimbre(t);
        if (timbre->maxVoices_ == 0) {
            continue;
        }
        const TimbreSharedParams& shared = timbre->sharedParams();
        cost += costOf(fx2Cost, shared.effect2.type);
        reverb = reverb || shared.reverbSend > 0.0f;
    }
    return reverb ? cost + kReverbCost : cost;
}

// Cost and number of the sounding voices, without those of `except`.
int PreenWaveEngine::voicesCost(const PreenWaveEngine* except, int& voices) const {
    int cost = 0;
    voices = 0;
    for (int v = 0; v < MAX_NUMBER_OF_VOICES; v++) {
        const PreenWaveEngine* owner = use_[v].owner;
        if (owner != nullptr && owner != except) {
            cost += owner->voiceCost(voiceState(v).copies[0], voiceState(v).copies[1]);
            voices++;
        }
    }
    return cost;
}

// How many voices of this cost the instrument can have if it stops all its notes.
int PreenWaveEngine::roomFor(int cost) const {
    int voices;
    const int left = kBudget - fixedCost() - voicesCost(this, voices);
    const int byCost = left > 0 ? left / cost : 0;
    const int byCount = PW_MAX_VOICES - voices;
    return byCost < byCount ? byCost : byCount;
}

// Fades the oldest notes of this instrument, released ones first, until a voice
// of this cost fits. Only called when roomFor() is at least 1.
bool PreenWaveEngine::makeRoom(int cost) {
    while (true) {
        int voices;
        const int used = fixedCost() + voicesCost(nullptr, voices);
        if (voices < PW_MAX_VOICES && used + cost <= kBudget) {
            return true;
        }
        Voice* oldest = nullptr;
        for (int v = 0; v < MAX_NUMBER_OF_VOICES; v++) {
            if (use_[v].owner != this) {
                continue;
            }
            Voice* voice = timbre_->voices_[v];
            if (oldest == nullptr || (voice->isReleased() && !oldest->isReleased()) ||
                (voice->isReleased() == oldest->isReleased() && use_[v].order < use_[oldest->slot()].order)) {
                oldest = voice;
            }
        }
        if (oldest == nullptr) {
            return false;
        }
        fadeVoice(oldest);
    }
}

// A heavier effect or warp was chosen while notes are held: the oldest PreenWave
// note of any instrument goes, one per block, until the budget is respected.
void PreenWaveEngine::keepBudget() {
    int voices;
    if (fixedCost() + voicesCost(nullptr, voices) <= kBudget) {
        return;
    }
    int oldest = -1;
    for (int v = 0; v < MAX_NUMBER_OF_VOICES; v++) {
        if (use_[v].owner != nullptr && (oldest == -1 || use_[v].order < use_[oldest].order)) {
            oldest = v;
        }
    }
    if (oldest != -1) {
        fadeVoice(timbre_->voices_[oldest]);
    }
}

const PreenWaveVoice* PreenWaveEngine::lastVoice() const {
    int last = -1;
    for (int v = 0; v < MAX_NUMBER_OF_VOICES; v++) {
        if (use_[v].owner == this && (last == -1 || use_[v].order > use_[last].order)) {
            last = v;
        }
    }
    return last == -1 ? nullptr : &voiceState(last);
}

void PreenWaveEngine::fadeVoice(Voice* voice) {
    preenWaveFade(voiceState(voice->slot()));
    use_[voice->slot()].owner = nullptr;
    // Timbre::allocateVoice() takes it first if it needs a voice.
    voice->released_ = true;
}

float PreenWaveEngine::noteFrequency(int note) const {
    return timbre_->mixerState_->instrumentState_[timbreNumber_].scaleFrequencies[note];
}

void PreenWaveEngine::copyMpe(int slot) {
    if (use_[slot].channel >= 0) {
        const MpeChannel& mpe = mpe_[use_[slot].channel];
        voiceState(slot).pressure = mpe.pressure;
        voiceState(slot).bend = mpe.bend;
        voiceState(slot).slide = mpe.slide;
    }
}

void PreenWaveEngine::startVoice(Voice* voice, int note, int velocity) {
    // Timbre can give a voice that still sounds: its last sample is brought to 0
    // under the new note, or it would click.
    VoiceUse& use = use_[voice->slot()];
    const bool sounding = voice->isPlaying() && voiceState(voice->slot()).started;
    const float* last = voice->getSampleBlock() + (BLOCK_SIZE - 1) * 2;
    use.tailLeft = sounding ? last[0] : 0.0f;
    use.tailRight = sounding ? last[1] : 0.0f;
    use.owner = this;
    use.order = nextOrder_++;

    voice->resetVoiceState();

    const float frequency = noteFrequency(note);
    const float gain = (float)velocity * (1.0f / 127.0f);
    preenWaveStart(voiceState(voice->slot()), frequency * PREENFM_FREQUENCY_INVERSED, gain, (note - 60) * (1.0f / 60.0f),
                   (int)params_.value[oscParam(0, PW_UNISON)], (int)params_.value[oscParam(1, PW_UNISON)]);
    copyMpe(voice->slot());

    voice->note_ = (char)note;
    voice->midiVelocity_ = (char)velocity;
    voice->fxNoteTrigger_ = 1;
    voice->noteFrequency_ = frequency;
    voice->velocity_ = gain;
    voice->index_ = timbre_->voiceIndex_++;
    voice->playing_ = true;
    voice->released_ = false;
    voice->isFullOfZero_ = false;
    voice->holdedByPedal_ = false;
}

void PreenWaveEngine::releaseVoice(Voice* voice) {
    if (!voice->isPlaying()) {
        return;
    }
    preenWaveRelease(voiceState(voice->slot()));
    voice->released_ = true;
}

void PreenWaveEngine::noteOn(char note, char velocity) {
    playNote(note & 0x7f, velocity, -1);
}

void PreenWaveEngine::playNote(int note, int velocity, int channel) {
    if (timbre_->maxVoices_ == 0) {
        return;
    }
    applyMode();
    const bool tied = heldCount_ > 0;
    holdNote(note, velocity, channel);
    if (mode_ != PW_POLY && monoVoice() != nullptr) {
        playMono(note, velocity, channel, tied);
        return;
    }

    // No room at all: the held notes are kept, and the new one does not play.
    const int cost = voiceCost((int)params_.value[oscParam(0, PW_UNISON)], (int)params_.value[oscParam(1, PW_UNISON)]);
    if (roomFor(cost) < 1 || !makeRoom(cost)) {
        return;
    }
    const int voiceToUse = timbre_->allocateVoice(note);
    if (voiceToUse == -1) {
        return;
    }
    timbre_->clearMpeMapping(voiceToUse);
    use_[voiceToUse].channel = (int8_t)channel;
    const float from = lastFrequency_;
    startVoice(timbre_->voices_[voiceToUse], note, velocity);
    startGlide(timbre_->voices_[voiceToUse], from, tied);

    timbre_->lastPlayedNote_ = voiceToUse;
    if (note <= timbre_->lowerNote_ || timbre_->lowerNoteReleased_) {
        timbre_->lowerNote_ = note;
        timbre_->lowerNoteReleased_ = false;
        timbre_->lowerNoteFrequency_ = timbre_->voices_[voiceToUse]->getNoteFrequency();
    }
}

// From the audio interrupt: the notes of another mode would never stop.
void PreenWaveEngine::applyMode() {
    const int mode = (int)params_.value[PW_MODE];
    if (likely(mode == mode_)) {
        return;
    }
    mode_ = mode;
    heldCount_ = 0;
    for (int k = 0; k < (int)timbre_->numberOfVoices_; k++) {
        Voice* voice = timbre_->voices_[timbre_->voiceNumber_[k]];
        if (voice->isPlaying() && !voice->isReleased()) {
            voice->setHoldedByPedal(false);
            releaseVoice(voice);
        }
    }
}

// The last voice of the instrument that sounds, or nullptr.
Voice* PreenWaveEngine::monoVoice() const {
    Voice* last = nullptr;
    for (int k = 0; k < (int)timbre_->numberOfVoices_; k++) {
        Voice* voice = timbre_->voices_[timbre_->voiceNumber_[k]];
        if (use_[voice->slot()].owner == this && (last == nullptr || use_[voice->slot()].order > use_[last->slot()].order)) {
            last = voice;
        }
    }
    return last;
}

// The next note of the voice that sounds.
void PreenWaveEngine::playMono(int note, int velocity, int channel, bool tied) {
    Voice* voice = monoVoice();
    const int slot = voice->slot();
    const PreenWaveVoice& state = voiceState(slot);
    const float from = state.frequency * powf(2.0f, state.glide);
    if (mode_ == PW_LEGATO && tied && !voice->isReleased()) {
        moveVoice(voice, note, channel);
    } else {
        timbre_->clearMpeMapping(slot);
        use_[slot].channel = (int8_t)channel;
        startVoice(voice, note, velocity);
    }
    startGlide(voice, from, tied);
}

// Another note, without a new attack.
void PreenWaveEngine::moveVoice(Voice* voice, int note, int channel) {
    const int slot = voice->slot();
    timbre_->clearMpeMapping(slot);
    use_[slot].channel = (int8_t)channel;
    copyMpe(slot);
    voice->note_ = (char)note;
    voice->noteFrequency_ = noteFrequency(note);
    voice->holdedByPedal_ = false;
    voiceState(slot).frequency = voice->noteFrequency_ * PREENFM_FREQUENCY_INVERSED;
    voiceState(slot).note = (note - 60) * (1.0f / 60.0f);
}

// `tied`: another key was down.
void PreenWaveEngine::startGlide(Voice* voice, float from, bool tied) {
    PreenWaveVoice& state = voiceState(voice->slot());
    const float time = params_.value[PW_GLIDE];
    const bool wanted = from > 0.0f && (tied || (int)params_.value[PW_GLIDE_ON] == PW_GLIDE_ALWAYS);
    preenWaveGlide(state, from, wanted ? 8.0f * time * time * time : 0.0f);
    lastFrequency_ = state.frequency;
}

void PreenWaveEngine::holdNote(int note, int velocity, int channel) {
    dropNote(note, channel);
    if (heldCount_ == kMaxHeld) {
        heldCount_--;
        memmove(held_, held_ + 1, heldCount_ * sizeof(HeldNote));
    }
    held_[heldCount_++] = {(uint8_t)note, (uint8_t)velocity, (int8_t)channel};
}

// True when it was the last key.
bool PreenWaveEngine::dropNote(int note, int channel) {
    for (int i = 0; i < heldCount_; i++) {
        if (held_[i].note == note && (channel < 0 || held_[i].channel == channel)) {
            heldCount_--;
            memmove(held_ + i, held_ + i + 1, (heldCount_ - i) * sizeof(HeldNote));
            return i == heldCount_;
        }
    }
    return false;
}

void PreenWaveEngine::noteOff(char note) {
    stopNote(note, -1);
}

void PreenWaveEngine::stopNote(int note, int channel) {
    if (note == timbre_->lowerNote_) {
        timbre_->lowerNoteReleased_ = true;
    }

    const bool wasLast = dropNote(note, channel);
    if (mode_ != PW_POLY && heldCount_ > 0) {
        // Back to the key still down.
        if (wasLast && monoVoice() != nullptr) {
            const HeldNote& back = held_[heldCount_ - 1];
            playMono(back.note, back.velocity, back.channel, true);
        }
        return;
    }

    for (int k = 0; k < (int)timbre_->numberOfVoices_; k++) {
        Voice* voice = timbre_->voices_[timbre_->voiceNumber_[k]];
        if (!voice->isPlaying() || voice->isReleased()) {
            continue;
        }
        if (voice->getNote() == note && (channel < 0 || use_[voice->slot()].channel == channel)) {
            if (timbre_->holdPedal_) {
                voice->setHoldedByPedal(true);
            } else {
                releaseVoice(voice);
            }
        }
    }
}

void PreenWaveEngine::silence(Voice* voice) {
    voice->resetVoiceState();
    use_[voice->slot()].owner = nullptr;
}

// The next ones are not for a key: all the notes off, or a voice taken.
void PreenWaveEngine::killVoice(Voice* voice) {
    heldCount_ = 0;
    silence(voice);
}

void PreenWaveEngine::noteOffVoice(Voice* voice) {
    if (!voice->isHoldedByPedal()) {
        heldCount_ = 0;
    }
    releaseVoice(voice);
}

void PreenWaveEngine::noteOffVoiceQuick(Voice* voice) {
    killVoice(voice);
}

void PreenWaveEngine::noteOnMpe(uint8_t channel, uint8_t note, uint8_t velocity) {
    playNote(note & 0x7f, velocity, channel & 15);
}

void PreenWaveEngine::noteOffMpe(uint8_t channel, uint8_t note, uint8_t velocity) {
    (void)velocity;
    stopNote(note, channel & 15);
}

// One block of the way, about 20 ms for all of it.
static inline float towardsKnob(float value, float knob) {
    const float way = knob - value;
    return fabsf(way) < 0.0005f ? knob : value + way * 0.1f;
}

// Also called when no note is played.
void PreenWaveEngine::prepareBlock() {
    applyMode();
    if (patchChanged_) {
        updatePatch();
    }
    for (PreenWaveOscPatch& osc : patch_.osc) {
        osc.position = towardsKnob(osc.position, osc.positionKnob);
        osc.warpAmount = towardsKnob(osc.warpAmount, osc.warpKnob);
    }
    preenWaveMoveLfos(patch_);
    blocksSinceStep_++;
}

uint8_t PreenWaveEngine::voicesNextBlock() {
    keepBudget();
    uint8_t playing = 0;
    for (int k = 0; k < (int)timbre_->numberOfVoices_; k++) {
        Voice* voice = timbre_->voices_[timbre_->voiceNumber_[k]];
        if (!voice->isPlaying()) {
            voice->emptyBuffer();
            continue;
        }
        if (preenWaveRender(voiceState(voice->slot()), patch_, voice->getSampleBlock())) {
            playing++;
        } else {
            silence(voice);
        }

        VoiceUse& use = use_[voice->slot()];
        if (unlikely(use.tailLeft != 0.0f || use.tailRight != 0.0f)) {
            float* out = voice->getSampleBlock();
            for (int s = 0; s < BLOCK_SIZE; s++) {
                const float gain = 1.0f - (s + 1) * (1.0f / BLOCK_SIZE);
                *out++ += use.tailLeft * gain;
                *out++ += use.tailRight * gain;
            }
            use.tailLeft = 0.0f;
            use.tailRight = 0.0f;
        }
    }
    return playing;
}

void PreenWaveEngine::engineParamChanged(int paramId, int context, float oldValue, float newValue) {
    (void)context;
    (void)oldValue;
    if (paramId < 0 || paramId >= PW_PARAM_COUNT) {
        return;
    }
    params_.value[paramId] = clampf(newValue, preenWaveParamInfo[paramId].min, preenWaveParamInfo[paramId].max);
    if (paramId >= PW_LFOS && paramId < PW_MACRO) {
        float* lfo = params_.value + lfoParam((paramId - PW_LFOS) / PW_LFO_PARAM_COUNT, 0);
        const int param = (paramId - PW_LFOS) % PW_LFO_PARAM_COUNT;
        if (param >= PW_LFO_POINT) {
            lfo[PW_LFO_SHAPE] = PW_LFO_USER;
        } else if (param == PW_LFO_SHAPE && (int)lfo[PW_LFO_SHAPE] < PW_LFO_USER) {
            const float* shape = lfoShapes[(int)lfo[PW_LFO_SHAPE]];
            memcpy(lfo + PW_LFO_POINT, shape, PW_LFO_POINTS * sizeof(float));
            lfo[PW_LFO_CURVE] = shape[PW_LFO_POINTS];
        }
    }
    if (paramId == oscParam(0, PW_TABLE) || paramId == oscParam(1, PW_TABLE)) {
        findTable(paramId / PW_OSC_PARAM_COUNT);
    }
    patchChanged_ = true;
}

// In the audio interrupt. The message is not sent back.
void PreenWaveEngine::setParamFromMidi(int paramId, float value) {
    const float oldValue = params_.value[paramId];
    const float newValue = clampf(value, preenWaveParamInfo[paramId].min, preenWaveParamInfo[paramId].max);
    if (newValue != oldValue) {
        synthState_->propagateNewEngineParamValueFromExternal(timbreNumber_, paramId, 0, oldValue, newValue);
    }
}

// On the steps of the encoder.
bool PreenWaveEngine::setParamFromCc(int paramId, int ccValue) {
    if (paramId < 0) {
        return false;
    }
    const PreenWaveParamInfo& info = preenWaveParamInfo[paramId];
    setParamFromMidi(paramId, info.min + roundf(ccValue * INV127 * (info.max - info.min) / info.step) * info.step);
    return true;
}

bool PreenWaveEngine::midiParamFeedback(int paramId, int context, float newValue, MidiParamMessage& out) const {
    if (context != 0 || paramId < 0 || paramId >= PW_PARAM_COUNT) {
        return false;
    }
    const PreenWaveParamInfo& info = preenWaveParamInfo[paramId];
    const int mode = (int)synthState_->fullState_.midiConfigValue[MIDICONFIG_SENDS];
    if (mode == 1) {
        const int cc = ccOfParam(paramId);
        if (cc == -1) {
            return false;
        }
        out.isNrpn = false;
        out.cc = (uint8_t)cc;
        out.ccValue = (uint8_t)((newValue - info.min) / (info.max - info.min) * 127.0f + 0.5f);
        return true;
    }
    if (mode != 2) {
        return false;
    }
    out.isNrpn = true;
    out.nrpn = (uint16_t)paramId;
    if (info.step >= 1.0f) {
        out.nrpnValue = (uint16_t)(newValue - info.min + 0.5f);
    } else if (info.min < 0.0f) {
        out.nrpnValue = (uint16_t)(8192.0f + newValue / info.max * 8191.0f + 0.5f);
    } else {
        out.nrpnValue = (uint16_t)(newValue / info.max * 16383.0f + 0.5f);
    }
    return true;
}

bool PreenWaveEngine::midiData(int timbre, const MidiData& data) {
    (void)timbre;
    const float bend = ((int)data.nrpnValue - 8192) * (1.0f / 8192.0f);
    switch (data.type) {
    case MIDI_DATA_CC:
        if (data.cc == CC_MODWHEEL) {
            setMatrixSource(MATRIX_SOURCE_MODWHEEL, data.ccValue * INV127);
            return true;
        }
        if (data.cc == CC_MPE_SLIDE_CC74) {
            if (!(synthState_->mixerState_.MPE_inst1_ > 0) || timbreNumber_ != 0) {
                setMatrixSource(MATRIX_SOURCE_MPESLIDE, data.ccValue * INV127);
            }
            return true;
        }
        return setParamFromCc(paramOfCc(data.cc), data.ccValue);
    case MIDI_DATA_USER_CC:
        for (int i = 0; i < 4; i++) {
            if (synthState_->mixerState_.userCC_[i] == data.cc) {
                return setParamFromCc(PW_MACRO + i, data.ccValue);
            }
        }
        return false;
    case MIDI_DATA_NRPN: {
        if (data.nrpnParam >= PW_PARAM_COUNT) {
            return false;
        }
        const PreenWaveParamInfo& info = preenWaveParamInfo[data.nrpnParam];
        float value;
        if (info.step >= 1.0f) {
            value = info.min + (float)data.nrpnValue;
        } else if (info.min < 0.0f) {
            value = ((int)data.nrpnValue - 8192) * info.max * (1.0f / 8191.0f);
        } else {
            value = data.nrpnValue * info.max * (1.0f / 16383.0f);
        }
        setParamFromMidi(data.nrpnParam, value);
        return true;
    }
    case MIDI_DATA_AFTERTOUCH:
        setMatrixSource(MATRIX_SOURCE_AFTERTOUCH, data.nrpnValue * INV127);
        return true;
    case MIDI_DATA_PITCHBEND:
        setMatrixSource(MATRIX_SOURCE_PITCHBEND, bend);
        return true;
    case MIDI_DATA_MPE_AFTERTOUCH:
        setMatrixSourceMPE(data.channel, MATRIX_SOURCE_AFTERTOUCH_MPE, data.nrpnValue * INV127);
        return true;
    case MIDI_DATA_MPE_PITCHBEND:
        setMatrixSourceMPE(data.channel, MATRIX_SOURCE_PITCHBEND_MPE, bend);
        return true;
    case MIDI_DATA_MPE_SLIDE:
        setMatrixSourceMPE(data.channel, MATRIX_SOURCE_MPESLIDE, data.nrpnValue * INV127);
        return true;
    default:
        return false;
    }
}

void PreenWaveEngine::setMatrixSource(SourceEnum source, float value) {
    switch (source) {
    case MATRIX_SOURCE_MODWHEEL:
        patch_.wheel = value;
        break;
    case MATRIX_SOURCE_AFTERTOUCH:
        patch_.pressure = value;
        break;
    case MATRIX_SOURCE_MPESLIDE:
        patch_.slide = value;
        break;
    case MATRIX_SOURCE_PITCHBEND:
        patch_.bend = value;
        patch_.bendOctaves = value * (kPitchBendRange / 12.0f);
        break;
    default:
        break;
    }
}

void PreenWaveEngine::setMatrixSourceMPE(uint8_t channel, SourceEnum source, float value) {
    channel &= 15;
    MpeChannel& mpe = mpe_[channel];
    switch (source) {
    case MATRIX_SOURCE_AFTERTOUCH_MPE:
        mpe.pressure = value;
        break;
    case MATRIX_SOURCE_PITCHBEND_MPE:
        mpe.bend = value;
        break;
    case MATRIX_SOURCE_MPESLIDE:
        mpe.slide = value;
        break;
    default:
        return;
    }
    for (int v = 0; v < MAX_NUMBER_OF_VOICES; v++) {
        // A released note keeps its pitch when the channel is used again.
        if (use_[v].owner == this && use_[v].channel == channel && !timbre_->voices_[v]->isReleased()) {
            voiceState(v).pressure = mpe.pressure;
            voiceState(v).bend = mpe.bend;
            voiceState(v).slide = mpe.slide;
        }
    }
}

void PreenWaveEngine::setMatrixPolyAfterTouch(uint8_t note, float value) {
    for (int v = 0; v < MAX_NUMBER_OF_VOICES; v++) {
        if (use_[v].owner == this && timbre_->voices_[v]->getNote() == note) {
            voiceState(v).pressure = value;
        }
    }
}

void PreenWaveEngine::midiClockContinue(int songPosition) {
    (void)songPosition;
    clockRuns_ = false;
}

void PreenWaveEngine::midiClockStart() {
    clockRuns_ = false;
}

void PreenWaveEngine::midiClockStop() {
    clockRuns_ = false;
}

// Every 1/16.
void PreenWaveEngine::midiClockSongPositionStep(int songPosition) {
    (void)songPosition;
    // 20 to 400 BPM. Anything else is the first step after a stop.
    if (clockRuns_ && blocksSinceStep_ > 55 && blocksSinceStep_ < 1125) {
        const float beats = 0.25f / (float)blocksSinceStep_;
        const float change = beats / patch_.beatsPerBlock;
        // A small change comes from the size of the blocks.
        patch_.beatsPerBlock = change > 0.95f && change < 1.05f ? patch_.beatsPerBlock + (beats - patch_.beatsPerBlock) * 0.1f : beats;
    }
    clockRuns_ = true;
    blocksSinceStep_ = 0;
}

// A preset: the values before PW_VOICE, the files, the name, the shared
// parameters, then the other values.
static constexpr uint32_t kValuesSize = PW_VOICE * sizeof(float);
static constexpr uint32_t kNameOffset = kValuesSize + 2 * PW_FILE_NAME_SIZE;
static constexpr uint32_t kVoiceSize = (PW_PARAM_COUNT - PW_VOICE) * sizeof(float);

uint32_t PreenWaveEngine::getStorageMagic() const {
    return PREENWAVE_PRESET_MAGIC;
}

int PreenWaveEngine::getStorageNameOffset(uint32_t magic) const {
    if (magic == PREENWAVE_OLD_PRESET_MAGIC) {
        return kValuesSize;
    }
    return magic == PREENWAVE_PRESET_MAGIC ? (int)kNameOffset : -1;
}

const char* PreenWaveEngine::getStorageDefaultName() const {
    return "Wave";
}

uint32_t PreenWaveEngine::getStorageBlob(uint8_t* out, uint32_t maxSize, const TimbreSharedParams& shared) {
    const uint32_t sharedOffset = kNameOffset + 16;
    const uint32_t voiceOffset = sharedOffset + sizeof(TimbreSharedParams);
    if (maxSize < voiceOffset + kVoiceSize) {
        return 0;
    }
    memcpy(out, params_.value, kValuesSize);
    memcpy(out + kValuesSize, params_.file, sizeof(params_.file));
    memcpy(out + kNameOffset, shared.presetName, 13);
    memcpy(out + sharedOffset, &shared, sizeof(TimbreSharedParams));
    memcpy(out + voiceOffset, params_.value + PW_VOICE, kVoiceSize);
    return voiceOffset + kVoiceSize;
}

bool PreenWaveEngine::loadStorageBlob(const uint8_t* in, uint32_t size, uint32_t magic) {
    const bool hasFiles = magic != PREENWAVE_OLD_PRESET_MAGIC;
    const uint32_t sharedOffset = (hasFiles ? kNameOffset : kValuesSize) + 16;
    const uint32_t voiceOffset = sharedOffset + sizeof(TimbreSharedParams);
    if (size < sharedOffset + sizeof(TimbreSharedParams)) {
        return false;
    }

    memset(params_.file, 0, sizeof(params_.file));
    memcpy(params_.value, in, kValuesSize);
    if (hasFiles) {
        memcpy(params_.file, in + kValuesSize, sizeof(params_.file));
    }
    for (int o = 0; o < 2; o++) {
        params_.file[o][PW_FILE_NAME_LENGTH] = 0;
    }
    for (int i = 0; i < PW_VOICE; i++) {
        params_.value[i] = clampf(params_.value[i], preenWaveParamInfo[i].min, preenWaveParamInfo[i].max);
    }
    // An older mixer can have anything there.
    for (int i = PW_VOICE; i < PW_PARAM_COUNT; i++) {
        const PreenWaveParamInfo& info = preenWaveParamInfo[i];
        float value = info.init;
        if (hasFiles && size >= voiceOffset + kVoiceSize) {
            memcpy(&value, in + voiceOffset + (i - PW_VOICE) * sizeof(float), sizeof(value));
        }
        params_.value[i] = value >= info.min && value <= info.max ? value : info.init;
    }
    TimbreSharedParams shared;
    memcpy(&shared, in + sharedOffset, sizeof(shared));
    timbre_->setSharedParams(shared);
    patchMemoryChanged();
    return true;
}
