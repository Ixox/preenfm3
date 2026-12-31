/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef RANDOM_TOOLS_H_
#define RANDOM_TOOLS_H_

#include <stdint.h>

#include "stm32h7xx_hal.h"

extern RNG_HandleTypeDef hrng;

// 0 to max - 1.
static inline int getRandomInt(int max) {
    uint32_t rnd;
    HAL_RNG_GenerateRandomNumber(&hrng, &rnd);
    return rnd % max;
}

// min to max, both included.
static inline int getRandomBetween(int min, int max) {
    return min + getRandomInt(max - min + 1);
}

static inline float getRandomFloat(float min, float max) {
    uint32_t rnd;
    HAL_RNG_GenerateRandomNumber(&hrng, &rnd);
    float f = ((float)(rnd % 100000)) / 100000.0f;
    return f * (max - min) + min;
}

#endif
