/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef FMINI_STORAGE_H_
#define FMINI_STORAGE_H_

#include <stdint.h>
#include <string.h>

#include "FminiParams.h"
#include "TimbreParams.h"

/*
 * Engine blob layout inside a 1024-byte patch slot:
 *   [0  .. 28)   FminiParams
 *   [28 .. 44)   12-byte preset name + padding
 *   [44 .. 180)  TimbreSharedParams
 * The storage layer writes the magic at ALIGNED_PATCH_SIZE - 5.
 *
 * Shared by FminiEngine and the bank generator so the two cannot drift apart.
 */

// The init patch.
inline void fminiDefaultParams(FminiParams& p) {
    p.wave = 0; // SAW
    p.dtn = 12;
    p.mix = 64;
    p.nois = 0;
    p.cut = 90;
    p.res = 30;
    p.drv = 0;
    p.ktr = 64;
    p.ftype = 0; // LP
    p.fenv = 30;
    p.atk = 10;
    p.dec = 60;
    p.sus = 100;
    p.rel = 40;
}

inline uint32_t fminiBuildStorageBlob(uint8_t* out, uint32_t maxSize, const FminiParams& params, const TimbreSharedParams& shared) {
    const uint32_t nameOffset = sizeof(FminiParams);
    const uint32_t sharedOffset = nameOffset + 16;
    if (maxSize < sharedOffset + sizeof(TimbreSharedParams)) {
        return 0;
    }
    memcpy(out, &params, sizeof(FminiParams));
    memcpy(out + nameOffset, shared.presetName, 13);
    memcpy(out + sharedOffset, &shared, sizeof(TimbreSharedParams));
    return sharedOffset + sizeof(TimbreSharedParams);
}

#endif
