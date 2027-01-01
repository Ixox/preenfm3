/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "Canvas.h"

#include <math.h>

static inline int maxInt(int a, int b) {
    return a > b ? a : b;
}
static inline int minInt(int a, int b) {
    return a < b ? a : b;
}
static inline float maxFloat(float a, float b) {
    return a > b ? a : b;
}
static inline float minFloat(float a, float b) {
    return a < b ? a : b;
}

static inline int toAlpha32(float alpha) {
    const int a = (int)(alpha * 32.0f + 0.5f);
    return a < 0 ? 0 : (a > 32 ? 32 : a);
}

// Red and blue on one side, green on the other, in one 32-bit word.
static inline uint32_t spread565(uint32_t c) {
    return (c | (c << 16)) & 0x07e0f81f;
}

// The bytes of the pixels are swapped for the panel, not those of the colors.
static inline uint16_t swapBytes(uint16_t c) {
    return __builtin_bswap16(c);
}

static inline uint16_t mixPixel(uint16_t under, uint32_t over, int alpha32) {
    const uint32_t u = spread565(swapBytes(under));
    const uint32_t m = (u + (((over - u) * (uint32_t)alpha32) >> 5)) & 0x07e0f81f;
    return swapBytes((uint16_t)(m | (m >> 16)));
}

Canvas::Canvas(uint16_t* screen, int top, int bottom) : screen_(screen), top_(top), bottom_(bottom) {
    clearClip();
}

void Canvas::setClip(int x0, int y0, int x1, int y1) {
    x0_ = maxInt(x0, 0);
    y0_ = maxInt(y0, top_);
    x1_ = minInt(x1, WIDTH);
    y1_ = minInt(y1, bottom_);
}

void Canvas::clearClip() {
    setClip(0, top_, WIDTH, bottom_);
}

inline void Canvas::blend(int x, int y, CanvasColor color, int alpha32) {
    uint16_t& p = screen_[y * WIDTH + x];
    p = mixPixel(p, spread565(color), alpha32);
}

void Canvas::fill(int x, int y, int w, int h, CanvasColor color, float alpha) {
    const int xa = maxInt(x, x0_), xb = minInt(x + w, x1_);
    const int ya = maxInt(y, y0_), yb = minInt(y + h, y1_);
    const int a = toAlpha32(alpha);
    const uint32_t over = spread565(color);
    const uint16_t plain = swapBytes(color);
    for (int row = ya; row < yb; row++) {
        uint16_t* p = screen_ + row * WIDTH;
        if (a == 32) {
            for (int col = xa; col < xb; col++) {
                p[col] = plain;
            }
        } else {
            for (int col = xa; col < xb; col++) {
                p[col] = mixPixel(p[col], over, a);
            }
        }
    }
}

void Canvas::curve(int x, const float* y, int n, float thickness, CanvasColor color, float alpha) {
    const float half = thickness * 0.5f;
    const float alpha32 = alpha * 32.0f;
    const int from = maxInt(0, x0_ - x), to = minInt(n, x1_ - x);
    for (int i = from; i < to; i++) {
        const float low = minFloat(y[i], y[i + 1]) - half;
        const float high = maxFloat(y[i], y[i + 1]) + half;
        if (high <= y0_ || low >= y1_) {
            continue;
        }
        const int ya = maxInt((int)floorf(low), y0_);
        const int yb = minInt((int)ceilf(high), y1_);
        for (int row = ya; row < yb; row++) {
            const float cover = minFloat(high, row + 1.0f) - maxFloat(low, (float)row);
            blend(x + i, row, color, (int)(cover * alpha32 + 0.5f));
        }
    }
}

void Canvas::curveRange(int x, float middle, const float* low, const float* high, int n, float thickness, CanvasColor color,
                        float alpha) {
    const float half = thickness * 0.5f;
    const float alpha32 = alpha * 32.0f;
    const int from = maxInt(0, x0_ - x), to = minInt(n, x1_ - x);
    for (int i = from; i < to; i++) {
        const float top = middle - high[i] - half;
        const float bottom = middle - low[i] + half;
        const int ya = maxInt((int)floorf(top), y0_);
        const int yb = minInt((int)ceilf(bottom), y1_);
        for (int row = ya; row < yb; row++) {
            const float cover = minFloat(bottom, row + 1.0f) - maxFloat(top, (float)row);
            blend(x + i, row, color, (int)(cover * alpha32 + 0.5f));
        }
    }
}

