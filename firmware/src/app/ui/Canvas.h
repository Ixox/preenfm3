/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef CANVAS_H_
#define CANVAS_H_

#include <stdint.h>

#include "fonts.h"

typedef uint16_t CanvasColor;

static constexpr CanvasColor canvasRgb(uint32_t rgb) {
    return (CanvasColor)(((rgb >> 8) & 0xf800) | ((rgb >> 5) & 0x07e0) | ((rgb >> 3) & 0x001f));
}

/*
 * Drawing with smooth edges, by the CPU, in some rows of the screen: the
 * coordinates are those of the screen, and what is out of the rows is skipped.
 * `alpha` goes from 0 to 1.
 *
 * Fill the background with alpha 1 first. The smooth edges read the pixels under
 * them, and the CPU does not see in its cache those drawn by the DMA2D.
 */
class Canvas {
public:
    static const int WIDTH = 240;

    // `screen` is the first row of the screen, with the bytes swapped for the
    // panel. `bottom` is not included.
    Canvas(uint16_t* screen, int top, int bottom);

    // x1 and y1 are not included.
    void setClip(int x0, int y0, int x1, int y1);
    void clearClip();

    void fill(int x, int y, int w, int h, CanvasColor color, float alpha = 1.0f);
    // A curve with one y for each of the n + 1 column edges from x.
    void curve(int x, const float* y, int n, float thickness, CanvasColor color, float alpha = 1.0f);
    // A curve with a lowest and a highest place for each of the n columns, in
    // pixels above `middle`.
    void curveRange(int x, float middle, const float* low, const float* high, int n, float thickness, CanvasColor color,
                    float alpha = 1.0f);
    // Everything between the curve and `base`, below it.
    void curveFill(int x, const float* y, int n, int base, CanvasColor color, float alpha = 1.0f);
    // Everything between the curve and `base`, above and below it. With `fade`,
    // it is a gradient: `alpha` at `fade` rows from `base`, almost nothing on it.
    void curveArea(int x, const float* y, int n, float base, CanvasColor color, float alpha = 1.0f, int fade = 0);
    void disc(float x, float y, float radius, CanvasColor color, float alpha = 1.0f);
    // Part of a ring. Angles in turns: 0 is at the bottom, clockwise.
    void ring(float x, float y, float radius, float thickness, float from, float to, CanvasColor color);
    void line(float x0, float y0, float x1, float y1, float thickness, CanvasColor color);
    // Box with round corners. The border is inside.
    void roundBox(float x, float y, float w, float h, float radius, float border, CanvasColor borderColor, CanvasColor fillColor);
    void text(const char* str, int x, int y, CanvasColor color, const FontDef& font = Font_Small);
    void textCentered(const char* str, int x, int y, CanvasColor color, const FontDef& font = Font_Small);
    void textRight(const char* str, int x, int y, CanvasColor color, const FontDef& font = Font_Small);

private:
    void blend(int x, int y, CanvasColor color, int alpha32);

    uint16_t* screen_;
    int top_, bottom_;
    int x0_, y0_, x1_, y1_;
};

// Draws the zones asked to FirmwareTftDisplay::drawCanvas().
class CanvasPainter {
public:
    virtual void paintCanvas(int zone, Canvas& canvas) = 0;

protected:
    ~CanvasPainter() {
    }
};

#endif
