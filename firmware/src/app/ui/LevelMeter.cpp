/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "LevelMeter.h"

extern uint16_t tftPalette565[NUMBER_OF_TFT_COLORS];

static const CanvasColor kBlack = 0;
static const CanvasColor kThreshold = canvasRgb(0xc0c0c0);

static const int kLed = 3, kLedStep = 4;
static const int kReductionW = 3;
// Without a compressor, a meter thicker than this is made thinner: it looks like
// the ones that have a compressor.
static const int kThick = 10;
static const int kOffPercent = 17, kTrackPercent = 15;
static const uint32_t kPeakMs = 1000;

// The colors of the palette have their bytes swapped for the panel.
static CanvasColor shadeOf(TFT_COLOR color, int percent) {
    const uint32_t c = __builtin_bswap16(tftPalette565[color]);
    const uint32_t r = (c >> 11) * percent / 100;
    const uint32_t g = ((c >> 5) & 0x3f) * percent / 100;
    const uint32_t b = (c & 0x1f) * percent / 100;
    return (CanvasColor)((r << 11) | (g << 5) | b);
}

// `db` from the start of the meter, on `size` steps.
static int stepsOf(float db, int size) {
    const int n = (int)(db * (float)size / (float)METER_DB_RANGE + 0.5f);
    return db <= 0.0f ? 0 : (n > size ? size : n);
}

bool LevelMeter::setPlace(const Rect& rect, const MeterColors& colors, bool vertical, bool compressor) {
    const bool sameRect = rect.x == rect_.x && rect.y == rect_.y && rect.w == rect_.w && rect.h == rect_.h && vertical == vertical_;
    const bool same = sameRect && compressor == compressor_ && colors.low == colors_.low && colors.mid == colors_.mid &&
                      colors.high == colors_.high;
    if (!sameRect) {
        // Not the same number of LEDs
        wanted_.peak = 0;
    }
    rect_ = rect;
    colors_ = colors;
    vertical_ = vertical;
    compressor_ = compressor;
    ledCount_ = (uint8_t)((length() + kLedStep - kLed) / kLedStep);
    return same;
}

void LevelMeter::setLevel(const MeterLevel& level, uint32_t now) {
    wanted_.lit = (uint8_t)stepsOf(level.volume + level.gainReduction + METER_DB_RANGE, ledCount_);
    if (wanted_.lit >= wanted_.peak || now - peakMs_ >= kPeakMs) {
        wanted_.peak = wanted_.lit;
        peakMs_ = now;
    }
    wanted_.reduction = compressor_ && level.gainReduction < -0.5f ? (uint8_t)stepsOf(-level.gainReduction, length()) : 0;
    const int threshold = stepsOf(level.threshold + METER_DB_RANGE, length() - 1);
    wanted_.threshold = compressor_ ? (uint8_t)threshold : 0;
}

bool LevelMeter::hasChanged() const {
    return wanted_.lit != shown_.lit || wanted_.peak != shown_.peak || wanted_.reduction != shown_.reduction ||
           wanted_.threshold != shown_.threshold;
}

Rect LevelMeter::area(int from, int size, int side, int thickness) const {
    if (vertical_) {
        return {(int16_t)(rect_.x + side), (int16_t)(rect_.y + rect_.h - from - size), (int16_t)thickness, (int16_t)size};
    }
    return {(int16_t)(rect_.x + from), (int16_t)(rect_.y + side), (int16_t)size, (int16_t)thickness};
}

void LevelMeter::clear(Canvas& canvas) const {
    canvas.fill(rect_.x, rect_.y, rect_.w, rect_.h, kBlack);
}

bool LevelMeter::paintPart(Canvas& canvas, int part, bool all, Rect& rows) const {
    const int across = vertical_ ? rect_.w : rect_.h;

    if (part < ledCount_) {
        const bool lit = isLit(wanted_, part);
        if (!all && lit == isLit(shown_, part)) {
            return false;
        }
        // Red for the last 6 dB, the middle color for the 12 dB before.
        const int percent = (part * 2 + 1) * 50 / ledCount_;
        const TFT_COLOR color = percent < 70 ? colors_.low : (percent < 90 ? colors_.mid : colors_.high);
        const int thin = across > kThick ? across - across / 4 : across;
        rows = compressor_ ? area(part * kLedStep, kLed, 0, across - kReductionW - 1)
                           : area(part * kLedStep, kLed, (across - thin) / 2, thin);
        canvas.fill(rows.x, rows.y, rows.w, rows.h, shadeOf(color, lit ? 100 : kOffPercent));
        return true;
    }

    if (!compressor_) {
        return false;
    }
    // From the 0 dB end. Only between the old and the new value.
    const int size = length();
    int from = 0, to = size;
    if (!all && wanted_.threshold == shown_.threshold) {
        const bool more = wanted_.reduction > shown_.reduction;
        from = size - (more ? wanted_.reduction : shown_.reduction);
        to = size - (more ? shown_.reduction : wanted_.reduction);
    }
    if (from >= to) {
        return false;
    }
    const int side = across - kReductionW;
    const int start = size - wanted_.reduction;
    rows = area(from, to - from, side, kReductionW);
    canvas.fill(rows.x, rows.y, rows.w, rows.h, shadeOf(COLOR_ORANGE, start <= from ? 100 : kTrackPercent));
    if (start > from && start < to) {
        const Rect lit = area(start, to - start, side, kReductionW);
        canvas.fill(lit.x, lit.y, lit.w, lit.h, shadeOf(COLOR_ORANGE, 100));
    }
    if (wanted_.threshold >= from && wanted_.threshold < to) {
        const Rect mark = area(wanted_.threshold, 1, side, kReductionW);
        canvas.fill(mark.x, mark.y, mark.w, mark.h, kThreshold);
    }
    return true;
}
