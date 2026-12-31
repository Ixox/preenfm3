/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef SHARED_PICTURES_H_
#define SHARED_PICTURES_H_

#include <stdint.h>

#include "Canvas.h"
#include "SynthState.h"
#include "engine/pfm3/Pfm3Params.h"

/*
 * Pictures of the steps (arpeggiator, step sequencer) and of the effects, in any
 * size and color. Used by the oscilloscope area and by the editors that draw the
 * whole screen.
 *
 * Clear them with memset() first: FirmwareTftDisplay compares them with memcmp().
 */
struct StepPicture {
    uint8_t height[16]; // in %, 0 for an empty step
    uint8_t mode[16];   // ArpStepMode: color of the cap
    uint8_t length;
    int8_t cursor; // step being edited, -1 for none
    int8_t played; // -1 for none
};

// Heights of the arpeggiator
static const uint8_t STEP_HEIGHT_NORMAL = 61;
static const uint8_t STEP_HEIGHT_ACCENT = 100;

// The effects in the order of the sound.
struct EffectPicture {
    static const int MAX = 3;
    char name[MAX][10];
    uint8_t percent[MAX];
    bool on[MAX];
    uint8_t count;
    uint8_t selected;
};

// By ArpStepMode
extern const char* const arpModeNames[ARP_STEP_MODE_COUNT];
extern const CanvasColor arpModeColors[ARP_STEP_MODE_COUNT];
// By FILTER2_TYPE, 9 characters at most
extern const char* const fx2LongNames[FILTER2_LAST];

// mask and accent have one bit for each step.
void setArpSteps(StepPicture& picture, uint16_t mask, uint16_t accent, int length, const int modes[16]);

// `base` is under the bars, `pitch` is the width of a step, `height` is the one of
// the highest bar, without its cap.
void paintSteps(Canvas& canvas, const StepPicture& picture, int x, int base, int pitch, int height, CanvasColor color,
                CanvasColor emptyColor);
void paintEffectBox(Canvas& canvas, const char* name, int x, int y, int w, int h, CanvasColor color, bool on, float alpha = 0.2f);
// From top to bottom, with their values.
void paintEffects(Canvas& canvas, const EffectPicture& picture, int x, int y, int w, int h, CanvasColor color, CanvasColor offColor);

#endif
