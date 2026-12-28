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

#include <math.h>
#include <stdint.h>

// Stored in the presets. The settings added later are in PreenSampModParams,
// PreenSampPositions and PreenSampTuning, below.
enum PreenSampLoopMode : uint8_t {
    PREENSAMP_LOOP_ONESHOT = 0,
    PREENSAMP_LOOP_FORWARD = 1,
};

// Presets saved before PreenSampPositions hold the markers as 14-bit fractions of the
// file (0 = first frame, MAX = last).
#define PREENSAMP_POS_MAX 16383

struct PreenSampParams {
    uint8_t rootNote;  // MIDI note the sample plays back at its native rate
    uint8_t oldLevel;  // 0..200, 100 = unity, only in the presets: see PreenSampTuning::gain
    uint8_t attack;    // 0..127 (0 = instant)
    uint8_t release;   // 0..127 (0 = instant)
    uint8_t loopMode;  // PreenSampLoopMode
    uint8_t xfade;     // PreenSampXfade
    uint16_t oldStart; // 0..PREENSAMP_POS_MAX, only in the presets: see PreenSampPositions
    uint16_t oldEnd;
};

// Settings added after PreenSampParams. Stored at the end of the preset behind a
// tag, so the offsets of the older presets do not move.
#define PREENSAMP_MOD_TAG 0x31444F4D // "MOD1"

enum PreenSampParamId {
    // 0..7 are the PreenSampParams fields.
    PREENSAMP_PARAM_VELO = 8,
    PREENSAMP_PARAM_ENV2_ATTACK,
    PREENSAMP_PARAM_ENV2_DECAY,
    PREENSAMP_PARAM_ENV2_SUSTAIN,
    PREENSAMP_PARAM_ENV2_RELEASE,
    PREENSAMP_PARAM_ENV2_DEST,
    PREENSAMP_PARAM_ENV2_AMOUNT,
    PREENSAMP_PARAM_LFO_SHAPE,
    PREENSAMP_PARAM_LFO_SPEED,
    PREENSAMP_PARAM_LFO_SYNC,
    PREENSAMP_PARAM_LFO_RESTART,
    PREENSAMP_PARAM_LFO_DEST,
    PREENSAMP_PARAM_LFO_AMOUNT,
    PREENSAMP_PARAM_LAST,
    PREENSAMP_PARAM_LOOP_START = PREENSAMP_PARAM_LAST, // a position, not a one-byte value
    PREENSAMP_PARAM_FINE,
    PREENSAMP_PARAM_GAIN,
    PREENSAMP_PARAM_STEREO
};

enum PreenSampModDest : uint8_t {
    PREENSAMP_DEST_FX1_PARAM1 = 0,
    PREENSAMP_DEST_FX1_PARAM2,
    PREENSAMP_DEST_FX1_MIX,
    PREENSAMP_DEST_COUNT
};

enum PreenSampLfoShape : uint8_t {
    PREENSAMP_LFO_SINE = 0,
    PREENSAMP_LFO_TRIANGLE,
    PREENSAMP_LFO_SAW,
    PREENSAMP_LFO_SQUARE,
    PREENSAMP_LFO_RANDOM,
    PREENSAMP_LFO_SHAPE_COUNT
};

// Every value but oldLoopStart is one byte, in PreenSampParamId order.
struct PreenSampModParams {
    uint32_t tag;
    uint8_t velo; // 0 = velocity ignored, 127 = full range
    uint8_t env2Attack;
    uint8_t env2Decay;
    uint8_t env2Sustain;
    uint8_t env2Release;
    uint8_t env2Dest;
    int8_t env2Amount; // -100..100
    uint8_t lfoShape;
    uint8_t lfoSpeed; // Hz, or a note division when lfoSync is on
    uint8_t lfoSync;
    uint8_t lfoRestart; // 1 = each note starts its own LFO
    uint8_t lfoDest;
    int8_t lfoAmount; // -100..100
    uint8_t hasTuning; // only in the presets: PreenSampTuning follows PreenSampPositions
    uint16_t oldLoopStart; // like PreenSampParams::oldStart
};
static_assert(sizeof(PreenSampModParams) == 20, "PreenSampModParams is stored in the presets");

// The markers, in frames. Stored at the end of the preset, after PreenSampModParams.
#define PREENSAMP_POSITIONS_TAG 0x31534F50 // "POS1"

