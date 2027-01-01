/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef TB303_PICTURE_H_
#define TB303_PICTURE_H_

#include "FirmwareTftDisplay.h"

// A low-pass filter moved by a decay envelope, on normal and accented notes.
struct FilterPicture {
    float restHz; // cutoff without the envelope
    float envOctaves;
    float accentOctaves;
    float resonance; // 0 to 1
    float attackMs;
    float decayMs;
    float accentDecayMs;
    float feedbackHighpassHz; // in the resonance loop
    float volumeDecayMs;
    uint8_t sweep; // 0: filter response, 1: cutoff over time
};

// The picture of the oscilloscope, `data` is a FilterPicture: the response at rest
// and at the envelope peaks, or the cutoff over 2 seconds (`sweep`).
void paintTb303Filter(Canvas& canvas, const OscilloArea& area, const void* data);

#endif
