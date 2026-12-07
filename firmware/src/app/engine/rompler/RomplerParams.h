/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef ROMPLER_PARAMS_H_
#define ROMPLER_PARAMS_H_

#include <stdint.h>

// Phase 1: root note, level and a simple attack/release envelope. The WAV /
// streaming phases add loop points and sample selection.
enum RomplerLoopMode : uint8_t {
    ROMPLER_LOOP_ONESHOT = 0,
    ROMPLER_LOOP_FORWARD = 1,
};

struct RomplerParams {
    uint8_t rootNote; // MIDI note the sample plays back at its native rate
    uint8_t level;    // 0..127
    uint8_t attack;   // 0..127 (0 = instant)
    uint8_t release;  // 0..127 (0 = instant)
    uint8_t loopMode; // RomplerLoopMode
    uint8_t start;    // 0..127 -> fraction of the file (playback start)
    uint8_t end;      // 0..127 -> fraction of the file (playback end)
};

#endif
