/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

/*
 * PFM3 DSP data: oscillator shapes, user waveforms, envelope curves and the
 * LFO curve tables. They live in the engine folder so a build without PFM3
 * does not carry them.
 */

#include "Common.h"
#include "DspTables.h"
#include "Env.h"
#include "Osc.h"
#include "Pfm3Waves.h"
#include "waves.h"

float silence[1];

// User waveforms (ITCM): 1024 samples to load the old files, then 1016 for the levels.
float userWaveform[6][1024] __attribute__((section(".instruction_ram")));

// clang-format off
struct WaveTable waveTables[NUMBER_OF_WAVETABLES]  = {
        //		OSC_SHAPE_SIN = 0,
        {
                sinTable,
                0x7ff,
                1.0f,
                0.0f,
                0.0f
        },
        //		OSC_SHAPE_SAW,
        {
                sawTable,
                WAVE_SAMPLES - 1,
                1.0f,
                0.0f,
                0.0f
        },
        //		OSC_SHAPE_SQUARE,
        {
                squareTable,
                WAVE_SAMPLES - 1,
                1.0f,
                0.0f,
                0.0f
        },
        //		OSC_SHAPE_SIN_SQUARE,
        {
                sinSquareTable,
                WAVE_SAMPLES - 1,
                1.0f,
                0.0f,
                0.0f
        },
        //		OSC_SHAPE_SIN_ZERO,
        {
                sinOrZeroTable,
                WAVE_SAMPLES - 1,
                1.0f,
                0.0f,
                0.0f
        },
        //		OSC_SHAPE_SIN_POS,
        {
                sinPosTable,
                WAVE_SAMPLES - 1,
                1.0f,
                0.0f,
                0.0f
        },
        //		OSC_SHAPE_RAND,
        {
                noise,
                0x1f,
                0.0f,
                1.0f,
                0.0f
        },
        //	OSC_SHAPE_OFF,
        {
                silence,
                0x00, // Must be 0 to reset index when switching from an other shape.
                0.0f,
                0.0f,
                0.0f
        },
        //  USER waveform 1
        {
                userWaveform[0],
                WAVE_SAMPLES - 1,
                1.0f,
                0.0f,
                0.0f
        },
        //  USER waveform 2
        {
                userWaveform[1],
                WAVE_SAMPLES - 1,
                1.0f,
                0.0f,
                0.0f
        },
        //  USER waveform 3
        {
                userWaveform[2],
                WAVE_SAMPLES - 1,
                1.0f,
                0.0f,
                0.0f
        },
        //  USER waveform 4
        {
                userWaveform[3],
                WAVE_SAMPLES - 1,
                1.0f,
                0.0f,
                0.0f
        },
        //  USER waveform 5
        {
                userWaveform[4],
                WAVE_SAMPLES - 1,
                1.0f,
                0.0f,
                0.0f
        },
        //  USER waveform 6
        {
                userWaveform[5],
                WAVE_SAMPLES - 1,
                1.0f,
                0.0f,
                0.0f
        }

};
// clang-format on

#define WAVE_LEVEL(table, offset, samples) \
    { (table) + (offset), (samples) - 1, 1.0f, 0.0f, (samples) * PREENFM_FREQUENCY_INVERSED, 1.0f / (samples) }

#define BUILTIN_LEVELS(table) \
    { WAVE_LEVEL(table, 512, 256), WAVE_LEVEL(table, 768, 128), WAVE_LEVEL(table, 896, 64) }

#define USER_LEVELS(table) \
    { \
        WAVE_LEVEL(table, 512, 256), WAVE_LEVEL(table, 768, 128), WAVE_LEVEL(table, 896, 64), WAVE_LEVEL(table, 960, 32), \
            WAVE_LEVEL(table, 992, 16), WAVE_LEVEL(table, 1008, 8) \
    }