void Canvas::curveFill(int x, const float* y, int n, int base, CanvasColor color, float alpha) {
    const int a = toAlpha32(alpha);
    const uint32_t over = spread565(color);
    const uint16_t plain = swapBytes(color);
    const int from = maxInt(0, x0_ - x), to = minInt(n, x1_ - x);
    const int yb = minInt(base, y1_);
    for (int i = from; i < to; i++) {
        const int ya = maxInt((int)((y[i] + y[i + 1]) * 0.5f + 0.5f), y0_);
        uint16_t* p = screen_ + ya * WIDTH + x + i;
        for (int row = ya; row < yb; row++) {
            *p = a == 32 ? plain : mixPixel(*p, over, a);
            p += WIDTH;
        }
    }
}

void Canvas::curveArea(int x, const float* y, int n, float base, CanvasColor color, float alpha, int fade) {
    const int from = maxInt(0, x0_ - x), to = minInt(n, x1_ - x);

    // One opacity for each row of the gradient
    uint8_t levels[320];
    if (fade > 0) {
        for (int row = y0_; row < y1_; row++) {
            const float t = minFloat(fabsf(row + 0.5f - base) / fade, 1.0f);
            levels[row - top_] = (uint8_t)toAlpha32(alpha * (0.06f + 0.94f * t * (0.7f + 0.3f * t)));
        }
    }

    for (int i = from; i < to; i++) {
        const float middle = (y[i] + y[i + 1]) * 0.5f;
        const int ya = (int)(minFloat(middle, base) + 0.5f);
        const int yb = (int)(maxFloat(middle, base) + 0.5f);
        if (fade > 0) {
            for (int row = maxInt(ya, y0_); row < minInt(yb, y1_); row++) {
                blend(x + i, row, color, levels[row - top_]);
            }
        } else {
            fill(x + i, ya, 1, yb - ya, color, alpha);
        }
    }
}

void Canvas::disc(float x, float y, float radius, CanvasColor color, float alpha) {
    const int xa = maxInt((int)floorf(x - radius - 1), x0_), xb = minInt((int)ceilf(x + radius + 1), x1_);
    const int ya = maxInt((int)floorf(y - radius - 1), y0_), yb = minInt((int)ceilf(y + radius + 1), y1_);
    for (int row = ya; row < yb; row++) {
        for (int col = xa; col < xb; col++) {
            const float dx = col + 0.5f - x, dy = row + 0.5f - y;
            const float cover = radius + 0.5f - sqrtf(dx * dx + dy * dy);
            if (cover > 0.0f) {
                blend(col, row, color, toAlpha32(minFloat(cover, 1.0f) * alpha));
            }
        }
    }
}

void Canvas::ring(float x, float y, float radius, float thickness, float from, float to, CanvasColor color) {
    const float outer = radius + thickness * 0.5f + 0.5f;
    const int xa = maxInt((int)floorf(x - outer), x0_), xb = minInt((int)ceilf(x + outer), x1_);
    const int ya = maxInt((int)floorf(y - outer), y0_), yb = minInt((int)ceilf(y + outer), y1_);
    const float turnToPixels = 6.2831853f * radius;
    for (int row = ya; row < yb; row++) {
        for (int col = xa; col < xb; col++) {
            const float dx = col + 0.5f - x, dy = row + 0.5f - y;
            const float distance = sqrtf(dx * dx + dy * dy);
            const float cover = thickness * 0.5f + 0.5f - fabsf(distance - radius);
            if (cover <= 0.0f) {
                continue;
            }
            float turn = atan2f(-dx, dy) * 0.15915494f;
            if (turn < 0.0f) {
                turn += 1.0f;
            }
            const float end = minFloat((turn - from) * turnToPixels, (to - turn) * turnToPixels) + 0.5f;
            if (end > 0.0f) {
                blend(col, row, color, toAlpha32(minFloat(cover, 1.0f) * minFloat(end, 1.0f)));
            }
        }
    }
}

