/*
 *
 * Copyright (C) 2004, 2009, 2012 Sean Bolton and others.
 * Adapted for the PreenFM : Xavier Hosxe (xavier . hosxe (at) gmail . com)
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License as
 * published by the Free Software Foundation; either version 2 of
 * the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be
 * useful, but WITHOUT ANY WARRANTY; without even the implied
 * warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR
 * PURPOSE.  See the GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public
 * License along with this program; if not, write to the Free
 * Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301 USA.
 */

#include "Hexter.h"
#include "SynthState.h"
#include <math.h>

/* This table converts LFO speed to frequency in Hz. It is based on
 * interpolation of Jamie Bullock's measurements. */
const float dx7_voice_lfo_frequency[128] = {
    0.062506,  0.124815,  0.311474,  0.435381,  0.619784,  0.744396,  0.930495,  1.116390,  1.284220,  1.496880,  1.567830,  1.738994,
    1.910158,  2.081322,  2.252486,  2.423650,  2.580668,  2.737686,  2.894704,  3.051722,  3.208740,  3.366820,  3.524900,  3.682980,
    3.841060,  3.999140,  4.159420,  4.319700,  4.479980,  4.640260,  4.800540,  4.953584,  5.106628,  5.259672,  5.412716,  5.565760,
    5.724918,  5.884076,  6.043234,  6.202392,  6.361550,  6.520044,  6.678538,  6.837032,  6.995526,  7.154020,  7.300500,  7.446980,
    7.593460,  7.739940,  7.886420,  8.020588,  8.154756,  8.288924,  8.423092,  8.557260,  8.712624,  8.867988,  9.023352,  9.178716,
    9.334080,  9.669644,  10.005208, 10.340772, 10.676336, 11.011900, 11.963680, 12.915460, 13.867240, 14.819020, 15.770800, 16.640240,
    17.509680, 18.379120, 19.248560, 20.118000, 21.040700, 21.963400, 22.886100, 23.808800, 24.731500, 25.759740, 26.787980, 27.816220,
    28.844460, 29.872700, 31.228200, 32.583700, 33.939200, 35.294700, 36.650200, 37.812480, 38.974760, 40.137040, 41.299320, 42.461600,
    43.639800, 44.818000, 45.996200, 47.174400, 47.174400, 47.174400, 47.174400, 47.174400, 47.174400, 47.174400, 47.174400, 47.174400,
    47.174400, 47.174400, 47.174400, 47.174400, 47.174400, 47.174400, 47.174400, 47.174400, 47.174400, 47.174400, 47.174400, 47.174400,
    47.174400, 47.174400, 47.174400, 47.174400, 47.174400, 47.174400, 47.174400, 47.174400};

// DX7 levels: 1/256 octave, as in the envelope of the DX7 engine.
#define DX7_LEVEL_MAX 3840
#define DX7_LEVEL_MIN 16
// A rise starts there at once.
#define DX7_LEVEL_JUMP 1716
// Modulation index of a DX7 modulator at DX7_LEVEL_MAX, 4 PI.
#define DX7_MAX_INDEX 12.566f
#define MAX_INDEX 16.0f
#define MAX_ENV_TIME 16.0f
#define MIN_RELEASE_TIME .04f
// PFM3 feedback for the feedback 7 of a DX7 operator at DX7_LEVEL_MAX.
#define MAX_FEEDBACK 2.0f
// The operator becomes a saw above this when PFM3 has its feedback elsewhere.
#define SAW_FEEDBACK .3f

/*
 * How the algorithms map. im: DX7 operator behind each modulation index, 0 when
 * the preenFM3 connection is not in the DX7 algorithm. mix: operators behind the
 * mixer. feedback and preenFeedback: operator with the feedback on each side.
 */
struct Dx7AlgoMap {
    uint8_t preenAlgo;
    uint8_t im[5];
    uint8_t mix[6];
    uint8_t feedback;
    uint8_t preenFeedback;
};

