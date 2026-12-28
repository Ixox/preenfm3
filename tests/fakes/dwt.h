// Host replacement for firmware/src/platform/clock/dwt.h: the real one reads
// the cycle counter at a fixed address. Every measure is 0 here.
#ifndef DWT_H_
#define DWT_H_

#include "RingBuffer.h"

typedef RingBuffer<uint32_t, 32> CYCCNT_buffer;

#define CYCLE_MEASURE_START(x) (x).insert(0)
#define CYCLE_MEASURE_END() \
    do {                    \
    } while (0)

#endif
