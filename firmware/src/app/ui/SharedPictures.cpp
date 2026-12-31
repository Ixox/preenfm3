/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "SharedPictures.h"

static constexpr CanvasColor kWhite = canvasRgb(0xffffff);
static constexpr CanvasColor kDim = canvasRgb(0x8f9bad);
static constexpr CanvasColor kBlack = canvasRgb(0x000000);

constexpr const char* const arpModeNames[ARP_STEP_MODE_COUNT] = {"Normal", "Tie",  "Oct up", "Ratchet",
                                                                 "Chord",  "Slap", "Dyad",   "Oct down"};
constexpr CanvasColor arpModeColors[ARP_STEP_MODE_COUNT] = {kDim,
                                                            canvasRgb(0x4fd6e8),
                                                            canvasRgb(0x5f8cff),
                                                            kWhite,
                                                            canvasRgb(0xffc14d),
                                                            canvasRgb(0xff5f5f),
                                                            canvasRgb(0xf48fd0),
                                                            canvasRgb(0xb49bff)};
constexpr const char* const fx2LongNames[FILTER2_LAST] = {"Off",      "Flanger", "Dimension", "Chorus",    "Wide",
                                                          "Doubler",  "3 voices", "Bode",     "Delay",     "Ping pong",
                                                          "Diffuse",  "Grain 1", "Grain 2",   "St. band"};
static_assert(arpModeNames[ARP_STEP_MODE_COUNT - 1] != nullptr, "arpModeNames");
static_assert(arpModeColors[ARP_STEP_MODE_COUNT - 1] != 0, "arpModeColors");
static_assert(fx2LongNames[FILTER2_LAST - 1] != nullptr, "fx2LongNames");

void setArpSteps(StepPicture& picture, uint16_t mask, uint16_t accent, int length, const int modes[16]) {
    for (int k = 0; k < 16; k++) {
        const bool on = (mask >> k & 1) != 0;
        picture.height[k] = !on ? 0 : ((accent >> k & 1) != 0 ? STEP_HEIGHT_ACCENT : STEP_HEIGHT_NORMAL);
        picture.mode[k] = (uint8_t)modes[k];
    }
    picture.length = (uint8_t)(length < 1 ? 1 : (length > 16 ? 16 : length));
}

void paintSteps(Canvas& canvas, const StepPicture& picture, int x, int base, int pitch, int height, CanvasColor color,
                CanvasColor emptyColor) {
    static const int kCapH = 5;
    const int barW = pitch - (pitch > 10 ? 3 : 2);
    if (picture.cursor >= 0) {
        canvas.fill(x + picture.cursor * pitch, base + 5, barW, 3, kWhite);
    }
    for (int k = 0; k < picture.length; k++, x += pitch) {
        const bool played = k == picture.played;
        if (picture.height[k] == 0) {
            canvas.fill(x, base - 3, barW, 3, played ? color : emptyColor);
            continue;
        }
        const int h = (picture.height[k] * height + 50) / 100;
        canvas.fill(x, base - h, barW, h, color, played ? 1.0f : 0.55f);
        if (picture.mode[k] != ARP_STEP_MODE_NORM) {
            canvas.fill(x, base - h - kCapH - 2, barW, kCapH, arpModeColors[picture.mode[k]]);
        }
    }
}

void paintEffectBox(Canvas& canvas, const char* name, int x, int y, int w, int h, CanvasColor color, bool on, float alpha) {
    canvas.fill(x, y, w, h, kBlack);
    canvas.fill(x, y, w, h, color, alpha);
    // No room for the line over the text in a thin box.
    if (h >= 20) {
        canvas.fill(x, y, w, 2, color);
    }
    canvas.textCentered(name, x + w / 2, y + h / 2 - 6, on ? kWhite : kDim);
}

void paintEffects(Canvas& canvas, const EffectPicture& picture, int x, int y, int w, int h, CanvasColor color, CanvasColor offColor) {
    const int pitch = h / picture.count;
    const bool thin = pitch < 24;
    const int boxH = thin ? pitch - 2 : (pitch < 30 ? 20 : 24);
    const int margin = thin ? 2 : 6;
    // The value has 4 characters.
    const int boxW = w - 2 * margin - 34;
    y += (pitch - boxH) / 2;
    for (int k = 0; k < picture.count; k++, y += pitch) {
        const bool on = picture.on[k];
        if (k > 0 && !thin) {
            canvas.fill(x + margin + boxW / 2 - 1, y - pitch + boxH, 2, pitch - boxH, color, 0.55f);
        }
        paintEffectBox(canvas, picture.name[k], x + margin, y, boxW, boxH, on ? color : offColor, on, k == picture.selected ? 0.45f : 0.2f);
        if (on) {
            char text[5];
            int length = 0;
            const int percent = picture.percent[k];
            if (percent >= 100) {
                text[length++] = (char)('0' + percent / 100);
            }
            if (percent >= 10) {
                text[length++] = (char)('0' + percent / 10 % 10);
            }
            text[length++] = (char)('0' + percent % 10);
            text[length++] = '%';
            text[length] = 0;
            canvas.textRight(text, x + w - margin, y + boxH / 2 - 6, k == picture.selected ? kWhite : kDim);
        }
    }
}