static const struct Dx7AlgoMap algoMaps[32] = {
    {ALG10, {2, 4, 5, 6, 0}, {1, 3, 0, 0, 0, 0}, 6, 2}, // 1
    {ALG10, {2, 4, 5, 6, 0}, {1, 3, 0, 0, 0, 0}, 2, 2}, // 2
    {ALG11, {2, 3, 5, 6, 0}, {1, 4, 0, 0, 0, 0}, 6, 6}, // 3
    {ALG11, {2, 3, 5, 6, 0}, {1, 4, 0, 0, 0, 0}, 6, 6}, // 4
    {ALG12, {2, 4, 6, 0, 0}, {1, 3, 5, 0, 0, 0}, 6, 6}, // 5
    {ALG12, {2, 4, 6, 0, 0}, {1, 3, 5, 0, 0, 0}, 6, 6}, // 6
    {ALG13, {2, 4, 5, 6, 0}, {1, 3, 0, 0, 0, 0}, 6, 4}, // 7
    {ALG13, {2, 4, 5, 6, 0}, {1, 3, 0, 0, 0, 0}, 4, 4}, // 8
    {ALG13, {2, 4, 5, 6, 0}, {1, 3, 0, 0, 0, 0}, 2, 4}, // 9
    {ALG14, {2, 3, 5, 6, 0}, {1, 4, 0, 0, 0, 0}, 3, 6}, // 10
    {ALG14, {2, 3, 5, 6, 0}, {1, 4, 0, 0, 0, 0}, 6, 6}, // 11
    {ALG15, {2, 4, 5, 6, 0}, {1, 3, 0, 0, 0, 0}, 2, 6}, // 12
    {ALG15, {2, 4, 5, 6, 0}, {1, 3, 0, 0, 0, 0}, 6, 6}, // 13
    {ALG16, {2, 4, 5, 6, 0}, {1, 3, 0, 0, 0, 0}, 6, 2}, // 14
    {ALG16, {2, 4, 5, 6, 0}, {1, 3, 0, 0, 0, 0}, 2, 2}, // 15
    {ALG17, {2, 3, 4, 5, 6}, {1, 0, 0, 0, 0, 0}, 6, 2}, // 16
    {ALG17, {2, 3, 4, 5, 6}, {1, 0, 0, 0, 0, 0}, 2, 2}, // 17
    {ALG18, {2, 3, 4, 5, 6}, {1, 0, 0, 0, 0, 0}, 3, 3}, // 18
    {ALG19, {2, 3, 6, 6, 0}, {1, 4, 5, 0, 0, 0}, 6, 6}, // 19
    {ALG20, {3, 3, 5, 6, 0}, {1, 2, 4, 0, 0, 0}, 3, 3}, // 20
    {ALG21, {3, 3, 6, 6, 0}, {1, 2, 4, 5, 0, 0}, 3, 3}, // 21
    {ALG22, {2, 6, 6, 6, 0}, {1, 3, 4, 5, 0, 0}, 6, 6}, // 22
    {ALG21, {6, 6, 3, 0, 0}, {4, 5, 2, 1, 0, 0}, 6, 6}, // 23, see algo23Order
    {ALG23, {6, 6, 6, 0, 0}, {1, 2, 3, 4, 5, 0}, 6, 6}, // 24
    {ALG23, {0, 6, 6, 0, 0}, {1, 2, 3, 4, 5, 0}, 6, 6}, // 25
    {ALG20, {0, 3, 5, 6, 0}, {1, 2, 4, 0, 0, 0}, 6, 3}, // 26
    {ALG20, {0, 3, 5, 6, 0}, {1, 2, 4, 0, 0, 0}, 3, 3}, // 27
    {ALG24, {2, 4, 5, 0, 0}, {1, 3, 6, 0, 0, 0}, 5, 5}, // 28
    {ALG25, {4, 6, 0, 0, 0}, {1, 2, 3, 5, 0, 0}, 6, 6}, // 29
    {ALG26, {4, 5, 0, 0, 0}, {1, 2, 3, 6, 0, 0}, 5, 5}, // 30
    {ALG28, {6, 0, 0, 0, 0}, {1, 2, 3, 4, 5, 0}, 6, 6}, // 31
    {ALG27, {0, 0, 0, 0, 0}, {1, 2, 3, 4, 5, 6}, 6, 6}, // 32
};

// The DX7 operators of algorithm 23 in the order of ALG21, which has the
// feedback on its operator 3.
static const uint8_t algo23Order[6] = {4, 5, 6, 2, 1, 3};
static const uint8_t normalOrder[6] = {1, 2, 3, 4, 5, 6};

static const uint8_t pitchSensitivity[8] = {0, 10, 20, 33, 55, 92, 153, 255};

static const uint8_t velocityLevels[3] = {178, 240, 218}; // velocity 40, 100 and 75

static const uint8_t scalingCurve[33] = {0,  1,  2,  3,  4,  5,  6,   7,   8,   9,   11,  14,  16,  19,  23,  27, 33,
                                         39, 47, 56, 66, 80, 94, 110, 126, 142, 158, 174, 190, 206, 222, 238, 250};

