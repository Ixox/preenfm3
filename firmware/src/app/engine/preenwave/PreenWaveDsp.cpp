/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "PreenWaveDsp.h"

#include <math.h>
#include <string.h>

#if defined(__ARM_FEATURE_DSP)
#include <arm_acle.h>
#endif

static const uint8_t levelBits[PW_LEVELS] = {10, 9, 8, 7, 6, 6, 6, 6};
static const uint16_t levelOffset[PW_LEVELS] = {0, 0, 513, 770, 899, 964, 1029, 1094}; // level 0 is in lowTable

static constexpr float kPhaseScale = 4294967296.0f;
static constexpr float kPhaseToUnit = 1.0f / 4294967296.0f;
static constexpr float kBlockInverse = 1.0f / BLOCK_SIZE;

static inline float clampf(float v, float low, float high) {
    return v < low ? low : (v > high ? high : v);
}

// 2^x, better than 0.1 cent.
static inline float fastExp2(float x) {
    const int i = (int)floorf(x);
    const float f = x - i;
    union {
        int32_t i;
        float f;
    } scale;
    scale.i = (i + 127) << 23;
    return scale.f * (1.0f + f * (0.6931472f + f * (0.2402265f + f * (0.0555033f + f * (0.0096181f + f * 0.0013398f)))));
}

float preenWaveBlockCoef(float seconds) {
    if (seconds < 0.001f) {
        return 1.0f;
    }
    // -60 dB after `seconds`.
    return 1.0f - expf(-6.9f * BLOCK_SIZE / (seconds * PREENFM_FREQUENCY));
}

float preenWaveAttackBend(float curve) {
    const float bend = 4.0f * curve;
    return fabsf(bend) < 0.05f ? 0.05f : bend;
}

float preenWaveDecayBend(float curve) {
    const float bend = 5.0f + 5.0f * curve;
    return bend < 0.05f ? 0.05f : bend;
}

static float stageCoef(float seconds, float bend) {
    static const float blockTime = BLOCK_SIZE * PREENFM_FREQUENCY_INVERSED;
    return 1.0f - expf(seconds > blockTime ? -bend * blockTime / seconds : -bend);
}

void preenWaveSetEnvelope(PreenWaveEnvPatch& env, const float* params) {
    const float attackBend = preenWaveAttackBend(params[PW_ENV_CURVE]);
    const float decayBend = preenWaveDecayBend(params[PW_ENV_CURVE]);
    const float decayWay = 1.0f / (1.0f - expf(-decayBend));
    env.attackTarget = 1.0f / (1.0f - expf(-attackBend));
    env.attackCoef = stageCoef(preenWaveSeconds(params[PW_ATTACK]), attackBend);
    env.sustain = params[PW_SUSTAIN];
    env.decayTarget = 1.0f - (1.0f - env.sustain) * decayWay;
    env.decayCoef = stageCoef(preenWaveSeconds(params[PW_DECAY]), decayBend);
    env.releaseTarget = 1.0f - decayWay;
    env.releaseCoef = stageCoef(preenWaveSeconds(params[PW_RELEASE]), decayBend);
    env.velocity = params[PW_ENV_VELOCITY];
}

// The warps work on the 32-bit phase: conversions to float cost too much here.
struct WarpSetup {
    uint32_t a, b, c;
    float fmDepth;
    float slope; // steepest reading speed, 1 = no warp
    // Added at each sample while the amount moves.
    int32_t aStep, bStep, cStep;
    float fmStep;
};

static inline uint32_t mulHigh(uint32_t x, uint32_t y) {
    return (uint32_t)(((uint64_t)x * y) >> 32);
}

// A factor below 8, for (mulHigh(phase, factor) << 3).
static inline uint32_t warpFactor(float factor) {
    return (uint32_t)(factor * (kPhaseScale * 0.125f));
}

static WarpSetup setupWarp(int warp, float amount) {
    WarpSetup w = {0, 0, 0, 0.0f, 1.0f, 0, 0, 0, 0.0f};
    switch (warp) {
    case PW_WARP_SYNC:
        w.slope = 1.0f + 3.0f * amount;
        w.a = (uint32_t)(w.slope * 65536.0f);
        break;
    case PW_WARP_BEND: {
        const float k = 0.5f - 0.35f * amount;
        w.slope = 0.5f / k;
        w.a = (uint32_t)(k * kPhaseScale);
        w.b = warpFactor(w.slope);
        w.c = warpFactor(0.5f / (1.0f - k));
        break;
    }
    case PW_WARP_PWM:
        w.slope = 1.0f / (1.0f - 0.75f * amount);
        w.a = warpFactor(w.slope);
        break;
    case PW_WARP_MIRROR:
        w.a = (uint32_t)(amount * 1073741824.0f);
        w.slope = 1.0f + 2.0f * amount;
        break;
    case PW_WARP_QUANT: {
        const float steps = 64.0f - 60.0f * amount;
        w.a = (uint32_t)(steps * 16777216.0f);
        w.b = (uint32_t)(kPhaseScale / steps);
        break;
    }
    case PW_WARP_FM:
        w.fmDepth = amount * 0.5f * 2147483648.0f;
        w.slope = 1.0f + 2.0f * amount;
        break;
    default:
        break;
    }
    return w;
}

