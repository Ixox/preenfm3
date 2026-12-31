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

#include "TftDisplay.h"
#include "ili9341.h"
#include "stm32h7xx_hal.h"
#include "stm32h7xx_hal_rng.h"
#include <stdlib.h>
#include <string.h>

#define likely(x)   __builtin_expect((x), 1)
#define unlikely(x) __builtin_expect((x), 0)

// Foreground is A4 (4-bit alpha, two pixels per byte).
// Big font glyphs are padded to 12 px per row (6 bytes) so each row is
// byte-aligned; 10 px are visible, the rest is transparent padding.
#define TFT_FG_BIG_STRIDE          (12)
#define TFT_FG_BIG_BYTES           (TFT_FG_BIG_STRIDE / 2)
#define TFT_FG_SMALL_BYTES         (8 / 2)
#define TFT_BIG_HEIGHT             (16)
#define TFT_FOREGROUND_BIG_CHARS   (101 * TFT_BIG_HEIGHT * TFT_FG_BIG_BYTES)
#define TFT_FOREGROUND_SMALL_CHARS (96 * 12 * TFT_FG_SMALL_BYTES)
// init() leaves 4 bytes after each font.
#define TFT_FOREGROUND_ENTRIES (TFT_FOREGROUND_BIG_CHARS + 4 + TFT_FOREGROUND_SMALL_CHARS + 4)
// Round up to 32 bytes so the next buffer is 32-byte aligned.
#define TFT_FOREGROUND_SIZE (((TFT_FOREGROUND_ENTRIES + 31) / 32) * 32)

RAM_D1_SECTION uint8_t tftForeground[TFT_FOREGROUND_SIZE];
RAM_D1_SECTION uint8_t tftBgCharAlpha[20 * 11];
RAM_D1_SECTION uint16_t tftMemory[240 * 320];

extern DMA2D_HandleTypeDef hdma2d;
extern RNG_HandleTypeDef hrng;

uint32_t tftPalette[NUMBER_OF_TFT_COLORS];
uint16_t tftPalette565[NUMBER_OF_TFT_COLORS];

// Convert a memory-order RGB565 value (as stored in tftMemory / tftPalette565)
// into an ARGB8888 CLUT word that the DMA2D turns back into the same RGB565
// pixel.  Expand the memory-order value's fields to 8 bits without swapping;
// the DMA2D's little-endian write matches the panel's big-endian read.
static uint32_t rgb565ToClut(uint16_t mem565) {
    uint8_t r8 = (uint8_t)(((mem565 >> 11) & 0x1F) << 3);
    uint8_t g8 = (uint8_t)(((mem565 >> 5) & 0x3F) << 2);
    uint8_t b8 = (uint8_t)((mem565 & 0x1F) << 3);
    return 0xFF000000u | ((uint32_t)r8 << 16) | ((uint32_t)g8 << 8) | b8;
}

// A4 helper: two 4-bit alpha pixels per byte, even x in the low nibble.
static inline void setA4Pixel(uint8_t* buffer, int pixelIndex, uint8_t alpha) {
    uint8_t& b = buffer[pixelIndex >> 1];
    if (pixelIndex & 1) {
        b = (uint8_t)((b & 0x0F) | (alpha << 4));
    } else {
        b = (uint8_t)((b & 0xF0) | (alpha & 0x0F));
    }
}

uint32_t reducedColor(uint32_t x) {
    return
        // RED
        (((x & 0xe00000) >> 21) << 10) +
        (((x & 0x180000) >> 19) << 6)
        // GREEN
        + (((x & 0xe000) >> 13) << 3) +
        (((x & 0x1c00) >> 10) << 21)
        // BLUE
        + (((x & 0xc0) >> 6) << 19) + (((x & 0x38) >> 3) << 13);
}

uint16_t convertTo565(uint32_t x) {
    return ((x & 0xf80000) >> 8) + ((x & 0xfc00) >> 5) + ((x & 0xf8) >> 3);
}

TftDisplay::TftDisplay() {
    pushToTftInProgress_ = false;
    pushEndMillis_ = 0;
    pushingY0_ = 0;
    pushingY1_ = 0;
    nextDirtyRow_ = 0;
    markAllDirty();

    currentAction_.actionType = 0;
    currentActionStep_ = 0;

    oscilloSamplePeriod_ = PREENFM_FREQUENCY / 440;
    oscilloSampleInc_ = oscilloSamplePeriod_ / oscilloW_;
    oscilloLowerFrequency_ = 440.0f;
    oscilloSmoothedValid_ = false;
    for (int x = 0; x < OSCILLO_MAX_WIDTH; x++) {
        oscilloLow_[x] = 0.0f;
        oscilloHigh_[x] = 0.0f;
    }

    for (int o = 0; o < OSCILLO_BUFFER_SIZE; o++) {
        oscilloFullPeriodSampl_[o] = 0.0f;
    }

    memset(tftMemory, 0, 240 * 320 * 2);

    tftPalette[COLOR_BLACK] = reducedColor(0x000000);
    tftPalette[COLOR_WHITE] = reducedColor(0xffffff);
    tftPalette[COLOR_CREAM] = reducedColor(0xfff1c8);

    tftPalette[COLOR_GRAY_DARK] = reducedColor(0x202020);
    tftPalette[COLOR_GRAY] = reducedColor(0x606060);
    tftPalette[COLOR_GRAY_MEDIUM] = reducedColor(0x858585);
    tftPalette[COLOR_GRAY_LIGHT] = reducedColor(0xa0a0a0);

    tftPalette[COLOR_RED_DARK] = reducedColor(0x60150c);
    tftPalette[COLOR_RED] = reducedColor(0xbb2817);
    tftPalette[COLOR_RED_LIGHT] = reducedColor(0xf8513e);
    tftPalette[COLOR_BURNT_PEACH] = reducedColor(0xe07a5f);

    tftPalette[COLOR_ORANGE_DARK] = reducedColor(0x804000);
    tftPalette[COLOR_ORANGE] = reducedColor(0xff7f00);
    tftPalette[COLOR_ORANGE_LIGHT] = reducedColor(0xffc080);
    tftPalette[COLOR_APRICOT_CREAM] = reducedColor(0xf2cc8f);

    tftPalette[COLOR_YELLOW_DARK] = reducedColor(0x504010);
    tftPalette[COLOR_YELLOW] = reducedColor(0xffff00);
    tftPalette[COLOR_YELLOW_LIGHT] = reducedColor(0xffffa0);

    tftPalette[COLOR_GREEN_VERY_DARK] = reducedColor(0x10302a);
    tftPalette[COLOR_GREEN_DARK] = reducedColor(0x1c4a3a);
    tftPalette[COLOR_GREEN] = reducedColor(0x40ca64);
    tftPalette[COLOR_GREEN_LIGHT] = reducedColor(0x70f994);
    tftPalette[COLOR_MUTED_TEAL] = reducedColor(0x81b2ac);

    tftPalette[COLOR_CYAN_DARK] = reducedColor(0x006060);
    tftPalette[COLOR_CYAN] = reducedColor(0x00c0c0);
    tftPalette[COLOR_CYAN_LIGHT] = reducedColor(0x76dfef);

    tftPalette[COLOR_BLUE_VERY_DARK] = reducedColor(0x102030);
    tftPalette[COLOR_BLUE_EDGE] = reducedColor(0x304860);
    tftPalette[COLOR_BLUE_DARK] = reducedColor(0x0a3d4e);
    tftPalette[COLOR_BLUE] = reducedColor(0x147392);
    tftPalette[COLOR_BLUE_LIGHT] = reducedColor(0x259bc2);

    tftPalette[COLOR_STEEL_BLUE] = reducedColor(0x383c55);
    tftPalette[COLOR_STEEL_BLUE_DARK] = reducedColor(0x1b1d29);
    tftPalette[COLOR_STEEL_BLUE_LIGHT] = reducedColor(0x6f75a4);

    tftPalette[COLOR_LOGO_BLUE] = reducedColor(0x399ef7);
    tftPalette[COLOR_LOGO_BLUE_LIGHT] = reducedColor(0xbddbf7);
    tftPalette[COLOR_LOGO_BLUE_DARK] = reducedColor(0x103052);
    tftPalette[COLOR_LOGO_BLUE_VERY_DARK] = reducedColor(0x082042);

    tftPalette[COLOR_PURPLE_DARK] = reducedColor(0x400080);
    tftPalette[COLOR_PURPLE] = reducedColor(0x9040ff);
    tftPalette[COLOR_PURPLE_LIGHT] = reducedColor(0xc0a0ff);

    tftPalette[COLOR_MAGENTA_DARK] = reducedColor(0x800060);
    tftPalette[COLOR_MAGENTA] = reducedColor(0xff00c0);
    tftPalette[COLOR_MAGENTA_LIGHT] = reducedColor(0xff80e0);

    tftPalette[COLOR_BROWN_DARK] = reducedColor(0x3a2410);
    tftPalette[COLOR_BROWN] = reducedColor(0x8b5a2b);
    tftPalette[COLOR_BROWN_LIGHT] = reducedColor(0xc89b6a);

    tftPalette[COLOR_INSTRUMENT_1] = reducedColor(0x4858e8);
    tftPalette[COLOR_INSTRUMENT_2] = reducedColor(0x30c8c8);
    tftPalette[COLOR_INSTRUMENT_3] = reducedColor(0x3f8f3a);
    tftPalette[COLOR_INSTRUMENT_4] = reducedColor(0xc9761f);
    tftPalette[COLOR_INSTRUMENT_5] = reducedColor(0xc4453f);
    tftPalette[COLOR_INSTRUMENT_6] = reducedColor(0x8748b0);

    for (int c = 0; c < NUMBER_OF_TFT_COLORS; c++) {
        tftPalette565[c] = convertTo565(tftPalette[c]);
    }

    charColor_ = COLOR_GREEN;
    charBackgroundColor_ = COLOR_BLACK;
    buttonColor_ = COLOR_NONE;
    tftRefreshing_ = true;
    flatOscilloAlreadyDisplayed_ = true;
    olscilloYScale_ = 1.0f;
}

