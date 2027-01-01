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

#include "FirmwareTftDisplay.h"

#include <string.h>

#include "Common.h"
#include "SynthState.h"

extern DMA2D_HandleTypeDef hdma2d;
extern RNG_HandleTypeDef hrng;

extern uint16_t tftPalette565[NUMBER_OF_TFT_COLORS];
extern uint16_t tftMemory[240 * 320];

const float randomDisplay[32] = {0.679268211,  -0.559346101, 0.93210829,   0.263967825,  0.868206376, -0.955814486, 0.767822461,
                                 -0.260222359, -0.617473204, -0.844648436, 0.380078337,  0.481601148, -0.807739871, 0.995462356,
                                 -0.854993442, 0.704896648,  0.258727388,  0.947767668,  -0.12564,    0.513101208,  -0.75714895,
                                 -0.11723284,  0.026869686,  -0.738605819, -0.262181885, 0.856453,    0.209812963,  -0.976879332,
                                 -0.019152814, -0.213303568, 0.55,         0.379348783};

FirmwareTftDisplay::FirmwareTftDisplay() : TftDisplay() {
    memset(&steps_, 0, sizeof(steps_));
    memset(&effects_, 0, sizeof(effects_));
}

FirmwareTftDisplay::~FirmwareTftDisplay() {
    // TODO Auto-generated destructor stub
}

void FirmwareTftDisplay::clearActions() {
    tftActions_.clear();
    picturesInQueue_ = 0;
    forgetMeters();
}

void FirmwareTftDisplay::drawCanvas(CanvasPainter* painter, uint8_t zone, uint16_t y, uint16_t height) {
    canvasPainter_ = painter;
    TFTAction newAction;
    newAction.actionType = TFT_DRAW_CANVAS;
    newAction.param1 = zone;
    newAction.param2 = y;
    newAction.param4 = height;
    tftActions_.insert(newAction);
}

void FirmwareTftDisplay::releaseCanvas() {
    canvasPainter_ = nullptr;
}

bool FirmwareTftDisplay::drawMeter(int meter, const Rect& rect, const MeterColors& colors, bool vertical, const MeterLevel& level,
                                   bool all) {
    LevelMeter& m = meters_[meter];
    const bool samePlace = m.setPlace(rect, colors, vertical, level.compressor);
    m.setLevel(level, HAL_GetTick());
    all = all || !samePlace || meterForgotten_[meter];
    if (!all && !m.hasChanged()) {
        return false;
    }
    meterForgotten_[meter] = false;

    TFTAction newAction;
    newAction.actionType = TFT_DRAW_METER;
    newAction.param1 = (uint8_t)meter;
    newAction.param3 = all ? 1 : 0;
    tftActions_.insert(newAction);
    return true;
}

void FirmwareTftDisplay::forgetMeters() {
    for (int m = 0; m < NUMBER_OF_METERS; m++) {
        meterForgotten_[m] = true;
    }
}

void FirmwareTftDisplay::paintMeter(LevelMeter& meter, bool all) {
    const Rect& rect = meter.rect();
    Canvas canvas(tftMemory, rect.y, rect.y + rect.h);
    if (all) {
        meter.clear(canvas);
    }
    // LEDs side by side are sent together, with the gaps between them.
    int top = 0, bottom = 0;
    for (int part = 0; part < meter.partCount(); part++) {
        Rect rows;
        if (!meter.paintPart(canvas, part, all, rows)) {
            continue;
        }
        if (bottom > top && rows.y <= bottom + 1 && rows.y + rows.h >= top - 1) {
            top = rows.y < top ? rows.y : top;
            bottom = rows.y + rows.h > bottom ? rows.y + rows.h : bottom;
        } else {
            setDirtyArea(top, bottom - top);
            top = rows.y;
            bottom = rows.y + rows.h;
        }
    }
    if (all) {
        top = rect.y;
        bottom = rect.y + rect.h;
    }
    setDirtyArea(top, bottom - top);
    meter.painted();
}

