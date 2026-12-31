/*
 * Copyright 2020 Xavier Hosxe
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

#ifndef HARDWARE_TFTDISPLAY_H_
#define HARDWARE_TFTDISPLAY_H_

#include "RingBuffer.h"
#include "TftAlgo.h"
#include "fonts.h"
#include "stm32h7xx_hal.h"

#define TFTACTION_BUFFER_SIZE    400
#define TFT_MAX_ACTIONS_PER_LOOP 8

enum {
    TFT_NOP = 0,
    TFT_DISPLAY_ONE_CHAR,
    TFT_DISPLAY_ONE_SMALL_CHAR,
    TFT_DRAW_FILL_TFT,
    TFT_DRAW_OSCILLO,
    TFT_DRAW_ALGO,
    TFT_HIGHLIGHT_ALGO_OPERATOR,
    TFT_ERASE_HIGHLIGHT_ALGO_OPERATOR,
    TFT_HIGHTLIGHT_ALGO_IM,
    TFT_ERASE_HIGHTLIGHT_ALGO_IM,
    TFT_CLEAR_ALGO_FG,
    TFT_DRAW_FILL_AREA,
    TFT_RESTART_REFRESH,
    TFT_PAUSE_REFRESH,
    TFT_WAITCYCLE,
    TFT_STANDARD_LAST_ACTION = TFT_WAITCYCLE,
    TFT_HIGHLIGHT_ALGO_FEEDBACK,
    TFT_ERASE_HIGHLIGHT_ALGO_FEEDBACK,
    TFT_DRAW_LOGO
};

#define TFT_WIDTH           240
#define TFT_HEIGHT          320
#define TFT_DIRTY_WORDS     ((TFT_HEIGHT + 31) / 32)
#define TFT_MAX_BAND_HEIGHT 128
// Minimum quiet time between the end of a push and the start of the next one:
// back to back pushes are suspected to make the panel miss a band.
#define TFT_PUSH_GAP_MS 1

#define RAM_D1_SECTION        __attribute__((section(".ram_d1")))
#define DMA2D_POSITION_NLR_PL (uint32_t)POSITION_VAL(DMA2D_NLR_PL) /*!< Required left shift to set pixels per lines value */

enum TFT_COLOR {
    COLOR_NONE = -1,
    // Neutral
    COLOR_BLACK = 0,
    COLOR_WHITE,
    COLOR_CREAM,
    COLOR_GRAY_DARK,
    COLOR_GRAY,
    COLOR_GRAY_MEDIUM,
    COLOR_GRAY_LIGHT,

    // Red
    COLOR_RED_DARK,
    COLOR_RED,
    COLOR_RED_LIGHT,
    COLOR_BURNT_PEACH,

    // Orange
    COLOR_ORANGE_DARK,
    COLOR_ORANGE,
    COLOR_ORANGE_LIGHT,
    COLOR_APRICOT_CREAM,

    // Yellow
    COLOR_YELLOW_DARK,
    COLOR_YELLOW,
    COLOR_YELLOW_LIGHT,

    // Green
    COLOR_GREEN_VERY_DARK,
    COLOR_GREEN_DARK,
    COLOR_GREEN,
    COLOR_GREEN_LIGHT,
    COLOR_MUTED_TEAL,

    // Cyan
    COLOR_CYAN_DARK,
    COLOR_CYAN,
    COLOR_CYAN_LIGHT,

    // Blue
    COLOR_BLUE_VERY_DARK,
    COLOR_BLUE_EDGE, // last line of a COLOR_BLUE_VERY_DARK box
    COLOR_BLUE_DARK,
    COLOR_BLUE,
    COLOR_BLUE_LIGHT,

    COLOR_STEEL_BLUE_LIGHT,
    COLOR_STEEL_BLUE,
    COLOR_STEEL_BLUE_DARK,