static const uint8_t lowLevels[20] = {0, 5, 9, 13, 17, 20, 23, 25, 27, 29, 31, 33, 35, 37, 39, 41, 42, 43, 45, 46};

static int scaleOutLevel(int level) {
    return level >= 20 ? 28 + level : lowLevels[level];
}

static int getVelocityLevel(int velocityLevel, int sensitivity) {
    return ((sensitivity * (velocityLevel - 239) + 7) >> 3) << 4;
}

static int getKeyboardLevel(int note, const uint8_t* op) {
    int offset = note - op[8] - 17;
    bool right = offset >= 0;
    int group = right ? (offset + 1) / 3 : -(offset - 1) / 3;
    int depth = op[right ? 10 : 9];
    int curve = op[right ? 12 : 11] & 3;
    int scale;
    if (curve == 0 || curve == 3) {
        scale = (group * depth * 329) >> 12;
    } else {
        scale = (scalingCurve[group > 32 ? 32 : group] * depth * 329) >> 15;
    }
    return curve < 2 ? -scale : scale;
}

// Gain of a level compared to another one.
static float getGain(int level, int reference) {
    return powf(2.0f, (level - reference) / 256.0f);
}

// Time to go up from a level to another one: slower and slower.
static float getRiseTime(float from, float to, float rate) {
    float time = 0.0f;
    while (from < to) {
        int octave = (int)from >> 8;
        float next = (octave + 1) * 256;
        if (next > to) {
            next = to;
        }
        time += (next - from) / ((16 - octave) * rate);
        from = next;
    }
    return time;
}

Hexter::Hexter() {
}

void Hexter::loadHexterPatch(uint8_t* packedPatch, Pfm3Preset* params) {
    patchUnpack(packedPatch, unpackedData);
    voiceSetData(params, unpackedData);
}

void Hexter::patchUnpack(uint8_t* packed_patch, uint8_t* unpacked_patch) {
    uint8_t *up = unpacked_patch, *pp = packed_patch;
    int i, j;

    /* ugly because it used to be 68000 assembly... */
    for (i = 6; i > 0; i--) {
        for (j = 11; j > 0; j--) {
            *up++ = *pp++;
        } /* through rd */
        *up++ = (*pp) & 0x03;     /* lc */
        *up++ = (*pp++) >> 2;     /* rc */
        *up++ = (*pp) & 0x07;     /* rs */
        *(up + 6) = (*pp++) >> 3; /* pd */
        *up++ = (*pp) & 0x03;     /* ams */
        *up++ = (*pp++) >> 2;     /* kvs */
        *up++ = *pp++;            /* ol */
        *up++ = (*pp) & 0x01;     /* m */
        *up++ = (*pp++) >> 1;     /* fc */
        *up = *pp++;              /* ff */
        up += 2;
    } /* operator done */
    for (i = 9; i > 0; i--) {
        *up++ = *pp++;
    } /* through algorithm */
    *up++ = (*pp) & 0x07; /* feedback */
    *up++ = (*pp++) >> 3; /* oks */
    for (i = 4; i > 0; i--) {
        *up++ = *pp++;
    } /* through lamd */
    *up++ = (*pp) & 0x01;        /* lfo ks */
    *up++ = ((*pp) >> 1) & 0x07; /* lfo wave */
    *up++ = (*pp++) >> 4;        /* lfo pms */
    for (i = 11; i > 0; i--) {
        *up++ = *pp++;
    }
}

int Hexter::limit(int x, int min, int max) {
    if (x < min)
        return min;
    if (x > max)
        return max;
    return x;
}

void Hexter::readEnvelope(const uint8_t* op, int note, Dx7Envelope* env) {
    int outLevel = scaleOutLevel(limit(op[16], 0, 99)) + getKeyboardLevel(note, op);
    outLevel = (limit(outLevel, 0, 127) << 5) + getVelocityLevel(velocityLevels[1], op[15] & 7);
    int rateScaling = ((op[13] & 7) * limit(note / 3 - 7, 0, 31)) >> 3;

    env->peak = DX7_LEVEL_MIN;
    for (int k = 0; k < 4; k++) {
        int target = ((scaleOutLevel(limit(op[4 + k], 0, 99)) >> 1) << 6) + outLevel - 4256;
        env->targets[k] = limit(target, DX7_LEVEL_MIN, DX7_LEVEL_MAX);
        if (k < 3 && env->targets[k] > env->peak) {
            env->peak = env->targets[k];
        }

        int rate = limit(op[k], 0, 99);
        int qrate = limit(((rate * 41) >> 6) + rateScaling, 0, 63);
        env->rates[k] = (float)((4 + (qrate & 3)) << (qrate >> 2)) * (256.0f * 44100.0f / 64.0f / 65536.0f);
        env->holds[k] = .5f * powf(10.0f, (40 - limit(rate + rateScaling, 0, 99)) / 20.0f);
    }
}

