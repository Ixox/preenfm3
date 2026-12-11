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
#define TFT_FOREGROUND_OSCILLO     ((OSCILLO_MAX_WIDTH / 2) * (OSCILLO_MAX_HEIGHT + 2))
#define TFT_FOREGROUND_ALGO        ((80 / 2) * 100)
#define TFT_FOREGROUND_ENTRIES     (TFT_FOREGROUND_BIG_CHARS + TFT_FOREGROUND_SMALL_CHARS + TFT_FOREGROUND_OSCILLO + TFT_FOREGROUND_ALGO)
// Round up to 32 bytes so the next buffer is 32-byte aligned.
#define TFT_FOREGROUND_SIZE (((TFT_FOREGROUND_ENTRIES + 31) / 32) * 32)

// Background is L8 (palette indices); the CLUT expands it to RGB565 on blit.
#define TFT_BACKGROUND_ENTRIES (OSCILLO_MAX_WIDTH * OSCILLO_MAX_HEIGHT + 80 * 100)
// Round up to 32 bytes so the next buffer starts on a 32-byte boundary.
#define TFT_BACKGROUND_SIZE (((TFT_BACKGROUND_ENTRIES + 31) / 32) * 32)

RAM_D1_SECTION uint8_t tftForeground[TFT_FOREGROUND_SIZE];
RAM_D1_SECTION uint8_t tftBackground[TFT_BACKGROUND_SIZE];
RAM_D1_SECTION uint8_t tftBgCharAlpha[20 * 11];
RAM_D1_SECTION uint16_t tftMemory[240 * 320];
RAM_D1_SECTION uint32_t tftBgClut[256];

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
    pushingY0_ = 0;
    pushingY1_ = 0;
    nextDirtyRow_ = 0;
    markAllDirty();

    currentAction_.actionType = 0;
    lastOscilloSaturateTic_ = 0;
    currentActionStep_ = 0;

    oscilloSamplePeriod_ = PREENFM_FREQUENCY / 440;
    oscilloSampleInc_ = oscilloSamplePeriod_ / oscilloW_;
    oscilloPhaseIndex_ = 0.0f;
    oscilloLowerFrequency_ = 440.0f;
    oscilloSmoothedValid_ = false;
    oscilloHistoryIndex_ = 0;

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

    tftPalette[COLOR_GREEN_VERY_DARK] = reducedColor(0x145226);
    tftPalette[COLOR_GREEN_DARK] = reducedColor(0x246036);
    tftPalette[COLOR_GREEN] = reducedColor(0x40ca64);
    tftPalette[COLOR_GREEN_LIGHT] = reducedColor(0x70f994);
    tftPalette[COLOR_MUTED_TEAL] = reducedColor(0x81b2ac);

    tftPalette[COLOR_CYAN_DARK] = reducedColor(0x006060);
    tftPalette[COLOR_CYAN] = reducedColor(0x00c0c0);
    tftPalette[COLOR_CYAN_LIGHT] = reducedColor(0x76dfef);

    tftPalette[COLOR_BLUE_VERY_DARK] = reducedColor(0x051f28);
    tftPalette[COLOR_BLUE_DARK] = reducedColor(0x0a3d4e);
    tftPalette[COLOR_BLUE] = reducedColor(0x147392);
    tftPalette[COLOR_BLUE_LIGHT] = reducedColor(0x259bc2);

    tftPalette[COLOR_STEEL_BLUE] = reducedColor(0x383c55);
    tftPalette[COLOR_STEEL_BLUE_DARK] = reducedColor(0x1b1d29);
    tftPalette[COLOR_STEEL_BLUE_LIGHT] = reducedColor(0x6f75a4);

    tftPalette[COLOR_PURPLE_DARK] = reducedColor(0x400080);
    tftPalette[COLOR_PURPLE] = reducedColor(0x9040ff);
    tftPalette[COLOR_PURPLE_LIGHT] = reducedColor(0xc0a0ff);

    tftPalette[COLOR_MAGENTA_DARK] = reducedColor(0x800060);
    tftPalette[COLOR_MAGENTA] = reducedColor(0xff00c0);
    tftPalette[COLOR_MAGENTA_LIGHT] = reducedColor(0xff80e0);

    tftPalette[COLOR_BROWN_DARK] = reducedColor(0x3a2410);
    tftPalette[COLOR_BROWN] = reducedColor(0x8b5a2b);
    tftPalette[COLOR_BROWN_LIGHT] = reducedColor(0xc89b6a);

    for (int c = 0; c < NUMBER_OF_TFT_COLORS; c++) {
        tftPalette565[c] = convertTo565(tftPalette[c]);
    }

    charColor_ = COLOR_GREEN;
    charBackgroundColor_ = COLOR_BLACK;
    tftRefreshing_ = true;
    fgAlgoDirty_ = true;
    flatOscilloAlreadyDisplayed_ = true;
    tftGetStatusMillis_ = 0;
    olscilloYScale_ = 1.0f;
    tftMustBeReset_ = false;
}

