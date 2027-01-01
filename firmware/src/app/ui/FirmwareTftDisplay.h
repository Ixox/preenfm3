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

enum { TFT_DRAW_CANVAS = TFT_DRAW_LOGO + 1, TFT_DRAW_METER, TFT_DRAW_ALGO_LEVELS };

// One level meter for each instrument, and the one of the Record page.
enum { METER_RECORD = NUMBER_OF_TIMBRES, NUMBER_OF_METERS };

// Number of op waveforms
enum { TFT_NUMBER_OF_WAVEFORM_EXT = 14 };

struct WaveFormExt {
    const float* waveForms;
    int size;
};

// A palette color at `percent` of its brightness. COLOR_NONE is the color of the
// picture.
struct OscilloShade {
    TFT_COLOR color;
    uint8_t percent;
};

// The box of the oscilloscope and of the algorithm, and what is drawn in it.
struct OscilloColors {
    // Inside the box, very dark
    OscilloShade panel = {COLOR_NONE, 5};
    CanvasColor panelBorder = canvasRgb(0x373a3e);
    // Shape, envelope, LFO, steps and effects. COLOR_NONE is the button color.
    OscilloShade picture = {COLOR_NONE, 100};
    OscilloShade point = {COLOR_WHITE, 100};
    // The live sound behind a picture.
    OscilloShade ghostTrace = {COLOR_WHITE, 100};
};

// The box of the oscilloscope and the colors of the editor, for the picture of an engine.
struct OscilloArea {
    int x, y, w, h;
    CanvasColor color;
    CanvasColor dimColor;
};

typedef void (*OscilloPainter)(Canvas& canvas, const OscilloArea& area, const void* data);

static const int OSCILLO_PICTURE_BYTES = 48;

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

    // `around` is the color of the screen, seen at the corners of the box.
    void setOscilloColors(const OscilloColors& colors, TFT_COLOR around) {
        oscilloColors_ = colors;
        oscilloAround_ = around;
    }

    // The amount of each link of the algorithm, by source and destination: 0 is
    // none, 1 to 128 the usual range, then up to 255 it turns red. Draws the algorithm again only when a value has changed.
    void setAlgoLinkLevels(const uint8_t (&levels)[6][6]);

    void oscilloBgActionOperatorShape(int wfNumber);
    void oscilloBgActionEnvelope();
    void oscilloBgActionLfo();
    // Without the live sound. Drawn again only when something has changed, or when
    // `force` is set because the screen has been cleared.
    void oscilloBgActionSteps(const StepPicture& steps, bool force);
    void oscilloBgActionEffects(const EffectPicture& effects, bool force);
    // Picture of an engine, with the live sound behind. `data` is copied, as `paint`
    // is called later: drawn again when `paint` or the bytes of `data` change, or with
    // `force`. Clear `data` with memset() first.
    void oscilloBgActionPicture(OscilloPainter paint, const void* data, int size, bool force);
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
    // What is drawn in the oscilloscope, with the live sound up to PICTURE_ENGINE.
    enum OscilloPicture { PICTURE_NONE, PICTURE_SHAPE, PICTURE_ENVELOPE, PICTURE_LFO, PICTURE_ENGINE, PICTURE_STEPS, PICTURE_EFFECTS };

    void paintMeter(LevelMeter& meter, bool all);
    void queuePicture(OscilloPicture picture);
    void drawOscillo();
    void drawBox(Canvas& canvas, int x, int y, int w, int h);
    void drawTraceArea(Canvas& canvas);
    CanvasColor oscilloShade(const OscilloShade& shade) const;
    CanvasColor panelShade() const;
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
    // The box of the algorithm is a bit wider than the area of the operators.
    static const int ALGO_PANEL_W = TftAlgo::WIDTH + 4;
    int algoLeft() const {
        return algoX_ + 1;
    }
    // The operators are in the middle of the height of the oscilloscope.
    int algoTop() const {
        return oscilloY_ + (oscilloH_ - TftAlgo::HEIGHT) / 2;
    }
    void drawAlgo();
    void drawAlgoLink(Canvas& canvas, const AlgoLink& link);

    // The operators outlined in yellow, one bit for each.
    bool algoShown_ = false;
    uint8_t algoLevels_[6][6] = {};
    bool algoLevelsQueued_ = false;
    uint8_t highlightedOperators_ = 0;

    OscilloColors oscilloColors_;
    TFT_COLOR oscilloAround_ = COLOR_BLACK;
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
    OscilloPainter enginePainter_ = nullptr;
    alignas(4) uint8_t engineData_[OSCILLO_PICTURE_BYTES] = {};

    CanvasPainter* canvasPainter_ = nullptr;
    uint16_t canvasTop_ = 0;

    LevelMeter meters_[NUMBER_OF_METERS];
    bool meterForgotten_[NUMBER_OF_METERS] = {};
};

#endif /* HARDWARE_FIRMWARETFTDISPLAY_H_KO_ */