/*
 * The preenFM3 envelope moves in amplitude, the DX7 one in dB. Takes the curve
 * closest to the DX7 one, with the time that makes both cross at mid height.
 */
Hexter::Segment Hexter::getSegment(int from, int to, float rate, float hold) {
    Segment segment = {hold, 1.0f, to};
    if (from == to) {
        return segment;
    }
    float half = 256.0f * log2f((getGain(from, DX7_LEVEL_MAX) + getGain(to, DX7_LEVEL_MAX)) / 2.0f) + DX7_LEVEL_MAX;
    float halfTime;
    if (to > from) {
        float start = from < DX7_LEVEL_JUMP ? DX7_LEVEL_JUMP : from;
        halfTime = half > start ? getRiseTime(start, half, rate) : 0.0f;
        segment.time = getRiseTime(start, to, rate);
    } else {
        // What the DX7 does not finish in the longest time.
        if (from - to > rate * MAX_ENV_TIME) {
            to = from - (int)(rate * MAX_ENV_TIME);
            segment.to = to;
            half = 256.0f * log2f((getGain(from, DX7_LEVEL_MAX) + getGain(to, DX7_LEVEL_MAX)) / 2.0f) + DX7_LEVEL_MAX;
        }
        halfTime = (from - half) / rate;
        segment.time = (from - to) / rate;
    }
    // Mid height is at 0.17 of the exponential curve, 0.5 of the linear one and
    // 0.77 of the logarithmic one.
    float position = segment.time > 0.0f ? halfTime / segment.time : .5f;
    if (position < .33f) {
        segment.curve = 0.0f;
        // Longer than 0.17 gives: closer to the end of the DX7 decays.
        segment.time = halfTime / .13f;
    } else if (position > .64f) {
        segment.curve = 2.0f;
        segment.time = halfTime / .773f;
    }
    return segment;
}

void Hexter::setEnvelope(const Dx7Envelope* env, bool carrier, struct EnvelopeTimeMemory* time, struct EnvelopeLevelMemory* level,
                         struct EnvelopeCurveParams* curve) {
    float* times = &time->attackTime;
    float* levels = &level->attackLevel;
    float* curves = &curve->attackCurve;
    int from = DX7_LEVEL_MIN;
    int loudest = DX7_LEVEL_MIN;
    for (int k = 0; k < 3; k++) {
        Segment segment = getSegment(from, env->targets[k], env->rates[k], env->holds[k]);
        times[k] = segment.time > MAX_ENV_TIME ? MAX_ENV_TIME : segment.time;
        curves[k] = segment.curve;
        levels[k] = segment.to <= DX7_LEVEL_MIN ? 0.0f : getGain(segment.to, env->peak);
        from = segment.to;
        if (from > loudest) {
            loudest = from;
        }
    }

    // A sound that ends by itself is released before its end.
    if (env->peak - from > 1024) {
        from = loudest;
    }
    // The voice stops at the end of the release of the carriers.
    int to = carrier || env->targets[3] <= DX7_LEVEL_MIN ? DX7_LEVEL_MIN : env->targets[3];
    if (carrier && from == to) {
        from = env->peak;
    }
    Segment segment = getSegment(from, to, env->rates[3], 0.0f);
    levels[3] = to == DX7_LEVEL_MIN ? 0.0f : getGain(to, env->peak);
    curves[3] = segment.curve;
    // Pfm3Env::noteOff() makes the release shorter when the level is low.
    float height = getGain(from, env->peak) - levels[3];
    times[3] = segment.time * 2.0f / (1.0f + (height < 0.0f ? -height : height));
    if (times[3] > MAX_ENV_TIME) {
        times[3] = MAX_ENV_TIME;
    } else if (times[3] < MIN_RELEASE_TIME) {
        times[3] = MIN_RELEASE_TIME;
    }
}