TftDisplay::~TftDisplay() {
    // TODO Auto-generated destructor stub
}

void TftDisplay::init(TftAlgo* tftAlgo) {

    this->tftAlgo_ = tftAlgo;

    // Characters (A4, two pixels per byte)
    int tftTmpIndex = 0;

    fgBigChars_ = &tftForeground[tftTmpIndex];
    const uint16_t* bigData = static_cast<const uint16_t*>(Font_Large.data);

    for (int ch = 0; ch < Font_Large.numberOfChars; ch++) {
        uint8_t* glyph = fgBigChars_ + ch * Font_Large.height * TFT_FG_BIG_BYTES;
        int index = ch * Font_Large.height;
        for (int i = 0; i < Font_Large.height; i++) {
            uint32_t b = bigData[index + i];
            for (int j = 0; j < TFT_FG_BIG_STRIDE; j++) {
                // j >= width is transparent padding.
                uint8_t alpha = (j < Font_Large.width && ((b << j) & 0x8000)) ? 0x0f : 0x00;
                setA4Pixel(glyph, i * TFT_FG_BIG_STRIDE + j, alpha);
            }
        }
        tftTmpIndex += Font_Large.height * TFT_FG_BIG_BYTES;
    }

    tftTmpIndex /= 4;
    tftTmpIndex++;
    tftTmpIndex *= 4;

    fgSmallChars_ = &tftForeground[tftTmpIndex];
    const uint16_t* smallData = static_cast<const uint16_t*>(Font_Small.data);

    for (int ch = 0; ch < Font_Small.numberOfChars; ch++) {
        uint8_t* glyph = fgSmallChars_ + ch * Font_Small.height * TFT_FG_SMALL_BYTES;
        int index = ch * Font_Small.height;
        for (int i = 0; i < Font_Small.height; i++) {
            uint32_t b = smallData[index + i];
            for (int j = 0; j < Font_Small.width; j++) {
                uint8_t alpha = ((b << j) & 0x8000) ? 0x0f : 0x00;
                setA4Pixel(glyph, i * Font_Small.width + j, alpha);
            }
        }
        tftTmpIndex += Font_Small.height * TFT_FG_SMALL_BYTES;
    }

    tftTmpIndex /= 4;
    tftTmpIndex++;
    tftTmpIndex *= 4;

    // Check tftTmpIndex here for tftForeground size

    // ==============================
    // init Background
    // Shared A8 background tile for characters; the color comes from BGCOLR.
    memset(tftBgCharAlpha, 0xFF, sizeof(tftBgCharAlpha));
    bgCharAlpha_ = tftBgCharAlpha;

    currentAction_.actionType = 0;
}

void TftDisplay::markRows(uint16_t y0, uint16_t y1) {
    if (y0 >= TFT_HEIGHT || y1 <= y0) {
        return;
    }
    if (y1 > TFT_HEIGHT) {
        y1 = TFT_HEIGHT;
    }

    // Keep the multi-word dirty-bitmap update atomic with the SPI error ISR.
    uint32_t primask = __get_PRIMASK();
    __disable_irq();

    uint16_t firstWord = y0 >> 5;
    uint16_t lastWord = (y1 - 1) >> 5;
    uint32_t firstMask = 0xFFFFFFFFUL << (y0 & 31);
    uint32_t lastMask = 0xFFFFFFFFUL >> (31 - ((y1 - 1) & 31));

    if (firstWord == lastWord) {
        dirtyRows_[firstWord] |= firstMask & lastMask;
    } else {
        dirtyRows_[firstWord] |= firstMask;
        for (uint16_t w = firstWord + 1; w < lastWord; w++) {
            dirtyRows_[w] = 0xFFFFFFFFUL;
        }
        dirtyRows_[lastWord] |= lastMask;
    }

    __set_PRIMASK(primask);
}

void TftDisplay::clearRows(uint16_t y0, uint16_t y1) {
    if (y0 >= TFT_HEIGHT || y1 <= y0) {
        return;
    }
    if (y1 > TFT_HEIGHT) {
        y1 = TFT_HEIGHT;
    }

    uint16_t firstWord = y0 >> 5;
    uint16_t lastWord = (y1 - 1) >> 5;
    uint32_t firstMask = 0xFFFFFFFFUL << (y0 & 31);
    uint32_t lastMask = 0xFFFFFFFFUL >> (31 - ((y1 - 1) & 31));

    if (firstWord == lastWord) {
        dirtyRows_[firstWord] &= ~(firstMask & lastMask);
    } else {
        dirtyRows_[firstWord] &= ~firstMask;
        for (uint16_t w = firstWord + 1; w < lastWord; w++) {
            dirtyRows_[w] = 0;
        }
        dirtyRows_[lastWord] &= ~lastMask;
    }
}

