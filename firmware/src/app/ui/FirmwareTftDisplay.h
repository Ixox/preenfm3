/*
 * Copyright 2022 Xavier Hosxe
 *
 * Author: Xavier Hosxe (xavier <dot> hosxe (at) g m a i l <dot> com)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef HARDWARE_FIRMWARETFTDISPLAY_H_
#define HARDWARE_FIRMWARETFTDISPLAY_H_

#include "Canvas.h"
#include "LevelMeter.h"
#include "SharedPictures.h"
#include "TftDisplay.h"

enum { TFT_DRAW_CANVAS = TFT_DRAW_LOGO + 1, TFT_DRAW_METER };

// One level meter for each instrument, and the one of the Record page.
enum { METER_RECORD = NUMBER_OF_TIMBRES, NUMBER_OF_METERS };

// Number of op waveforms
enum { TFT_NUMBER_OF_WAVEFORM_EXT = 14 };

struct WaveFormExt {
    const float* waveForms;
    int size;
};

/*
 * Add specific firmware display features
 * Added 12/2022 to access env user waveforms
 */
class FirmwareTftDisplay : public TftDisplay {
public:
    FirmwareTftDisplay();
    virtual ~FirmwareTftDisplay();

    void initWaveFormExt(int index, const float* waveform, int size);
    // Envelope curve tables (CURVE_TYPE_MAX entries) used to draw non-linear
    // envelope segments. Set by the active engine editor; nullptr draws
    // straight lines.
    void setLfoCurves(const struct table* curves) {
        lfoCurves_ = curves;
    }

    void oscilloBgActionOperatorShape(int wfNumber);
    void oscilloBgActionEnvelope();
    void oscilloBgActionLfo();
    // Without the live sound. Drawn again only when something has changed, or when
    // `force` is set because the screen has been cleared.
    void oscilloBgActionSteps(const StepPicture& steps, bool force);
    void oscilloBgActionEffects(const EffectPicture& effects, bool force);
    void oscilloBgActionClear();

    void oscilloBgSetEnvelope(float a, float d, float s, float r, float aL, float dL, float sL, float rL, int8_t aCurve, int8_t dCurve,
                              int8_t sCurve, int8_t rCurve);
    void oscilloBgSetLfoEnvelope(float a, float d, float s, float r, float aL, float dL, float sL, float rL);
    void oscilloBgSetLfo(float shape, float freq, float kSyn, float bias, float phase);

    // Asks `painter` to draw the rows y to y + height - 1 as the zone `zone`.
    void drawCanvas(CanvasPainter* painter, uint8_t zone, uint16_t y, uint16_t height);
    // Forgets the drawings that are still waiting.
    void releaseCanvas();
    // The canvas leaves the rows above `y` as they are.
    void setCanvasTop(uint16_t y) {
        canvasTop_ = y;
    }

    // Draws the LEDs that have changed, or the whole meter when `all` is set or
    // when it has moved. False when there is nothing to draw.
    bool drawMeter(int meter, const Rect& rect, const MeterColors& colors, bool vertical, const MeterLevel& level, bool all);
    // Something may have been drawn over the meters: the next drawing of each
    // one is complete.
    void forgetMeters();
    bool isMeterPeakHeld(int meter) const {
        return meters_[meter].isPeakHeld();
    }

    void additionalActions();
    void clearActions();

private:
    // What is drawn in the oscilloscope, with the live sound up to PICTURE_LFO.
    enum OscilloPicture { PICTURE_NONE, PICTURE_SHAPE, PICTURE_ENVELOPE, PICTURE_LFO, PICTURE_STEPS, PICTURE_EFFECTS };

    void paintMeter(LevelMeter& meter, bool all);
    void queuePicture(OscilloPicture picture);
    void drawOscillo();
    void drawTrace(Canvas& canvas, CanvasColor color, float thickness, float alpha);
    void drawWave(Canvas& canvas);
    void drawEnvelope(Canvas& canvas);
    void computeShape();
    void computeLfo();
    void computeRandomLfo(int type);
    float envelopeLevel(float time) const;
    // `percent` of the picture color, the rest is black.
    CanvasColor pictureShade(int percent) const;

    void clearHighlights();
    void setOperatorHighlight(bool on);
    void setHighlight(uint8_t* destinations, bool on);
    void drawAlgo();
    void drawAlgoLink(Canvas& canvas, const AlgoLink& link, CanvasColor color);

    // What is shown in yellow: one bit for each operator, and one byte of
    // destinations for each source.
    bool algoShown_ = false;
    uint8_t highlightedOperators_ = 0;
    uint8_t highlightedIms_[6] = {};
    uint8_t highlightedFeedbacks_[6] = {};

    OscilloPicture picture_ = PICTURE_NONE;
    uint8_t picturesInQueue_ = 0;
    uint8_t shape_ = 0;
    // One value for each edge of the columns.
    float curve_[OSCILLO_MAX_WIDTH + 1];

    WaveFormExt waveForm_[TFT_NUMBER_OF_WAVEFORM_EXT];
    const struct table* lfoCurves_ = nullptr;
    float oscilParams1_[5];
    float oscilParams2_[4];
    uint8_t envCurve_[4];

    StepPicture steps_;
    EffectPicture effects_;

    CanvasPainter* canvasPainter_ = nullptr;
    uint16_t canvasTop_ = 0;

    LevelMeter meters_[NUMBER_OF_METERS];
    bool meterForgotten_[NUMBER_OF_METERS] = {};
};

#endif /* HARDWARE_FIRMWARETFTDISPLAY_H_KO_ */