// From one amount to another one in one block.
static WarpSetup setupWarpRamp(int warp, float from, float to) {
    const WarpSetup end = setupWarp(warp, to);
    if (from == to) {
        return end;
    }
    WarpSetup w = setupWarp(warp, from);
    w.aStep = (int32_t)(end.a - w.a) / BLOCK_SIZE;
    w.bStep = (int32_t)(end.b - w.b) / BLOCK_SIZE;
    w.cStep = (int32_t)(end.c - w.c) / BLOCK_SIZE;
    w.fmStep = (end.fmDepth - w.fmDepth) * kBlockInverse;
    w.slope = end.slope > w.slope ? end.slope : w.slope;
    return w;
}

template <int WARP> static inline void moveWarp(WarpSetup& w) {
    if (WARP == PW_WARP_FM) {
        w.fmDepth += w.fmStep;
    } else if (WARP != PW_WARP_OFF) {
        w.a += w.aStep;
    }
    if (WARP == PW_WARP_BEND || WARP == PW_WARP_QUANT) {
        w.b += w.bStep;
    }
    if (WARP == PW_WARP_BEND) {
        w.c += w.cStep;
    }
}

template <int WARP> static inline uint32_t warpPhase(uint32_t p, const WarpSetup& w, float modulator) {
    switch (WARP) {
    case PW_WARP_SYNC:
        return (uint32_t)(((uint64_t)p * w.a) >> 16);
    case PW_WARP_BEND:
        // Two straight lines that meet at (w.a, half a cycle).
        return p < w.a ? mulHigh(p, w.b) << 3 : 0x80000000u + (mulHigh(p - w.a, w.c) << 3);
    case PW_WARP_PWM: {
        const uint32_t q = mulHigh(p, w.a);
        return q < 0x20000000u ? q << 3 : 0xFFFFFFFFu;
    }
    case PW_WARP_MIRROR: {
        // Half the distance from the phase to a triangle, signed.
        const int32_t d = (int32_t)(p < 0x80000000u ? p >> 1 : 0u - 3u * (p >> 1));
        return p + ((uint32_t)(int32_t)(((int64_t)d * (int32_t)w.a) >> 32) << 3);
    }
    case PW_WARP_QUANT:
        return (mulHigh(p, w.a) >> 24) * w.b;
    case PW_WARP_FM:
        return p + (uint32_t)(int32_t)(modulator * w.fmDepth);
    default:
        return p;
    }
}

void preenWaveShapeIndex(int warp, float amount, uint16_t* index, int n) {
    const WarpSetup w = setupWarp(warp, amount);
    for (int i = 0; i <= n; i++) {
        const uint32_t phase = i < n ? (uint32_t)(i * (kPhaseScale / n)) : 0xFFFFFFFFu;
        // FM depends on the other oscillator: a sine shows the idea.
        const float x = (float)(int32_t)phase * (1.0f / 2147483648.0f);
        const float sine = 3.9f * x * (1.0f - fabsf(x));
        uint32_t q = phase;
        switch (warp) {
        case PW_WARP_SYNC:
            q = warpPhase<PW_WARP_SYNC>(phase, w, 0.0f);
            break;
        case PW_WARP_BEND:
            q = warpPhase<PW_WARP_BEND>(phase, w, 0.0f);
            break;
        case PW_WARP_PWM:
            q = warpPhase<PW_WARP_PWM>(phase, w, 0.0f);
            break;
        case PW_WARP_MIRROR:
            q = warpPhase<PW_WARP_MIRROR>(phase, w, 0.0f);
            break;
        case PW_WARP_QUANT:
            q = warpPhase<PW_WARP_QUANT>(phase, w, 0.0f);
            break;
        case PW_WARP_FM:
            q = warpPhase<PW_WARP_FM>(phase, w, sine);
            break;
        default:
            break;
        }
        index[i] = (uint16_t)(q >> 23);
    }
}

// Reads the level of 512 samples.
void preenWaveShape(const int16_t* table, float position, const uint16_t* index, float* out, int n) {
    const float p = clampf(position, 0.0f, 1.0f) * (PW_FRAMES - 1);
    int frame = (int)p;
    if (frame > PW_FRAMES - 2) {
        frame = PW_FRAMES - 2;
    }
    const float morph = p - frame;
    const int16_t* const f0 = table + frame * PW_FRAME_SIZE + levelOffset[1];
    const int16_t* const f1 = f0 + PW_FRAME_SIZE;
    for (int i = 0; i <= n; i++) {
        const float a = f0[index[i]];
        out[i] = (a + (f1[index[i]] - a) * morph) * (1.0f / 32768.0f);
    }
}