#define RICH_LEVELS(table) \
    { WAVE_LEVEL(table, 512, 256), WAVE_LEVEL(table, 768, 128), WAVE_LEVEL(table, 896, 64), WAVE_LEVEL(table, 960, 32), \
        WAVE_LEVEL(table, 992, 16) }

static const int kBuiltinLevels = 3;
static const int kRichLevels = 5;
static const int kUserLevels = 6;
// Harmonics of a waveform reduced to WAVE_SAMPLES samples.
static const int kUserHarmonics = 128;

static const struct WaveTable richLevelTables[2][kRichLevels] = {
    RICH_LEVELS(sawTable),
    RICH_LEVELS(squareTable),
};

static const struct WaveTable builtinLevelTables[2][kBuiltinLevels] = {
    BUILTIN_LEVELS(sinOrZeroTable),
    BUILTIN_LEVELS(sinPosTable),
};

static const struct WaveTable userLevelTables[6][kUserLevels] = {
    USER_LEVELS(userWaveform[0]), USER_LEVELS(userWaveform[1]), USER_LEVELS(userWaveform[2]),
    USER_LEVELS(userWaveform[3]), USER_LEVELS(userWaveform[4]), USER_LEVELS(userWaveform[5]),
};

// The saw and the square have 80 harmonics, the sine variants 20.
#define RICH_MAX_FREQUENCY    (PREENFM_FREQUENCY * .5f / 80)
#define BUILTIN_MAX_FREQUENCY (PREENFM_FREQUENCY * .5f / 20)
#define USER_MAX_FREQUENCY    (PREENFM_FREQUENCY * .5f / kUserHarmonics)

const struct WaveLevels waveLevels[NUMBER_OF_WAVETABLES] = {
    {nullptr, 0, 0, 0.0f}, // sine
    {richLevelTables[0], kRichLevels, 40, RICH_MAX_FREQUENCY},
    {richLevelTables[1], kRichLevels, 40, RICH_MAX_FREQUENCY},
    {nullptr, 0, 0, 0.0f}, // sin square: a pure sine at twice the frequency
    {builtinLevelTables[0], kBuiltinLevels, 10, BUILTIN_MAX_FREQUENCY},
    {builtinLevelTables[1], kBuiltinLevels, 10, BUILTIN_MAX_FREQUENCY},
    {nullptr, 0, 0, 0.0f}, // noise
    {nullptr, 0, 0, 0.0f}, // off
    {userLevelTables[0], kUserLevels, 64, USER_MAX_FREQUENCY},
    {userLevelTables[1], kUserLevels, 64, USER_MAX_FREQUENCY},
    {userLevelTables[2], kUserLevels, 64, USER_MAX_FREQUENCY},
    {userLevelTables[3], kUserLevels, 64, USER_MAX_FREQUENCY},
    {userLevelTables[4], kUserLevels, 64, USER_MAX_FREQUENCY},
    {userLevelTables[5], kUserLevels, 64, USER_MAX_FREQUENCY},
};

// Fills target with the average and the first harmonics of source.
static void copyHarmonics(const float* source, int sourceSize, float* target, int targetSize, int harmonics) {
    float average = 0.0f;
    for (int i = 0; i < sourceSize; i++) {
        average += source[i];
    }
    average /= sourceSize;
    for (int i = 0; i < targetSize; i++) {
        target[i] = average;
    }

    for (int h = 1; h <= harmonics; h++) {
        // A rotating (co, si) pair instead of a sine per sample.
        float step = 2.0f * (float)M_PI * h / sourceSize;
        float stepCos = cosf(step);
        float stepSin = sinf(step);
        float co = 1.0f;
        float si = 0.0f;
        float a = 0.0f;
        float b = 0.0f;
        for (int i = 0; i < sourceSize; i++) {
            a += source[i] * co;
            b += source[i] * si;
            float next = co * stepCos - si * stepSin;
            si = si * stepCos + co * stepSin;
            co = next;
        }
        a *= 2.0f / sourceSize;
        b *= 2.0f / sourceSize;

        step = 2.0f * (float)M_PI * h / targetSize;
        stepCos = cosf(step);
        stepSin = sinf(step);
        co = 1.0f;
        si = 0.0f;
        for (int i = 0; i < targetSize; i++) {
            target[i] += a * co + b * si;
            float next = co * stepCos - si * stepSin;
            si = si * stepCos + co * stepSin;
            co = next;
        }
    }
}