    // Blues of the preenfm3 logo
    COLOR_LOGO_BLUE,
    COLOR_LOGO_BLUE_LIGHT,
    COLOR_LOGO_BLUE_DARK,
    COLOR_LOGO_BLUE_VERY_DARK,

    // Purple
    COLOR_PURPLE_DARK,
    COLOR_PURPLE,
    COLOR_PURPLE_LIGHT,

    // Magenta
    COLOR_MAGENTA_DARK,
    COLOR_MAGENTA,
    COLOR_MAGENTA_LIGHT,

    // Brown
    COLOR_BROWN_DARK,
    COLOR_BROWN,
    COLOR_BROWN_LIGHT,

    // One per instrument, in order
    COLOR_INSTRUMENT_1,
    COLOR_INSTRUMENT_2,
    COLOR_INSTRUMENT_3,
    COLOR_INSTRUMENT_4,
    COLOR_INSTRUMENT_5,
    COLOR_INSTRUMENT_6,

    // Darker shades of the colour of the buttons, see setButtonColor()
    COLOR_BUTTON,
    COLOR_BUTTON_SELECTED,
    COLOR_BUTTON_LINE,
    COLOR_BUTTON_DOT,
    COLOR_BUTTON_DOT_CURRENT,

    NUMBER_OF_TFT_COLORS
};

// The six buttons at the bottom of the screen.
#define TFT_BUTTON_X(button) (((button) % 3) * 81)
#define TFT_BUTTON_Y(button) (268 + ((button) / 3) * 27)
#define TFT_BUTTON_WIDTH     78
#define TFT_BUTTON_HEIGHT    25

enum ButtonType {
    BUTTON_TYPE_EMPTY = 0,
    // Thin border
    BUTTON_TYPE_ACTION,
    // An action or a page that is not available now
    BUTTON_TYPE_DISABLED,
    // Opens a page: coloured line on top.
    BUTTON_TYPE_TAB,
    BUTTON_TYPE_TAB_SELECTED
};

enum TFTActionType { clear, charAt };

// Flash-resident L4 logo: 2 pixels per byte, MSB first, width must be even.
// The CLUT holds 16 ARGB8888 entries (the DMA2D has no RGB565 CLUT mode).
struct TftLogo {
    const uint8_t* data;
    const uint32_t* clut;
    uint8_t width;
    uint8_t height;
};

struct TFTAction {
    uint8_t actionType = 0;
    uint8_t param1 = 0;
    uint16_t param2 = 0;
    uint8_t param3 = 0;
    uint16_t param4 = 0;
    uint8_t param5 = 0;
    union {
        const uint8_t* algoTable = nullptr;
        const TftLogo* logo;
    };
};

// The bar and the line under it.
#define TFT_HEADER_HEIGHT     21
#define TFT_HEADER_BAR_HEIGHT 19

#define OSCILLO_WIDTH      160
#define OSCILLO_MAX_WIDTH  200
#define OSCILLO_MAX_HEIGHT 106
// Longest period of the trace, in samples.
#define OSCILLO_MAX_PERIOD 1024
// Two periods, so the displayed trace never has to wrap inside the buffer, and
// one audio block for the interpolation after the last sample.
#define OSCILLO_BUFFER_SIZE (2 * OSCILLO_MAX_PERIOD + 32)

// Level meters span 0 dBFS down to -METER_DB_RANGE dB, whatever their width.
#define METER_DB_RANGE 60

struct MeterColors {
    TFT_COLOR low;
    TFT_COLOR mid;
    TFT_COLOR high;
    MeterColors(TFT_COLOR low = COLOR_GREEN, TFT_COLOR mid = COLOR_YELLOW, TFT_COLOR high = COLOR_RED) : low(low), mid(mid), high(high) {
    }
};