struct CopySetup {
    const int16_t* frame0;
    const int16_t* frame1;
    int bits;
    float morph, morphInc;
    float left, right;
};

// The sum of the products of the low halves and of the high halves.
static inline int32_t dualMultiply(uint32_t x, uint32_t y) {
#if defined(__ARM_FEATURE_DSP)
    return __smuad((int32_t)x, (int32_t)y);
#else
    return (int32_t)(int16_t)x * (int16_t)y + (int32_t)(int16_t)(x >> 16) * (int16_t)(y >> 16);
#endif
}

// Two samples in one word: this one in the low half, the next one in the high half.
static inline uint32_t samplePair(const int16_t* sample) {
    uint32_t pair;
    memcpy(&pair, sample, sizeof(pair));
    return pair;
}

// The first copy fills `out`, the others are added to it.
template <int WARP, bool FIRST>
static uint32_t renderCopy(uint32_t phase, uint32_t inc, const CopySetup& c, const WarpSetup& warp, const float* modulator, float* out) {
    WarpSetup w = warp;
    const int16_t* const f0 = c.frame0;
    const int16_t* const f1 = c.frame1;
    const int bits = c.bits;
    const int shift = 32 - bits;
    const float left = c.left;
    const float right = c.right;
    const float morphInc = c.morphInc;
    float morph = c.morph;

    for (int k = 0; k < BLOCK_SIZE; k++) {
        moveWarp<WARP>(w);
        const uint32_t q = warpPhase<WARP>(phase, w, WARP == PW_WARP_FM ? modulator[k] : 0.0f);
        phase += inc;
        const uint32_t index = q >> shift;
        // Weights of the two samples, on 15 bits.
        const uint32_t fraction = (q << bits) >> 17;
        const uint32_t weights = (fraction << 16) + (32767u - fraction);
        const float a = (float)dualMultiply(weights, samplePair(f0 + index));
        const float b = (float)dualMultiply(weights, samplePair(f1 + index));
        const float v = a + (b - a) * morph;
        morph += morphInc;
        if (FIRST) {
            out[0] = v * left;
            out[1] = v * right;
        } else {
            out[0] += v * left;
            out[1] += v * right;
        }
        out += 2;
    }
    return phase;
}

template <int WARP>
static void renderCopies(PreenWaveVoice& voice, int osc, float inc, CopySetup& c, const WarpSetup& w, float width, float detune,
                         const float* modulator, float* out) {
    static const float copyGain[PW_UNISON_MAX + 1] = {0.0f, 1.0f, 0.7071f, 0.5774f, 0.5f, 0.4472f, 0.4082f, 0.378f};
    const int copies = voice.copies[osc];
    // Samples of 16 bits, weights of 15 bits.
    const float gain = copyGain[copies] * (1.0f / 1073741824.0f);

    for (int i = 0; i < copies; i++) {
        const float spread = copies > 1 ? 2.0f * i / (copies - 1) - 1.0f : 0.0f;
        c.left = gain * (1.0f - width * spread);
        c.right = gain * (1.0f + width * spread);
        const uint32_t copyInc = (uint32_t)(inc * (1.0f + spread * detune * 0.03f) * kPhaseScale);
        uint32_t& phase = voice.phase[osc][i];
        phase = i == 0 ? renderCopy<WARP, true>(phase, copyInc, c, w, modulator, out)
                       : renderCopy<WARP, false>(phase, copyInc, c, w, modulator, out);
    }
}

// Copies computed with a width of 1: the real one moves without steps.
static void applyWidth(float width, float end, float* samples) {
    const float inc = (end - width) * kBlockInverse;
    for (int k = 0; k < BLOCK_SIZE; k++) {
        width += inc;
        const float middle = (samples[0] + samples[1]) * 0.5f;
        const float side = (samples[1] - samples[0]) * 0.5f * width;
        *samples++ = middle - side;
        *samples++ = middle + side;
    }
}