void buildWaveLevels(int shape) {
    const struct WaveLevels& levels = waveLevels[shape];
    int harmonics = levels.harmonics;
    for (int l = 0; l < levels.count; l++) {
        const struct WaveTable& level = levels.tables[l];
        copyHarmonics(waveTables[shape].table, WAVE_SAMPLES, (float*)level.table, level.max + 1, harmonics);
        harmonics >>= 1;
    }
}

void convertUserWaveform(int index, int sampleCount) {
    float* samples = userWaveform[index];
    if (sampleCount < WAVE_SAMPLES) {
        // Repeat the samples: a short waveform keeps its steps.
        for (int i = WAVE_SAMPLES - 1; i >= 0; i--) {
            samples[i] = samples[i * sampleCount / WAVE_SAMPLES];
        }
    } else if (sampleCount > WAVE_SAMPLES) {
        float* source = (float*)storageBuffer;
        memcpy(source, samples, sampleCount * sizeof(float));
        copyHarmonics(source, sampleCount, samples, WAVE_SAMPLES, kUserHarmonics);
    }
    buildWaveLevels(index + 8);
}

float envLinear[] = {0.0f, 1.0f};

float envExponential[] = {0.000000, 0.062148, 0.120174, 0.174684, 0.225892, 0.273997, 0.319188, 0.361640, 0.401521, 0.438985, 0.474180,
                          0.507242, 0.538301, 0.567478, 0.594887, 0.620636, 0.644825, 0.667548, 0.688895, 0.708948, 0.727786, 0.745483,
                          0.762108, 0.777725, 0.792397, 0.806179, 0.819126, 0.831289, 0.842715, 0.853449, 0.863532, 0.873005, 0.881903,
                          0.890263, 0.898115, 0.905493, 0.912423, 0.918933, 0.925049, 0.930794, 0.936192, 0.941262, 0.946025, 0.950499,
                          0.954703, 0.958651, 0.962361, 0.965846, 0.969119, 0.972195, 0.975083, 0.977797, 0.980347, 0.982742, 0.984992,
                          0.987105, 0.989091, 0.990956, 0.992708, 0.994354, 0.995901, 0.997353, 0.998718, 1.000000};
float envLog[] = {0.000000, 0.000080, 0.00018,  0.000495, 0.001016, 0.001775, 0.002799, 0.004115, 0.005746, 0.007714, 0.010039,
                  0.012739, 0.015834, 0.019343, 0.02328,  0.027662, 0.032505, 0.037824, 0.043635, 0.049949, 0.056784, 0.06415,
                  0.072062, 0.080532, 0.089573, 0.099197, 0.109416, 0.120242, 0.131687, 0.143762, 0.156477, 0.169845, 0.183876,
                  0.198579, 0.213966, 0.230048, 0.246834, 0.264334, 0.282558, 0.301516, 0.321217, 0.341672, 0.362888, 0.384875,
                  0.407643, 0.431201, 0.455557, 0.480722, 0.506701, 0.533505, 0.561143, 0.589623, 0.618952, 0.64914,  0.680195,
                  0.712123, 0.744936, 0.778638, 0.81324,  0.848748, 0.88517,  0.922515, 0.960788, 1};

// User curves (DTCM).
float userEnvCurves[4][64];

struct table allLfoTables[CURVE_TYPE_MAX] = {{envExponential, 63},   {envLinear, 1},         {envLog, 63},          {userEnvCurves[0], 63},
                                             {userEnvCurves[1], 63}, {userEnvCurves[2], 63}, {userEnvCurves[3], 63}};