void TftDisplay::markAllDirty() {
    memset(dirtyRows_, 0xFF, sizeof(dirtyRows_));
}

bool TftDisplay::anyDirty() const {
    for (uint16_t w = 0; w < TFT_DIRTY_WORDS; w++) {
        if (dirtyRows_[w] != 0) {
            return true;
        }
    }
    return false;
}

bool TftDisplay::findNextDirtyRun(uint16_t startRow, uint16_t& y0, uint16_t& y1) const {
    if (startRow >= TFT_HEIGHT) {
        startRow = 0;
    }

    for (uint16_t pass = 0; pass < 2; pass++) {
        uint16_t begin = (pass == 0) ? startRow : 0;
        uint16_t end = (pass == 0) ? TFT_HEIGHT : startRow;

        for (uint16_t row = begin; row < end; row++) {
            if (dirtyRows_[row >> 5] & (1UL << (row & 31))) {
                y0 = row;

                uint16_t maxEnd = row + TFT_MAX_BAND_HEIGHT;
                if (maxEnd > TFT_HEIGHT) {
                    maxEnd = TFT_HEIGHT;
                }

                y1 = row + 1;
                while (y1 < maxEnd && (dirtyRows_[y1 >> 5] & (1UL << (y1 & 31)))) {
                    y1++;
                }
                return true;
            }
        }
    }

    return false;
}

void TftDisplay::setDirtyArea(uint16_t y, uint16_t height) {
    uint32_t end = (uint32_t)y + height;
    if (y >= TFT_HEIGHT || end <= y) {
        return;
    }
    if (end > TFT_HEIGHT) {
        end = TFT_HEIGHT;
    }
    markRows(y, (uint16_t)end);
}

void TftDisplay::processActions(uint8_t maxSteps) {
    for (uint8_t n = 0; n < maxSteps; n++) {
        // The SPI push reads tftMemory directly. Do not start a DMA2D fill or a
        // glyph blend while a band is on the wire, or the panel gets a mix of
        // the old and new pixels (the RAM framebuffer, and a screenshot of it,
        // stay correct).
        if (pushToTftInProgress_) {
            break;
        }
        if (!PFM_IS_DMA2D_READY()) {
            break;
        }
        if (currentAction_.actionType == 0) {
            if (tftActions_.getCount() == 0) {
                break;
            }
            uint32_t primask = __get_PRIMASK();
            __disable_irq();
            currentAction_ = tftActions_.remove();
            currentActionStep_ = 0;
            __set_PRIMASK(primask);
            if (currentAction_.actionType == TFT_WAITCYCLE) {
                // param2 is a duration in ms: turn it into a deadline so the
                // wait keeps its wall-clock meaning now that it is no longer
                // counted by the 1 kHz tick.
                waitUntilMs_ = HAL_GetTick() + currentAction_.param2;
            }
        }
        if (currentAction_.actionType == TFT_WAITCYCLE) {
            if ((int32_t)(HAL_GetTick() - waitUntilMs_) < 0) {
                break;
            }
            currentAction_.actionType = 0;
        }
        processActionStep();
    }

    if (!pushToTftInProgress_ && anyDirty()) {
        pushToTft();
    }
}