// Fills `out` with the copies of one oscillator, at full level.
static void renderOscillator(PreenWaveVoice& voice, int osc, const PreenWavePatch& patch, float bendOctaves, const float* modulator,
                             float* out) {
    const PreenWaveOscPatch& p = patch.osc[osc];
    const float* mod = voice.mod + oscDest(osc, 0);
    float position = clampf(p.position + mod[PW_DST_POSITION], 0.0f, 1.0f);
    const float warpAmount = clampf(p.warpAmount + mod[PW_DST_WARP], 0.0f, 1.0f);
    const float detune = clampf(p.detune + mod[PW_DST_DETUNE], 0.0f, 1.0f);
    const float width = clampf(p.width + mod[PW_DST_WIDTH], 0.0f, 1.0f);
    const float from = voice.started ? voice.position[osc] : position;
    // Only two frames are read in one block: a longer way goes on in the next ones.
    static constexpr float kFrameStep = 1.0f / (PW_FRAMES - 1);
    const float start = from * (PW_FRAMES - 1);
    int frame = (int)(start + 0.001f);
    if (frame > PW_FRAMES - 2 || (frame > 0 && position < from && start - frame < 0.001f)) {
        frame--;
    }
    position = clampf(position, frame * kFrameStep, (frame + 1) * kFrameStep);
    const float widthFrom = voice.started ? voice.width[osc] : width;
    voice.width[osc] = width;
    voice.position[osc] = position;
    const float warpFrom = voice.started ? voice.warpAmount[osc] : warpAmount;
    voice.warpAmount[osc] = warpAmount;
    if (!p.active) {
        return;
    }

    const WarpSetup w = setupWarpRamp(p.warp, warpFrom, warpAmount);
    const bool pitchMoves = bendOctaves != 0.0f || mod[PW_DST_FINE] != 0.0f;
    // Fine: one octave for an amount of 100 %.
    const float inc = voice.frequency * p.ratio * (pitchMoves ? fastExp2(bendOctaves + mod[PW_DST_FINE]) : 1.0f);

    // Highest harmonic of level n: 256 >> n. Up to 0.55 it folds above 21 kHz.
    float top = inc * w.slope * 256.0f;
    int n = 0;
    while (top > 0.55f && n < PW_LEVELS - 1) {
        top *= 0.5f;
        n++;
    }
    if (n == 0 && p.lowTable == nullptr) {
        n = 1;
    }
    const int frameSize = n == 0 ? PW_LOW_FRAME_SIZE : PW_FRAME_SIZE;

    const float end = position * (PW_FRAMES - 1);
    CopySetup c;
    c.frame0 = (n == 0 ? p.lowTable : p.table) + frame * frameSize + levelOffset[n];
    c.frame1 = c.frame0 + frameSize;
    c.bits = levelBits[n];
    c.morph = start - frame;
    c.morphInc = (end - start) * kBlockInverse;
    const float copyWidth = p.widthMoves ? 1.0f : width;

    switch (p.warp) {
    case PW_WARP_SYNC:
        renderCopies<PW_WARP_SYNC>(voice, osc, inc, c, w, copyWidth, detune, modulator, out);
        break;
    case PW_WARP_BEND:
        renderCopies<PW_WARP_BEND>(voice, osc, inc, c, w, copyWidth, detune, modulator, out);
        break;
    case PW_WARP_PWM:
        renderCopies<PW_WARP_PWM>(voice, osc, inc, c, w, copyWidth, detune, modulator, out);
        break;
    case PW_WARP_MIRROR:
        renderCopies<PW_WARP_MIRROR>(voice, osc, inc, c, w, copyWidth, detune, modulator, out);
        break;
    case PW_WARP_QUANT:
        renderCopies<PW_WARP_QUANT>(voice, osc, inc, c, w, copyWidth, detune, modulator, out);
        break;
    case PW_WARP_FM:
        renderCopies<PW_WARP_FM>(voice, osc, inc, c, w, copyWidth, detune, modulator, out);
        break;
    default:
        renderCopies<PW_WARP_OFF>(voice, osc, inc, c, w, copyWidth, detune, modulator, out);
        break;
    }
    if (p.widthMoves) {
        applyWidth(widthFrom, width, out);
    }
}

struct OscMix {
    const float* samples;
    float left, right;
    float leftInc, rightInc;
};

struct SubMix {
    uint32_t phase, inc;
    uint32_t seed;
    float level, levelInc;
    float squareGain;
    float noiseGain, noiseInc;
};