void FirmwareTftDisplay::initWaveFormExt(int index, const float* waveform, int size) {
    waveForm_[index].waveForms = waveform;
    waveForm_[index].size = size;
}

void FirmwareTftDisplay::additionalActions() {

    // Just in case
    if (tftActions_.getCount() == 0) {
        picturesInQueue_ = 0;
    }

    switch (currentAction_.actionType) {
    case TFT_DRAW_CANVAS: {
        const int top = canvasTop_ > currentAction_.param2 ? canvasTop_ : currentAction_.param2;
        const int bottom = currentAction_.param2 + currentAction_.param4;
        if (canvasPainter_ != nullptr && bottom > top) {
            Canvas canvas(tftMemory, top, bottom);
            canvasPainter_->paintCanvas(currentAction_.param1, canvas);
            setDirtyArea(top, bottom - top);
        }
        currentAction_.actionType = 0;
        break;
    }
    case TFT_DRAW_ALGO_LEVELS:
        algoLevelsQueued_ = false;
        drawAlgo();
        break;
    case TFT_DRAW_METER:
        paintMeter(meters_[currentAction_.param1], currentAction_.param3 != 0);
        currentAction_.actionType = 0;
        break;
    case TFT_DRAW_OSCILLO:
        if (currentAction_.param1 == 1 && picturesInQueue_ > 0) {
            picturesInQueue_--;
        }
        // Not when the editor has been left since the request: another screen
        // is there now.
        if (oscilloEnabled_) {
            drawOscillo();
        }
        currentAction_.actionType = 0;
        break;
    case TFT_DRAW_ALGO:
        tftAlgo_->setTable(currentAction_.algoTable);
        algoShown_ = true;
        clearHighlights();
        drawAlgo();
        break;
    case TFT_CLEAR_ALGO_FG:
        clearHighlights();
        drawAlgo();
        break;
    case TFT_HIGHLIGHT_ALGO_OPERATOR:
        setOperatorHighlight(true);
        drawAlgo();
        break;
    case TFT_ERASE_HIGHLIGHT_ALGO_OPERATOR:
        setOperatorHighlight(false);
        drawAlgo();
        break;
    }
}

void FirmwareTftDisplay::queuePicture(OscilloPicture picture) {
    picture_ = picture;
    if (picturesInQueue_ >= 2) {
        // The next drawing will use the new values
        return;
    }
    picturesInQueue_++;
    TFTAction newAction;
    newAction.actionType = TFT_DRAW_OSCILLO;
    newAction.param1 = 1;
    tftActions_.insert(newAction);
}

void FirmwareTftDisplay::oscilloBgActionClear() {
    if (picture_ != PICTURE_NONE) {
        queuePicture(PICTURE_NONE);
    }
}

void FirmwareTftDisplay::oscilloBgActionOperatorShape(int wfNumber) {
    shape_ = (uint8_t)wfNumber;
    queuePicture(PICTURE_SHAPE);
}

void FirmwareTftDisplay::oscilloBgActionLfo() {
    queuePicture(PICTURE_LFO);
}

void FirmwareTftDisplay::oscilloBgActionEnvelope() {
    queuePicture(PICTURE_ENVELOPE);
}

void FirmwareTftDisplay::oscilloBgActionSteps(const StepPicture& steps, bool force) {
    if (force || picture_ != PICTURE_STEPS || memcmp(&steps_, &steps, sizeof(steps)) != 0) {
        steps_ = steps;
        queuePicture(PICTURE_STEPS);
    }
}

void FirmwareTftDisplay::oscilloBgActionEffects(const EffectPicture& effects, bool force) {
    if (force || picture_ != PICTURE_EFFECTS || memcmp(&effects_, &effects, sizeof(effects)) != 0) {
        effects_ = effects;
        queuePicture(PICTURE_EFFECTS);
    }
}