void TftDisplay::processActionStep() {

    uint32_t offset;

    switch (currentAction_.actionType) {
    case TFT_NOP:
        return;
    case TFT_DISPLAY_ONE_CHAR:
        // Display Char
        if (PFM_IS_DMA2D_READY()) {

            WRITE_REG(hdma2d.Instance->FGCOLR, tftPalette[currentAction_.param4]);
            MODIFY_REG(hdma2d.Instance->CR, DMA2D_CR_MODE, DMA2D_M2M_BLEND);
            MODIFY_REG(hdma2d.Instance->FGPFCCR, DMA2D_FGPFCCR_CM, DMA2D_INPUT_A4);
            MODIFY_REG(hdma2d.Instance->BGPFCCR, DMA2D_BGPFCCR_CM, DMA2D_INPUT_A8);
            WRITE_REG(hdma2d.Instance->BGCOLR, tftPalette[currentAction_.param5]);

            offset = currentAction_.param2 * 240 + currentAction_.param1;
            MODIFY_REG(hdma2d.Instance->OOR, DMA2D_OOR_LO, 240 - TFT_FG_BIG_STRIDE);
            MODIFY_REG(hdma2d.Instance->BGOR, DMA2D_OOR_LO, 0);
            // Glyph rows are padded to a 12-pixel (6-byte) stride; read all 12
            // so no line offset is needed (the 12th column is transparent).
            MODIFY_REG(hdma2d.Instance->FGOR, DMA2D_FGOR_LO, 0);
            MODIFY_REG(hdma2d.Instance->NLR, (DMA2D_NLR_NL | DMA2D_NLR_PL),
                       (TFT_BIG_HEIGHT | (TFT_FG_BIG_STRIDE << DMA2D_POSITION_NLR_PL)));
            WRITE_REG(hdma2d.Instance->FGMAR, (uint32_t)(fgBigChars_ + currentAction_.param3 * TFT_BIG_HEIGHT * TFT_FG_BIG_BYTES));
            WRITE_REG(hdma2d.Instance->BGMAR, (uint32_t)bgCharAlpha_);
            WRITE_REG(hdma2d.Instance->OMAR, (uint32_t)(tftMemory + offset));

            setDirtyArea(currentAction_.param2, TFT_BIG_HEIGHT);

            currentAction_.actionType = 0;

            PFM_START_DMA2D();
        }
        break;
    case TFT_DISPLAY_ONE_SMALL_CHAR:
        // Display Char
        if (PFM_IS_DMA2D_READY()) {

            WRITE_REG(hdma2d.Instance->FGCOLR, tftPalette[currentAction_.param4]);
            MODIFY_REG(hdma2d.Instance->CR, DMA2D_CR_MODE, DMA2D_M2M_BLEND);
            MODIFY_REG(hdma2d.Instance->FGPFCCR, DMA2D_FGPFCCR_CM, DMA2D_INPUT_A4);
            MODIFY_REG(hdma2d.Instance->BGPFCCR, DMA2D_BGPFCCR_CM, DMA2D_INPUT_A8);
            WRITE_REG(hdma2d.Instance->BGCOLR, tftPalette[currentAction_.param5]);
            offset = currentAction_.param2 * 240 + currentAction_.param1;
            MODIFY_REG(hdma2d.Instance->OOR, DMA2D_OOR_LO, 240 - 8);
            MODIFY_REG(hdma2d.Instance->BGOR, DMA2D_OOR_LO, 0);
            MODIFY_REG(hdma2d.Instance->FGOR, DMA2D_FGOR_LO, 0);
            MODIFY_REG(hdma2d.Instance->NLR, (DMA2D_NLR_NL | DMA2D_NLR_PL), (12 | (8 << DMA2D_POSITION_NLR_PL)));
            WRITE_REG(hdma2d.Instance->FGMAR, (uint32_t)(fgSmallChars_ + currentAction_.param3 * 12 * TFT_FG_SMALL_BYTES));
            WRITE_REG(hdma2d.Instance->BGMAR, (uint32_t)bgCharAlpha_);
            WRITE_REG(hdma2d.Instance->OMAR, (uint32_t)(tftMemory + offset));

            setDirtyArea(currentAction_.param2, 12);

            currentAction_.actionType = 0;
            PFM_START_DMA2D();
        }
        break;
    case TFT_DRAW_FILL_TFT:
        // CLEAR tftMemory
        if (PFM_IS_DMA2D_READY()) {

            MODIFY_REG(hdma2d.Instance->CR, DMA2D_CR_MODE, DMA2D_R2M);
            WRITE_REG(hdma2d.Instance->OCOLR, tftPalette565[currentAction_.param5]);

            MODIFY_REG(hdma2d.Instance->OOR, DMA2D_OOR_LO, 0);
            MODIFY_REG(hdma2d.Instance->NLR, (DMA2D_NLR_NL | DMA2D_NLR_PL), (TFT_HEIGHT | (TFT_WIDTH << DMA2D_POSITION_NLR_PL)));
            WRITE_REG(hdma2d.Instance->OMAR, (uint32_t)tftMemory);
            PFM_START_DMA2D();

            markAllDirty();
            currentAction_.actionType = 0;
        }
        break;
    case TFT_DRAW_FILL_AREA:
        // Fill area of tftMemory defined by params
        if (PFM_IS_DMA2D_READY()) {

            MODIFY_REG(hdma2d.Instance->CR, DMA2D_CR_MODE, DMA2D_R2M);
            WRITE_REG(hdma2d.Instance->OCOLR, tftPalette565[currentAction_.param5]);

            offset = currentAction_.param1 + currentAction_.param2 * 240;

            MODIFY_REG(hdma2d.Instance->OOR, DMA2D_OOR_LO, 240 - currentAction_.param3);
            MODIFY_REG(hdma2d.Instance->NLR, (DMA2D_NLR_NL | DMA2D_NLR_PL),
                       (currentAction_.param4 | (currentAction_.param3 << DMA2D_POSITION_NLR_PL)));
            WRITE_REG(hdma2d.Instance->OMAR, (uint32_t)(tftMemory + offset));

            PFM_START_DMA2D();

            setDirtyArea(currentAction_.param2, currentAction_.param4);
            currentAction_.actionType = 0;
        }
        break;
    case TFT_DRAW_LOGO: {
        const TftLogo* logo = currentAction_.logo;
        // param5: 0 = algorithm box (clear + centre), 1 = absolute top-left.
        const bool atPosition = currentAction_.param5 != 0;
        switch (currentAction_.param3) {
        case 0:
            if (atPosition) {
                // The asset carries its own background; no box clear needed.
                currentAction_.param3 = 1;
                break;
            }
            // Clear the whole 80x100 box in tftMemory.
            if (PFM_IS_DMA2D_READY()) {
                MODIFY_REG(hdma2d.Instance->CR, DMA2D_CR_MODE, DMA2D_R2M);
                WRITE_REG(hdma2d.Instance->OCOLR, tftPalette565[COLOR_BLACK]);

                MODIFY_REG(hdma2d.Instance->OOR, DMA2D_OOR_LO, 240 - 80);
                MODIFY_REG(hdma2d.Instance->NLR, (DMA2D_NLR_NL | DMA2D_NLR_PL), (100 | (80 << DMA2D_POSITION_NLR_PL)));
                WRITE_REG(hdma2d.Instance->OMAR, (uint32_t)(tftMemory + algoY_ * 240 + algoX_));
                PFM_START_DMA2D();

                currentAction_.param3 = 1;
            }
            break;
        case 1:
            // Load the 16-entry ARGB8888 CLUT into the foreground layer.
            if (PFM_IS_DMA2D_READY() && (hdma2d.Instance->FGPFCCR & DMA2D_FGPFCCR_START) == 0) {
                WRITE_REG(hdma2d.Instance->FGCMAR, (uint32_t)logo->clut);
                // CS is the number of 32-bit CLUT entries minus 1 (16 entries here).
                MODIFY_REG(hdma2d.Instance->FGPFCCR, (DMA2D_FGPFCCR_CS | DMA2D_FGPFCCR_CCM),
                           (15 << DMA2D_FGPFCCR_CS_Pos) | (DMA2D_CCM_ARGB8888 << DMA2D_FGPFCCR_CCM_Pos));
                SET_BIT(hdma2d.Instance->FGPFCCR, DMA2D_FGPFCCR_START);

                currentAction_.param3 = 2;
            }
            break;
        case 2:
            // Wait for the CLUT load, then blit L4 from flash.
            if ((hdma2d.Instance->FGPFCCR & DMA2D_FGPFCCR_START) == 0) {
                uint16_t x;
                uint16_t y;
                if (atPosition) {
                    x = currentAction_.param1;
                    y = currentAction_.param2;
                } else {
                    // Algorithm logos stick to the right border of the 80x100 box.
                    x = algoX_ + 80 - logo->width;
                    y = algoY_ + (100 - logo->height) / 2;
                }

                MODIFY_REG(hdma2d.Instance->CR, DMA2D_CR_MODE, DMA2D_M2M_PFC);
                MODIFY_REG(hdma2d.Instance->FGPFCCR, DMA2D_FGPFCCR_CM, DMA2D_INPUT_L4);
                WRITE_REG(hdma2d.Instance->FGOR, 0);
                WRITE_REG(hdma2d.Instance->FGMAR, (uint32_t)logo->data);
                MODIFY_REG(hdma2d.Instance->OOR, DMA2D_OOR_LO, 240 - logo->width);
                MODIFY_REG(hdma2d.Instance->NLR, (DMA2D_NLR_NL | DMA2D_NLR_PL), (logo->height | (logo->width << DMA2D_POSITION_NLR_PL)));
                WRITE_REG(hdma2d.Instance->OMAR, (uint32_t)(tftMemory + y * 240 + x));
                PFM_START_DMA2D();

                currentAction_.param3 = 3;
            }
            break;
        case 3:
            if (PFM_IS_DMA2D_READY()) {
                // Restore the A4 mode used by the foreground overlays.
                MODIFY_REG(hdma2d.Instance->FGPFCCR, (DMA2D_FGPFCCR_CM | DMA2D_FGPFCCR_CS | DMA2D_FGPFCCR_CCM), DMA2D_INPUT_A4);
                if (atPosition) {
                    setDirtyArea(currentAction_.param2, logo->height);
                } else {
                    setDirtyArea(algoY_, 100);
                }
                currentAction_.actionType = 0;
            }
            break;
        }
        break;
    }
    case TFT_RESTART_REFRESH:
        tftRefreshing_ = true;
        // start from the top
        nextDirtyRow_ = 0;
        currentAction_.actionType = 0;
        break;
    case TFT_PAUSE_REFRESH:
        tftRefreshing_ = false;
        currentAction_.actionType = 0;
        break;
    }
    additionalActions();
}

/*
 * Push tftMemory to physical TFT.
 * Dirty rows are tracked as a 320-bit bitmap; one contiguous run is pushed
 * per call, capped at TFT_MAX_BAND_HEIGHT rows.
 */