// Everything that goes into the filter, in one pass: OSCS oscillators with
// their level and pan, the sub and the noise.
template <int WAVE, int OSCS> static void mixSources(const OscMix* osc, SubMix& sub, float* out) {
    OscMix a = osc[0];
    OscMix b = osc[1];
    uint32_t phase = sub.phase;
    uint32_t seed = sub.seed;
    const uint32_t inc = sub.inc;
    float level = WAVE == PW_SUB_SINE ? sub.level * 4.0f : sub.level;
    const float levelInc = WAVE == PW_SUB_SINE ? sub.levelInc * 4.0f : sub.levelInc;
    const float squareGain = sub.squareGain;
    float noiseGain = sub.noiseGain;
    const float noiseInc = sub.noiseInc;
    for (int k = 0; k < BLOCK_SIZE; k++) {
        const float x = (float)(int32_t)phase * (1.0f / 2147483648.0f);
        phase += inc;
        seed = seed * 1664525u + 1013904223u;
        float v;
        if (WAVE == PW_SUB_SINE) {
            v = x * (1.0f - fabsf(x));
        } else {
            v = 1.0f - 2.0f * fabsf(x);
            if (WAVE == PW_SUB_SQUARE) {
                v = clampf(v * squareGain, -0.7f, 0.7f);
            }
        }
        level += levelInc;
        noiseGain += noiseInc;
        v = v * level + (float)(int32_t)seed * noiseGain;
        float left = v, right = v;
        if (OSCS > 0) {
            a.left += a.leftInc;
            a.right += a.rightInc;
            left += a.samples[2 * k] * a.left;
            right += a.samples[2 * k + 1] * a.right;
        }
        if (OSCS > 1) {
            b.left += b.leftInc;
            b.right += b.rightInc;
            left += b.samples[2 * k] * b.left;
            right += b.samples[2 * k + 1] * b.right;
        }
        out[2 * k] = left;
        out[2 * k + 1] = right;
    }
    sub.phase = phase;
    sub.seed = seed;
}

template <int WAVE> static void mixSourcesOf(int oscs, const OscMix* osc, SubMix& sub, float* out) {
    if (oscs == 2) {
        mixSources<WAVE, 2>(osc, sub, out);
    } else if (oscs == 1) {
        mixSources<WAVE, 1>(osc, sub, out);
    } else {
        mixSources<WAVE, 0>(osc, sub, out);
    }
}

// 1.5 x - 0.5 x^3 up to 1, written u - u^3 to save time: x is first divided by
// sqrt(3), and the result must be multiplied by kSaturateGain.
static constexpr float kSaturateInput = 0.57735027f;
static constexpr float kSaturateGain = 2.5980762f;

static inline float saturate(float u) {
    u = clampf(u, -kSaturateInput, kSaturateInput);
    return u - u * u * u;
}

// End of the ramps of one block.
struct FilterRamps {
    float a, g; // 1 / (1 + g (g + k)), then g
    float drive;
    float amp;
    float wet, dry;
};

// Trapezoidal state variable filter, one or two stages, with the drive before
// it and the volume after it.
template <bool TWO_STAGES, bool DRY>
static void renderFilter(PreenWaveVoice& voice, const FilterRamps& end, float m0, float m1, float m2, const float* in, float* out) {
    float a = voice.filterCoef[0], g = voice.filterCoef[1];
    const float aInc = (end.a - a) * kBlockInverse;
    const float gInc = (end.g - g) * kBlockInverse;
    float drive = voice.drive;
    const float driveInc = (end.drive - drive) * kBlockInverse;
    float amp = voice.amp;
    const float ampInc = (end.amp - amp) * kBlockInverse;
    float wet = voice.wet, dry = voice.dry;
    const float wetInc = (end.wet - wet) * kBlockInverse;
    const float dryInc = (end.dry - dry) * kBlockInverse;
    float l0 = voice.filterState[0][0], l1 = voice.filterState[0][1], l2 = voice.filterState[0][2], l3 = voice.filterState[0][3];
    float r0 = voice.filterState[1][0], r1 = voice.filterState[1][1], r2 = voice.filterState[1][2], r3 = voice.filterState[1][3];

#define PW_SVF(x, s1, s2)                                                                                                                  \
    {                                                                                                                                      \
        const float v1 = a * (s1 + g * (x - s2));                                                                                          \
        const float v2 = s2 + g * v1;                                                                                                      \
        s1 = 2.0f * v1 - s1;                                                                                                               \
        s2 = 2.0f * v2 - s2;                                                                                                               \
        x = m0 * x + m1 * v1 + m2 * v2;                                                                                                    \
    }

    for (int k = 0; k < BLOCK_SIZE; k++) {
        a += aInc;
        g += gInc;
        amp += ampInc;
        drive += driveInc;
        float l = saturate(in[0] * drive);
        float r = saturate(in[1] * drive);
        PW_SVF(l, l0, l1);
        PW_SVF(r, r0, r1);
        if (TWO_STAGES) {
            PW_SVF(l, l2, l3);
            PW_SVF(r, r2, r3);
        }
        if (DRY) {
            wet += wetInc;
            dry += dryInc;
            l = l * wet + in[0] * dry;
            r = r * wet + in[1] * dry;
        }
        out[0] = l * amp;
        out[1] = r * amp;
        in += 2;
        out += 2;
    }
#undef PW_SVF

    voice.filterState[0][0] = l0;
    voice.filterState[0][1] = l1;
    voice.filterState[0][2] = l2;
    voice.filterState[0][3] = l3;
    voice.filterState[1][0] = r0;
    voice.filterState[1][1] = r1;
    voice.filterState[1][2] = r2;
    voice.filterState[1][3] = r3;
    voice.filterCoef[0] = end.a;
    voice.filterCoef[1] = end.g;
    voice.drive = end.drive;
    voice.amp = end.amp;
    voice.wet = end.wet;
    voice.dry = end.dry;
}

