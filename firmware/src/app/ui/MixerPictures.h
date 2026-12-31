/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef MIXER_PICTURES_H_
#define MIXER_PICTURES_H_

#include "FirmwareTftDisplay.h"

enum MixerPicture {
    MIXER_PICTURE_NONE = 0,
    MIXER_PICTURE_BAR,     // amount, 0 to 1
    MIXER_PICTURE_CENTER,  // amount, -1 to 1
    MIXER_PICTURE_BLOCKS,  // first to last are lit, of count
    MIXER_PICTURE_JACKS,   // first to last are lit
    MIXER_PICTURE_RANGE,   // notes first to last, the mark is on amount
    MIXER_PICTURE_SWITCH,  // on if lit
    MIXER_PICTURE_COLOR
};

// A value of the mixer: its text, and a small picture of it in one color.
struct MixerValue {
    char text[10];
    bool small;  // font
    TFT_COLOR textColor;
    TFT_COLOR color;
    MixerPicture picture;
    bool lit;
    float amount;
    int8_t first, last, count;
};

// The boxes of the values of a mixer page, one per row.
class MixerPictures : public CanvasPainter {
public:
    static const int WIDTH = 70;
    static const int HEIGHT = 30;

    // Draws the box of the row, with its top left corner in x, y.
    void draw(FirmwareTftDisplay* tft, int row, int x, int y, const MixerValue& value);
    void paintCanvas(int zone, Canvas& canvas) override;

private:
    static const int NUMBER_OF_ROWS = 6;

    struct Box {
        int16_t x, y;
        MixerValue value;
    };
    Box boxes_[NUMBER_OF_ROWS];
};

#endif
