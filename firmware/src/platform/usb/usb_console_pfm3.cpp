/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

/*
 * PFM3 side of the USB console: user waveforms, user envelope curves and the
 * builtin oscillator shapes. This is the only console file that knows about
 * PFM3; the console itself only sees the six calls above.
 */

#include "usb_console_pfm3.h"

#if ENGINE_ENABLED_PFM3

#include "Common.h"
#include "CommonParam.h"
#include "Pfm3DspTables.h"
#include "Pfm3UserTables.h"
#include "UserEnvCurve.h"
#include "UserWaveform.h"
#include "waves.h"

namespace {

enum TableRange : uint8_t { RANGE_NONE, RANGE_USER_WAVE, RANGE_USER_ENV, RANGE_BUILTIN };

TableRange rangeOf(uint32_t target) {
    if (target >= 21 && target <= 26) {
        return RANGE_USER_WAVE;
    }
    if (target >= 31 && target <= 34) {
        return RANGE_USER_ENV;
    }
    if (target >= 41 && target <= 46) {
        return RANGE_BUILTIN;
    }
    return RANGE_NONE;
}

int indexOf(uint32_t target) {
    if (target >= 21 && target <= 26) {
        return (int)(target - 21);
    }
    if (target >= 31 && target <= 34) {
        return (int)(target - 31);
    }
    return (int)(target - 41);
}

// A pushed sine keeps its new sample count and the derived increments. The other
// shapes always have the same size: only their smaller levels change.
void finalizeBuiltinWaveform(int index, int sampleCount) {
    if (index != 0) {
        buildWaveLevels(index);
        return;
    }
    waveTables[index].max = sampleCount - 1;
    waveTables[index].precomputedValue = (float)sampleCount * waveTables[index].useFreq * PREENFM_FREQUENCY_INVERSED;
    waveTables[index].phaseMul = 1.f / (float)sampleCount;
    sinTableSize = (uint16_t)sampleCount;
}

} // namespace

bool pfm3DumpSize(uint32_t target, uint16_t* count) {
    switch (rangeOf(target)) {
    case RANGE_USER_WAVE:
        *count = (uint16_t)(waveTables[indexOf(target) + 8].max + 1);
        return true;
    case RANGE_USER_ENV:
        *count = 64;
        return true;
    case RANGE_BUILTIN:
        *count = (uint16_t)(waveTables[indexOf(target)].max + 1);
        return true;
    default:
        return false;
    }
}

bool pfm3DumpSample(uint32_t target, uint16_t ordinal, float* value) {
    const int index = indexOf(target);
    switch (rangeOf(target)) {
    case RANGE_USER_WAVE:
        *value = userWaveform[index][ordinal];
        return true;
    case RANGE_USER_ENV:
        *value = userEnvCurves[index][ordinal];
        return true;
    case RANGE_BUILTIN:
        *value = waveTables[index].table[ordinal];
        return true;
    default:
        return false;
    }
}

bool pfm3PushSample(uint32_t target, uint16_t ordinal, float value) {
    const int index = indexOf(target);
    switch (rangeOf(target)) {
    case RANGE_USER_WAVE:
        pfm3UserWaveform()->setUserWaveformSample(index, ordinal, value);
        return true;
    case RANGE_USER_ENV:
        pfm3UserEnvCurve()->setUserEnvCurveSample(index, ordinal, value);
        return true;
    case RANGE_BUILTIN:
        if (value != value) {
            value = 0.0f;
        } else if (value < -1.0f) {
            value = -1.0f;
        } else if (value > 1.0f) {
            value = 1.0f;
        }
        ((float*)waveTables[index].table)[ordinal] = value;
        return true;
    default:
        return false;
    }
}

bool pfm3PushFinalize(uint32_t target, const char name[4], uint16_t count) {
    const int index = indexOf(target);
    switch (rangeOf(target)) {
    case RANGE_USER_WAVE:
        pfm3UserWaveform()->finalizeUserWaveform(index, name);
        return true;
    case RANGE_USER_ENV:
        pfm3UserEnvCurve()->finalizeUserEnvCurve(index, name);
        return true;
    case RANGE_BUILTIN:
        setBuiltinShapeName(index, name);
        finalizeBuiltinWaveform(index, count);
        return true;
    default:
        return false;
    }
}

bool pfm3Save(uint32_t target) {
    switch (rangeOf(target)) {
    case RANGE_USER_WAVE:
        return pfm3UserWaveform()->saveUserWaveform(indexOf(target));
    case RANGE_USER_ENV:
        return pfm3UserEnvCurve()->saveUserEnvCurve(indexOf(target));
    default:
        return false;
    }
}

#else // !ENGINE_ENABLED_PFM3

/*
 * PFM3 is not in this build: the console keeps its protocol but every table
 * access reports "not available", so the host gets the usual target error.
 */

bool pfm3DumpSize(uint32_t target, uint16_t* count) {
    (void)target;
    (void)count;
    return false;
}

bool pfm3DumpSample(uint32_t target, uint16_t ordinal, float* value) {
    (void)target;
    (void)ordinal;
    (void)value;
    return false;
}

bool pfm3PushSample(uint32_t target, uint16_t ordinal, float value) {
    (void)target;
    (void)ordinal;
    (void)value;
    return false;
}

bool pfm3PushFinalize(uint32_t target, const char name[4], uint16_t count) {
    (void)target;
    (void)name;
    (void)count;
    return false;
}

bool pfm3Save(uint32_t target) {
    (void)target;
    return false;
}

#endif // ENGINE_ENABLED_PFM3