template <bool TWO_STAGES>
static void filterWithDry(PreenWaveVoice& voice, const FilterRamps& end, float m0, float m1, float m2, const float* in, float* out) {
    if (end.wet < 1.0f || voice.wet < 1.0f) {
        renderFilter<TWO_STAGES, true>(voice, end, m0, m1, m2, in, out);
    } else {
        renderFilter<TWO_STAGES, false>(voice, end, m0, m1, m2, in, out);
    }
}

void preenWaveStart(PreenWaveVoice& voice, float frequency, float velocity, float note, int copiesA, int copiesB) {
    static uint32_t seed = 1;
    memset(&voice, 0, sizeof(voice));
    for (int osc = 0; osc < 2; osc++) {
        for (int i = 0; i < PW_UNISON_MAX; i++) {
            seed = seed * 1664525u + 1013904223u;
            // The first copy starts at 0, for a constant attack.
            voice.phase[osc][i] = i == 0 ? 0 : seed;
        }
    }
    voice.noiseSeed = seed | 1;
    voice.frequency = frequency;
    voice.velocity = velocity;
    voice.note = note;
    voice.copies[0] = (uint8_t)copiesA;
    voice.copies[1] = (uint8_t)copiesB;
}

void preenWaveGlide(PreenWaveVoice& voice, float from, float seconds) {
    const float blocks = seconds * (PREENFM_FREQUENCY / BLOCK_SIZE);
    voice.glide = blocks > 1.0f ? log2f(from / voice.frequency) : 0.0f;
    voice.glideInc = blocks > 1.0f ? -voice.glide / blocks : 0.0f;
}

void preenWaveRelease(PreenWaveVoice& voice) {
    for (int i = 0; i < 3; i++) {
        voice.envStage[i] = PW_ENV_RELEASE;
        voice.envFrom[i] = voice.envLevel[i];
    }
}

void preenWaveFade(PreenWaveVoice& voice) {
    voice.fading = true;
}

static float nextEnvelope(PreenWaveVoice& voice, int i, const PreenWaveEnvPatch& p) {
    float level = voice.envLevel[i];
    switch (voice.envStage[i]) {
    case PW_ENV_ATTACK:
        level += (p.attackTarget - level) * p.attackCoef;
        if (level >= 0.9999f) {
            level = 1.0f;
            voice.envStage[i] = PW_ENV_DECAY;
        }
        break;
    case PW_ENV_DECAY:
        level += (p.decayTarget - level) * p.decayCoef;
        if (level <= p.sustain + 0.00001f) {
            level = p.sustain;
            voice.envStage[i] = PW_ENV_SUSTAIN;
        }
        break;
    case PW_ENV_SUSTAIN:
        // Follows the knob.
        level += (p.sustain - level) * 0.05f;
        break;
    default:
        level += (p.releaseTarget * voice.envFrom[i] - level) * p.releaseCoef;
        if (level < 0.000001f) {
            level = 0.0f;
        }
        break;
    }
    voice.envLevel[i] = level;
    return level * (1.0f - p.velocity + p.velocity * voice.velocity);
}

void preenWaveSetLfo(PreenWaveLfoPatch& lfo, const float* params) {
    memcpy(lfo.point, params + PW_LFO_POINT, PW_LFO_POINTS * sizeof(float));
    lfo.point[PW_LFO_POINTS] = lfo.point[0];
    // At 100 % the level stays until the next point.
    lfo.bend = params[PW_LFO_CURVE] > 0.995f ? 1.0e9f : powf(2.0f, 6.0f * params[PW_LFO_CURVE]);
    lfo.mode = (int)params[PW_LFO_MODE];
    // From 16 beats to 1/8 of a beat.
    lfo.cyclesPerBeat = 0.0625f * (float)(1 << (int)params[PW_LFO_RATE]);
}

float preenWaveLfoValue(const PreenWaveLfoPatch& lfo, float phase) {
    const float x = phase * PW_LFO_POINTS;
    int n = (int)x;
    if (n > PW_LFO_POINTS - 1) {
        n = PW_LFO_POINTS - 1;
    }
    float t = x - n;
    if (lfo.bend != 1.0f) {
        t = t / (t + (1.0f - t) * lfo.bend);
    }
    return lfo.point[n] + (lfo.point[n + 1] - lfo.point[n]) * t;
}

void preenWaveMoveLfos(PreenWavePatch& patch) {
    for (int i = 0; i < 3; i++) {
        PreenWaveLfoPatch& lfo = patch.lfo[i];
        lfo.phase += lfo.cyclesPerBeat * patch.beatsPerBlock;
        if (lfo.phase >= 1.0f) {
            lfo.phase -= 1.0f;
        }
        lfo.value = preenWaveLfoValue(lfo, lfo.phase);
    }
}