void Canvas::line(float x0, float y0, float x1, float y1, float thickness, CanvasColor color) {
    const float reach = thickness * 0.5f + 0.5f;
    const int xa = maxInt((int)floorf(minFloat(x0, x1) - reach), x0_), xb = minInt((int)ceilf(maxFloat(x0, x1) + reach), x1_);
    const int ya = maxInt((int)floorf(minFloat(y0, y1) - reach), y0_), yb = minInt((int)ceilf(maxFloat(y0, y1) + reach), y1_);
    const float lx = x1 - x0, ly = y1 - y0;
    const float length2 = lx * lx + ly * ly;
    for (int row = ya; row < yb; row++) {
        for (int col = xa; col < xb; col++) {
            const float px = col + 0.5f - x0, py = row + 0.5f - y0;
            // Nearest point of the line, from 0 to 1
            const float t = length2 > 0.0f ? minFloat(maxFloat((px * lx + py * ly) / length2, 0.0f), 1.0f) : 0.0f;
            const float dx = px - t * lx, dy = py - t * ly;
            const float cover = reach - sqrtf(dx * dx + dy * dy);
            if (cover > 0.0f) {
                blend(col, row, color, toAlpha32(minFloat(cover, 1.0f)));
            }
        }
    }
}

void Canvas::roundBox(float x, float y, float w, float h, float radius, float border, CanvasColor borderColor, CanvasColor fillColor) {
    const int xa = maxInt((int)floorf(x), x0_), xb = minInt((int)ceilf(x + w), x1_);
    const int ya = maxInt((int)floorf(y), y0_), yb = minInt((int)ceilf(y + h), y1_);
    for (int row = ya; row < yb; row++) {
        for (int col = xa; col < xb; col++) {
            // Distance to the edge, positive inside
            const float dx = fabsf(col + 0.5f - x - w * 0.5f) - w * 0.5f + radius;
            const float dy = fabsf(row + 0.5f - y - h * 0.5f) - h * 0.5f + radius;
            const float cx = maxFloat(dx, 0.0f), cy = maxFloat(dy, 0.0f);
            const float inside = radius - sqrtf(cx * cx + cy * cy) - minFloat(maxFloat(dx, dy), 0.0f);
            blend(col, row, borderColor, toAlpha32(minFloat(maxFloat(inside + 0.5f, 0.0f), 1.0f)));
            blend(col, row, fillColor, toAlpha32(minFloat(maxFloat(inside - border + 0.5f, 0.0f), 1.0f)));
        }
    }
}

void Canvas::text(const char* str, int x, int y, CanvasColor color, const FontDef& font) {
    if (y >= y1_ || y + font.height <= y0_) {
        return;
    }
    const uint16_t* data = static_cast<const uint16_t*>(font.data);
    const uint16_t plain = swapBytes(color);
    for (; *str != 0; str++, x += font.stepX) {
        const int glyph = (uint8_t)*str - ' ';
        if (glyph < 0 || glyph >= font.numberOfChars) {
            continue;
        }
        for (int row = maxInt(y, y0_); row < minInt(y + font.height, y1_); row++) {
            const uint32_t bits = data[glyph * font.height + row - y];
            for (int col = maxInt(x, x0_); col < minInt(x + font.width, x1_); col++) {
                if (bits & (0x8000u >> (col - x))) {
                    screen_[row * WIDTH + col] = plain;
                }
            }
        }
    }
}

static int textWidth(const char* str, const FontDef& font) {
    int length = 0;
    while (str[length] != 0) {
        length++;
    }
    return length * font.stepX;
}

void Canvas::textCentered(const char* str, int x, int y, CanvasColor color, const FontDef& font) {
    text(str, x - textWidth(str, font) / 2, y, color, font);
}

void Canvas::textRight(const char* str, int x, int y, CanvasColor color, const FontDef& font) {
    text(str, x - textWidth(str, font), y, color, font);
}
