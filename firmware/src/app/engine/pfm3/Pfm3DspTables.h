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
extern float userEnvCurves[4][64];
extern struct table allLfoTables[];
extern float envLinear[];

#endif /* PFM3_DSP_TABLES_H_ */