static float nextLfo(PreenWaveVoice& voice, int i, const PreenWaveLfoPatch& lfo, float beatsPerBlock) {
    if (lfo.mode == PW_LFO_FREE) {
        voice.lfoPhase[i] = lfo.phase;
        return lfo.value;
    }
    const float phase = voice.lfoPhase[i];
    float next = phase + lfo.cyclesPerBeat * beatsPerBlock;
    if (lfo.mode == PW_LFO_ONCE) {
        // Stays on the last point.
        static const float last = (PW_LFO_POINTS - 1.0f) / PW_LFO_POINTS;
        next = next > last ? last : next;
    } else if (next >= 1.0f) {
        next -= 1.0f;
    }
    voice.lfoPhase[i] = next;
    return preenWaveLfoValue(lfo, phase);
}

// Computes voice.mod. `note` follows the glide.
static float modulate(PreenWaveVoice& voice, const PreenWavePatch& patch, float note) {
    float source[PW_SRC_COUNT];
    source[PW_SRC_NONE] = 0.0f;
    for (int i = 0; i < 3; i++) {
        source[PW_SRC_ENV1 + i] = nextEnvelope(voice, i, patch.env[i]);
        source[PW_SRC_LFO1 + i] = nextLfo(voice, i, patch.lfo[i], patch.beatsPerBlock);
    }
    for (int i = 0; i < PW_MACROS; i++) {
        source[PW_SRC_MACRO1 + i] = patch.macro[i];
    }
    source[PW_SRC_VELOCITY] = voice.velocity;
    source[PW_SRC_NOTE] = note;
    source[PW_SRC_WHEEL] = patch.wheel;
    source[PW_SRC_PRESSURE] = voice.pressure > patch.pressure ? voice.pressure : patch.pressure;
    source[PW_SRC_BEND] = clampf(patch.bend + voice.bend, -1.0f, 1.0f);
    source[PW_SRC_SLIDE] = voice.slide > patch.slide ? voice.slide : patch.slide;

    float* const mod = voice.mod;
    for (int i = 0; i < PW_DST_COUNT; i++) {
        mod[i] = 0.0f;
    }
    for (int i = 0; i < patch.connections; i++) {
        const PreenWaveConnection& c = patch.connection[i];
        const float target = source[c.source] * c.amount;
        float& value = voice.smoothed[c.slot];
        value = voice.started ? value + (target - value) * c.smooth : target;
        mod[c.dest] += value;
    }
    return source[PW_SRC_ENV1];
}