void FirmwareTftDisplay::oscilloBgActionPicture(OscilloPainter paint, const void* data, int size, bool force) {
    if (size > OSCILLO_PICTURE_BYTES) {
        return;
    }
    if (force || picture_ != PICTURE_ENGINE || enginePainter_ != paint || memcmp(engineData_, data, size) != 0) {
        enginePainter_ = paint;
        memcpy(engineData_, data, size);
        queuePicture(PICTURE_ENGINE);
    }
}

void FirmwareTftDisplay::oscilloBgSetEnvelope(float a, float d, float s, float r, float aL, float dL, float sL, float rL, int8_t aCurve,
                                              int8_t dCurve, int8_t sCurve, int8_t rCurve) {
    oscilParams1_[0] = a;
    oscilParams1_[1] = d + oscilParams1_[0];
    oscilParams1_[2] = s + oscilParams1_[1];
    oscilParams1_[3] = r + oscilParams1_[2];

    oscilParams2_[0] = aL;
    oscilParams2_[1] = dL;
    oscilParams2_[2] = sL;
    oscilParams2_[3] = rL;

    envCurve_[0] = aCurve;
    envCurve_[1] = dCurve;
    envCurve_[2] = sCurve;
    envCurve_[3] = rCurve;
}

void FirmwareTftDisplay::oscilloBgSetLfoEnvelope(float a, float d, float s, float r, float aL, float dL, float sL, float rL) {
    oscilParams1_[0] = a;
    oscilParams1_[1] = d + oscilParams1_[0];
    oscilParams1_[2] = s + oscilParams1_[1];
    oscilParams1_[3] = r + oscilParams1_[2];

    oscilParams2_[0] = aL;
    oscilParams2_[1] = dL;
    oscilParams2_[2] = sL;
    oscilParams2_[3] = rL;

    envCurve_[0] = 1;
    envCurve_[1] = 1;
    envCurve_[2] = 1;
    envCurve_[3] = 1;
}

void FirmwareTftDisplay::oscilloBgSetLfo(float shape, float freq, float kSyn, float bias, float phase) {
    if (freq >= 100.0f) {
        freq = 1.0f;
    }
    oscilParams1_[0] = shape;
    oscilParams1_[1] = freq;
    oscilParams1_[2] = kSyn;
    oscilParams1_[3] = bias;
    oscilParams1_[4] = phase;
}

// The colors of the palette have their bytes swapped for the panel.
static CanvasColor shadeOf(TFT_COLOR color, int percent) {
    const uint32_t c = __builtin_bswap16(tftPalette565[color]);
    const uint32_t r = (c >> 11) * percent / 100;
    const uint32_t g = ((c >> 5) & 0x3f) * percent / 100;
    const uint32_t b = (c & 0x1f) * percent / 100;
    return (CanvasColor)((r << 11) | (g << 5) | b);
}

// `percent` of a color, the rest is black.
static CanvasColor dimmed(CanvasColor c, int percent) {
    const uint32_t r = (c >> 11) * percent / 100;
    const uint32_t g = ((c >> 5) & 0x3f) * percent / 100;
    const uint32_t b = (c & 0x1f) * percent / 100;
    return (CanvasColor)((r << 11) | (g << 5) | b);
}

// `percent` of the way from the color `from` to `to`.
static CanvasColor mixed(CanvasColor from, CanvasColor to, int percent) {
    const uint32_t keep = 100 - percent;
    const uint32_t r = ((from >> 11) * keep + (to >> 11) * percent) / 100;
    const uint32_t g = (((from >> 5) & 0x3f) * keep + ((to >> 5) & 0x3f) * percent) / 100;
    const uint32_t b = ((from & 0x1f) * keep + (to & 0x1f) * percent) / 100;
    return (CanvasColor)((r << 11) | (g << 5) | b);
}

CanvasColor FirmwareTftDisplay::pictureShade(int percent) const {
    const OscilloShade& picture = oscilloColors_.picture;
    const TFT_COLOR color = picture.color == COLOR_NONE ? oscilloPictureColor_ : picture.color;
    return shadeOf(color, percent * picture.percent / 100);
}

