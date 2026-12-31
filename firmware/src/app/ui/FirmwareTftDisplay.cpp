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
    case TFT_HIGHTLIGHT_ALGO_IM:
    case TFT_ERASE_HIGHTLIGHT_ALGO_IM:
        setHighlight(highlightedIms_, currentAction_.actionType == TFT_HIGHTLIGHT_ALGO_IM);
        drawAlgo();
        break;
    case TFT_HIGHLIGHT_ALGO_FEEDBACK:
    case TFT_ERASE_HIGHLIGHT_ALGO_FEEDBACK:
        setHighlight(highlightedFeedbacks_, currentAction_.actionType == TFT_HIGHLIGHT_ALGO_FEEDBACK);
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

CanvasColor FirmwareTftDisplay::pictureShade(int percent) const {
    return shadeOf(oscilloPictureColor_, percent);
}

// Background, picture and live sound, directly in the memory of the screen.
void FirmwareTftDisplay::drawOscillo() {
    const int x = oscilloX_, y = oscilloY_, w = oscilloW_, h = oscilloH_;
    Canvas canvas(tftMemory, y, y + h);
    canvas.setClip(x, y, x + w, y + h);
    canvas.fill(x, y, w, h, pictureShade(8));
    if (picture_ < PICTURE_STEPS) {
        for (int k = 1; k < 4; k++) {
            canvas.fill(x + w * k / 4, y, 1, h, pictureShade(16));
        }
        canvas.fill(x, y + h / 2, w, 1, pictureShade(25));
    }

    switch (picture_) {
    case PICTURE_NONE:
        drawTrace(canvas, shadeOf(oscilloTraceColor_, 100), 1.6f, 1.0f);
        break;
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
        drawTrace(canvas, shadeOf(COLOR_WHITE, 100), 1.2f, 0.4f);
        drawWave(canvas);
        break;
    case PICTURE_ENVELOPE:
        drawTrace(canvas, shadeOf(COLOR_WHITE, 100), 1.2f, 0.4f);
        drawEnvelope(canvas);
        break;
    }
    setDirtyArea(y, h);
}

void FirmwareTftDisplay::drawTrace(Canvas& canvas, CanvasColor color, float thickness, float alpha) {
    const float middle = oscilloY_ + oscilloH_ / 2 + 0.5f;
    canvas.curveRange(oscilloX_, middle, oscilloLow_, oscilloHigh_, oscilloW_, thickness, color, alpha);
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
    canvas.curveArea(oscilloX_, curve_, oscilloW_, middle, pictureShade(100), 0.25f);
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
    canvas.curveArea(left, curve_, columns, base, color, 0.25f);
    for (int s = 0; s < 3; s++) {
        const float y = base - oscilParams2_[s] * height;
        canvas.fill(left + (int)(oscilParams1_[s] * scale), (int)y, 1, (int)(base - y), color, 0.3f);
    }
    canvas.curve(left, curve_, columns, 1.8f, color);
    canvas.disc(left, base, 2.2f, canvasRgb(0xffffff));
    for (int s = 0; s < 4; s++) {
        canvas.disc(left + oscilParams1_[s] * scale, base - oscilParams2_[s] * height, 2.2f, canvasRgb(0xffffff));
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
        canvas.textRight(text, oscilloX_ + oscilloW_ - 3, oscilloY_ + 2, pictureShade(80));
    }
}

void FirmwareTftDisplay::clearHighlights() {
    highlightedOperators_ = 0;
    for (int op = 0; op < 6; op++) {
        highlightedIms_[op] = 0;
        highlightedFeedbacks_[op] = 0;
    }
}

// The operator of the current action goes from 0 to 5.
void FirmwareTftDisplay::setOperatorHighlight(bool on) {
    if (currentAction_.param1 < 6) {
        const uint8_t bit = (uint8_t)(1 << currentAction_.param1);
        highlightedOperators_ = on ? highlightedOperators_ | bit : highlightedOperators_ & (uint8_t)~bit;
    }
}

// The operators of the current action go from 1 to 6, 0 when there is no link.
void FirmwareTftDisplay::setHighlight(uint8_t* destinations, bool on) {
    const int source = currentAction_.param4;
    const int destination = currentAction_.param5;
    if (source < 1 || source > 6 || destination < 1 || destination > 6) {
        return;
    }
    const uint8_t bit = (uint8_t)(1 << (destination - 1));
    if (on) {
        destinations[source - 1] |= bit;
    } else {
        destinations[source - 1] &= (uint8_t)~bit;
    }
}