bool TftDisplay::pushToTft() {

    if (!tftRefreshing_ || pushToTftInProgress_ || !anyDirty()) {
        return false;
    }

    // Do not start an SPI transfer while DMA2D is still composing tftMemory.
    if (!PFM_IS_DMA2D_READY()) {
        return false;
    }

    // One tick more than the gap: the first one can be almost over already.
    if ((HAL_GetTick() - pushEndMillis_) <= TFT_PUSH_GAP_MS) {
        return false;
    }

    uint16_t y0, y1;
    if (!findNextDirtyRun(nextDirtyRow_, y0, y1)) {
        return false;
    }

    ILI9341_Select();

    if (ILI9341_SetAddressWindow(y0, y1 - 1) != HAL_OK) {
        ILI9341_Unselect();
        return false;
    }

    PFM_SET_PIN(ILI9341_DC_GPIO_Port, ILI9341_DC_Pin);

    // Make sure the composed pixels are visible before SPI DMA reads them.
    __DSB();

    uint32_t offset = (uint32_t)y0 * TFT_WIDTH * 2;
    uint32_t size = (uint32_t)(y1 - y0) * TFT_WIDTH * 2;

    pushingY0_ = y0;
    pushingY1_ = y1;
    pushToTftInProgress_ = true;
    clearRows(y0, y1);

    if (HAL_OK != HAL_SPI_Transmit_DMA(&ILI9341_SPI_PORT, (uint8_t*)tftMemory + offset, (uint16_t)size)) {
        markRows(y0, y1);
        pushToTftInProgress_ = false;
        ILI9341_Unselect();
        return false;
    }

    nextDirtyRow_ = (y1 >= TFT_HEIGHT) ? 0 : y1;
    return true;
}

void TftDisplay::pushToTftFinished() {
    ILI9341_Unselect();
    pushEndMillis_ = HAL_GetTick();
    pushToTftInProgress_ = false;
}

void TftDisplay::pushToTftError() {
    // Restore the in-flight range so it is retried on the next push.
    ILI9341_Unselect();
    markRows(pushingY0_, pushingY1_);
    pushEndMillis_ = HAL_GetTick();
    pushToTftInProgress_ = false;
}

void TftDisplay::setCursor(uint8_t x, uint16_t y) {
    cursorX_ = x * Font_Large.stepX;
    cursorY_ = y * Font_Large.stepY;
}

void TftDisplay::setCursorSmallChar(uint8_t x, uint16_t y) {
    cursorX_ = x * Font_Small.stepX;
    cursorY_ = y * Font_Small.stepY;
}

void TftDisplay::setCursorInPixel(uint8_t x, uint16_t y) {
    cursorX_ = x;
    cursorY_ = y;
}

void TftDisplay::clearMixerValues() {
    TFTAction newAction;
    newAction.actionType = TFT_DRAW_FILL_AREA;
    newAction.param1 = 170;
    newAction.param2 = 75;
    newAction.param3 = 69;
    newAction.param4 = 190;
    newAction.param5 = COLOR_BLACK;
    tftActions_.insert(newAction);
}

void TftDisplay::clearMixerLabels() {
    TFTAction newAction;
    newAction.actionType = TFT_DRAW_FILL_AREA;
    newAction.param1 = 0;
    newAction.param2 = 75;
    newAction.param3 = 166;
    newAction.param4 = 190;
    newAction.param5 = COLOR_BLACK;
    tftActions_.insert(newAction);
}

void TftDisplay::clear(TFT_COLOR color) {
    TFTAction newAction;
    newAction.actionType = TFT_DRAW_FILL_TFT;
    newAction.param5 = color;
    tftActions_.insert(newAction);
    bHasJustBeenCleared_ = true;
}

void TftDisplay::print(float f) {
    if (f < 0.0) {
        print('-');
        f = -f;
    } else {
        print(' ');
    }
    if (f < 10.0f) {
        int integer = (int)f;
        print((char)((char)integer + '0'));
        print('.');
        f -= integer;
        int valueTimes100 = (int)(f * 100 + .0005);
        if (valueTimes100 < 10) {
            print("0");
            print(valueTimes100);
        } else {
            print(valueTimes100);
        }
    } else {
        int integer = (int)f;
        print(integer);
        print('.');
        f -= integer;
        print((int)(f * 10));
    }
}

void TftDisplay::printFloatWithOneDecimal(float f) {
    if (f < 10.0f) {
        print('0');
    }
    int integer = (int)f;
    print(integer);
    print('.');
    f -= integer;
    int valueTimes10 = (int)(f * 10 + .0005);
    print(valueTimes10);
}

void TftDisplay::print(const char* str) {
    int i = 0;
    char c = str[i++];
    while (c != '\0') {
        print(c);
        c = str[i++];
    }
}

bool TftDisplay::print(const char* str, int length) {
    int i = 0;
    char c = str[i++];
    while (c != '\0' && i <= length) {
        print(c);
        c = str[i++];
    }
    return c == '\0';
}

void TftDisplay::printSmallChars(const char* str) {
    int i = 0;
    char c = str[i++];
    while (c != '\0') {
        printSmallChar(c);
        c = str[i++];
    }
}

void TftDisplay::printSmallChars(const char* str, int length) {
    int i = 0;
    char c = str[i++];
    while (c != '\0' and i <= length) {
        printSmallChar(c);
        c = str[i++];
    }
}

void TftDisplay::print(const char* str, TFT_COLOR color, TFT_COLOR bgColor) {

    int i = 0;
    char c = str[i++];
    while (c != '\0') {
        print(c, color, bgColor);
        c = str[i++];
    }
}

void TftDisplay::printSpaceTillEndOfLine() {
    while (this->cursorX_ <= 240 - Font_Large.stepX) {
        print(' ');
    }
}

void TftDisplay::print(int n) {
    unsigned char buf[12];
    unsigned long i = 0;

    if (unlikely(n == 0)) {
        print('0');
        return;
    }

    if (unlikely(n < 0)) {
        print('-');
        n = -n;
    }

    while (n > 0) {
        buf[i++] = n % 10;
        n /= 10;
    }

    for (; i > 0; i--) {
        print((char)('0' + buf[i - 1]));
    }
}

void TftDisplay::printSmallChar(int n) {
    unsigned char buf[12];
    unsigned long i = 0;

    if (unlikely(n == 0)) {
        printSmallChar('0');
        return;
    }

    if (unlikely(n < 0)) {
        printSmallChar('-');
        n = -n;
    }

    while (n > 0) {
        buf[i++] = n % 10;
        n /= 10;
    }

    for (; i > 0; i--) {
        printSmallChar((char)('0' + buf[i - 1]));
    }
}

void TftDisplay::print(char c, TFT_COLOR color, TFT_COLOR bgColor) {
    TFTAction newAction;
    newAction.actionType = TFT_DISPLAY_ONE_CHAR;
    newAction.param1 = cursorX_;
    newAction.param2 = cursorY_;
    // Unsigned on purpose: the custom glyphs (127..132, e.g. the note) must not
    // fall back to the default glyph.
    const int code = (uint8_t)c;
    if ((code >= 32) && (code < 32 + Font_Large.numberOfChars)) {
        newAction.param3 = code - 32;
    } else {
        newAction.param3 = 35;
    }
    newAction.param4 = color;
    newAction.param5 = bgColor;
    tftActions_.insert(newAction);
    cursorX_ += Font_Large.stepX;
}

