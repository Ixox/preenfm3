/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef PFM3_WAVES_H_
#define PFM3_WAVES_H_

#ifdef __cplusplus
extern "C" {
#endif

// PFM3 oscillator shapes other than sine (the sine is shared, in synth/waves.c).
extern float squareTable[];
extern float sawTable[];
extern float sinPosTable[];
extern float sinOrZeroTable[];
extern float sinSquareTable[];

// Copies the flash images into the RAM tables above.
void initPfm3Waves(void);

#ifdef __cplusplus
}
#endif

#endif /* PFM3_WAVES_H_ */
