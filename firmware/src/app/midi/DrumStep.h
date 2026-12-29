/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef DRUM_STEP_H_
#define DRUM_STEP_H_

#include <stdint.h>

/*
 * One step of a drum sequence, in the 8 bytes of a normal step:
 *   bits 0..11   one bit per drum that plays
 *   bits 12..59  one byte per hit, in the order of the drums, 6 at most
 *   bits 60..63  free, 0
 * Byte of a hit: level - 1 (4 bits), ratchet - 1 (2 bits), probability (2 bits).
 */
#define DRUM_STEP_MAX_DRUMS 12
#define DRUM_STEP_MAX_HITS  6
#define DRUM_STEP_LEVELS    16

struct DrumHit {
    uint8_t level;   // 1..16
    uint8_t ratchet; // 1..4
    uint8_t chance;  // 0..3: 100, 75, 50, 25 %
};

// A drum of an engine, as the drum steps page needs it.
struct DrumInfo {
    uint8_t note;
    const char* name; // 2 letters
};

static inline int drumStepSlot(uint64_t step, int drum) {
    return __builtin_popcount((uint32_t)step & ((1u << drum) - 1));
}

static inline int drumStepCount(uint64_t step) {
    return __builtin_popcount((uint32_t)step & 0xfff);
}

static inline bool drumStepGet(uint64_t step, int drum, DrumHit& hit) {
    const int slot = drumStepSlot(step, drum);
    if (((step >> drum) & 1) == 0 || slot >= DRUM_STEP_MAX_HITS) {
        return false;
    }
    const uint8_t data = (uint8_t)(step >> (12 + slot * 8));
    hit.level = (uint8_t)((data & 0x0f) + 1);
    hit.ratchet = (uint8_t)(((data >> 4) & 3) + 1);
    hit.chance = data >> 6;
    return true;
}

static inline uint64_t drumStepRemove(uint64_t step, int drum) {
    if (((step >> drum) & 1) == 0) {
        return step;
    }
    const int slot = drumStepSlot(step, drum);
    const uint32_t mask = (uint32_t)step & 0xfff & ~(1u << drum);
    const uint64_t data = (step >> 12) & 0xffffffffffffull;
    const uint64_t below = data & ((1ull << (slot * 8)) - 1);
    const uint64_t above = (data >> (slot * 8 + 8)) << (slot * 8);
    return mask | ((below | above) << 12);
}

// Adds or replaces the hit of a drum. False, and no change, when the step is full.
static inline bool drumStepSet(uint64_t& step, int drum, const DrumHit& hit) {
    const uint64_t without = drumStepRemove(step, drum);
    if (drumStepCount(without) >= DRUM_STEP_MAX_HITS) {
        return false;
    }
    const int slot = drumStepSlot(without, drum);
    const uint64_t data = (without >> 12) & 0xffffffffffffull;
    const uint64_t below = data & ((1ull << (slot * 8)) - 1);
    const uint64_t above = (data >> (slot * 8)) << (slot * 8 + 8);
    const uint64_t value = (uint64_t)((hit.level - 1) | ((hit.ratchet - 1) << 4) | (hit.chance << 6)) << (slot * 8);
    step = ((uint32_t)without & 0xfff) | (1u << drum) | ((below | value | above) << 12);
    return true;
}

static inline uint8_t drumLevelToVelocity(int level) {
    return (uint8_t)(level * 127 / DRUM_STEP_LEVELS);
}

static inline uint8_t drumVelocityToLevel(int velocity) {
    const int level = (velocity + 7) / 8;
    return (uint8_t)(level < 1 ? 1 : (level > DRUM_STEP_LEVELS ? DRUM_STEP_LEVELS : level));
}

static inline uint8_t drumChanceToPercent(int chance) {
    return (uint8_t)(100 - chance * 25);
}

// 0 is 100 %, as in a normal step.
static inline uint8_t drumPercentToChance(int percent) {
    if (percent == 0 || percent >= 88) {
        return 0;
    }
    return percent >= 63 ? 1 : (percent >= 38 ? 2 : 3);
}

// General MIDI drums, when a drum sequence plays on an engine without its own.
static const DrumInfo kGmDrums[DRUM_STEP_MAX_DRUMS] = {{36, "BD"}, {38, "SD"}, {41, "LT"}, {45, "MT"}, {48, "HT"}, {37, "RS"},
                                                       {39, "CP"}, {42, "CH"}, {46, "OH"}, {49, "CR"}, {51, "RD"}, {56, "CB"}};

// -1 when no drum has this note.
static inline int gmDrumOfNote(int note) {
    switch (note) {
    case 35: note = 36; break;
    case 40: note = 38; break;
    case 43: note = 41; break;
    case 47: note = 45; break;
    case 50: note = 48; break;
    case 44: note = 42; break;
    case 57: note = 49; break;
    case 59: note = 51; break;
    default: break;
    }
    for (int d = 0; d < DRUM_STEP_MAX_DRUMS; d++) {
        if (kGmDrums[d].note == note) {
            return d;
        }
    }
    return -1;
}

#endif