void TftDisplay::print(char c) {
    TFTAction newAction;
    newAction.actionType = TFT_DISPLAY_ONE_CHAR;
    newAction.param1 = cursorX_;
    newAction.param2 = cursorY_;
    // Unsigned on purpose: custom glyphs live at 127..132, and a signed char
    // would turn them negative and fall back to the default glyph.
    const int code = (uint8_t)c;
    if ((code >= 32) && (code <= 32 + Font_Large.numberOfChars)) {
        newAction.param3 = code - 32;
    } else {
        newAction.param3 = 3;
    }
    newAction.param4 = charColor_;
    newAction.param5 = charBackgroundColor_;
    tftActions_.insert(newAction);
    cursorX_ += Font_Large.stepX;
}

void TftDisplay::printSmallChar(char c) {
    TFTAction newAction;
    newAction.actionType = TFT_DISPLAY_ONE_SMALL_CHAR;
    newAction.param1 = cursorX_;
    newAction.param2 = cursorY_;
    const int code = (uint8_t)c;
    if ((code >= 32) && (code < 32 + Font_Small.numberOfChars)) {
        newAction.param3 = code - 32;
    } else {
        newAction.param3 = 3;
    }
    newAction.param4 = charColor_;
    newAction.param5 = charBackgroundColor_;
    tftActions_.insert(newAction);
    cursorX_ += Font_Small.stepX;
}

static inline float sampleAt(const float* samples, float position) {
    const int i = (int)position;
    return samples[i] + (samples[i + 1] - samples[i]) * (position - i);
}

// One cycle for `phase` from 0 to 1, close to a sine.
static inline float roundWave(float phase) {
    const float p = phase < 0.5f ? phase : phase - 0.5f;
    const float v = 16.0f * p * (0.5f - p);
    return phase < 0.5f ? v : -v;
}

// How much the period recorded at `start` looks like the trace on the screen. The
// sine is alone for the first trace of a note. Then it is weak, and stops a trace
// that slides slowly.
float TftDisplay::oscilloMatch(float start) const {
    float match = 0.0f;
    float position = start + 0.5f * oscilloSampleInc_;
    const float turn = 1.0f / oscilloW_;
    const float sine = 0.1f * oscilloH_;
    for (int x = 0; x < oscilloW_; x++) {
        float wanted = sine * roundWave((x + 0.5f) * turn);
        if (oscilloSmoothedValid_) {
            wanted += oscilloLow_[x] + oscilloHigh_[x];
        }
        match += wanted * sampleAt(oscilloFullPeriodSampl_, position);
        position += oscilloSampleInc_;
    }
    return match;
}

// Where the trace starts in the two recorded periods, so that it stands still.
float TftDisplay::oscilloFindStart() const {
    // One try per column, then one per sample around the best one.
    const int last = (int)oscilloSamplePeriod_ + 1;
    const int step = oscilloSampleInc_ > 1.0f ? (int)oscilloSampleInc_ : 1;
    int best = 0;
    float bestMatch = -1e30f;
    for (int start = 0; start <= last; start += step) {
        const float match = oscilloMatch(start);
        if (match > bestMatch) {
            bestMatch = match;
            best = start;
        }
    }
    const int coarse = best;
    for (int start = coarse - step + 1; start < coarse + step; start++) {
        if (start < 0 || start > last || start == coarse) {
            continue;
        }
        const float match = oscilloMatch(start);
        if (match > bestMatch) {
            bestMatch = match;
            best = start;
        }
    }
    if (best == 0 || best == last) {
        return best;
    }
    // The top of the parabola through the three best places.
    const float before = oscilloMatch(best - 1);
    const float after = oscilloMatch(best + 1);
    const float bend = before - 2.0f * bestMatch + after;
    const float shift = bend < 0.0f ? 0.5f * (before - after) / bend : 0.0f;
    return best + (shift < -0.5f ? -0.5f : (shift > 0.5f ? 0.5f : shift));
}

void TftDisplay::oscilloRrefresh() {
    const int half = oscilloH_ / 2;
    const int width = oscilloW_;
    const float start = oscilloFindStart();

    // Measure the raw peak before scaling, so autoscale still works when the
    // sample is below one pixel.
    float peak = 0.0f;
    const int end = (int)(start + oscilloSamplePeriod_);
    for (int i = (int)start; i <= end; i++) {
        const float v = fabsf(oscilloFullPeriodSampl_[i]);
        if (unlikely(v > peak)) {
            peak = v;
        }
    }

    static constexpr float PEAK_FLOOR = 1e-4f;
    static constexpr float TARGET_FRAC = 0.85f;
    static constexpr float MIN_GAIN = 0.25f;
    static constexpr float MAX_GAIN = 256.0f;
    static constexpr float ATTACK = 0.8f;
    static constexpr float RELEASE = 0.7f;

    if (peak >= PEAK_FLOOR) {
        float desired = TARGET_FRAC / peak;
        if (desired < MIN_GAIN) {
            desired = MIN_GAIN;
        } else if (desired > MAX_GAIN) {
            desired = MAX_GAIN;
        }
        float k = (desired > olscilloYScale_) ? ATTACK : RELEASE;
        olscilloYScale_ += (desired - olscilloYScale_) * k;
    }

    const float multiplier = olscilloYScale_ * (float)half;
    uint32_t total = 0;
    float left = sampleAt(oscilloFullPeriodSampl_, start);
    for (int x = 0; x < width; x++) {
        // The two edges of the column, and all the samples between them.
        const float from = start + x * oscilloSampleInc_;
        const float to = from + oscilloSampleInc_;
        const float right = sampleAt(oscilloFullPeriodSampl_, to);
        float low = left < right ? left : right;
        float high = left < right ? right : left;
        for (int i = (int)from + 1; i <= (int)to; i++) {
            const float v = oscilloFullPeriodSampl_[i];
            if (v < low) {
                low = v;
            } else if (v > high) {
                high = v;
            }
        }
        left = right;

        low *= multiplier;
        high *= multiplier;
        low = low < -half ? -half : (low > half ? half : low);
        high = high < -half ? -half : (high > half ? half : high);
        total += abs((int)lrintf(low)) + abs((int)lrintf(high));

        // Low-pass the displayed trace per column (alpha = 0.5). Restart on the
        // first frame, so it never fades from zeros.
        oscilloLow_[x] = oscilloSmoothedValid_ ? (oscilloLow_[x] + low) * 0.5f : low;
        oscilloHigh_[x] = oscilloSmoothedValid_ ? (oscilloHigh_[x] + high) * 0.5f : high;
    }
    oscilloSmoothedValid_ = (total > 0);
    if (total == 0) {
        for (int x = 0; x < width; x++) {
            oscilloLow_[x] = 0.0f;
            oscilloHigh_[x] = 0.0f;
        }
    }

    // flatOscillo must be displayed only once
    if (total == 0) {
        if (!flatOscilloAlreadyDisplayed_) {
            total = 1;
            flatOscilloAlreadyDisplayed_ = true;
        }
    } else {
        flatOscilloAlreadyDisplayed_ = false;
    }

    // Queue the refresh only when there is a trace to show (or the one-shot
    // first flat frame). FirmwareTftDisplay draws it.
    if (total > 0) {
        TFTAction newAction;
        newAction.actionType = TFT_DRAW_OSCILLO;
        newAction.param1 = 0;
        newAction.param3 = 0;
        tftActions_.insert(newAction);
    }
    // We can start filling again the oscillo buffer
    oscilloDataWritePtr_ = 0;
}

