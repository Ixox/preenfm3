/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef FMINI_PARAMS_H_
#define FMINI_PARAMS_H_

#include <stddef.h>
#include <stdint.h>

#include "FminiDsp.h"

// One entry per FMINI_P_* index, in the same order, so the struct can be
// handed to fminiSetParams() as an int16_t array.
struct FminiParams {
    int16_t wave;  // 0..6: saw, square, tri, sine, PWM, SYNC, SUB
    int16_t dtn;   // 0..127
    int16_t mix;   // 0..127
    int16_t nois;  // 0..127
    int16_t cut;   // 0..127
    int16_t res;   // 0..127
    int16_t drv;   // 0..127
    int16_t ktr;   // 0..127
    int16_t ftype; // 0 LP, 1 BP, 2 HP
    int16_t fenv;  // -64..63
    int16_t atk;   // 0..127
    int16_t dec;   // 0..127
    int16_t sus;   // 0..127
    int16_t rel;   // 0..127
};

static_assert(sizeof(FminiParams) == FMINI_P_COUNT * sizeof(int16_t), "FminiParams must match FMINI_P_COUNT");
static_assert(offsetof(FminiParams, wave) == FMINI_P_WAVE * sizeof(int16_t), "FminiParams order");
static_assert(offsetof(FminiParams, dtn) == FMINI_P_DTN * sizeof(int16_t), "FminiParams order");
static_assert(offsetof(FminiParams, ftype) == FMINI_P_FTYPE * sizeof(int16_t), "FminiParams order");
static_assert(offsetof(FminiParams, fenv) == FMINI_P_FENV * sizeof(int16_t), "FminiParams order");
static_assert(offsetof(FminiParams, atk) == FMINI_P_ATK * sizeof(int16_t), "FminiParams order");
static_assert(offsetof(FminiParams, rel) == FMINI_P_REL * sizeof(int16_t), "FminiParams order");

#endif
