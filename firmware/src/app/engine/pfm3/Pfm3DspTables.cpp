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

// User waveforms (DTCM).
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
                0x7ff,
                1.0f,
                0.0f,
                0.0f
        },
        //		OSC_SHAPE_SQUARE,
        {
                squareTable,
                0x7ff,
                1.0f,
                0.0f,
                0.0f
        },
        //		OSC_SHAPE_SIN_SQUARE,
        {
                sinSquareTable,
                0x3ff,
                1.0f,
                0.0f,
                0.0f
        },
        //		OSC_SHAPE_SIN_ZERO,
        {
                sinOrZeroTable,
                0x3ff,
                1.0f,
                0.0f,
                0.0f
        },
        //		OSC_SHAPE_SIN_POS,
        {
                sinPosTable,
                0x3ff,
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
                0x3ff,
                1.0f,
                0.0f,
                0.0f
        },
        //  USER waveform 2
        {
                userWaveform[1],
                0x3ff,
                1.0f,
                0.0f,
                0.0f
        },
        //  USER waveform 3
        {
                userWaveform[2],
                0x3ff,
                1.0f,
                0.0f,
                0.0f
        },
        //  USER waveform 4
        {
                userWaveform[3],
                0x3ff,
                1.0f,
                0.0f,
                0.0f
        },
        //  USER waveform 5
        {
                userWaveform[4],
                0x3ff,
                1.0f,
                0.0f,
                0.0f
        },
        //  USER waveform 6
        {
                userWaveform[5],
                0x3ff,
                1.0f,
                0.0f,
                0.0f
        }

};
// clang-format on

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