#define PFM_IS_DMA2D_READY() (hdma2d.Instance->CR & DMA2D_CR_START) == 0
#define PFM_START_DMA2D()                                                                                                                  \
    do {                                                                                                                                   \
        __DSB();                                                                                                                           \
        hdma2d.Instance->CR |= DMA2D_CR_START;                                                                                             \
    } while (0)

class TftDisplay {
public:
    TftDisplay();
    virtual ~TftDisplay();
    void init(TftAlgo* tftAlgo);

    void processActions(uint8_t maxSteps);
    virtual void additionalActions() {};

    bool pushToTft();
    void pushToTftFinished();
    void pushToTftError();

    void setCursor(uint8_t x, uint16_t y);
    void setCursorSmallChar(uint8_t x, uint16_t y);
    void setCursorInPixel(uint8_t x, uint16_t y);
    void pauseRefresh();
    void waitCycle(uint16_t waitCycle);
    void restartRefreshTft();
    // Changes a palette entry (0xRRGGBB). What is already drawn keeps the old one.
    void setPaletteColor(uint8_t color, uint32_t rgb);

    void print(const char* str);
    bool print(const char* str, int length);
    void print(const char* str, TFT_COLOR color, TFT_COLOR bgColor);
    void printSpaceTillEndOfLine();
    void print(int number);
    void print(char c);
    void printSmallChars(const char* str);
    void printSmallChars(const char* str, int length);
    void printSmallChar(char c);
    void printSmallChar(int number);
    void print(char c, TFT_COLOR color, TFT_COLOR bgColor);
    void printFloatWithOneDecimal(float f);
    void print(float f);
    void setDirtyArea(uint16_t y, uint16_t height);

    // The bar at the top of a page, in the colors of its buttons. Texts can then be
    // printed on it, from 2 pixels under the top.
    void drawHeader(TFT_COLOR color);
    // `color` is the one of the page, the others are made from it. A tab with
    // several states has one dot for each: `state` is the current one, also when
    // the tab is not selected. `textColor` is for the actions.
    void drawButton(uint8_t button, ButtonType type, const char* label, TFT_COLOR color, uint8_t numberOfStates = 0, uint8_t state = 0,
                    TFT_COLOR textColor = COLOR_WHITE);
    // Two numbers in one button. The one opened by the button is `first` + `state`.
    void drawButtonPair(uint8_t button, uint8_t first, uint8_t last, uint8_t selected, uint8_t state, TFT_COLOR color);

    void clear(TFT_COLOR color = COLOR_BLACK);
    void clearMixerValues();
    void clearMixerLabels();
    void fillArea(uint8_t x, uint16_t y, uint8_t width, uint16_t height, uint8_t color);
    virtual void clearActions() {
        tftActions_.clear();
    }

    // Oscillo
    void oscilloRrefresh();
    void oscilloNewLowerFrequency(float lf);
    void oscilloRecord32Samples(float* samples);
    void setOscilloPosition(uint8_t x, uint8_t y);
    void setOscilloSize(uint8_t w, uint8_t h);
    void setOscilloTraceColor(TFT_COLOR color);
    // Colour of the shape, envelope or LFO. The background is made from it.
    void setOscilloPictureColor(TFT_COLOR color) {
        oscilloPictureColor_ = color;
    }
    void setOscilloEnabled(bool enabled);
    void setAlgoPosition(uint8_t x, uint8_t y);
    void setAlgoColor(TFT_COLOR color) {
        algoColor_ = color;
    }

