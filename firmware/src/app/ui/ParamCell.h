/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef PARAM_CELL_H_
#define PARAM_CELL_H_

#include "Canvas.h"
#include "TftDisplay.h"

// A palette color at `percent` of its brightness.
CanvasColor canvasShade(TFT_COLOR color, int percent);
// Box with round corners of 4 pixels and a border of one pixel. Much faster than
// Canvas::roundBox() for a large box. Changes the clip.
void paintPanel(Canvas& canvas, int x, int y, int w, int h, CanvasColor border, CanvasColor fill);

/*
 * What an editor shows for one encoder: a name, a value, and a bar that gives
 * the place of the value in its range. An editor fills it in
 * EditorEngine::readParamCell(). Spaces at the end of the texts are removed.
 */
class ParamCell {
public:
    // Under the title, and above the pictures of all the editors.
    static const int PITCH_X = 81, TOP = 55, PITCH_Y = 49, HEIGHT = 40;
    // The tile behind a cell starts a bit above it.
    static const int TILE_MARGIN = 2, TILE_HEIGHT = 43;

    static int left(int encoder) {
        return encoder % 3 * PITCH_X;
    }
    static int top(int encoder) {
        return TOP + encoder / 3 * PITCH_Y;
    }

    void setName(const char* name);
    void setText(const char* text);
    void setInt(int value);
    // Two decimals below 10, one above.
    void setFloat(float value);
    void setPercent(float value);

    // The bar starts from zero when the value can be negative.
    void setRange(float value, float min, float max);
    void setChoice(int index, int count);

    // The name is dark, without value nor bar.
    void setUnavailable() {
        available_ = false;
    }
    // The value is shown, but the encoder does not change it.
    void setReadOnly() {
        readOnly_ = true;
    }
    void setWrong() {
        wrong_ = true;
    }

    bool isEmpty() const {
        return name_[0] == 0;
    }
    bool isAvailable() const {
        return available_;
    }
    bool isNone() const;

    // `changed` is the color of a value that has just changed, or COLOR_NONE.
    void paint(Canvas& canvas, int encoder, TFT_COLOR color, TFT_COLOR background, TFT_COLOR changed) const;
    // Matrix row: the source (encoder 0), the amount (1) and two destinations
    // (2 and 5), with the lines between them. `linked`: destination 2 is used.
    void paintMatrix(Canvas& canvas, int encoder, bool linked, TFT_COLOR color, TFT_COLOR background, TFT_COLOR changed) const;

private:
    enum Bar { BAR_NONE, BAR_RANGE, BAR_CHOICE };

    void paintBar(Canvas& canvas, int x, int y, int w, int h, CanvasColor color) const;
    void paintValue(Canvas& canvas, int x, int y, bool centered, CanvasColor color) const;

    char name_[10] = "";
    char value_[10] = "";
    bool available_ = true;
    bool readOnly_ = false;
    bool wrong_ = false;
    Bar bar_ = BAR_NONE;
    float part_ = 0.0f;
    float zero_ = 0.0f;
    int index_ = 0;
    int count_ = 0;
};

#endif
