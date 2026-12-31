/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef LEVELMETER_H_
#define LEVELMETER_H_

#include "Canvas.h"
#include "ScreenTypes.h"
#include "TftDisplay.h"

struct MeterLevel {
    float volume = -(float)METER_DB_RANGE; // dB, 0 is the maximum
    bool compressor = false;
    float gainReduction = 0.0f; // dB, negative
    float threshold = 0.0f;     // dB
};

/*
 * A row of LEDs, from the bottom to the top or from the left to the right, and
 * the gain reduction beside it when there is a compressor. It knows what is on
 * the screen, to draw only what changes.
 */
class LevelMeter {
public:
    // False when the meter has moved, or has new colors: draw it all.
    bool setPlace(const Rect& rect, const MeterColors& colors, bool vertical, bool compressor);
    void setLevel(const MeterLevel& level, uint32_t now);

    // Something is not on the screen yet.
    bool hasChanged() const;
    // The peak LED has to go off, even if the level does not move.
    bool isPeakHeld() const {
        return wanted_.peak > wanted_.lit;
    }

    const Rect& rect() const {
        return rect_;
    }
    void clear(Canvas& canvas) const;
    // The parts are the LEDs, then the gain reduction. `rows` is what has been
    // drawn. False when the part has not changed.
    int partCount() const {
        return ledCount_ + 1;
    }
    bool paintPart(Canvas& canvas, int part, bool all, Rect& rows) const;
    void painted() {
        shown_ = wanted_;
    }

private:
    struct State {
        uint8_t lit = 0;  // number of LEDs
        uint8_t peak = 0; // the last LED, from 1
        uint8_t reduction = 0; // pixels
        uint8_t threshold = 0; // pixels
    };

    static bool isLit(const State& state, int led) {
        return led < state.lit || led + 1 == state.peak;
    }
    int length() const {
        return vertical_ ? rect_.h : rect_.w;
    }
    // `from` and `size` go along the meter, `side` and `thickness` across it.
    Rect area(int from, int size, int side, int thickness) const;

    Rect rect_ = {0, 0, 0, 0};
    MeterColors colors_;
    bool vertical_ = false;
    bool compressor_ = false;
    uint8_t ledCount_ = 0;
    uint32_t peakMs_ = 0;
    State wanted_, shown_;
};

#endif
