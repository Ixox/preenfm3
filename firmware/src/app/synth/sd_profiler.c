#include "sd_profiler.h"

#include "stm32h7xx_hal.h"

/* 480 MHz core: one microsecond is 480 cycles. */
#define SD_PROF_CYCLES_PER_US 480u

static volatile uint32_t sdProfMax[SD_PROF_COUNT];
static volatile uint32_t sdProfCallCount[SD_PROF_COUNT];
static volatile uint32_t sdProfSlowCount[SD_PROF_COUNT];
static volatile uint8_t sdProfOn = 0;

static const char* const sdProfNames[SD_PROF_COUNT] = {"open", "read", "write", "seek", "scan", "load", "loop"};

void sdProfInit(void) {
    /* DWT cycle counter: only used for sub-millisecond resolution. */
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    sdProfReset();
    sdProfOn = 1;
}

void sdProfSetEnabled(int on) {
    sdProfOn = on ? 1 : 0;
}

int sdProfEnabled(void) {
    return sdProfOn;
}

SdProfStamp sdProfStart(void) {
    SdProfStamp s;
    s.tick = HAL_GetTick();
    s.cycles = DWT->CYCCNT;
    return s;
}

void sdProfEnd(int op, SdProfStamp start) {
    if (!sdProfOn || op < 0 || op >= SD_PROF_COUNT) {
        return;
    }

    const uint32_t nowTick = HAL_GetTick();
    const uint32_t tickDelta = nowTick - start.tick;
    uint32_t us;

    if (tickDelta == 0) {
        /* Less than one millisecond: measure the remainder in cycles. The delta
           cannot wrap here because it is bounded by one tick. */
        const uint32_t cycles = DWT->CYCCNT - start.cycles;
        us = cycles / SD_PROF_CYCLES_PER_US;
        if (us > 1000u) {
            us = 1000u;
        }
    } else {
        /* One millisecond or more: the tick counter is authoritative and never
           wraps into a bogus value. */
        us = tickDelta * 1000u;
    }

    if (us > sdProfMax[op]) {
        sdProfMax[op] = us;
    }
    sdProfCallCount[op]++;
    if (us >= SD_PROF_SLOW_US) {
        sdProfSlowCount[op]++;
    }
}

uint32_t sdProfMaxUs(int op) {
    return (op >= 0 && op < SD_PROF_COUNT) ? sdProfMax[op] : 0;
}

uint32_t sdProfCalls(int op) {
    return (op >= 0 && op < SD_PROF_COUNT) ? sdProfCallCount[op] : 0;
}

uint32_t sdProfSlow(int op) {
    return (op >= 0 && op < SD_PROF_COUNT) ? sdProfSlowCount[op] : 0;
}

void sdProfReset(void) {
    for (int i = 0; i < SD_PROF_COUNT; i++) {
        sdProfMax[i] = 0;
        sdProfCallCount[i] = 0;
        sdProfSlowCount[i] = 0;
    }
}

const char* sdProfName(int op) {
    return (op >= 0 && op < SD_PROF_COUNT) ? sdProfNames[op] : "";
}
