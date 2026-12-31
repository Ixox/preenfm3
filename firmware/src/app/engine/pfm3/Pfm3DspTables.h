/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef PFM3_DSP_TABLES_H_
#define PFM3_DSP_TABLES_H_

#include "Common.h"

#define NUMBER_OF_WAVETABLES 14

/*
 * PFM3 DSP data (definitions in Pfm3DspTables.cpp). Only the PFM3 engine and
 * the code that owns its user tables may use them; everything else goes
 * through the engine.
 */
extern float silence[1];
extern float userWaveform[6][1024];
extern struct WaveTable waveTables[NUMBER_OF_WAVETABLES];

// Smaller tables with fewer harmonics, for the high notes. waveTables[] is the
// first level: above maxFrequency use tables[0], above twice that tables[1]...
struct WaveLevels {
    const struct WaveTable* tables;
    uint8_t count; // 0: this shape has only its first level
    uint8_t harmonics; // kept in tables[0], halved at each level
    float maxFrequency;
};
extern const struct WaveLevels waveLevels[NUMBER_OF_WAVETABLES];

// Computes the smaller levels of a shape from its first one. Not for the audio path.
void buildWaveLevels(int shape);
// Converts a user waveform to WAVE_SAMPLES samples, in place, then builds its levels.
void convertUserWaveform(int index, int sampleCount);
extern float userEnvCurves[4][64];
extern struct table allLfoTables[];
extern float envLinear[];

#endif /* PFM3_DSP_TABLES_H_ */