void TftDisplay::fillArea(uint8_t x, uint16_t y, uint8_t width, uint16_t height, uint8_t color) {
    TFTAction newAction;
    newAction.actionType = TFT_DRAW_FILL_AREA;
    newAction.param1 = x;
    newAction.param2 = y;
    newAction.param3 = width;
    newAction.param4 = height;
    newAction.param5 = color;
    tftActions_.insert(newAction);
}

void TftDisplay::oscilloNewLowerFrequency(float lf) {
    oscilloSamplePeriod_ = PREENFM_FREQUENCY / lf;
    // The buffer holds two periods; the trace uses one of them.
    if (oscilloSamplePeriod_ > OSCILLO_MAX_PERIOD) {
        oscilloSamplePeriod_ = OSCILLO_MAX_PERIOD;
    } else if (oscilloSamplePeriod_ < 8.0f) {
        oscilloSamplePeriod_ = 8.0f;
    }
    oscilloSampleInc_ = (float)oscilloSamplePeriod_ / oscilloW_;

    // Forget the old trace on a note change (> 5%).
    if (lf > oscilloLowerFrequency_ * 1.05f || lf < oscilloLowerFrequency_ * 0.95f) {
        oscilloSmoothedValid_ = false;
    }
    oscilloLowerFrequency_ = lf;
}

void TftDisplay::oscilloRecord32Samples(float* samples) {
    // Record two periods so the displayed window is always contiguous.
    if (oscilloDataWritePtr_ < oscilloSamplePeriod_ * 2.0f + 4.0f) {
        for (int r = 0; r < 32; r++) {
            oscilloFullPeriodSampl_[oscilloDataWritePtr_++] = (samples[r * 2] + samples[r * 2 + 1]) * 0.5f;
        }
    }
}

void TftDisplay::setOscilloPosition(uint8_t x, uint8_t y) {
    oscilloX_ = x;
    oscilloY_ = y;
}

void TftDisplay::setOscilloEnabled(bool enabled) {
    oscilloEnabled_ = enabled;
}

void TftDisplay::setOscilloTraceColor(TFT_COLOR color) {
    oscilloTraceColor_ = color;
}

void TftDisplay::setOscilloSize(uint8_t w, uint8_t h) {
    if (w < 3) {
        w = 3;
    }
    if (w > OSCILLO_MAX_WIDTH) {
        w = OSCILLO_MAX_WIDTH;
    }
    if (h < 3) {
        h = 3;
    }
    if (h > OSCILLO_MAX_HEIGHT) {
        h = OSCILLO_MAX_HEIGHT;
    }
    if (oscilloX_ + w > 240) {
        w = 240 - oscilloX_;
    }
    if (oscilloY_ + h > 320) {
        h = 320 - oscilloY_;
    }
    if (w == oscilloW_ && h == oscilloH_) {
        return;
    }
    oscilloW_ = w;
    oscilloH_ = h;
    oscilloSampleInc_ = oscilloSamplePeriod_ / oscilloW_;
    oscilloSmoothedValid_ = false;
}

void TftDisplay::setAlgoPosition(uint8_t x, uint8_t y) {
    algoX_ = x;
    algoY_ = y;
}

void TftDisplay::drawAlgoTable(const uint8_t* algoTable) {
    TFTAction newAction;
    newAction.actionType = TFT_DRAW_ALGO;
    newAction.param3 = 0;
    newAction.algoTable = algoTable;
    tftActions_.insert(newAction);
}

void TftDisplay::drawLogo(const TftLogo* logo) {
    if (logo == nullptr) {
        return;
    }
    TFTAction newAction;
    newAction.actionType = TFT_DRAW_LOGO;
    newAction.param3 = 0;
    newAction.param5 = 0;
    newAction.logo = logo;
    tftActions_.insert(newAction);
}

void TftDisplay::drawLogoAt(const TftLogo* logo, uint8_t x, uint16_t y) {
    if (logo == nullptr) {
        return;
    }
    TFTAction newAction;
    newAction.actionType = TFT_DRAW_LOGO;
    newAction.param1 = x;
    newAction.param2 = y;
    newAction.param3 = 0;
    newAction.param5 = 1;
    newAction.logo = logo;
    tftActions_.insert(newAction);
}

void TftDisplay::clearAlgoFG() {
    TFTAction newAction;
    newAction.actionType = TFT_CLEAR_ALGO_FG;
    tftActions_.insert(newAction);
}

void TftDisplay::highlightOperator(int op) {
    TFTAction newAction;
    newAction.actionType = TFT_HIGHLIGHT_ALGO_OPERATOR;
    newAction.param1 = op;
    newAction.param3 = 0;
    tftActions_.insert(newAction);
}

void TftDisplay::eraseHighlightOperator(int op) {
    TFTAction newAction;
    newAction.actionType = TFT_ERASE_HIGHLIGHT_ALGO_OPERATOR;
    newAction.param1 = op;
    newAction.param3 = 0;
    tftActions_.insert(newAction);
}

void TftDisplay::highlightIM(uint8_t imNum, uint8_t opSource, uint8_t opDest) {
    TFTAction newAction;
    newAction.actionType = TFT_HIGHTLIGHT_ALGO_IM;
    newAction.param1 = imNum;
    newAction.param3 = 0;
    newAction.param4 = opSource;
    newAction.param5 = opDest;
    tftActions_.insert(newAction);
}

void TftDisplay::eraseHighlightIM(uint8_t imNum, uint8_t opSource, uint8_t opDest) {
    TFTAction newAction;
    newAction.actionType = TFT_ERASE_HIGHTLIGHT_ALGO_IM;
    newAction.param1 = imNum;
    newAction.param3 = 0;
    newAction.param4 = opSource;
    newAction.param5 = opDest;
    tftActions_.insert(newAction);
}

void TftDisplay::highlightFeedback(uint8_t imNum, uint8_t opSource, uint8_t opDest) {
    TFTAction newAction;
    newAction.actionType = TFT_HIGHLIGHT_ALGO_FEEDBACK;
    newAction.param1 = imNum;
    newAction.param3 = 0;
    newAction.param4 = opSource;
    newAction.param5 = opDest;
    tftActions_.insert(newAction);
}

void TftDisplay::eraseHighlightFeedback(uint8_t imNum, uint8_t opSource, uint8_t opDest) {
    TFTAction newAction;
    newAction.actionType = TFT_ERASE_HIGHLIGHT_ALGO_FEEDBACK;
    newAction.param1 = imNum;
    newAction.param3 = 0;
    newAction.param4 = opSource;
    newAction.param5 = opDest;
    tftActions_.insert(newAction);
}

void TftDisplay::restartRefreshTft() {
    TFTAction newAction;
    newAction.actionType = TFT_RESTART_REFRESH;
    tftActions_.insert(newAction);
}

void TftDisplay::pauseRefresh() {
    TFTAction newAction;
    newAction.actionType = TFT_PAUSE_REFRESH;
    tftActions_.insert(newAction);
}

void TftDisplay::setPaletteColor(uint8_t color, uint32_t rgb) {
    tftPalette[color] = reducedColor(rgb);
    tftPalette565[color] = convertTo565(tftPalette[color]);
}

void TftDisplay::waitCycle(uint16_t waitCycle) {
    TFTAction newAction;
    newAction.actionType = TFT_WAITCYCLE;
    newAction.param2 = waitCycle;
    tftActions_.insert(newAction);
}