CanvasColor FirmwareTftDisplay::oscilloShade(const OscilloShade& shade) const {
    if (shade.color != COLOR_NONE) {
        return shadeOf(shade.color, shade.percent);
    }
    const TFT_COLOR picture = oscilloColors_.picture.color;
    return shadeOf(picture == COLOR_NONE ? oscilloPictureColor_ : picture, shade.percent);
}

// The panel color, with as many steps of green as of red and blue: a very dark
// gray stays gray.
CanvasColor FirmwareTftDisplay::panelShade() const {
    const OscilloShade& panel = oscilloColors_.panel;
    const TFT_COLOR color = panel.color == COLOR_NONE ? oscilloPictureColor_ : panel.color;
    const uint32_t c = __builtin_bswap16(tftPalette565[color]);
    const uint32_t r = (c >> 11) * panel.percent / 100;
    const uint32_t g = ((c >> 6) & 0x1f) * panel.percent / 100;
    const uint32_t b = (c & 0x1f) * panel.percent / 100;
    return (CanvasColor)((r << 11) | (g << 6) | b);
}

// Top left round corner of the box, the three others are mirrored. For each
// pixel, the coverage from 0 to 32 of the box and of what is inside its border.
static const int CORNER_RADIUS = 4;
static const uint8_t corner4x4[CORNER_RADIUS][CORNER_RADIUS][2] = {
    {{0, 0}, {5, 0}, {22, 0}, {31, 0}},
    {{5, 0}, {30, 1}, {32, 18}, {32, 30}},
    {{22, 0}, {32, 18}, {32, 32}, {32, 32}},
    {{31, 0}, {32, 30}, {32, 32}, {32, 32}},
};

// The box with its round corners and its border, of the oscilloscope and of the
// algorithm.
void FirmwareTftDisplay::drawBox(Canvas& canvas, int x, int y, int w, int h) {
    const CanvasColor background = panelShade();
    const CanvasColor border = oscilloColors_.panelBorder;
    const CanvasColor around = shadeOf(oscilloAround_, 100);

    canvas.fill(x, y, w, h, background);
    canvas.fill(x + CORNER_RADIUS, y, w - 2 * CORNER_RADIUS, 1, border);
    canvas.fill(x + CORNER_RADIUS, y + h - 1, w - 2 * CORNER_RADIUS, 1, border);
    canvas.fill(x, y + CORNER_RADIUS, 1, h - 2 * CORNER_RADIUS, border);
    canvas.fill(x + w - 1, y + CORNER_RADIUS, 1, h - 2 * CORNER_RADIUS, border);

    for (int corner = 0; corner < 4; corner++) {
        for (int row = 0; row < CORNER_RADIUS; row++) {
            const int py = (corner & 2) ? y + h - 1 - row : y + row;
            for (int col = 0; col < CORNER_RADIUS; col++) {
                const int px = (corner & 1) ? x + w - 1 - col : x + col;
                canvas.fill(px, py, 1, 1, around);
                canvas.fill(px, py, 1, 1, border, corner4x4[row][col][0] / 32.0f);
                canvas.fill(px, py, 1, 1, background, corner4x4[row][col][1] / 32.0f);
            }
        }
    }
}

