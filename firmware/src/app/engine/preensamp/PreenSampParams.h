/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef PREENSAMP_PARAMS_H_
#define PREENSAMP_PARAMS_H_

#include <stdint.h>

// Phase 1: root note, level and a simple attack/release envelope. The WAV /
// streaming phases add loop points and sample selection.
enum PreenSampLoopMode : uint8_t {
    PREENSAMP_LOOP_ONESHOT = 0,
    PREENSAMP_LOOP_FORWARD = 1,
};

// Start/end are 14-bit fractions of the file so the zoomed view can place a
// marker with ~1 pixel accuracy up to 100x (0 = first frame, MAX = last).
#define PREENSAMP_POS_MAX 16383

// Parameter (0..PREENSAMP_POS_MAX) -> absolute frame. The product needs 64 bits:
// param * frames overflows 32 bits for any sample longer than 262144 frames
// (8 s at 32 kHz), which silently truncated the start and end pointers.
static inline uint32_t sampFrameFromParam(uint16_t param, uint32_t frames) {
    return (uint32_t)(((uint64_t)param * frames) / (PREENSAMP_POS_MAX + 1));
}

struct PreenSampParams {
    uint8_t rootNote;  // MIDI note the sample plays back at its native rate
    uint8_t level;     // 0..200, 100 = unity (a full-scale sample plays at full scale)
    uint8_t attack;    // 0..127 (0 = instant)
    uint8_t release;   // 0..127 (0 = instant)
    uint8_t loopMode;  // PreenSampLoopMode
    uint8_t xfade;     // 0 = no loop crossfade, 1 = equal-power crossfade
    uint16_t start;    // 0..PREENSAMP_POS_MAX -> fraction of the file (playback start)
    uint16_t end;      // 0..PREENSAMP_POS_MAX -> fraction of the file (playback end)
};

// Length of the loop crossfade, in source frames. The last XFADE_FRAMES before
// `end` are mixed with the XFADE_FRAMES that follow `start`, and the head wraps
// to `start + XFADE_FRAMES`. Both partners are resident: the streamer already
// buffers the frames after `loopStart` while the head is close to `loopEnd`
// (see buildNeededRanges() in PreenSampSample.cpp).
#define PREENSAMP_XFADE_FRAMES 256

#endif