void Hexter::setIM(Pfm3Preset* params, int im, const uint8_t* op, const Dx7Envelope* env) {
    float index = DX7_MAX_INDEX * getGain(env->peak, DX7_LEVEL_MAX);
    // Right at velocity 40 and 100.
    int sensitivity = op[15] & 7;
    float soft = getGain(getVelocityLevel(velocityLevels[0], sensitivity), getVelocityLevel(velocityLevels[1], sensitivity));
    float velocity = (1.0f - soft) * 128.0f / 60.0f;
    if (velocity > 1.28f) {
        velocity = 1.28f;
    }
    // The line of PFM3 is far above the DX7 curve below velocity 100 when the
    // sensitivity is high: right at velocity 75 instead.
    if (sensitivity > 3) {
        index *= getGain(getVelocityLevel(velocityLevels[2], sensitivity), getVelocityLevel(velocityLevels[1], sensitivity)) * 100.0f / 75.0f;
    }
    float* indices = &params->engineIm1.modulationIndex1 + im * 2;
    indices[0] = index * (1.0f - velocity * 100.0f / 128.0f);
    indices[1] = index * velocity;
    if (indices[1] > MAX_INDEX) {
        indices[1] = MAX_INDEX;
    }
}

void Hexter::setFrequency(struct OscillatorParams* osc, const uint8_t* op, int transpose) {
    int coarse = op[18] & 0x1f;
    float fine = limit(op[19], 0, 99) / 100.0f;
    if (op[17] & 0x01) {
        osc->frequencyType = OSC_FT_FIXE;
        // In kHz
        osc->frequencyMul = powf(10.0f, (coarse & 3) + fine) / 1000.0f;
        osc->detune = 0.0f;
        return;
    }
    osc->frequencyType = OSC_FT_KEYBOARD;
    osc->frequencyMul = (coarse == 0 ? .5f : coarse) * (1.0f + fine) * powf(2.0f, transpose / 12.0f);
    while (osc->frequencyMul > 16.0f) {
        osc->frequencyMul /= 2.0f;
    }
    // 1.2 cents per step
    osc->detune = (limit(op[20], 0, 14) - 7) * .0138f;
}

void Hexter::setVibrato(Pfm3Preset* params, const uint8_t* patch) {
    static const uint8_t shapes[6] = {LFO_TRIANGLE, LFO_SAW, LFO_SAW, LFO_SQUARE, LFO_SIN, LFO_RANDOM};
    int wave = limit(patch[142], 0, 5);
    float freq = dx7_voice_lfo_frequency[limit(patch[137], 0, 99)];

    // Silence then fade in
    float ramp = 0.0f;
    int delay = 99 - limit(patch[138], 0, 99);
    if (delay != 99) {
        int step = (16 + (delay & 15)) << (1 + (delay >> 4));
        int fadeStep = step & 0xff80;
        if (fadeStep < 128) {
            fadeStep = 128;
        }
        const float seconds = 2147483648.0f / 36557.0f * 64.0f / 44100.0f;
        ramp = seconds / step + seconds / fadeStep;
        if (ramp > 16.0f) {
            ramp = 16.0f;
        }
    }

    params->lfoOsc1.shape = shapes[wave];
    params->lfoOsc1.freq = freq;
    params->lfoOsc1.keybRamp = ramp;
    params->lfoOsc1.bias = 0;

    // In octaves
    float depth = ((limit(patch[139], 0, 99) * 165) >> 6) * pitchSensitivity[patch[143] & 7] / 65536.0f;
    float mul = 5.0f * (powf(2.0f, depth) - powf(2.0f, -depth));
    params->matrixRowState1.source = MATRIX_SOURCE_LFO1;
    params->matrixRowState1.mul = wave == 1 ? -mul : mul; // 1: saw down
    params->matrixRowState1.dest1 = ALL_OSC_FREQ;
}

/*
 * dx7_voice_set_data
 */