void FirmwareTftDisplay::drawAlgoLink(Canvas& canvas, const AlgoLink& link, CanvasColor color) {
    static const float THICKNESS = 1.8f;
    const float size = TftAlgo::OPERATOR_SIZE;
    const float half = size / 2;
    const float x0 = algoX_ + tftAlgo_->getX(link.source), y0 = algoY_ + tftAlgo_->getY(link.source);
    const float x1 = algoX_ + tftAlgo_->getX(link.destination), y1 = algoY_ + tftAlgo_->getY(link.destination);

    if (link.type != FEEDBACK) {
        canvas.line(x0 + half, y0 + size - 1, x1 + half, y1, THICKNESS, color);
    } else if (link.source == link.destination) {
        // The operator hides the bottom left of the ring
        canvas.ring(x0 + 14.5f, y0 + 2.5f, 6.3f, THICKNESS, 0.0f, 1.0f, color);
    } else {
        // Around the operators, by the right side
        const float rightLimit = algoX_ + TftAlgo::WIDTH - 2;
        const float right = x0 + size + 2.5f < rightLimit ? x0 + size + 2.5f : rightLimit;
        const float points[8][2] = {{x0 + size, y0 + half}, {right - 2, y0 + half}, {right, y0 + half - 2}, {right, y1 - 2},
                                    {right - 2, y1 - 4},    {x1 + half + 2, y1 - 4}, {x1 + half, y1 - 2},    {x1 + half, y1}};
        for (int i = 0; i < 7; i++) {
            canvas.line(points[i][0], points[i][1], points[i + 1][0], points[i + 1][1], THICKNESS, color);
        }
    }
}

// The complete algorithm, directly in the memory of the screen.
void FirmwareTftDisplay::drawAlgo() {
    currentAction_.actionType = 0;
    if (!algoShown_) {
        return;
    }
    Canvas canvas(tftMemory, algoY_, algoY_ + TftAlgo::HEIGHT);
    canvas.setClip(algoX_, algoY_, algoX_ + TftAlgo::WIDTH, algoY_ + TftAlgo::HEIGHT);
    const CanvasColor black = canvasRgb(0x000000);
    const CanvasColor yellow = canvasRgb(0xffff00);
    const CanvasColor red = canvasRgb(0xff0000);
    const CanvasColor purple = canvasRgb(0xa000a0);
    canvas.fill(algoX_, algoY_, TftAlgo::WIDTH, TftAlgo::HEIGHT, black);

    // The highlighted links go over the others
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < tftAlgo_->getNumberOfLinks(); i++) {
            const AlgoLink& link = tftAlgo_->getLink(i);
            const uint8_t* destinations = link.type == FEEDBACK ? highlightedFeedbacks_ : highlightedIms_;
            const int highlighted = (destinations[link.source - 1] >> (link.destination - 1)) & 1;
            if (highlighted == pass) {
                drawAlgoLink(canvas, link, highlighted ? yellow : (link.type == IMSYNC ? purple : red));
            }
        }
    }

    const float size = TftAlgo::OPERATOR_SIZE;
    for (int op = 1; op <= 6; op++) {
        if (!tftAlgo_->hasOperator(op)) {
            continue;
        }
        const int x = algoX_ + tftAlgo_->getX(op), y = algoY_ + tftAlgo_->getY(op);
        const int type = tftAlgo_->getType(op);
        if ((highlightedOperators_ >> (op - 1)) & 1) {
            canvas.roundBox(x - 1.6f, y - 1.6f, size + 3.2f, size + 3.2f, 5.5f, 1.4f, yellow, black);
        }
        // The carriers are brighter, and filled
        const CanvasColor border = type == OPERATORSYNC ? purple : shadeOf(algoColor_, type == MIX ? 100 : 66);
        const CanvasColor inside = type == MIX ? shadeOf(algoColor_, 20) : black;
        canvas.roundBox(x + 0.3f, y + 0.3f, size - 0.6f, size - 0.6f, 4.0f, 1.7f, border, inside);
        const char number[2] = {(char)('0' + op), 0};
        canvas.text(number, x + 5, y + 4, yellow);
    }
    setDirtyArea(algoY_, TftAlgo::HEIGHT);
}