// Background, picture and live sound, directly in the memory of the screen.
void FirmwareTftDisplay::drawOscillo() {
    const int x = oscilloX_, y = oscilloY_, w = oscilloW_, h = oscilloH_;
    Canvas canvas(tftMemory, y, y + h);
    drawBox(canvas, x, y, w, h);
    // Inside the border
    canvas.setClip(x + 1, y + 1, x + w - 1, y + h - 1);
    if (picture_ < PICTURE_STEPS) {
        // The middle line
        canvas.fill(x + 1, y + h / 2, w - 2, 1, pictureShade(100), 0.4f);
    }

    switch (picture_) {
    case PICTURE_NONE:
        drawTraceArea(canvas);
        drawTrace(canvas, shadeOf(oscilloTraceColor_, 100), 1.6f, 1.0f);
        break;
    case PICTURE_ENGINE: {
        drawTrace(canvas, oscilloShade(oscilloColors_.ghostTrace), 1.2f, 0.4f);
        const OscilloArea area = {x, y, w, h, pictureShade(100), pictureShade(60)};
        enginePainter_(canvas, area, engineData_);
        break;
    }
    case PICTURE_STEPS: {
        const int pitch = w / 16;
        // Room for the cap above, and for the cursor below.
        paintSteps(canvas, steps_, x + (w - pitch * 16) / 2 + 1, y + h - 10, pitch, h - 20, pictureShade(100), pictureShade(25));
        break;
    }
    case PICTURE_EFFECTS:
        paintEffects(canvas, effects_, x, y, w, h, pictureShade(100), pictureShade(40));
        break;
    case PICTURE_SHAPE:
    case PICTURE_LFO:
        drawTrace(canvas, oscilloShade(oscilloColors_.ghostTrace), 1.2f, 0.4f);
        drawWave(canvas);
        break;
    case PICTURE_ENVELOPE:
        drawTrace(canvas, oscilloShade(oscilloColors_.ghostTrace), 1.2f, 0.4f);
        drawEnvelope(canvas);
        break;
    }
    setDirtyArea(y, h);
}

void FirmwareTftDisplay::drawTrace(Canvas& canvas, CanvasColor color, float thickness, float alpha) {
    const float middle = oscilloY_ + oscilloH_ / 2 + 0.5f;
    canvas.curveRange(oscilloX_, middle, oscilloLow_, oscilloHigh_, oscilloW_, thickness, color, alpha);
}

// The live sound filled down to the middle line.
void FirmwareTftDisplay::drawTraceArea(Canvas& canvas) {
    const float middle = oscilloY_ + oscilloH_ / 2 + 0.5f;
    for (int i = 0; i < oscilloW_; i++) {
        curve_[i] = middle - (oscilloLow_[i] + oscilloHigh_[i]) * 0.5f;
    }
    curve_[oscilloW_] = curve_[oscilloW_ - 1];
    canvas.curveArea(oscilloX_, curve_, oscilloW_, middle, shadeOf(oscilloTraceColor_, 100), 0.6f, oscilloH_ / 2 - 5);
}

// The shape of an operator or a LFO, from -1 to 1 around the middle line.
void FirmwareTftDisplay::drawWave(Canvas& canvas) {
    if (picture_ == PICTURE_SHAPE) {
        computeShape();
    } else {
        computeLfo();
    }
    const float middle = oscilloY_ + oscilloH_ / 2 + 0.5f;
    const float height = oscilloH_ / 2 - 5;
    for (int x = 0; x <= oscilloW_; x++) {
        curve_[x] = middle - curve_[x] * height;
    }
    canvas.curveArea(oscilloX_, curve_, oscilloW_, middle, pictureShade(100), 0.65f, (int)height);
    canvas.curve(oscilloX_, curve_, oscilloW_, 1.8f, pictureShade(100));
}

void FirmwareTftDisplay::computeShape() {
    const WaveFormExt& wave = waveForm_[shape_ < TFT_NUMBER_OF_WAVEFORM_EXT ? shape_ : 0];
    for (int x = 0; x <= oscilloW_; x++) {
        const int index = x * wave.size / oscilloW_;
        curve_[x] = wave.waveForms[index < wave.size ? index : wave.size - 1];
    }
}

/*
 * type == 0 : random
 * type == 1 : Brownian
 * type == 2 : Wandering
 * type == 3 : Flow
 */