TftDisplay::~TftDisplay() {
    // TODO Auto-generated destructor stub
}

void TftDisplay::init(TftAlgo* tftAlgo) {

    this->tftAlgo_ = tftAlgo;

    // Build the background CLUT: TFT_COLOR palette first, then the algorithm
    // colours.  Everything else stays black.
    for (int c = 0; c < NUMBER_OF_TFT_COLORS; c++) {
        tftBgClut[c] = rgb565ToClut(tftPalette565[c]);
    }
    for (int c = NUMBER_OF_TFT_COLORS; c < ALGO_PALETTE_BASE; c++) {
        tftBgClut[c] = rgb565ToClut(tftPalette565[COLOR_BLACK]);
    }
    for (int c = ALGO_PALETTE_BASE; c < ALGO_PALETTE_END; c++) {
        tftBgClut[c] = rgb565ToClut(TftAlgo::color565((uint8_t)c));
    }
    for (int c = ALGO_PALETTE_END; c < 256; c++) {
        tftBgClut[c] = rgb565ToClut(tftPalette565[COLOR_BLACK]);
    }
    // Load the background CLUT (256 ARGB8888 entries) once.
    if (PFM_IS_DMA2D_READY()) {
        WRITE_REG(hdma2d.Instance->BGCMAR, (uint32_t)tftBgClut);
        MODIFY_REG(hdma2d.Instance->BGPFCCR, (DMA2D_BGPFCCR_CS | DMA2D_BGPFCCR_CCM),
                   (255 << DMA2D_BGPFCCR_CS_Pos) | (DMA2D_CCM_ARGB8888 << DMA2D_BGPFCCR_CCM_Pos));
        SET_BIT(hdma2d.Instance->BGPFCCR, DMA2D_BGPFCCR_START);
        while ((hdma2d.Instance->BGPFCCR & DMA2D_BGPFCCR_START) != 0) {
        }
    }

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

    fgOscillo_ = &tftForeground[tftTmpIndex];

    memset(fgOscillo_, 0, TFT_FOREGROUND_OSCILLO);
    tftTmpIndex += TFT_FOREGROUND_OSCILLO;

    fgAlgo_ = &tftForeground[tftTmpIndex];
    memset(fgAlgo_, 0, TFT_FOREGROUND_ALGO);
    tftTmpIndex += TFT_FOREGROUND_ALGO;

    // Check tftTmpIndex here for tftForeground size

    // ==============================
    // init Background
    int bgIndex = 0;

    // Shared A8 background tile for characters; the color comes from BGCOLR.
    memset(tftBgCharAlpha, 0xFF, sizeof(tftBgCharAlpha));
    bgCharAlpha_ = tftBgCharAlpha;

    // BG OScillo
    bgOscillo_ = &tftBackground[bgIndex];

    drawOscilloBorder();
    bgIndex += OSCILLO_MAX_WIDTH * OSCILLO_MAX_HEIGHT;

    bgAlgo_ = &tftBackground[bgIndex];

    memset(bgAlgo_, 0, 80 * 100);
    bgIndex += 80 * 100;
    // Check bgIndex here for tftBackground size

    currentAction_.actionType = 0;
}

