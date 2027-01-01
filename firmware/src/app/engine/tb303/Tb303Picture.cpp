/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "Tb303Picture.h"

#include <math.h>

static constexpr CanvasColor kWhite = canvasRgb(0xffffff);
static constexpr CanvasColor kAccent = canvasRgb(0xff8c00);
// Smoothing of the accent sweep of the TB-303
static const float ACCENT_RC_MS = 15.0f;
static const float SWEEP_MS = 2000.0f;

// An exponential decay seen through a one pole low-pass, at `t` ms.
static float smoothedDecay(float t, float decay, float attack) {
    if (attack <= 0.0f) {
        return expf(-t / decay);
    }
    if (fabsf(decay - attack) < 0.01f * decay) {
        attack = decay * 0.99f;
    }
    return decay / (decay - attack) * (expf(-t / decay) - expf(-t / attack));
}

// Octaves above the resting cutoff, `t` ms after the start of a note.
static float cutoffOctaves(const FilterPicture& picture, float t, bool accent) {
    if (!accent) {
        return picture.envOctaves * smoothedDecay(t, picture.decayMs, picture.attackMs);
    }
    return picture.envOctaves * smoothedDecay(t, picture.accentDecayMs, picture.attackMs) +
           picture.accentOctaves * smoothedDecay(t, picture.accentDecayMs, ACCENT_RC_MS);
}

static float cutoffPeak(const FilterPicture& picture, bool accent) {
    float peak = 0.0f;
    for (float t = 0.5f; t < SWEEP_MS; t *= 1.15f) {
        const float octaves = cutoffOctaves(picture, t, accent);
        if (octaves > peak) {
            peak = octaves;
        }
    }
    return peak;
}

// The limits of rosic::TeeBeeFilter
static float filterCutoff(float hz) {
    return hz < 200.0f ? 200.0f : (hz > 20000.0f ? 20000.0f : hz);
}

// In kHz, without the unit: "0.47", "5.8" or "20"
static void formatKhz(char* text, float hz) {
    int length = 0;
    const int hundredths = (int)(hz * 0.1f + 0.5f);
    const int tenths = (int)(hz * 0.01f + 0.5f);
    if (hundredths < 100) {
        text[length++] = '0';
        text[length++] = '.';
        text[length++] = (char)('0' + hundredths / 10);
        text[length++] = (char)('0' + hundredths % 10);
    } else if (tenths < 100) {
        text[length++] = (char)('0' + tenths / 10);
        text[length++] = '.';
        text[length++] = (char)('0' + tenths % 10);
    } else {
        const int khz = (int)(hz * 0.001f + 0.5f);
        text[length++] = (char)('0' + khz / 10);
        text[length++] = (char)('0' + khz % 10);
    }
    text[length] = 0;
}

// Four pole low-pass with resonance: a simplified filter, from 60 Hz to 20 kHz.
// Returns the number of columns to draw: the curve ends where it leaves the box.
static int responseCurve(float* curve, int n, float cutoff, float resonance, float highpass, int y, int h) {
    const float k = resonance * 3.7f;
    const float num = (1.0f + 0.5f * k) * (1.0f + 0.5f * k);
    const float step = powf(20000.0f / 60.0f, 1.0f / n);
    float frequency = 60.0f;
    for (int i = 0; i <= n; i++) {
        const float r = frequency / cutoff;
        const float r2 = r * r;
        // The resonance goes through a one pole highpass
        const float q = frequency / highpass;
        const float loop = k * q / (1.0f + q * q);
        const float re = 1.0f - 6.0f * r2 + r2 * r2 + loop * q;
        const float im = 4.0f * r - 4.0f * r2 * r + loop;
        const float db = 10.0f * log10f(num / (re * re + im * im));
        const float row = y + h * 0.45f - db * h / 55.0f;
        if (row > y + h) {
            curve[i] = y + h;
            return i;
        }
        curve[i] = row < y ? y : row;
        frequency *= step;
    }
    return n;
}

static void paintFilterResponse(Canvas& canvas, const FilterPicture& picture, int x, int y, int w, int h, CanvasColor color,
                         CanvasColor peakColor) {
    float curve[OSCILLO_MAX_WIDTH + 1];
    const int left = x + 4, n = w - 8, top = y + 16, height = h - 20;

    const float rest = filterCutoff(picture.restHz);
    const float peak = filterCutoff(picture.restHz * exp2f(cutoffPeak(picture, false)));
    const float accent = filterCutoff(picture.restHz * exp2f(cutoffPeak(picture, true)));

    int columns = responseCurve(curve, n, accent, picture.resonance, picture.feedbackHighpassHz, top, height);
    canvas.curve(left, curve, columns, 1.2f, kAccent);
    columns = responseCurve(curve, n, peak, picture.resonance, picture.feedbackHighpassHz, top, height);
    canvas.curve(left, curve, columns, 1.2f, peakColor);
    columns = responseCurve(curve, n, rest, picture.resonance, picture.feedbackHighpassHz, top, height);
    canvas.curve(left, curve, columns, 1.8f, color);

    char text[8];
    formatKhz(text, rest);
    canvas.text(text, x + 6, y + 3, color);
    formatKhz(text, peak);
    canvas.textCentered(text, x + w / 2, y + 3, peakColor);
    formatKhz(text, accent);
    canvas.textRight(text, x + w - 6, y + 3, kAccent);
}

static void paintFilterSweep(Canvas& canvas, const FilterPicture& picture, int x, int y, int w, int h, CanvasColor color,
                      CanvasColor restColor) {
    float curve[OSCILLO_MAX_WIDTH + 1];
    const int left = x + 4, n = w - 8, base = y + h - 7;
    // A fixed scale, so that the height follows the amount of modulation
    const float octave = (h - 12) / 5.5f;

    for (int col = left; col < left + n; col += 4) {
        canvas.fill(col, base, 2, 1, restColor);
    }
    // The volume of a held note, from full to silent
    for (int i = 0; i <= n; i += 3) {
        const float level = expf(-(i * SWEEP_MS / n) / picture.volumeDecayMs);
        canvas.fill(left + i, base - (int)(level * (h - 18) + 0.5f), 1, 1, kWhite, 0.7f);
    }
    for (int accent = 1; accent >= 0; accent--) {
        for (int i = 0; i <= n; i++) {
            const float row = base - cutoffOctaves(picture, i * SWEEP_MS / n, accent != 0) * octave;
            curve[i] = row < y + 2 ? y + 2 : row;
        }
        canvas.curve(left, curve, n, accent ? 1.4f : 1.8f, accent ? kAccent : color);
    }
    canvas.textRight("2s", x + w - 6, y + 3, restColor);
}

void paintTb303Filter(Canvas& canvas, const OscilloArea& area, const void* data) {
    const FilterPicture& picture = *static_cast<const FilterPicture*>(data);
    if (picture.sweep != 0) {
        paintFilterSweep(canvas, picture, area.x, area.y, area.w, area.h, area.color, area.dimColor);
    } else {
        paintFilterResponse(canvas, picture, area.x, area.y, area.w, area.h, area.color, area.dimColor);
    }
}