void FirmwareTftDisplay::computeRandomLfo(int type) {
    const float increment = oscilParams1_[1] / (float)oscilloW_;
    float from = 0.0f;
    float to = 0.0f;
    float filtered = 0.0f;
    int randomIndex = 0;

    // Adjusted to take a new value when x == 0
    float index = oscilParams1_[4] + 1.0f - increment;
    for (int x = 0; x <= oscilloW_; x++) {
        index += increment;
        if (unlikely(index >= 1.0f)) {
            index -= 1.0f;
            const float value = randomDisplay[(randomIndex++) % 32];
            filtered = value * 0.4f + filtered * 0.6f;
            from = to;
            to = (type & 1) ? filtered : value;
        }
        curve_[x] = type <= 1 ? to : from + (to - from) * index;
    }
}

void FirmwareTftDisplay::computeLfo() {
    const int shape = (int)oscilParams1_[0];
    if (shape >= 4) {
        computeRandomLfo(shape - 4);
    } else {
        const WaveFormExt& sine = waveForm_[0];
        for (int x = 0; x <= oscilloW_; x++) {
            float phase = (float)x / (float)oscilloW_ * oscilParams1_[1] + oscilParams1_[4];
            phase -= floorf(phase);
            switch (shape) {
            case 0:
                curve_[x] = sine.waveForms[(int)(phase * (float)sine.size) % sine.size];
                break;
            case 1:
                curve_[x] = phase * 2.0f - 1.0f;
                break;
            case 2:
                curve_[x] = phase < 0.5f ? phase * 4.0f - 1.0f : 3.0f - phase * 4.0f;
                break;
            default:
                curve_[x] = phase < 0.5f ? 1.0f : -1.0f;
                break;
            }
        }
    }

    const float syncWidth = oscilParams1_[2] * (float)oscilloW_;
    for (int x = 0; x <= oscilloW_; x++) {
        if (x < syncWidth) {
            curve_[x] *= x / syncWidth;
        }
        curve_[x] += oscilParams1_[3];
    }
}

// Level at `time`, in the units of the stages.
float FirmwareTftDisplay::envelopeLevel(float time) const {
    float stageStart = 0.0f;
    float level = 0.0f;
    if (time <= 0.0f) {
        return level;
    }
    for (int s = 0; s < 4; s++) {
        const float stageEnd = oscilParams1_[s];
        if (time < stageEnd) {
            float position = (time - stageStart) / (stageEnd - stageStart);
            if (lfoCurves_ != nullptr && envCurve_[s] != CURVE_TYPE_LIN) {
                const float* table = lfoCurves_[envCurve_[s]].table;
                const float index = position * 63.0f;
                const int i = index < 62.0f ? (int)index : 62;
                position = table[i] + (table[i + 1] - table[i]) * (index - i);
            }
            return level + (oscilParams2_[s] - level) * position;
        }
        stageStart = stageEnd;
        level = oscilParams2_[s];
    }
    return level;
}