void Hexter::voiceSetData(Pfm3Preset* params, uint8_t* patch) {
    for (int k = 0; k < (int)(sizeof(Pfm3Preset) / sizeof(float)); k++) {
        // Don't override the arpeggiator neither the ENGINE
        if (k < 4 || (k >= Pfm3PresetLayout::sharedBlockStart && k < Pfm3PresetLayout::sharedBlockStart + 8)) {
        } else {
            ((float*)params)[k] = ((float*)&defaultPreset)[k];
        }
    }

    struct EnvelopeTimeMemory* envTimes[] = {&params->env1Time, &params->env2Time, &params->env3Time,
                                             &params->env4Time, &params->env5Time, &params->env6Time};
    struct EnvelopeLevelMemory* envLevels[] = {&params->env1Level, &params->env2Level, &params->env3Level,
                                               &params->env4Level, &params->env5Level, &params->env6Level};
    struct OscillatorParams* oscParams[] = {&params->osc1, &params->osc2, &params->osc3, &params->osc4, &params->osc5, &params->osc6};

    struct EnvelopeCurveParams* envCurves[] = {&params->env1Curve, &params->env2Curve, &params->env3Curve,
                                               &params->env4Curve, &params->env5Curve, &params->env6Curve};

    int algo = patch[134] & 0x1f;
    const struct Dx7AlgoMap& map = algoMaps[algo];
    const uint8_t* order = algo == 22 ? algo23Order : normalOrder;
    int transpose = limit(patch[144], 0, 48) - 24;

    // By DX7 operator
    Dx7Envelope envelopes[6];
    int loudest = DX7_LEVEL_MIN;
    for (int op = 0; op < 6; op++) {
        readEnvelope(patch + (5 - op) * 21, 60 + transpose, &envelopes[op]);
    }
    bool carriers[6] = {false, false, false, false, false, false};
    for (int k = 0; k < 6 && map.mix[k] != 0; k++) {
        int op = map.mix[k] - 1;
        carriers[op] = true;
        if (envelopes[op].peak > loudest) {
            loudest = envelopes[op].peak;
        }
    }

    for (int k = 0; k < 6; k++) {
        int op = order[k] - 1;
        oscParams[k]->shape = OSC_SHAPE_SIN;
        setFrequency(oscParams[k], patch + (5 - op) * 21, transpose);
        setEnvelope(&envelopes[op], carriers[op], envTimes[k], envLevels[k], envCurves[k]);
    }

    params->engine1.algo = map.preenAlgo;
    for (int k = 0; k < 5; k++) {
        if (map.im[k] != 0) {
            int op = map.im[k] - 1;
            setIM(params, k, patch + (5 - op) * 21, &envelopes[op]);
        }
    }
    // The loudest carrier is at 1
    for (int k = 0; k < 6 && map.mix[k] != 0; k++) {
        (&params->engineMix1.mixOsc1)[k * 2] = getGain(envelopes[map.mix[k] - 1].peak, loudest);
    }

    int feedback = patch[135] & 0x07;
    if (feedback > 0) {
        float amount = MAX_FEEDBACK * powf(2.0f, feedback - 7) * getGain(envelopes[map.feedback - 1].peak, DX7_LEVEL_MAX);
        if (map.feedback == map.preenFeedback) {
            params->engineIm3.modulationIndex6 = amount > 1.0f ? 1.0f : amount;
        } else if (amount > SAW_FEEDBACK) {
            oscParams[map.feedback - 1]->shape = OSC_SHAPE_SAW;
        }
    }

    voiceCopyName(params->presetName, patch);

    setVibrato(params, patch);

    params->matrixRowState10.source = MATRIX_SOURCE_AFTERTOUCH;
    params->matrixRowState10.mul = 0.0f;
    params->matrixRowState10.dest1 = INDEX_MODULATION1;

    params->matrixRowState11.source = MATRIX_SOURCE_MODWHEEL;
    params->matrixRowState11.mul = 3.0f;
    params->matrixRowState11.dest1 = INDEX_ALL_MODULATION;

    params->matrixRowState12.source = MATRIX_SOURCE_PITCHBEND;
    params->matrixRowState12.mul = .5f;
    params->matrixRowState12.dest1 = ALL_OSC_FREQ_HARM;
}

/*
 * dx7_bulk_dump_checksum
 */
int Hexter::bulkDumpChecksum(uint8_t* data, int length) {
    int sum = 0;
    int i;

    for (i = 0; i < length; sum -= data[i++])
        ;
    return sum & 0x7F;
}

/*
 * dx7_voice_copy_name
 */
void Hexter::voiceCopyName(char* name, uint8_t* patch) {
    int i;
    unsigned char c;

    for (i = 0; i < 10; i++) {
        c = (unsigned char)patch[i + 145];
        switch (c) {
        case 92:
            c = 'Y';
            break; /* yen */
        case 126:
            c = '>';
            break; /* >> */
        case 127:
            c = '<';
            break; /* << */
        default:
            if (c < 32 || c > 127)
                c = 32;
            break;
        }
        name[i] = c;
    }
    name[10] = 0;
}