struct PreenSampPositions {
    uint32_t tag;
    uint32_t start;
    uint32_t end;       // first frame that is not played
    uint32_t loopStart; // not after start: the loop begins at start
    uint32_t frames;    // length of the sample they were set for, 0 = not known yet
};
static_assert(sizeof(PreenSampPositions) == 20, "PreenSampPositions is stored in the presets");

// Stored at the end of the preset, after PreenSampPositions.
#define PREENSAMP_TUNING_TAG 0x314E5554 // "TUN1"

struct PreenSampTuning {
    uint32_t tag;
    int8_t fine; // cents added to the pitch, -50..50
    uint8_t stereo; // 1 = a stereo sample is played in stereo, with two voices of the pool
    int16_t gain; // tenths of dB, -400..400, or PREENSAMP_GAIN_OFF
};
static_assert(sizeof(PreenSampTuning) == 8, "PreenSampTuning is stored in the presets");
#define PREENSAMP_FINE_MAX  50
#define PREENSAMP_GAIN_MAX  400
#define PREENSAMP_GAIN_STEP 5 // one encoder detent
#define PREENSAMP_GAIN_OFF  (-PREENSAMP_GAIN_MAX - PREENSAMP_GAIN_STEP)

// At 0 dB, a full-scale sample plays at full scale.
static inline float sampGainFactor(int gain) {
    return gain <= PREENSAMP_GAIN_OFF ? 0.0f : powf(10.0f, (float)gain * (1.0f / 200.0f));
}

// Level in the presets of the older firmwares.
static inline uint8_t sampOldLevel(int gain) {
    const float level = 100.0f * sampGainFactor(gain) + 0.5f;
    return (uint8_t)(level < 200.0f ? level : 200.0f);
}

static inline int16_t sampGainFromOldLevel(uint8_t level) {
    return level == 0 ? (int16_t)PREENSAMP_GAIN_OFF : (int16_t)lroundf(200.0f * log10f((float)level * 0.01f));
}

// Live parameters. PreenSampParams comes first: getPatchMemory() is read as one.
struct PreenSampPatch : PreenSampParams {
    PreenSampModParams mod;
    PreenSampPositions pos;
    PreenSampTuning tuning;
};

static inline uint32_t sampScalePosition(uint32_t position, uint32_t from, uint32_t to) {
    return (uint32_t)(((uint64_t)position * to) / from);
}

// Adapt the markers to the length of the sample. They keep their proportions.
static inline void sampSetLength(PreenSampPositions& pos, uint32_t frames) {
    if (frames == 0 || pos.frames == frames) {
        return;
    }
    if (pos.frames == 0) {
        pos.start = 0;
        pos.end = frames;
        pos.loopStart = 0;
    } else {
        pos.start = sampScalePosition(pos.start, pos.frames, frames);
        pos.end = sampScalePosition(pos.end, pos.frames, frames);
        pos.loopStart = sampScalePosition(pos.loopStart, pos.frames, frames);
        if (pos.end <= pos.start) {
            pos.end = pos.start + 1;
        }
    }
    pos.frames = frames;
}

// Position in the presets of the older firmwares.
static inline uint16_t sampOldPosition(uint32_t position, uint32_t frames) {
    if (frames == 0) {
        return 0;
    }
    const uint32_t old = (uint32_t)(((uint64_t)position * (PREENSAMP_POS_MAX + 1) + frames / 2) / frames);
    return (uint16_t)(old < PREENSAMP_POS_MAX ? old : PREENSAMP_POS_MAX);
}

static inline bool sampIsModParam(int id) {
    return id >= PREENSAMP_PARAM_VELO && id < PREENSAMP_PARAM_LAST;
}

static inline bool sampModIsAmount(int id) {
    return id == PREENSAMP_PARAM_ENV2_AMOUNT || id == PREENSAMP_PARAM_LFO_AMOUNT;
}

static inline int sampModMin(int id) {
    return sampModIsAmount(id) ? -100 : 0;
}

static inline int sampModMax(int id) {
    switch (id) {
    case PREENSAMP_PARAM_ENV2_DEST:
    case PREENSAMP_PARAM_LFO_DEST:
        return PREENSAMP_DEST_COUNT - 1;
    case PREENSAMP_PARAM_LFO_SHAPE:
        return PREENSAMP_LFO_SHAPE_COUNT - 1;
    case PREENSAMP_PARAM_LFO_SYNC:
    case PREENSAMP_PARAM_LFO_RESTART:
        return 1;
    case PREENSAMP_PARAM_ENV2_AMOUNT:
    case PREENSAMP_PARAM_LFO_AMOUNT:
        return 100;
    default:
        return 127;
    }
}