void FirmwareTftDisplay::drawEnvelope(Canvas& canvas) {
    const float total = oscilParams1_[3];
    float seconds;
    bool displayScale = true;
    if (total < 0.2f) {
        // Very short envelope: keep it visible at about 1/5 of the width.
        // The scale label is hidden in this case.
        seconds = total * 5.0f;
        if (seconds < 0.0001f) {
            seconds = 0.0001f;
        }
        displayScale = false;
    } else if (total < 1.0f) {
        seconds = 1.0f;
    } else if (total < 2.0f) {
        seconds = 2.0f;
    } else {
        seconds = ((int)(total * .2f)) * 5.0f + 5.0f;
    }

    // Room for the points at both ends.
    static const int MARGIN = 4;
    const int left = oscilloX_ + MARGIN;
    const int width = oscilloW_ - 2 * MARGIN;
    const float scale = (float)width / seconds;
    const float base = oscilloY_ + oscilloH_ - 5;
    const float height = oscilloH_ - 11;
    const CanvasColor color = pictureShade(100);

    int columns = (int)ceilf(total * scale);
    columns = columns < 1 ? 1 : (columns > width ? width : columns);
    for (int x = 0; x <= columns; x++) {
        curve_[x] = base - envelopeLevel(x / scale) * height;
    }
    canvas.curveArea(left, curve_, columns, base, color, 0.65f, (int)height);
    for (int s = 0; s < 3; s++) {
        const float y = base - oscilParams2_[s] * height;
        canvas.fill(left + (int)(oscilParams1_[s] * scale), (int)y, 1, (int)(base - y), color, 0.3f);
    }
    canvas.curve(left, curve_, columns, 1.8f, color);
    const CanvasColor point = oscilloShade(oscilloColors_.point);
    canvas.disc(left, base, 2.2f, point);
    for (int s = 0; s < 4; s++) {
        canvas.disc(left + oscilParams1_[s] * scale, base - oscilParams2_[s] * height, 2.2f, point);
    }

    if (displayScale) {
        const int number = (int)seconds;
        char text[4];
        int length = 0;
        if (number >= 10) {
            text[length++] = (char)('0' + (number / 10) % 10);
        }
        text[length++] = (char)('0' + number % 10);
        text[length++] = 's';
        text[length] = 0;
        canvas.textRight(text, oscilloX_ + oscilloW_ - 6, oscilloY_ + 3, pictureShade(80));
    }
}

void FirmwareTftDisplay::setAlgoLinkLevels(const uint8_t (&levels)[6][6]) {
    if (memcmp(algoLevels_, levels, sizeof(algoLevels_)) == 0) {
        return;
    }
    memcpy(algoLevels_, levels, sizeof(algoLevels_));
    if (algoShown_ && !algoLevelsQueued_) {
        algoLevelsQueued_ = true;
        TFTAction newAction;
        newAction.actionType = TFT_DRAW_ALGO_LEVELS;
        tftActions_.insert(newAction);
    }
}

void FirmwareTftDisplay::clearHighlights() {
    highlightedOperators_ = 0;
}

// The operator of the current action goes from 0 to 5.
void FirmwareTftDisplay::setOperatorHighlight(bool on) {
    if (currentAction_.param1 < 6) {
        const uint8_t bit = (uint8_t)(1 << currentAction_.param1);
        highlightedOperators_ = on ? highlightedOperators_ | bit : highlightedOperators_ & (uint8_t)~bit;
    }
}

// A link is dark gray without modulation, then blue, thicker and brighter, and it
// turns red in the upper range.
void FirmwareTftDisplay::drawAlgoLink(Canvas& canvas, const AlgoLink& link) {
    const int level = algoLevels_[link.source - 1][link.destination - 1];
    const CanvasColor blue = shadeOf(COLOR_LOGO_BLUE, 100);
    const CanvasColor purple = canvasRgb(0xa000a0);
    const CanvasColor base = link.type == IMSYNC ? purple : blue;
    float thickness = 1.1f;
    CanvasColor color = canvasRgb(0x383a3e);
    if (level > 128) {
        thickness = 2.1f;
        color = mixed(base, canvasRgb(0xff3c28), (level - 128) * 100 / 127);
    } else if (level > 0) {
        // Full brightness a bit before the end of the blue range
        const int percent = 30 + level * 70 / 115;
        thickness += level / 128.0f;
        color = dimmed(base, percent > 100 ? 100 : percent);
    }
    const float size = TftAlgo::OPERATOR_SIZE;
    const float half = size / 2;
    const float x0 = algoLeft() + tftAlgo_->getX(link.source), y0 = algoTop() + tftAlgo_->getY(link.source);
    const float x1 = algoLeft() + tftAlgo_->getX(link.destination), y1 = algoTop() + tftAlgo_->getY(link.destination);

    if (link.type != FEEDBACK) {
        canvas.line(x0 + half, y0 + size - 1, x1 + half, y1, thickness, color);
    } else if (link.source == link.destination) {
        // The operator hides the bottom left of the ring
        const float scale = size / 18.0f;
        canvas.ring(x0 + 14.5f * scale, y0 + 2.5f * scale, 6.0f * scale, thickness, 0.0f, 1.0f, color);
    } else {
        // Around the operators, by the right side
        const float rightLimit = algoLeft() + TftAlgo::WIDTH - 4;
        const float right = x0 + size + 2.5f < rightLimit ? x0 + size + 2.5f : rightLimit;
        const float points[8][2] = {{x0 + size, y0 + half}, {right - 2, y0 + half}, {right, y0 + half - 2}, {right, y1 - 2},
                                    {right - 2, y1 - 4},    {x1 + half + 2, y1 - 4}, {x1 + half, y1 - 2},    {x1 + half, y1}};
        for (int i = 0; i < 7; i++) {
            canvas.line(points[i][0], points[i][1], points[i + 1][0], points[i + 1][1], thickness, color);
        }
    }
}