void TftDisplay::reset() {
    clearActions();
    ILI9341_Init();
    tftMustBeReset_ = false;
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

void TftDisplay::ticTimer(bool checkDisplayPower) {

    uint32_t currentMillis = HAL_GetTick();

    if (checkDisplayPower && (currentMillis - tftGetStatusMillis_) > 500) {
        status_[1] = 1;
        if (ILI9341_ReadPowerMode(status_) != HAL_OK) {
            status_[1] = 1;
        }
        // Try to detect when TFT is BLANK
        if (status_[1] != 222 && status_[1] != 156) {
            if (status_[3] == status_[1]) {
                tftMustBeReset_ = true;
            }
        }
        // status_2 allows to make sure we got 2 wrong number in a row
        status_[3] = status_[1];
        tftGetStatusMillis_ = currentMillis;
        return;
    }
    // The TFT_WAITCYCLE countdown used to live here, but this runs in the
    // SysTick ISR while processActions() owns currentAction_ in the main loop.
    // It now runs in processActions().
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
    case TFT_DRAW_OSCILLO:
        // Drop a stale oscillo action (e.g. after leaving the editor) so it
        // cannot overwrite the screen that is currently being drawn.
        if (!oscilloEnabled_) {
            currentAction_.actionType = 0;
            break;
        }
        // 3 steps
        // 0 : DMA2D clear foreground trace buffer
        // 1 : CPU draw trace into foreground
        // 2 : DMA2D blend foreground+background => tftMemory
        switch (currentAction_.param3) {
        case 0:
            // Clear the foreground trace buffer (A4, CPU memset).
            memset(fgOscillo_, 0, TFT_FOREGROUND_OSCILLO);
            currentAction_.param3 = 1;
            break;
        case 1:
            // Draw the current trace into the freshly cleared foreground.
            oscilloDrawTrace();
            currentAction_.param3 = 2;
            break;
        case 2:
            // Display Oscilloscope
            if (PFM_IS_DMA2D_READY()) {
                uint32_t currentTic = HAL_GetTick();

                // Keep red color for 5 refreshes after saturation detected
                // param param1 == 1 means last oscillo refresh saturated
                if (unlikely(currentAction_.param1 == 1)) {
                    lastOscilloSaturateTic_ = currentTic;
                }
                if (unlikely(currentAction_.param1 == 1 || (currentTic < (lastOscilloSaturateTic_ + 10)))) {
                    WRITE_REG(hdma2d.Instance->FGCOLR, tftPalette[COLOR_RED]);
                } else {
                    WRITE_REG(hdma2d.Instance->FGCOLR, tftPalette[oscilloTraceColor_]);
                }
                MODIFY_REG(hdma2d.Instance->CR, DMA2D_CR_MODE, DMA2D_M2M_BLEND);

                offset = oscilloY_ * 240 + oscilloX_;
                MODIFY_REG(hdma2d.Instance->OOR, DMA2D_OOR_LO, 240 - oscilloW_);
                MODIFY_REG(hdma2d.Instance->BGOR, DMA2D_OOR_LO, OSCILLO_MAX_WIDTH - oscilloW_);
                MODIFY_REG(hdma2d.Instance->FGOR, DMA2D_FGOR_LO, OSCILLO_MAX_WIDTH - oscilloW_);
                MODIFY_REG(hdma2d.Instance->NLR, (DMA2D_NLR_NL | DMA2D_NLR_PL), (oscilloH_ | (oscilloW_ << DMA2D_POSITION_NLR_PL)));
                WRITE_REG(hdma2d.Instance->FGMAR, (uint32_t)(fgOscillo_));
                MODIFY_REG(hdma2d.Instance->FGPFCCR, DMA2D_FGPFCCR_CM, DMA2D_INPUT_A4);
                MODIFY_REG(hdma2d.Instance->BGPFCCR, DMA2D_BGPFCCR_CM, DMA2D_INPUT_L8);
                WRITE_REG(hdma2d.Instance->BGMAR, (uint32_t)(bgOscillo_));
                WRITE_REG(hdma2d.Instance->OMAR, (uint32_t)(tftMemory + offset));
                PFM_START_DMA2D();
                currentAction_.actionType = 0;
                setDirtyArea(oscilloY_, oscilloH_);
            }
            break;
        }
        break;
    case TFT_DRAW_ALGO:
        switch (currentAction_.param3) {
        case 0:
            // Clear ALGO ON BackGround (L8, CPU memset).
            memset(bgAlgo_, 0, 80 * 100);
            currentAction_.param3 = 1;
            break;
        case 1:
            this->tftAlgo_->setBufferAdress(bgAlgo_);
            this->tftAlgo_->drawAlgoFromTable(currentAction_.algoTable);

            if (fgAlgoDirty_) {
                currentAction_.param3 = 2;
            } else {
                currentAction_.param3 = 3;
            }
            break;
        case 2:
            // And clean FG
            // Clear ALGO ON Foreground (A4, CPU memset).
            memset(fgAlgo_, 0, TFT_FOREGROUND_ALGO);
            fgAlgoDirty_ = false;
            currentAction_.param3 = 3;
            break;
        case 3:
            // Copy ALGO from BG to TFT
            if (PFM_IS_DMA2D_READY()) {
                WRITE_REG(hdma2d.Instance->FGCOLR, tftPalette[COLOR_YELLOW]);
                MODIFY_REG(hdma2d.Instance->CR, DMA2D_CR_MODE, DMA2D_M2M_BLEND);

                MODIFY_REG(hdma2d.Instance->BGOR, DMA2D_OOR_LO, 0);
                MODIFY_REG(hdma2d.Instance->FGOR, DMA2D_FGOR_LO, 0);
                MODIFY_REG(hdma2d.Instance->OOR, DMA2D_OOR_LO, 240 - 80);
                MODIFY_REG(hdma2d.Instance->NLR, (DMA2D_NLR_NL | DMA2D_NLR_PL), (100 | (80 << DMA2D_POSITION_NLR_PL)));
                WRITE_REG(hdma2d.Instance->FGMAR, (uint32_t)fgAlgo_);
                MODIFY_REG(hdma2d.Instance->FGPFCCR, DMA2D_FGPFCCR_CM, DMA2D_INPUT_A4);
                MODIFY_REG(hdma2d.Instance->BGPFCCR, DMA2D_BGPFCCR_CM, DMA2D_INPUT_L8);
                WRITE_REG(hdma2d.Instance->BGMAR, (uint32_t)(bgAlgo_));
                WRITE_REG(hdma2d.Instance->OMAR, (uint32_t)(tftMemory + algoY_ * 240 + algoX_));
                PFM_START_DMA2D();

                setDirtyArea(algoY_, 100);
                currentAction_.actionType = 0;
            }
            break;
        }

        break;
    case TFT_ERASE_HIGHLIGHT_ALGO_OPERATOR:
        this->tftAlgo_->setFGBufferAdress(fgAlgo_);
        this->tftAlgo_->highlightOperator(false, currentAction_.param1);

        // Switch to draw_algo step 2
        // To copy ALGO to TFT
        fgAlgoDirty_ = true;
        currentAction_.actionType = TFT_DRAW_ALGO;
        currentAction_.param3 = 3;
        break;
    case TFT_HIGHLIGHT_ALGO_OPERATOR:
        this->tftAlgo_->setFGBufferAdress(fgAlgo_);
        this->tftAlgo_->highlightOperator(true, currentAction_.param1);

        // Switch to draw_algo step 2
        // To copy ALGO to TFT
        fgAlgoDirty_ = true;
        currentAction_.actionType = TFT_DRAW_ALGO;
        currentAction_.param3 = 3;
        break;
    case TFT_CLEAR_ALGO_FG:
        // Clear ALGO ON Foreground (A4, CPU memset).
        memset(fgAlgo_, 0, TFT_FOREGROUND_ALGO);
        fgAlgoDirty_ = false;
        currentAction_.actionType = TFT_DRAW_ALGO;
        currentAction_.param3 = 3;
        break;
    case TFT_HIGHTLIGHT_ALGO_IM:
        this->tftAlgo_->setFGBufferAdress(fgAlgo_);
        this->tftAlgo_->highlightIM(true, currentAction_.param1, currentAction_.param4, currentAction_.param5);

        // Switch to draw_algo step 2
        // To copy ALGO to TFT
        fgAlgoDirty_ = true;
        currentAction_.actionType = TFT_DRAW_ALGO;
        currentAction_.param3 = 3;
        break;
    case TFT_ERASE_HIGHTLIGHT_ALGO_IM:
        this->tftAlgo_->setFGBufferAdress(fgAlgo_);
        this->tftAlgo_->highlightIM(false, currentAction_.param1, currentAction_.param4, currentAction_.param5);

        // Switch to draw_algo step 2
        // To copy ALGO to TFT
        fgAlgoDirty_ = true;
        currentAction_.actionType = TFT_DRAW_ALGO;
        currentAction_.param3 = 3;
        break;
    case TFT_HIGHLIGHT_ALGO_FEEDBACK:
        this->tftAlgo_->setFGBufferAdress(fgAlgo_);
        this->tftAlgo_->highlightFeedback(true, currentAction_.param4, currentAction_.param5);

        // Switch to draw_algo step 2
        // To copy ALGO to TFT
        fgAlgoDirty_ = true;
        currentAction_.actionType = TFT_DRAW_ALGO;
        currentAction_.param3 = 3;
        break;
    case TFT_ERASE_HIGHLIGHT_ALGO_FEEDBACK:
        this->tftAlgo_->setFGBufferAdress(fgAlgo_);
        this->tftAlgo_->highlightFeedback(false, currentAction_.param4, currentAction_.param5);

        // Switch to draw_algo step 2
        // To copy ALGO to TFT
        fgAlgoDirty_ = true;
        currentAction_.actionType = TFT_DRAW_ALGO;
        currentAction_.param3 = 3;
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
    pushToTftInProgress_ = false;
}

void TftDisplay::pushToTftError() {
    // Restore the in-flight range so it is retried on the next push.
    ILI9341_Unselect();
    markRows(pushingY0_, pushingY1_);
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
    // Clear info line
    newAction.param1 = 0;
    newAction.param2 = 50;
    newAction.param3 = 240;
    newAction.param4 = 20;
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

void TftDisplay::oscilloRrefresh() {
    const int half = oscilloH_ / 2;
    const int width = oscilloW_;

    // Measure the raw peak before scaling, so autoscale still works when the
    // sample is below one pixel.
    float probePtr = oscilloSamplePeriod_ - oscilloPhaseIndexToUse_;
    float peak = 0.0f;
    for (int x = 0; x < width; x++) {
        float v = fabsf(oscilloFullPeriodSampl_[(int)probePtr]);
        if (unlikely(v > peak)) {
            peak = v;
        }
        probePtr += oscilloSampleInc_;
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

    float oscilloSampleReadPtr = oscilloSamplePeriod_ - oscilloPhaseIndexToUse_;
    float multiplier = olscilloYScale_ * (float)half;
    uint32_t total = 0;
    for (int x = 0; x < width; x++) {
        int oValue = (int)lrintf(oscilloFullPeriodSampl_[(int)oscilloSampleReadPtr] * multiplier);
        if (unlikely(oValue > half)) {
            oValue = half;
        } else if (unlikely(oValue < -half)) {
            oValue = -half;
        }
        oscilloYValue_[x] = (int8_t)oValue;
        total += abs(oValue);

        oscilloSampleReadPtr += oscilloSampleInc_;
    }

    bool resetTrace = (!oscilloSmoothedValid_ || total == 0);

    // Low-pass the displayed trace per column (alpha = 0.5). Reset on the
    // first frame or when the trace goes flat, so it never fades from zeros.
    if (resetTrace) {
        for (int x = 0; x < width; x++) {
            oscilloSmoothedY_[x] = oscilloYValue_[x];
        }
        oscilloSmoothedValid_ = (total > 0);
    } else {
        for (int x = 0; x < width; x++) {
            oscilloSmoothedY_[x] = (int8_t)(oscilloSmoothedY_[x] + (oscilloYValue_[x] - oscilloSmoothedY_[x]) / 2);
        }
    }

    // Keep the last frames for the phosphor trail.
    if (resetTrace) {
        for (int h = 0; h < OSCILLO_TRAIL_FRAMES; h++) {
            memcpy(oscilloHistory_[h], oscilloSmoothedY_, width);
        }
        oscilloHistoryIndex_ = 0;
    } else {
        memcpy(oscilloHistory_[oscilloHistoryIndex_], oscilloSmoothedY_, width);
        oscilloHistoryIndex_ = (oscilloHistoryIndex_ + 1) % OSCILLO_TRAIL_FRAMES;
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
    // first flat frame). The actual clear/draw/blend runs as a multi-step
    // TFT_DRAW_OSCILLO action so the DMA2D ordering is controlled.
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

// Draws the current smoothed trace into the foreground (alpha) buffer. Called
// from the TFT_DRAW_OSCILLO action, after the DMA2D has cleared fgOscillo_.
void TftDisplay::oscilloDrawTrace() {
    const int half = oscilloH_ / 2;
    const int width = oscilloW_;
    int indexMiddle = half * OSCILLO_MAX_WIDTH;

    // Draw the older frames first (oldest to newest) as dim points.
#ifdef OSCILLO_TRAIL_FRAMES_NO
    static const uint8_t trailAlpha[5] = {0xff, 0x50, 0x40, 0x30, 0x20};
    static_assert(OSCILLO_TRAIL_FRAMES <= 5, "trailAlpha table too small");
    for (int age = OSCILLO_TRAIL_FRAMES - 1; age >= 1; age--) {
        uint8_t slot = (latestSlot + OSCILLO_TRAIL_FRAMES - age) % OSCILLO_TRAIL_FRAMES;
        uint8_t alpha = (uint8_t)(trailAlpha[age] >> 4);
        for (int x = 0; x < width; x++) {
            setA4Pixel(fgOscillo_, indexMiddle + x + oscilloHistory_[slot][x] * OSCILLO_MAX_WIDTH, alpha);
        }
    }
#endif

    for (int x = 0; x < width - 1; x++) {
        if (oscilloSmoothedY_[x] < (oscilloSmoothedY_[x + 1] - 1)) {
            for (int oy = oscilloSmoothedY_[x]; oy < oscilloSmoothedY_[x + 1]; oy++) {
                setA4Pixel(fgOscillo_, indexMiddle + x + oy * OSCILLO_MAX_WIDTH, 0x0f);
            }
        } else if (oscilloSmoothedY_[x] > (oscilloSmoothedY_[x + 1] + 1)) {
            for (int oy = oscilloSmoothedY_[x]; oy > oscilloSmoothedY_[x + 1]; oy--) {
                setA4Pixel(fgOscillo_, indexMiddle + x + oy * OSCILLO_MAX_WIDTH, 0x0f);
            }
        } else {
            setA4Pixel(fgOscillo_, indexMiddle + x + oscilloSmoothedY_[x] * OSCILLO_MAX_WIDTH, 0x0f);
        }
    }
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
    if (oscilloSamplePeriod_ > OSCILLO_BUFFER_SIZE / 2) {
        oscilloSamplePeriod_ = OSCILLO_BUFFER_SIZE / 2;
    }
    oscilloSampleInc_ = (float)oscilloSamplePeriod_ / oscilloW_;

    // Re-anchor the display low-pass on a note change (> 5%).
    if (oscilloLowerFrequency_ > 0.0f && (lf > oscilloLowerFrequency_ * 1.05f || lf < oscilloLowerFrequency_ * 0.95f)) {
        oscilloSmoothedValid_ = false;
    }
    oscilloLowerFrequency_ = lf;

    // oscilloPhaseIndexToUse = oscilloSamplePeriod - (oscilloPhaseIndex % ((int)oscilloSamplePeriod + 1));
    int divInt = oscilloPhaseIndex_ / oscilloSamplePeriod_;

    oscilloPhaseIndexToUse_ = oscilloPhaseIndex_ - divInt * oscilloSamplePeriod_;
}

void TftDisplay::oscilloRecord32Samples(float* samples) {
    oscilloPhaseIndex_ += 32.0f;
    // Record two periods so the displayed window is always contiguous.
    if (oscilloDataWritePtr_ < oscilloSamplePeriod_ * 2.0f) {
        for (int r = 0; r < 32; r++) {
            oscilloFullPeriodSampl_[oscilloDataWritePtr_++] = samples[r * 2];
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
    oscilloHistoryIndex_ = 0;
    drawOscilloBorder();
}

void TftDisplay::drawOscilloBorder() {
    memset(bgOscillo_, COLOR_BLACK, OSCILLO_MAX_WIDTH * OSCILLO_MAX_HEIGHT);
    const uint8_t oscilloColor = COLOR_GRAY_DARK;
    for (int x = 0; x < oscilloW_; x++) {
        bgOscillo_[x] = oscilloColor;
        bgOscillo_[x + (oscilloH_ - 1) * OSCILLO_MAX_WIDTH] = oscilloColor;
    }
    for (int y = 0; y < oscilloH_; y++) {
        bgOscillo_[y * OSCILLO_MAX_WIDTH] = oscilloColor;
        bgOscillo_[y * OSCILLO_MAX_WIDTH + oscilloW_ - 1] = oscilloColor;
    }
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

void TftDisplay::waitCycle(uint16_t waitCycle) {
    TFTAction newAction;
    newAction.actionType = TFT_WAITCYCLE;
    newAction.param2 = waitCycle;
    tftActions_.insert(newAction);
}

#define BUTTON_WIDTH 72

void TftDisplay::drawButton(const char* label, uint16_t y, uint8_t dyLine2, uint8_t buttonNumber, uint8_t numberOfStates,
                            uint8_t activeState, TFT_COLOR background, TFT_COLOR textColor, TFT_COLOR textColorInactive,
                            TFT_COLOR indicatorActive, TFT_COLOR indicatorInactive) {

    uint8_t x = (buttonNumber % 3) * 80 + 40; // 40 / 120 / 200
    y += buttonNumber > 2 ? dyLine2 : 0;
    int left = x - BUTTON_WIDTH / 2;
    fillArea(left, y, BUTTON_WIDTH, 21, background);

    if (activeState > 0) {

        switch (numberOfStates) {
        case 1:
            fillArea(left, y + 20, BUTTON_WIDTH, 1, indicatorActive);
            break;
        case 2:
            fillArea(left, y + 19, BUTTON_WIDTH / 2, 2, activeState == 1 ? indicatorActive : indicatorInactive);
            fillArea(x, y + 19, BUTTON_WIDTH / 2, 2, activeState == 2 ? indicatorActive : indicatorInactive);
            break;
        case 3:
            fillArea(left, y + 19, BUTTON_WIDTH / 3, 2, activeState == 1 ? indicatorActive : indicatorInactive);
            fillArea(left + BUTTON_WIDTH / 3, y + 19, BUTTON_WIDTH / 3, 2, activeState == 2 ? indicatorActive : indicatorInactive);
            fillArea(left + BUTTON_WIDTH / 3 * 2, y + 19, BUTTON_WIDTH / 3, 2, activeState == 3 ? indicatorActive : indicatorInactive);
            break;
        case 4:
            fillArea(left, y + 19, BUTTON_WIDTH / 4, 2, activeState == 1 ? indicatorActive : indicatorInactive);
            fillArea(left + BUTTON_WIDTH / 4, y + 19, 18, 2, activeState == 2 ? indicatorActive : indicatorInactive);
            fillArea(x, y + 19, BUTTON_WIDTH / 4, 2, activeState == 3 ? indicatorActive : indicatorInactive);
            fillArea(left + BUTTON_WIDTH / 4 * 3, y + 19, BUTTON_WIDTH / 4, 2, activeState == 4 ? indicatorActive : indicatorInactive);
            break;
        case 5:
            fillArea(left, y + 19, BUTTON_WIDTH / 5, 2, activeState == 1 ? indicatorActive : indicatorInactive);
            fillArea(left + BUTTON_WIDTH / 5, y + 19, 18, 2, activeState == 2 ? indicatorActive : indicatorInactive);
            fillArea(left + BUTTON_WIDTH / 5 * 2, y + 19, BUTTON_WIDTH / 5, 2, activeState == 3 ? indicatorActive : indicatorInactive);
            fillArea(left + BUTTON_WIDTH / 5 * 3, y + 19, BUTTON_WIDTH / 5, 2, activeState == 4 ? indicatorActive : indicatorInactive);
            fillArea(left + BUTTON_WIDTH / 5 * 4, y + 19, BUTTON_WIDTH / 5, 2, activeState == 5 ? indicatorActive : indicatorInactive);
            break;
        default: {
            // Generic indicator for pages with more than 5 states (9W9 TOM/HAT).
            const uint8_t segment = BUTTON_WIDTH / numberOfStates;
            for (uint8_t k = 0; k < numberOfStates; k++) {
                const uint8_t w = (k == numberOfStates - 1) ? (BUTTON_WIDTH - segment * (numberOfStates - 1)) : segment;
                fillArea(left + k * segment, y + 19, w, 2, activeState == k + 1 ? indicatorActive : indicatorInactive);
            }
            break;
        }
        }
    } else {
        if (numberOfStates > 0) {
            fillArea(left, y + 20, BUTTON_WIDTH, 1, indicatorInactive);
        }
    }

    int len = -1;
    while (label[++len] != 0)
        ;

    x = x - len * Font_Large.stepX / 2;
    y = y + 2;

    if (numberOfStates > 0) {
        setCharColor(activeState > 0 ? textColor : textColorInactive);
    } else {
        // No state.. simple button
        setCharColor(textColor);
    }
    setCharBackgroundColor(background);
    setCursorInPixel(x, y);
    print(label);
    setCharBackgroundColor(COLOR_BLACK);
}

void TftDisplay::drawSimpleButton(const char* label, uint16_t y, uint8_t dyLine2, uint8_t buttonNumber, TFT_COLOR color,
                                  TFT_COLOR background) {

    uint8_t x = (buttonNumber % 3) * 80 + 40; // 40 / 120 / 200
    y += buttonNumber > 2 ? dyLine2 : 0;
    fillArea(x - BUTTON_WIDTH / 2, y, BUTTON_WIDTH, 21, background);

    int len = -1;
    while (label[++len] != 0)
        ;

    x = x - len * Font_Large.stepX / 2;
    y = y + 1;

    setCharColor(color);
    setCharBackgroundColor(background);
    setCursorInPixel(x, y);
    print(label);
    setCharBackgroundColor(COLOR_BLACK);
}

void TftDisplay::drawButtonBiState(uint16_t y, uint8_t dyLine2, uint8_t buttonNumber, uint8_t currentSelection, uint8_t nulmberOfSelection,
                                   uint8_t buttonState, int8_t baseNumber, TFT_COLOR background, TFT_COLOR textColor,
                                   TFT_COLOR textColorInactive, TFT_COLOR indicatorActive, TFT_COLOR indicatorInactive, bool filled) {
    y += buttonNumber > 2 ? dyLine2 : 0;

    uint8_t x1 = (buttonNumber % 3) * 80 + 4;

    fillArea(x1, y, BUTTON_WIDTH, 21, background);
    TFT_COLOR inner = background;
    if (!filled) {
        fillArea(x1 + 1, y + 1, BUTTON_WIDTH - 2, 21 - 2, COLOR_BLACK);
        inner = COLOR_BLACK;
        // Outlined buttons always use white labels.
        textColor = COLOR_WHITE;
    }
    setCharBackgroundColor(inner);

    const uint8_t barY = filled ? 19 : 18;

    for (int b = 0; b < 2; b++) {
        uint8_t drawnSubButton = baseNumber + b;

        if (drawnSubButton > nulmberOfSelection) {
            continue;
        }

        int x2 = x1 + b * BUTTON_WIDTH / 2;
        const bool selected = (currentSelection == drawnSubButton);

        setCharColor(selected ? textColor : textColorInactive);
        int cursorX = x2 + 12;
        if (unlikely(drawnSubButton >= 9)) {
            cursorX -= 5;
        }
        setCursorInPixel(cursorX, y + 2);
        print(drawnSubButton + 1);

        // Draw the state bar after the character so the glyph cannot clip it.
        if (selected) {
            fillArea(x2, y + barY, BUTTON_WIDTH / 2, 2, indicatorActive);
        } else if (b == buttonState) {
            fillArea(x2, y + barY + 1, BUTTON_WIDTH / 2, 1, indicatorInactive);
        }
    }
}

void TftDisplay::drawSimpleBorderButton(const char* label, uint16_t y, uint8_t dyLine2, uint8_t buttonNumber, TFT_COLOR color,
                                        TFT_COLOR background) {

    uint8_t x = (buttonNumber % 3) * 80 + 40; // 40 / 120 / 200
    y += buttonNumber > 2 ? dyLine2 : 0;
    fillArea(x - BUTTON_WIDTH / 2, y, BUTTON_WIDTH, 21, background);
    fillArea(x - BUTTON_WIDTH / 2 + 1, y + 1, BUTTON_WIDTH - 2, 21 - 2, COLOR_BLACK);
    setCharBackgroundColor(COLOR_BLACK);

    if (label != nullptr) {
        int len = -1;
        while (label[++len] != 0) 
            ;

        x = x - len * Font_Large.stepX / 2;
        y = y + 3;

        setCharColor(color);
        setCursorInPixel(x, y);
        print(label);
    }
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

void TftDisplay::drawLevelMetter(uint16_t x, uint16_t y, uint16_t width, uint16_t height, const MeterColors& colors, float volume,
                                 bool isComp, float gr, float thresholdDb, bool vertical) {
    const uint8_t x0 = (uint8_t)x;

    // One fill for the whole rectangle: the 1 px border stays visible, the
    // interior is fully repainted by the bar and the black remainder below.
    fillArea(x0, y, (uint8_t)width, height, COLOR_GRAY_DARK);

    const int innerX = x0 + 1;
    const int innerY = y + 1;
    const int innerWidth = width - 2;
    const int innerHeight = height - 2;

    if (vertical) {
        const float pixelPerDb = (float)innerHeight / METER_DB_RANGE;

        int barH = (int)(innerHeight + (volume + gr) * pixelPerDb);
        if (barH < 0) {
            barH = 0;
        } else if (barH > innerHeight) {
            barH = innerHeight;
        }

        const int lowEnd = innerHeight * 70 / 100;
        const int midEnd = innerHeight * 90 / 100;

        if (barH > 0) {
            int lowH = barH < lowEnd ? barH : lowEnd;
            fillArea((uint8_t)innerX, (uint16_t)(innerY + innerHeight - lowH), (uint8_t)innerWidth, lowH, colors.low);
        }
        if (barH > lowEnd) {
            int midH = (barH < midEnd ? barH : midEnd) - lowEnd;
            fillArea((uint8_t)innerX, (uint16_t)(innerY + innerHeight - lowEnd - midH), (uint8_t)innerWidth, midH, colors.mid);
        }
        if (barH > midEnd) {
            int highH = barH - midEnd;
            fillArea((uint8_t)innerX, (uint16_t)(innerY + innerHeight - barH), (uint8_t)innerWidth, highH, colors.high);
        }
        if (barH < innerHeight) {
            fillArea((uint8_t)innerX, (uint16_t)innerY, (uint8_t)innerWidth, innerHeight - barH, COLOR_BLACK);
        }

        // Gain reduction shown at the start (bottom) of the bar.
        if (gr < -.5f) {
            int grH = (int)(-gr * pixelPerDb);
            if (grH > innerHeight) {
                grH = innerHeight;
            }
            if (grH > 0) {
                fillArea((uint8_t)innerX, (uint16_t)(innerY + innerHeight - grH), (uint8_t)innerWidth, grH, COLOR_ORANGE);
            }
        }

        // Compressor threshold: one thin dark line (the zone colour changes
        // already show the green/yellow/red boundaries).
        if (isComp) {
            int threshH = (int)(innerHeight + thresholdDb * pixelPerDb);
            if (threshH < 0) {
                threshH = 0;
            } else if (threshH > innerHeight - 1) {
                threshH = innerHeight - 1;
            }
            fillArea((uint8_t)innerX, (uint16_t)(innerY + innerHeight - threshH - 1), (uint8_t)innerWidth, 1, COLOR_GRAY_DARK);
        }
        return;
    }

    const float pixelPerDb = (float)innerWidth / METER_DB_RANGE;

    int maxX = (int)(innerWidth + (volume + gr) * pixelPerDb);
    if (maxX < 0) {
        maxX = 0;
    } else if (maxX > innerWidth) {
        maxX = innerWidth;
    }

    const int greenEnd = innerWidth * 70 / 100;
    const int yellowEnd = innerWidth * 90 / 100;

    if (maxX > 0) {
        int greenWidth = maxX < greenEnd ? maxX : greenEnd;
        fillArea((uint8_t)innerX, innerY, (uint8_t)greenWidth, innerHeight, colors.low);
    }
    if (maxX > greenEnd) {
        int yellowWidth = (maxX < yellowEnd ? maxX : yellowEnd) - greenEnd;
        fillArea((uint8_t)(innerX + greenEnd), innerY, (uint8_t)yellowWidth, innerHeight, colors.mid);
    }
    if (maxX > yellowEnd) {
        fillArea((uint8_t)(innerX + yellowEnd), innerY, (uint8_t)(maxX - yellowEnd), innerHeight, colors.high);
    }
    if (maxX < innerWidth) {
        fillArea((uint8_t)(innerX + maxX), innerY, (uint8_t)(innerWidth - maxX), innerHeight, COLOR_BLACK);
    }

    // Gain reduction shown at the start of the bar.
    if (gr < -.5f) {
        int grWidth = (int)(-gr * pixelPerDb);
        if (grWidth > innerWidth) {
            grWidth = innerWidth;
        }
        if (grWidth > 0) {
            fillArea((uint8_t)innerX, innerY, (uint8_t)grWidth, innerHeight, COLOR_ORANGE);
        }
    }

    // Compressor threshold: one thin dark line (the zone colour changes
    // already show the green/yellow/red boundaries).
    if (isComp) {
        int threshX = (int)(innerWidth + thresholdDb * pixelPerDb);
        if (threshX < 0) {
            threshX = 0;
        } else if (threshX > innerWidth - 1) {
            threshX = innerWidth - 1;
        }
        fillArea((uint8_t)(innerX + threshX), innerY, 1, innerHeight, COLOR_GRAY_DARK);
    }
}