static inline int sampModGet(const PreenSampModParams& mod, int id) {
    const uint8_t raw = (&mod.velo)[id - PREENSAMP_PARAM_VELO];
    return sampModIsAmount(id) ? (int)(int8_t)raw : (int)raw;
}

static inline void sampModSet(PreenSampModParams& mod, int id, int value) {
    if (value < sampModMin(id)) {
        value = sampModMin(id);
    } else if (value > sampModMax(id)) {
        value = sampModMax(id);
    }
    (&mod.velo)[id - PREENSAMP_PARAM_VELO] = (uint8_t)value;
}

// Loop start really used.
static inline uint32_t sampLoopStart(const PreenSampPatch& patch) {
    return patch.pos.loopStart > patch.pos.start ? patch.pos.loopStart : patch.pos.start;
}

// Synced LFO: lfoSpeed is split in equal parts, one per note division.
#define PREENSAMP_LFO_DIV_COUNT 11

static inline int sampLfoDivision(int speed) {
    return speed * PREENSAMP_LFO_DIV_COUNT / 128;
}

static inline int sampLfoSpeedForDivision(int division) {
    return (division * 128 + 64) / PREENSAMP_LFO_DIV_COUNT;
}

// 0..127 -> 0.05..20 Hz
static inline float sampLfoHz(int speed) {
    return 0.05f * powf(400.0f, (float)speed * (1.0f / 127.0f));
}

// Length of the loop crossfade. 1 was the only length of the older firmwares.
enum PreenSampXfade : uint8_t {
    PREENSAMP_XFADE_OFF = 0,
    PREENSAMP_XFADE_256 = 1,
    PREENSAMP_XFADE_128 = 2,
    PREENSAMP_XFADE_512 = 3,
    PREENSAMP_XFADE_1024 = 4,
    PREENSAMP_XFADE_COUNT
};
#define PREENSAMP_XFADE_MAX_FRAMES 1024
#define PREENSAMP_XFADE_MIN_FRAMES 32

static inline uint32_t sampXfadeFrames(int xfade) {
    static const uint16_t kFrames[PREENSAMP_XFADE_COUNT] = {0, 256, 128, 512, 1024};
    return xfade >= 0 && xfade < PREENSAMP_XFADE_COUNT ? kFrames[xfade] : 0;
}

// The loop as it is played and streamed: the last `fade` frames before `end` are mixed
// with the `fade` frames that follow `start`, then the head wraps to `start + fade`.
struct PreenSampLoop {
    uint32_t start;
    uint32_t end;
    uint32_t fade;
};

// The fade uses frames out of the loop, before its start then after its end, so that
// the loop repeats every `loopEnd - loopStart` frames. When there are none, as in a
// loop of the whole file, it is taken from the loop, which is then shorter. Only the
// frames from `first` to `frames` can be read.
static inline PreenSampLoop sampPlaceFade(uint32_t loopStart, uint32_t loopEnd, uint32_t first, uint32_t frames,
                                          uint32_t fade) {
    if (fade > (loopEnd - loopStart) / 2) {
        fade = (loopEnd - loopStart) / 2;
    }
    const uint32_t free = loopStart > first ? loopStart - first : 0;
    const uint32_t before = fade < free ? fade : free;
    const uint32_t left = frames > loopEnd ? frames - loopEnd : 0;
    const uint32_t after = fade - before < left ? fade - before : left;
    const uint32_t found = before + after;
    if (found < fade && found < PREENSAMP_XFADE_MIN_FRAMES) {
        return PreenSampLoop{loopStart, loopEnd, fade};
    }
    return PreenSampLoop{loopStart - before, loopEnd + after, found};
}

// The loop with its crossfade setting. `half` is the size of the stream buffers: when
// the loop is too long to stay in the two of them, the fade is behind the head as soon
// as it wraps, so it leaves half a block to read the next one.
static inline PreenSampLoop sampPlayedLoop(uint32_t loopStart, uint32_t loopEnd, uint32_t first, uint32_t frames,
                                           int xfade, uint32_t half) {
    const PreenSampLoop loop = sampPlaceFade(loopStart, loopEnd, first, frames, sampXfadeFrames(xfade));
    const uint32_t length = loop.end - loop.start;
    if (length <= 2 * half) {
        return loop;
    }
    const uint32_t blocks = (length + half - 1) / half;
    const uint32_t maxFade = length / blocks / 2;
    return loop.fade > maxFade ? sampPlaceFade(loopStart, loopEnd, first, frames, maxFade) : loop;
}

#endif