// A small arrow under a carrier: its sound goes to the output.
static void drawOutputArrow(Canvas& canvas, int centerX, int y, CanvasColor color) {
    for (int row = 0; row < 3; row++) {
        canvas.fill(centerX - 2 + row, y + row, 5 - 2 * row, 1, color);
    }
}

// The complete algorithm, directly in the memory of the screen.
void FirmwareTftDisplay::drawAlgo() {
    currentAction_.actionType = 0;
    if (!algoShown_) {
        return;
    }
    // The box has the top and the height of the oscilloscope.
    const int boxX = algoX_, boxY = oscilloY_;
    const int boxW = ALGO_PANEL_W, boxH = oscilloH_;
    Canvas canvas(tftMemory, boxY, boxY + boxH);
    const CanvasColor black = canvasRgb(0x000000);
    const CanvasColor yellow = canvasRgb(0xffff00);
    const CanvasColor purple = canvasRgb(0xa000a0);
    const CanvasColor color = shadeOf(algoColor_, 100);
    const CanvasColor background = panelShade();
    drawBox(canvas, boxX, boxY, boxW, boxH);
    // Inside the border
    canvas.setClip(boxX + 1, boxY + 1, boxX + boxW - 1, boxY + boxH - 1);

    uint8_t linkedBelow = 0;
    for (int i = 0; i < tftAlgo_->getNumberOfLinks(); i++) {
        const AlgoLink& link = tftAlgo_->getLink(i);
        if (link.type != FEEDBACK) {
            linkedBelow |= (uint8_t)(1 << (link.source - 1));
        }
        drawAlgoLink(canvas, link);
    }

    const int size = TftAlgo::OPERATOR_SIZE;
    for (int op = 1; op <= 6; op++) {
        if (!tftAlgo_->hasOperator(op)) {
            continue;
        }
        const int x = algoLeft() + tftAlgo_->getX(op), y = algoTop() + tftAlgo_->getY(op);
        const int type = tftAlgo_->getType(op);
        if ((highlightedOperators_ >> (op - 1)) & 1) {
            canvas.roundBox(x - 1.6f, y - 1.6f, size + 3.2f, size + 3.2f, 5.5f, 1.4f, yellow, background);
        }
        // The carriers are filled
        const bool carrier = type == MIX;
        const CanvasColor border = type == OPERATORSYNC ? purple : (carrier ? color : shadeOf(algoColor_, 66));
        canvas.roundBox(x + 0.3f, y + 0.3f, size - 0.6f, size - 0.6f, 4.0f, 1.7f, border, carrier ? color : background);
        const char number[2] = {(char)('0' + op), 0};
        canvas.text(number, x + (size - 8) / 2, y + (size - 12) / 2 + 1, carrier ? black : yellow);
        if (carrier) {
            // Beside the link when one leaves the bottom of the carrier
            const bool linked = (linkedBelow >> (op - 1)) & 1;
            drawOutputArrow(canvas, x + (linked ? 3 : size / 2), y + size, color);
        }
    }
    setDirtyArea(boxY, boxH);
}
