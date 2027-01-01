/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "ParamCell.h"

#include <string.h>

extern uint16_t tftPalette565[NUMBER_OF_TFT_COLORS];

static const CanvasColor kName = canvasRgb(0x969eaa);
static const CanvasColor kNameOff = canvasRgb(0x4c5058);
static const CanvasColor kLine = canvasRgb(0x2c3038);
static const CanvasColor kWhite = canvasRgb(0xffffff);

static const int kTextX = 4, kValueDy = 15, kBarDy = 36, kBarW = 70, kBarH = 3;
// More characters are drawn in the small font.
static const int kLargeChars = 7;

// The colors of the palette have their bytes swapped for the panel.
CanvasColor canvasShade(TFT_COLOR color, int percent) {
    const uint32_t c = __builtin_bswap16(tftPalette565[color]);
    const uint32_t r = (c >> 11) * percent / 100;
    const uint32_t g = ((c >> 5) & 0x3f) * percent / 100;
    const uint32_t b = (c & 0x1f) * percent / 100;
    return (CanvasColor)((r << 11) | (g << 5) | b);
}

static const int kPanelRadius = 4;

// Each pixel once, except in the corners: they are mixed with the background.
void paintPanel(Canvas& canvas, int x, int y, int w, int h, CanvasColor border, CanvasColor fill) {
    static const int k = kPanelRadius;
    for (int corner = 0; corner < 4; corner++) {
        const int cx = corner & 1 ? x + w - k : x, cy = corner & 2 ? y + h - k : y;
        canvas.setClip(cx, cy, cx + k, cy + k);
        canvas.roundBox(x, y, w, h, k, 1.0f, border, fill);
    }
    canvas.setClip(x, y, x + w, y + h);
    canvas.fill(x + k, y, w - 2 * k, 1, border);
    canvas.fill(x + k, y + 1, w - 2 * k, k - 1, fill);
    canvas.fill(x, y + k, 1, h - 2 * k, border);
    canvas.fill(x + 1, y + k, w - 2, h - 2 * k, fill);
    canvas.fill(x + w - 1, y + k, 1, h - 2 * k, border);
    canvas.fill(x + k, y + h - k, w - 2 * k, k - 1, fill);
    canvas.fill(x + k, y + h - 1, w - 2 * k, 1, border);
}

static void copyTrimmed(char* out, int size, const char* in) {
    int n = 0;
    while (*in == ' ') {
        in++;
    }
    while (n < size - 1 && in[n] != 0) {
        out[n] = in[n];
        n++;
    }
    while (n > 0 && out[n - 1] == ' ') {
        n--;
    }
    out[n] = 0;
}

static int appendNumber(char* out, int value) {
    char digits[10];
    int n = 0;
    do {
        digits[n++] = (char)('0' + value % 10);
        value /= 10;
    } while (value > 0 && n < 9);
    for (int i = 0; i < n; i++) {
        out[i] = digits[n - 1 - i];
    }
    out[n] = 0;
    return n;
}

void ParamCell::setName(const char* name) {
    copyTrimmed(name_, sizeof(name_), name);
}

void ParamCell::setText(const char* text) {
    copyTrimmed(value_, sizeof(value_), text);
}

void ParamCell::setInt(int value) {
    char text[12];
    int n = 0;
    if (value < 0) {
        text[n++] = '-';
        value = -value;
    }
    appendNumber(text + n, value);
    setText(text);
}

void ParamCell::setFloat(float value) {
    const float magnitude = value < 0.0f ? -value : value;
    const bool twoDecimals = magnitude < 10.0f;
    const int scale = twoDecimals ? 100 : 10;
    const int integer = (int)(magnitude + 0.0005f);
    const int fraction = (int)((magnitude - integer) * scale + 0.0005f);

    char text[24];
    int n = 0;
    // Not "-0.00"
    if (value < 0.0f && (integer != 0 || fraction != 0)) {
        text[n++] = '-';
    }
    n += appendNumber(text + n, integer);
    text[n++] = '.';
    if (twoDecimals && fraction < 10) {
        text[n++] = '0';
    }
    appendNumber(text + n, fraction);
    setText(text);
}

void ParamCell::setPercent(float value) {
    int percent = (int)(value * 100.0f + 0.5f);
    percent = percent < 0 ? 0 : (percent > 100 ? 100 : percent);
    char text[12];
    const int n = appendNumber(text, percent);
    text[n] = '%';
    text[n + 1] = 0;
    setText(text);
}

void ParamCell::setRange(float value, float min, float max) {
    if (max <= min) {
        return;
    }
    bar_ = BAR_RANGE;
    part_ = (value - min) / (max - min);
    part_ = part_ < 0.0f ? 0.0f : (part_ > 1.0f ? 1.0f : part_);
    zero_ = min < 0.0f && max > 0.0f ? -min / (max - min) : 0.0f;
}

void ParamCell::setChoice(int index, int count) {
    bar_ = count > 1 ? BAR_CHOICE : BAR_NONE;
    count_ = count;
    index_ = index < 0 ? 0 : (index >= count ? count - 1 : index);
}

bool ParamCell::isNone() const {
    return strcmp(value_, "None") == 0;
}

