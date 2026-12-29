/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef DRUM909_PARAMS_H_
#define DRUM909_PARAMS_H_

#include <stdint.h>

#include "9W9/x0x_param.h"

// Keep in sync with DR_NUM / DR_MAX_PARAMS in drum909.h.
#define DRUM909_DRUM_COUNT 11
#define DRUM909_MAX_PARAMS 11

// Room for the parameters of any 808 drum, more than D8_NUM_PARAMS.
#define DRUM808_MAX_PARAMS 8

struct Drum909Params {
    uint8_t pots[DRUM909_DRUM_COUNT + 1][DRUM909_MAX_PARAMS]; // the first presets stop here
    uint8_t pots808[DRUM909_DRUM_COUNT][DRUM808_MAX_PARAMS];
    uint8_t model[DRUM909_DRUM_COUNT]; // 0 = 909, 1 = 808, 2 = conga, claves, maracas
};

// Contexts of the engine parameters. 0 to 10 are the drums (DR_BD..DR_RD) with
// their 909 parameters, 11 is the kit.
#define DRUM909_CONTEXT_808   12 // 12 to 22: the drums with their 808 parameters
#define DRUM909_CONTEXT_MODEL 23 // parameter = drum

// nullptr when there is no such parameter.
const x0x_param_t* drum909ParamDesc(int paramId, int context);
int drum909ParamValue(const Drum909Params& params, int paramId, int context);

#endif
