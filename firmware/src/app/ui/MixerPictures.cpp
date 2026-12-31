/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "MixerPictures.h"

extern uint16_t tftPalette565[NUMBER_OF_TFT_COLORS];

static const CanvasColor kUnlit = canvasRgb(0x2c4256);
static const CanvasColor kCenter = canvasRgb(0x8f9bad);
static const CanvasColor kMark = canvasRgb(0xe8edf5);
static const CanvasColor kSwitchOff = canvasRgb(0x606c7c);

static const int kTextDy = 2, kPictureDy = 23, kPictureH = 3;
static const int kPictureX = 5, kPictureW = 60;
static const int kSwitchW = 22;
static const int kJacks = 6;

// The colors of the palette have their bytes swapped for the panel.
static CanvasColor paletteColor(TFT_COLOR color) {
    return __builtin_bswap16(tftPalette565[color]);
}

static float clamp(float value, float min, float max) {
    return value < min ? min : (value > max ? max : value);
}

static void paintPicture(Canvas& canvas, const MixerValue& value, int x, int y) {
    const CanvasColor color = paletteColor(value.color);

    switch (value.picture) {
    case MIXER_PICTURE_BAR:
        canvas.fill(x, y, kPictureW, kPictureH, kUnlit);
        if (value.lit) {
            canvas.fill(x, y, (int)(clamp(value.amount, 0.0f, 1.0f) * kPictureW + 0.5f), kPictureH, color);
        }
        break;
    case MIXER_PICTURE_CENTER: {
        canvas.fill(x, y, kPictureW, kPictureH, kUnlit);
        if (!value.lit) {
            break;
        }
        const int middle = x + kPictureW / 2;
        const float amount = clamp(value.amount, -1.0f, 1.0f);
        const int size = (int)((amount < 0.0f ? -amount : amount) * (kPictureW / 2) + 0.5f);
        canvas.fill(amount < 0.0f ? middle - size : middle, y, size, kPictureH, color);
        canvas.fill(middle, y - 2, 1, kPictureH + 4, kCenter);
        break;
    }
    case MIXER_PICTURE_BLOCKS: {
        const int step = kPictureW / value.count;
        const int gap = step > 5 ? 2 : 1;
        const int left = x + (kPictureW - step * value.count + gap) / 2;
        for (int i = 0; i < value.count; i++) {
            const bool lit = value.lit && i >= value.first && i <= value.last;
            canvas.fill(left + i * step, y, step - gap, kPictureH, lit ? color : kUnlit);
        }
        break;
    }
    case MIXER_PICTURE_JACKS:
        for (int i = 0; i < kJacks; i++) {
            // By pairs
            const int left = x - 1 + i * 10 + i / 2 * 2;
            const CanvasColor jack = value.lit && i >= value.first && i <= value.last ? color : kUnlit;
            canvas.fill(left + 1, y - 1, 6, 6, jack);
            canvas.fill(left, y, 8, 4, jack);
            canvas.fill(left + 3, y + 1, 2, 2, paletteColor(COLOR_BLUE_VERY_DARK));
        }
        break;
    case MIXER_PICTURE_RANGE: {
        canvas.fill(x, y, kPictureW, kPictureH, kUnlit);
        if (!value.lit) {
            break;
        }
        const int from = value.first * (kPictureW - 1) / 127;
        const int to = value.last * (kPictureW - 1) / 127;
        canvas.fill(x + from, y, to - from + 1, kPictureH, color, 0.65f);
        const int mark = (int)value.amount * (kPictureW - 1) / 127;
        canvas.fill(x + mark - 1, y - 2, 3, kPictureH + 4, kMark);
        break;
    }
    case MIXER_PICTURE_SWITCH: {
        const int left = x + (kPictureW - kSwitchW) / 2;
        canvas.fill(left, y - 2, kSwitchW, 7, value.lit ? color : kUnlit);
        canvas.fill(value.lit ? left + kSwitchW - 10 : left + 1, y - 1, 9, 5, value.lit ? kMark : kSwitchOff);
        break;
    }
    case MIXER_PICTURE_COLOR:
        canvas.fill(x, y - 2, kPictureW, 6, color);
        break;
    default:
        break;
    }
}

void MixerPictures::draw(FirmwareTftDisplay* tft, int row, int x, int y, const MixerValue& value) {
    boxes_[row].x = (int16_t)x;
    boxes_[row].y = (int16_t)y;
    boxes_[row].value = value;
    tft->drawCanvas(this, (uint8_t)row, (uint16_t)y, HEIGHT);
}

void MixerPictures::paintCanvas(int zone, Canvas& canvas) {
    if (zone >= NUMBER_OF_ROWS) {
        return;
    }
    const Box& box = boxes_[zone];
    const MixerValue& value = box.value;
    canvas.fill(box.x, box.y, WIDTH, HEIGHT - 1, paletteColor(COLOR_BLUE_VERY_DARK));
    canvas.fill(box.x, box.y + HEIGHT - 1, WIDTH, 1, paletteColor(COLOR_BLUE_EDGE));

    const FontDef& font = value.small ? Font_Small : Font_Large;
    const int textDy = value.picture == MIXER_PICTURE_NONE ? (HEIGHT - font.height) / 2
                                                           : kTextDy + (Font_Large.height - font.height) / 2;
    canvas.textCentered(value.text, box.x + WIDTH / 2, box.y + textDy, paletteColor(value.textColor), font);
    paintPicture(canvas, value, box.x + kPictureX, box.y + kPictureDy);
}