bool preenWaveRender(PreenWaveVoice& voice, const PreenWavePatch& patch, float* out) {
    // Only used while a voice is rendered, so shared by all of them.
    static float mix[BLOCK_SIZE * 2];
    static float modulatorB[BLOCK_SIZE];

    const float glide = voice.glide;
    if (unlikely(glide != 0.0f)) {
        voice.glide += voice.glideInc;
        if (voice.glide * voice.glideInc >= 0.0f) {
            voice.glide = 0.0f;
        }
    }
    // voice.note is 1 for 5 octaves.
    const float note = voice.note + glide * 0.2f;
    const float volume = modulate(voice, patch, note);
    const float* const mod = voice.mod;
    const float bendOctaves = patch.bendOctaves + voice.bend * PW_MPE_BEND_OCTAVES + glide;

    // B first: it modulates A in the same block, and A modulates B one block later.
    static float osc[2][BLOCK_SIZE * 2];
    OscMix oscMix[2];
    int oscs = 0;
    for (int o = 1; o >= 0; o--) {
        const PreenWaveOscPatch& p = patch.osc[o];
        renderOscillator(voice, o, patch, bendOctaves, o == 1 ? voice.modulatorA : modulatorB, osc[o]);

        // The knob and the modulation move the level and the pan without steps.
        const float level = p.active && !p.silent ? clampf(p.level + mod[oscDest(o, PW_DST_LEVEL)], 0.0f, 1.0f) * 0.45f : 0.0f;
        const float pan = clampf(p.pan + 2.0f * mod[oscDest(o, PW_DST_PAN)], -1.0f, 1.0f);
        const float leftEnd = pan > 0.0f ? level * (1.0f - pan) : level;
        const float rightEnd = pan < 0.0f ? level * (1.0f + pan) : level;
        const float left = voice.started ? voice.oscGain[o][0] : leftEnd;
        const float right = voice.started ? voice.oscGain[o][1] : rightEnd;
        voice.oscGain[o][0] = leftEnd;
        voice.oscGain[o][1] = rightEnd;
        if (!p.active) {
            continue;
        }
        OscMix& m = oscMix[oscs++];
        m.samples = osc[o];
        m.left = left;
        m.right = right;
        m.leftInc = (leftEnd - left) * kBlockInverse;
        m.rightInc = (rightEnd - right) * kBlockInverse;
        if (patch.osc[1 - o].warp == PW_WARP_FM) {
            float* modulator = o == 1 ? modulatorB : voice.modulatorA;
            for (int k = 0; k < BLOCK_SIZE; k++) {
                modulator[k] = p.silent ? 0.0f : clampf((osc[o][2 * k] + osc[o][2 * k + 1]) * 0.45f, -0.99f, 0.99f);
            }
        }
    }

    FilterRamps end;
    // 20 Hz to 20 kHz.
    const float cutoff = clampf(patch.cutoff + mod[PW_DST_CUTOFF] + patch.keyTrack * note * (5.0f / 9.96578f), 0.0f, 1.0f);
    const float w = 20.0f * fastExp2(cutoff * 9.96578f) * (3.14159265f / PREENFM_FREQUENCY);
    const float g = w * (15.0f - w * w) / (15.0f - 6.0f * w * w); // tan(w)
    const float reso = clampf(patch.reso + mod[PW_DST_RESO], 0.0f, 1.0f);
    const float k = 1.8f - 1.7f * reso;
    voice.cutoff = cutoff;
    voice.reso = reso;
    end.a = 1.0f / (1.0f + g * (g + k));
    end.g = g;

    const float drive = clampf(patch.drive + mod[PW_DST_DRIVE], 0.0f, 1.0f);
    end.drive = (0.5f + 3.5f * drive) * kSaturateInput;
    // Drive does not change the level of the dry sound.
    end.wet = clampf(patch.filterMix + mod[PW_DST_MIX], 0.0f, 1.0f);
    end.dry = (1.0f - end.wet) * (0.75f + drive) * (1.0f / kSaturateGain);
    const float gain = clampf(patch.volume + mod[PW_DST_VOLUME], 0.0f, 1.0f) * (1.25f * kSaturateGain);
    end.amp = voice.fading ? 0.0f : volume * gain / (0.75f + drive);

    const float subLevel = clampf(patch.sub + mod[PW_DST_SUB], 0.0f, 1.0f) * 0.5f;
    const float noiseLevel = clampf(patch.noise + mod[PW_DST_NOISE], 0.0f, 1.0f) * 0.3f * (1.0f / 2147483648.0f);

    if (!voice.started) {
        voice.started = true;
        voice.filterCoef[0] = end.a;
        voice.filterCoef[1] = end.g;
        voice.drive = end.drive;
        voice.wet = end.wet;
        voice.dry = end.dry;
        voice.subLevel = subLevel;
        voice.noiseLevel = noiseLevel;
    }

    // Sub, one octave down, and noise.
    const float subFrequency = voice.frequency * 0.5f * (bendOctaves != 0.0f ? fastExp2(bendOctaves) : 1.0f);
    SubMix sub;
    sub.phase = voice.subPhase;
    sub.inc = (uint32_t)(subFrequency * kPhaseScale);
    sub.seed = voice.noiseSeed;
    sub.level = voice.subLevel;
    sub.levelInc = (subLevel - voice.subLevel) * kBlockInverse;
    voice.subLevel = subLevel;
    // The square is a triangle cut so that it rises in about 4 samples.
    sub.squareGain = 0.125f / subFrequency;
    sub.noiseGain = voice.noiseLevel;
    sub.noiseInc = (noiseLevel - voice.noiseLevel) * kBlockInverse;
    voice.noiseLevel = noiseLevel;
    if (patch.subWave == PW_SUB_SQUARE) {
        mixSourcesOf<PW_SUB_SQUARE>(oscs, oscMix, sub, mix);
    } else if (patch.subWave == PW_SUB_TRIANGLE) {
        mixSourcesOf<PW_SUB_TRIANGLE>(oscs, oscMix, sub, mix);
    } else {
        mixSourcesOf<PW_SUB_SINE>(oscs, oscMix, sub, mix);
    }
    voice.subPhase = sub.phase;
    voice.noiseSeed = sub.seed;

    switch (patch.filterType) {
    case PW_LP12:
        filterWithDry<false>(voice, end, 0.0f, 0.0f, 1.0f, mix, out);
        break;
    case PW_BAND:
        filterWithDry<false>(voice, end, 0.0f, k, 0.0f, mix, out);
        break;
    case PW_HIGH:
        filterWithDry<false>(voice, end, 1.0f, -k, -1.0f, mix, out);
        break;
    case PW_NOTCH:
        filterWithDry<false>(voice, end, 1.0f, -k, 0.0f, mix, out);
        break;
    default:
        filterWithDry<true>(voice, end, 0.0f, 0.0f, 1.0f, mix, out);
        break;
    }

    return !voice.fading && (voice.envStage[0] != PW_ENV_RELEASE || voice.envLevel[0] > 0.0f);
}