    void drawAlgoTable(const uint8_t* algoTable);
    void drawLogo(const TftLogo* logo);
    void drawLogoAt(const TftLogo* logo, uint8_t x, uint16_t y);
    void highlightOperator(int op);
    void eraseHighlightOperator(int op);
    void highlightIM(uint8_t imNum, uint8_t opSource, uint8_t opDest);
    void eraseHighlightIM(uint8_t imNum, uint8_t opSource, uint8_t opDest);
    void highlightFeedback(uint8_t imNum, uint8_t opSource, uint8_t opDest);
    void eraseHighlightFeedback(uint8_t imNum, uint8_t opSource, uint8_t opDest);
    void clearAlgoFG();
    void setCursoraddXY(uint8_t x, uint16_t y) {
        cursorX_ += x;
        cursorY_ += y;
    }
    void setCharColor(TFT_COLOR newColor) {
        charColor_ = (uint8_t)newColor;
    }
    void setCharBackgroundColor(TFT_COLOR newColor) {
        charBackgroundColor_ = (uint8_t)newColor;
    }
    int getNumberOfPendingActions() {
        return tftActions_.getCount();
    }

    void printValueWithSpace(int value);
    void printFloatWithSpace(float value);
    // Print a short string left-aligned in a fixed 4-character field.
    void printStringWithSpace(const char* str);

    void oscilloForceNextDisplay() {
        flatOscilloAlreadyDisplayed_ = false;
        oscilloSmoothedValid_ = false;
    }

    bool hasJustBeenCleared() {
        return bHasJustBeenCleared_;
    }
    void resetHasJustBeenCleared() {
        bHasJustBeenCleared_ = false;
    }

protected:
    // Lowest and highest place of the trace in each column, in pixels above the
    // middle line.
    float oscilloLow_[OSCILLO_MAX_WIDTH];
    float oscilloHigh_[OSCILLO_MAX_WIDTH];
    bool oscilloSmoothedValid_;
    bool oscilloEnabled_ = false;
    uint8_t oscilloX_ = 0;
    uint8_t oscilloY_ = 160;
    uint8_t oscilloW_ = OSCILLO_WIDTH;
    uint8_t oscilloH_ = 100;
    TFT_COLOR oscilloTraceColor_ = COLOR_CYAN_LIGHT;
    TFT_COLOR oscilloPictureColor_ = COLOR_CYAN;
    uint8_t algoX_ = 160;
    uint8_t algoY_ = 160;
    TFT_COLOR algoColor_ = COLOR_BLUE_LIGHT;
    RingBuffer<TFTAction, TFTACTION_BUFFER_SIZE> tftActions_;
    TFTAction currentAction_;
    uint8_t currentActionStep_;
    // Deadline for a TFT_WAITCYCLE action (ms), set when it is picked up.
    uint32_t waitUntilMs_;
    TftAlgo* tftAlgo_;

private:
    float oscilloMatch(float start) const;
    float oscilloFindStart() const;
    void processActionStep();
    void markRows(uint16_t y0, uint16_t y1);
    void clearRows(uint16_t y0, uint16_t y1);
    void markAllDirty();
    bool anyDirty() const;
    bool findNextDirtyRun(uint16_t startRow, uint16_t& y0, uint16_t& y1) const;

    uint8_t* fgBigChars_;
    uint8_t* fgSmallChars_;
    uint8_t cursorX_;
    uint16_t cursorY_;

    float oscilloSamplePeriod_;
    float oscilloLowerFrequency_;
    float oscilloSampleInc_;
    int oscilloDataWritePtr_;
    float olscilloYScale_;

    float oscilloFullPeriodSampl_[OSCILLO_BUFFER_SIZE];
    void setButtonColor(TFT_COLOR color);

    uint8_t charBackgroundColor_, charColor_;
    TFT_COLOR buttonColor_;
    uint8_t* bgCharAlpha_;

    // TFT refresh
    bool tftRefreshing_;
    uint32_t dirtyRows_[TFT_DIRTY_WORDS];
    uint16_t nextDirtyRow_;

    bool flatOscilloAlreadyDisplayed_;
    bool bHasJustBeenCleared_;

    volatile bool pushToTftInProgress_;
    volatile uint32_t pushEndMillis_;
    uint16_t pushingY0_;
    uint16_t pushingY1_;

    uint8_t waitCycle_;
};

#endif /* HARDWARE_TFTDISPLAY_H_ */