// `percent` of the color `from`, the rest is black. The bytes are swapped for the panel.
static void setDarkerColor(TFT_COLOR to, TFT_COLOR from, uint32_t percent) {
    const uint32_t color = __builtin_bswap16(tftPalette565[from]);
    const uint32_t r = (color >> 11) * percent / 100;
    const uint32_t g = ((color >> 5) & 0x3f) * percent / 100;
    const uint32_t b = (color & 0x1f) * percent / 100;
    tftPalette565[to] = __builtin_bswap16((uint16_t)((r << 11) | (g << 5) | b));
    tftPalette[to] = rgb565ToClut(tftPalette565[to]) & 0xffffff;
}

void TftDisplay::setButtonColor(TFT_COLOR color) {
    if (color == buttonColor_) {
        return;
    }
    buttonColor_ = color;
    setDarkerColor(COLOR_BUTTON, color, 10);
    setDarkerColor(COLOR_BUTTON_SELECTED, color, 30);
    setDarkerColor(COLOR_BUTTON_LINE, color, 45);
    setDarkerColor(COLOR_BUTTON_DOT, color, 45);
    setDarkerColor(COLOR_BUTTON_DOT_CURRENT, color, 80);
}

void TftDisplay::drawHeader(TFT_COLOR color) {
    setButtonColor(color);
    fillArea(0, 0, 240, TFT_HEADER_BAR_HEIGHT, COLOR_BUTTON);
    fillArea(0, TFT_HEADER_BAR_HEIGHT, 240, TFT_HEADER_HEIGHT - TFT_HEADER_BAR_HEIGHT, color);
    setCharBackgroundColor(COLOR_BUTTON);
}

void TftDisplay::drawButton(uint8_t button, ButtonType type, const char* label, TFT_COLOR color, uint8_t numberOfStates, uint8_t state,
                            TFT_COLOR textColor) {
    setButtonColor(color);
    const uint8_t x = TFT_BUTTON_X(button);
    const uint16_t y = TFT_BUTTON_Y(button);
    const uint8_t middle = x + TFT_BUTTON_WIDTH / 2;
    const bool selected = type == BUTTON_TYPE_TAB_SELECTED;
    const bool tab = selected || type == BUTTON_TYPE_TAB;
    const TFT_COLOR background = selected ? COLOR_BUTTON_SELECTED : type == BUTTON_TYPE_ACTION ? COLOR_BLACK : COLOR_BUTTON;

    fillArea(x, y, TFT_BUTTON_WIDTH, TFT_BUTTON_HEIGHT, background);
    if (tab) {
        fillArea(x, y, TFT_BUTTON_WIDTH, 2, selected ? color : COLOR_BUTTON_LINE);
        textColor = selected ? COLOR_WHITE : COLOR_GRAY_LIGHT;
        const TFT_COLOR dot = selected ? COLOR_BUTTON_DOT : COLOR_BUTTON_SELECTED;
        const TFT_COLOR currentDot = selected ? color : COLOR_BUTTON_DOT_CURRENT;
        for (int i = 0; numberOfStates > 1 && i < numberOfStates; i++) {
            fillArea(middle - (numberOfStates * 7 - 3) / 2 + i * 7, y + 20, 4, 3, i == state ? currentDot : dot);
        }
    } else if (type == BUTTON_TYPE_ACTION) {
        fillArea(x, y, TFT_BUTTON_WIDTH, 1, COLOR_BUTTON_LINE);
        fillArea(x, y + TFT_BUTTON_HEIGHT - 1, TFT_BUTTON_WIDTH, 1, COLOR_BUTTON_LINE);
        fillArea(x, y, 1, TFT_BUTTON_HEIGHT, COLOR_BUTTON_LINE);
        fillArea(x + TFT_BUTTON_WIDTH - 1, y, 1, TFT_BUTTON_HEIGHT, COLOR_BUTTON_LINE);
    } else if (type == BUTTON_TYPE_DISABLED) {
        textColor = COLOR_GRAY;
    }
    if (type == BUTTON_TYPE_EMPTY || label[0] == 0) {
        return;
    }

    const int length = strlen(label);
    setCharColor(textColor);
    setCharBackgroundColor(background);
    if ((uint8_t)label[0] > 127) {
        // Symbols are only in the large font.
        setCursorInPixel(middle - length * Font_Large.stepX / 2, y + 4);
        print(label);
    } else {
        setCursorInPixel(middle - length * Font_Small.stepX / 2, y + (tab ? 6 : 7));
        // In upper case, but not the 'a' of the name editor.
        const bool quoted = label[0] == '\'';
        for (int i = 0; i < length; i++) {
            const char c = label[i];
            printSmallChar(!quoted && c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c);
        }
    }
    setCharBackgroundColor(COLOR_BLACK);
}

void TftDisplay::drawButtonPair(uint8_t button, uint8_t first, uint8_t last, uint8_t selected, uint8_t state, TFT_COLOR color) {
    setButtonColor(color);
    const uint8_t width = TFT_BUTTON_WIDTH / 2;
    const uint16_t y = TFT_BUTTON_Y(button);
    for (int k = 0; k < 2; k++) {
        const uint8_t x = TFT_BUTTON_X(button) + k * width;
        const int number = first + k;
        const bool isSelected = number == selected && number <= last;
        const TFT_COLOR background = isSelected ? COLOR_BUTTON_SELECTED : COLOR_BUTTON;

        fillArea(x, y, width, TFT_BUTTON_HEIGHT, background);
        if (number > last) {
            continue;
        }
        if (isSelected || k == state) {
            fillArea(x, y, width, 2, isSelected ? color : COLOR_BUTTON_LINE);
        }
        setCharColor(isSelected ? COLOR_WHITE : COLOR_GRAY_LIGHT);
        setCharBackgroundColor(background);
        setCursorInPixel(x + width / 2 - (number >= 9 ? Font_Small.stepX : Font_Small.stepX / 2), y + 7);
        printSmallChar(number + 1);
    }
    setCharBackgroundColor(COLOR_BLACK);
}

void TftDisplay::printValueWithSpace(int value) {
    print(value);

    if (value > 99) {
        print(' ');
    } else if (value > 9) {
        print("  ");
    } else if (value > -1) {
        print("   ");
    } else if (value > -10) {
        print("  ");
    } else if (value > -100) {
        print(' ');
    }
}

void TftDisplay::printStringWithSpace(const char* str) {
    int len = 0;
    while (str[len] != 0) {
        len++;
    }
    print(str);
    for (int i = len; i < 4; i++) {
        print(' ');
    }
}

void TftDisplay::printFloatWithSpace(float value) {
    // Two decimals below 10, one above: the field is always 5 characters.
    const float magnitude = value < 0.0f ? -value : value;
    const bool twoDecimals = magnitude < 10.0f;
    const int scale = twoDecimals ? 100 : 10;

    const int integer = (int)(magnitude + 0.0005f);
    const int fraction = (int)((magnitude - integer) * scale + 0.0005f);

    // Sign comes from the rounded value, so a tiny negative prints "0.00"
    // and not "-0.00".
    const bool minus = (value < 0.0f && (integer != 0 || fraction != 0));
    if (minus) {
        print('-');
    }
    print(integer);
    print('.');
    if (twoDecimals && fraction < 10) {
        print('0');
    }
    print(fraction);
    if (!minus) {
        print(' ');
    }
}
