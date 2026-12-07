#ifndef SD_PROFILER_H
#define SD_PROFILER_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Temporary instrumentation: duration of the FatFs calls that run in the main
 * loop. Those calls block everything behind them (audio streaming, the USB tap
 * ring), so their tail latency is what matters, not their throughput.
 *
 * Two clocks are sampled together:
 *  - HAL_GetTick() (1 ms, wraps after 49 days): used for anything >= 1 ms, so a
 *    long call can never be mis-reported because of a counter wrap;
 *  - DWT->CYCCNT (480 MHz, 2 ns): used only when the tick did not advance, for
 *    sub-millisecond resolution.
 *
 * Using CYCCNT alone is unsafe: it is 32 bits and wraps every 8.947 s, and a
 * stale/zero start stamp turns into a bogus ~8947 ms reading.
 */

enum {
    SD_PROF_OPEN = 0,
    SD_PROF_READ,
    SD_PROF_WRITE,
    SD_PROF_SEEK,
    SD_PROF_SCAN, /* f_opendir + f_readdir */
    SD_PROF_LOAD, /* whole sampLoadWav() */
    SD_PROF_LOOP, /* whole preenfm3Loop() iteration */
    SD_PROF_COUNT
};

typedef struct {
    uint32_t tick;
    uint32_t cycles;
} SdProfStamp;

/* Enable the cycle counter. Call once at boot. */
void sdProfInit(void);

void sdProfSetEnabled(int on);
int sdProfEnabled(void);

/* Take a stamp before the call, then pass it to sdProfEnd(). */
SdProfStamp sdProfStart(void);
void sdProfEnd(int op, SdProfStamp start);

/* Worst duration in microseconds since the last reset. */
uint32_t sdProfMaxUs(int op);
uint32_t sdProfCalls(int op);
/* Calls at or above SD_PROF_SLOW_US (long enough to starve the ROM stream). */
uint32_t sdProfSlow(int op);

void sdProfReset(void);

const char* sdProfName(int op);

/* 43 ms is the ROM stream buffer; anything above starts eating audio. */
#define SD_PROF_SLOW_US 40000u

#ifdef __cplusplus
}
#endif

#endif
