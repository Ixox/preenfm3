#ifndef WAVES_H_
#define WAVES_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

extern float sinTable[];
extern float squareTable[];
extern float sawTable[];
extern float sinPosTable[];
extern float sinOrZeroTable[];
extern float sinSquareTable[];

// Live sample count of sinTable (power of two, <= 2048). Pushing waveform 41
// from the USB console can shrink it; the LFO and the FX must follow.
extern uint16_t sinTableSize;

// Maps a 0..2047 phase onto the current sine table. Identity when the table is
// 2048 samples; loops over the live size otherwise.
static inline float sinTableLookup(uint32_t phase2048) {
    return sinTable[(phase2048 * (uint32_t)sinTableSize) >> 11];
}

void initWaveTables(void);

#ifdef __cplusplus
}
#endif

#endif /* WAVES_H_ */