void ParamCell::paintBar(Canvas& canvas, int x, int y, int w, int h, CanvasColor color) const {
    if (bar_ == BAR_CHOICE && count_ <= 9) {
        for (int i = 0; i < count_; i++) {
            const int from = (w + 2) * i / count_;
            const int to = (w + 2) * (i + 1) / count_ - 2;
            canvas.fill(x + from, y, to - from, h, i == index_ ? color : kLine);
        }
        return;
    }
    if (bar_ == BAR_NONE) {
        return;
    }
    canvas.fill(x, y, w, h, kLine);
    if (bar_ == BAR_CHOICE) {
        canvas.fill(x + (w - 8) * index_ / (count_ - 1), y, 8, h, color);
        return;
    }
    // At least 2 pixels, to see where the value is.
    int from = (int)(w * (part_ < zero_ ? part_ : zero_) + 0.5f);
    int to = (int)(w * (part_ < zero_ ? zero_ : part_) + 0.5f);
    if (to - from < 2) {
        from = from > w - 2 ? w - 2 : from;
        to = from + 2;
    }
    canvas.fill(x + from, y, to - from, h, color);
}

void ParamCell::paintValue(Canvas& canvas, int x, int y, bool centered, CanvasColor color) const {
    const bool large = strlen(value_) <= (size_t)kLargeChars;
    const FontDef& font = large ? Font_Large : Font_Small;
    y += large ? 0 : 2;
    if (centered) {
        canvas.textCentered(value_, x, y, color, font);
    } else {
        canvas.text(value_, x, y, color, font);
    }
}

void ParamCell::paint(Canvas& canvas, int encoder, TFT_COLOR color, TFT_COLOR background, TFT_COLOR changed) const {
    const int x = left(encoder), y = top(encoder);
    const int tileY = y - TILE_MARGIN;
    const CanvasColor tile = canvasShade(color, 6);
    canvas.setClip(x, tileY, x + PITCH_X, tileY + TILE_HEIGHT);
    // The background only where the tile does not cover it.
    static const int kTileW = 77;
    const CanvasColor back = canvasShade(background, 100);
    canvas.fill(x, tileY, 1, TILE_HEIGHT, back);
    canvas.fill(x + 1 + kTileW, tileY, PITCH_X - 1 - kTileW, TILE_HEIGHT, back);
    for (int corner = 0; corner < 4; corner++) {
        canvas.fill(corner & 1 ? x + 1 + kTileW - kPanelRadius : x + 1, corner & 2 ? tileY + TILE_HEIGHT - kPanelRadius : tileY,
                    kPanelRadius, kPanelRadius, back);
    }
    paintPanel(canvas, x + 1, tileY, kTileW, TILE_HEIGHT, tile, tile);
    canvas.setClip(x, tileY, x + PITCH_X, tileY + TILE_HEIGHT);
    canvas.text(name_, x + kTextX, y, available_ && !readOnly_ ? kName : kNameOff);
    if (!available_) {
        return;
    }
    const bool hasChanged = changed != COLOR_NONE;
    const CanvasColor lit = canvasShade(changed, 100);
    if (readOnly_) {
        paintValue(canvas, x + kTextX, y + kValueDy, false, kNameOff);
        return;
    }
    paintValue(canvas, x + kTextX, y + kValueDy, false, wrong_ ? canvasShade(COLOR_RED, 100) : (hasChanged ? lit : kWhite));
    paintBar(canvas, x + kTextX, y + kBarDy, kBarW, kBarH, hasChanged ? lit : canvasShade(color, 100));
}

void ParamCell::paintMatrix(Canvas& canvas, int encoder, bool linked, TFT_COLOR color, TFT_COLOR background, TFT_COLOR changed) const {
    // The second line joins the first one at kJoinX.
    static const int kBoxW = 77, kBoxH = 39, kJoinX = 160, kLinkDy = 19;
    const int x = left(encoder), y = top(encoder);
    const bool hasChanged = changed != COLOR_NONE;
    const CanvasColor lit = canvasShade(changed, 100);
    const CanvasColor link = canvasShade(color, 75);
    const CanvasColor join = linked ? link : kLine;

    if (encoder == 1) {
        const int middle = x + 39;
        canvas.setClip(78, y, 162, y + PITCH_Y);
        canvas.fill(78, y, 84, PITCH_Y, canvasShade(background, 100));
        canvas.textCentered(name_, middle, y, kName);
        canvas.fill(78, y + kLinkDy, 84, 2, link);
        canvas.fill(kJoinX, y + kLinkDy + 2, 2, PITCH_Y, join);
        paintBar(canvas, x, y + kLinkDy - 2, 76, 6, hasChanged ? lit : canvasShade(color, 100));
        paintValue(canvas, middle, y + kLinkDy + 7, true, hasChanged ? lit : kWhite);
        return;
    }

    const int from = encoder == 5 ? kJoinX : x;
    canvas.setClip(from, y, x + PITCH_X, y + HEIGHT);
    canvas.fill(from, y, x + PITCH_X - from, HEIGHT, canvasShade(background, 100));
    if (encoder == 5) {
        canvas.fill(kJoinX, y, 2, kLinkDy + 2, join);
        canvas.fill(kJoinX, y + kLinkDy, 4, 2, join);
    }
    const bool used = !isNone();
    canvas.roundBox(x + 1, y, kBoxW, kBoxH, 5.0f, 1.0f, used ? link : kLine, canvasShade(used ? color : background, used ? 20 : 100));
    canvas.textCentered(name_, x + 39, y + 5, used ? kName : kNameOff);
    paintValue(canvas, x + 39, y + 20, true, hasChanged ? lit : (used ? kWhite : kNameOff));
}
