/*
 * Copyright 2019 Xavier Hosxe
 *
 * Author: Xavier Hosxe (xavier . hosxe (at) gmail . com)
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

#include "Encoders.h"
#include "FirmwareFile.h"
#include "FirmwareUpdate.h"
#include "TftDisplay.h"
#include "fatfs.h"
#include "ili9341.h"
#include "leds.h"
#include "stm32h7xx_hal.h"
#include "usb_glue.h"
#include "version.h"

Encoders encoders;
TftDisplay tft;
TftAlgo dummyAlgo;
FirmwareFile firmwares;

#define BLOCK_SIZE_UINT32 4096
#define BLOCK_SIZE_UINT8  (BLOCK_SIZE_UINT32 * 4)
__attribute__((section(".ram_d2"))) uint32_t d2Buffer[BLOCK_SIZE_UINT32];

#ifdef __cplusplus
extern "C" {
#endif

#include "bootloader.h"
#include "flash_if.h"
#include "preenfm3lib.h"

typedef void (*pFunction)(void);

enum { STATE_INIT, STATE_MAIN_LOOP, STATE_FLASH, STATE_REBOOT };

bool readyForTFT = false;
uint32_t pfm3Millis = 1;
uint32_t cptMainLoop = 1;
uint32_t encoderMillis = 1;
uint32_t state = STATE_INIT;
uint32_t fileSelect = 0;
int32_t button = -1;
uint32_t sdError = 0;
// From the firmware settings file
bool backButton = false;

extern uint32_t readByteCount;
extern uint32_t writeByteCount;

// Centred status popup: black panel with a 1px white border, plus a green
// progress bar with a white outline for the format/flash messages.
static const int POPUP_X = 20;
static const int POPUP_Y = 110;
static const int POPUP_W = 200;
static const int POPUP_H = 100;

static const int TITLE_Y = 130;
static const int ERROR_Y = 168;

static const int BAR_X = 40;
static const int BAR_Y = 170;
static const int BAR_W = 160;
static const int BAR_H = 10;

static int barFilledPx = 0;
// RGB LED progress color, 0 = none
static uint32_t barLedColor = 0;

// Colors: levels from 0 to 32 (0x20)
#define LED_IDLE_COLOR  0x040202
#define LED_READ_COLOR  0x002000
#define LED_WRITE_COLOR 0x200000
// LEDs of the SD card access
#define LED_IDLE  1
#define LED_READ  2
#define LED_WRITE 3

// Idle: the LEDs flash one after another, 250 ms every 500 ms (the simple LED blinks the same way)
#define IDLE_CHASE_PERIOD_MS 500
#define IDLE_CHASE_FLASH_MS  250
static const uint8_t IDLE_CHASE_ORDER[NUMBER_OF_LEDS] = {1, 2, 3, 6, 5, 4};
static volatile bool idleChase = false;
static volatile uint16_t idleChaseMs = 0;
static volatile uint8_t idleChaseStep = 0;

static void ledsShowIdle() {
    leds.reset();
    leds.setColor(LED_IDLE, LED_IDLE_COLOR);
    idleChaseMs = 0;
    idleChaseStep = 0;
    idleChase = true;
}

// Called every 1 ms
static void ledsIdleChaseTic() {
    if (!idleChase) {
        return;
    }
    if (idleChaseMs == 0) {
        leds.flash(IDLE_CHASE_ORDER[idleChaseStep], IDLE_CHASE_FLASH_MS, LED_IDLE_COLOR);
        idleChaseStep = (idleChaseStep + 1) % NUMBER_OF_LEDS;
    }
    if (++idleChaseMs >= IDLE_CHASE_PERIOD_MS) {
        idleChaseMs = 0;
    }
}

// 0% all off, 100% all on, the next LED in proportion
static void ledsShowProgress(int percent, uint32_t color) {
    // The simple LED keeps its idle blink
    if (!leds.isRgb()) {
        return;
    }
    if (idleChase) {
        // Stop the chase, and the flash in progress
        idleChase = false;
        for (int led = 1; led <= NUMBER_OF_LEDS; led++) {
            leds.flash((uint8_t)led, 0, 0);
        }
    }
    for (int led = 1; led <= NUMBER_OF_LEDS; led++) {
        int level = percent * NUMBER_OF_LEDS - (led - 1) * 100;
        if (level > 100) {
            level = 100;
        }
        if (level > 0) {
            // Each channel in proportion of the level
            uint32_t scaled = 0;
            for (int shift = 0; shift <= 16; shift += 8) {
                scaled |= (((color >> shift) & 0xff) * (uint32_t)level / 100) << shift;
            }
            leds.setColor((uint8_t)led, scaled);
            leds.on((uint8_t)led);
        } else {
            leds.off((uint8_t)led);
        }
    }
}

#define LED_FORMAT_COLOR 0x002000
#define LED_FLASH_COLOR  0x202000

// Written by the firmware (PROPERTIES_NAME)
#define SETTINGS_FILE "0:/pfm3/Settings.txt"

static int textLen(const char* s) {
    int n = 0;
    while (s[n] != 0) {
        n++;
    }
    return n;
}

static int intDigits(int v) {
    int n = 1;
    while (v >= 10) {
        v /= 10;
        n++;
    }
    return n;
}

// Clears only a text row inside the popup and prints `s` centred horizontally.
static void popupText(const char* s, int y, TFT_COLOR color) {
    const int len = textLen(s);
    const int x = (TFT_WIDTH - len * Font_Large.stepX) / 2;
    tft.fillArea(POPUP_X + 1, y, POPUP_W - 2, Font_Large.stepY, COLOR_BLACK);
    tft.setCharBackgroundColor(COLOR_BLACK);
    tft.setCharColor(color);
    tft.setCursorInPixel(x, y);
    tft.print(s);
}

static void popupFrame() {
    tft.fillArea(POPUP_X, POPUP_Y, POPUP_W, POPUP_H, COLOR_BLUE_DARK);
    tft.fillArea(POPUP_X + 1, POPUP_Y + 1, POPUP_W - 2, POPUP_H - 2, COLOR_BLACK);
}

// "DFU MODE" with a 3, 2, 1 countdown, one second per step, before the reset
// that hands over to the ROM bootloader.
static void popupDfuCountdown() {
    char digit[2] = {0, 0};
    popupFrame();
    popupText("DFU MODE", TITLE_Y, COLOR_WHITE);
    for (int i = 3; i > 0; i--) {
        digit[0] = (char)('0' + i);
        popupText(digit, TITLE_Y + Font_Large.stepY + 8, COLOR_YELLOW);
        HAL_Delay(1000);
    }
}

// White-outlined black trough, and resets the fill position.
// ledColor: RGB LED progress color, 0 = no LED progress.
static void popupBarFrame(uint32_t ledColor) {
    tft.fillArea(BAR_X - 2, BAR_Y - 2, BAR_W + 4, BAR_H + 4, COLOR_WHITE);
    tft.fillArea(BAR_X, BAR_Y, BAR_W, BAR_H, COLOR_BLACK);
    barFilledPx = 0;
    barLedColor = ledColor;
    if (ledColor != 0) {
        ledsShowProgress(0, ledColor);
    }
}

// Fills only the delta so the bar grows without redrawing (no flicker).
static void popupBarSet(int percent) {
    if (percent < 0) {
        percent = 0;
    } else if (percent > 100) {
        percent = 100;
    }
    if (barLedColor != 0) {
        ledsShowProgress(percent, barLedColor);
    }
    const int target = percent * BAR_W / 100;
    if (target > barFilledPx) {
        tft.fillArea(BAR_X + barFilledPx, BAR_Y, target - barFilledPx, BAR_H, COLOR_GREEN);
        barFilledPx = target;
    }
}

static uint32_t bytesToKb(uint32_t bytes) {
    return bytes / 1024u;
}

// Small-font cell metrics.
#define SMALL_CW Font_Small.stepX
#define SMALL_CH Font_Small.stepY

// Field widths, sized for the largest value: "999999 KB" and "999 KB/s".
#define KB_FIELD_W   9
#define RATE_FIELD_W 8

// Two-column stats layout: end cell (exclusive) of each column and row cells.
static const uint8_t STAT_READ_END = 13;
static const uint8_t STAT_WRITE_END = 25;
static const uint8_t STAT_ROW_HEADER = 9;
static const uint8_t STAT_ROW_KB = 10;
static const uint8_t STAT_ROW_RATE = 11;

// Pads the leading part of a field with spaces so a shorter value overwrites a
// longer previous one. Avoids fillArea (which flickers on the shared TFT).
static void padField(uint8_t endCell, uint8_t fieldW, int len, uint8_t y) {
    tft.setCharBackgroundColor(COLOR_BLACK);
    tft.setCursorSmallChar((uint8_t)(endCell - fieldW), y);
    for (int i = 0; i < fieldW - len; i++) {
        tft.printSmallChar(' ');
    }
}

// Right-aligned "text" ending just before endCell.
static void printFieldText(const char* s, uint8_t endCell, uint8_t y, TFT_COLOR color) {
    const int len = textLen(s);
    padField(endCell, KB_FIELD_W, len, y);
    tft.setCursorSmallChar((uint8_t)(endCell - len), y);
    tft.setCharColor(color);
    tft.printSmallChars(s);
}

// Right-aligned "N KB" ending just before endCell.
static void printKbValue(uint32_t kb, uint8_t endCell, uint8_t y, TFT_COLOR color) {
    const int len = intDigits((int)kb) + 3; // " KB"
    padField(endCell, KB_FIELD_W, len, y);
    tft.setCursorSmallChar((uint8_t)(endCell - len), y);
    tft.setCharColor(color);
    tft.printSmallChar((int)kb);
    tft.printSmallChars(" KB");
}

// Right-aligned "N KB/s" ending just before endCell.
static void printKbRate(uint32_t kb, uint8_t endCell, uint8_t y, TFT_COLOR color) {
    const int len = intDigits((int)kb) + 5; // " KB/s"
    padField(endCell, RATE_FIELD_W, len, y);
    tft.setCursorSmallChar((uint8_t)(endCell - len), y);
    tft.setCharColor(color);
    tft.printSmallChar((int)kb);
    tft.printSmallChars(" KB/s");
}

static void popupError(const char* label, int code) {
    const int len = textLen(label) + intDigits(code);
    const int x = (TFT_WIDTH - len * Font_Large.stepX) / 2;
    tft.fillArea(POPUP_X + 1, BAR_Y - 2, POPUP_W - 2, BAR_H + 4, COLOR_BLACK);
    tft.setCharBackgroundColor(COLOR_BLACK);
    tft.setCharColor(COLOR_RED);
    tft.setCursorInPixel(x, ERROR_Y);
    tft.print(label);
    tft.print(code);
}

class BootloaderEncoderListener : public EncodersListener {
    void buttonPressed(int button);
    void encoderTurned(int encoder, int ticks) {};
    void encoderTurnedWhileButtonPressed(int encoder, int ticks, int button) {};
    void buttonLongPressed(int button) {};
    void twoButtonsPressed(int button1, int button2) {};
};
void BootloaderEncoderListener::buttonPressed(int b) {
    button = b;
}
BootloaderEncoderListener bootloaderEncoderListener;

void flashFirmware(const FirmwarePFM3File* pfm2File);
void formatFlash(int firmwareSize);
static bool isFirmwareFileForThisBoard(const char* fullName);
void jumpToBootloader();
void reboot();
void SDCardAccess();
void autoFlashFromSD();

void resetButtonPressed() {
    button = -1;
}

void waitForButtonRelease() {
    while (button) {
        resetButtonPressed();
        encoders.checkSimpleStatus(backButton);
    }
}

uint32_t getButtonPressed() {
    resetButtonPressed();
    encoders.checkSimpleStatus(backButton);
    return button;
}

static bool startsWith(const char* s, const char* prefix) {
    while (*prefix != 0) {
        if (*s++ != *prefix++) {
            return false;
        }
    }
    return true;
}

// LED 2 blinks green while reading, LED 3 red while writing
static void ledsShowActivity(bool read, bool write) {
    if (read) {
        leds.setColor(LED_READ, LED_READ_COLOR);
        leds.blink(LED_READ, 200);
    } else {
        leds.off(LED_READ);
    }
    if (write) {
        leds.setColor(LED_WRITE, LED_WRITE_COLOR);
        leds.blink(LED_WRITE, 200);
    } else {
        leds.off(LED_WRITE);
    }
}

// Back button and RGB LEDs, from the firmware settings file. "No" if it cannot be read.
static void readSettings() {
    bool rgb = false;
    backButton = false;

    FIL file;
    UINT byteRead = 0;
    if (sdError == 0 && f_open(&file, SETTINGS_FILE, FA_READ) == FR_OK) {
        char* text = (char*)d2Buffer;
        if (f_read(&file, text, BLOCK_SIZE_UINT8 - 1, &byteRead) != FR_OK) {
            byteRead = 0;
        }
        f_close(&file);
        text[byteRead] = 0;

        char* line = text;
        while (*line != 0) {
            if (startsWith(line, "backbutton=")) {
                backButton = line[11] == '1';
            } else if (startsWith(line, "rgbleds=")) {
                rgb = line[8] == '1';
            }
            while (*line != 0 && *line != '\n') {
                line++;
            }
            if (*line == '\n') {
                line++;
            }
        }
    }

    leds.setRgb(rgb);
}

void bootloaderInit() {
    sdError = preenfm3LibInitSD();

    tft.init(&dummyAlgo); // Dummy value is OK, we won't use algo
    ILI9341_Init();

    tft.clear();

    tft.fillArea(0, 0, 240, 23, COLOR_BLUE_DARK);
    tft.setCharBackgroundColor(COLOR_BLUE_DARK);
    tft.setCharColor(COLOR_YELLOW);
    tft.setCursorInPixel(10, 3);
    tft.print("pfm3 BootLoader ");
    tft.print(PFM3_BOOTLOADER_VERSION);
    tft.setCharBackgroundColor(COLOR_BLACK);

    readSettings();

    // Let's start main loop
    ledsShowIdle();
    readyForTFT = true;

    HAL_Delay(400);

    preenfm3ForceTftBacklight();
}

// Name band of the file list. The large font is 16 px tall with a 10 px step,
// so it has to be positioned in pixels: cell-based setCursor() rows are 16 px
// apart and no longer line up with this band. The band sits below the small
// "Firmware to flash" label (small-font row 8, y = 96..108).
static const int FILE_NAME_Y = 120;
static const int FILE_NAME_H = 22;

// Prints `s` in the large font, horizontally centred, with the cursor row
// cleared first.
static void printCenteredLarge(const char* s, int y, int clearH) {
    tft.fillArea(0, y - 2, TFT_WIDTH, clearH, COLOR_BLACK);
    tft.setCharBackgroundColor(COLOR_BLACK);
    const int x = (TFT_WIDTH - textLen(s) * Font_Large.stepX) / 2;
    tft.setCursorInPixel(x < 0 ? 0 : x, y);
    tft.print(s);
}

void displayFile(int fileNumber) {

    if (sdError != 0) {
        tft.fillArea(0, FILE_NAME_Y - 2, 240, FILE_NAME_H, COLOR_RED);
        tft.setCharBackgroundColor(COLOR_RED);
        tft.setCharColor(COLOR_BLACK);
        const int x = (TFT_WIDTH - textLen("SD CARD ERROR") * Font_Large.stepX) / 2;
        tft.setCursorInPixel(x, FILE_NAME_Y);
        tft.print("SD CARD ERROR");
        tft.setCharBackgroundColor(COLOR_BLACK);
    } else if (firmwares.getNumberOfFiles() == 0) {
        tft.setCharColor(COLOR_RED);
        printCenteredLarge("No firmware in '/'", FILE_NAME_Y, FILE_NAME_H);
    } else {
        tft.setCharColor(COLOR_CYAN_LIGHT);
        printCenteredLarge(firmwares.getFile(fileNumber)->name, FILE_NAME_Y, FILE_NAME_H);
    }
}

void bootloaderLoop() {
    switch (state) {
    case STATE_INIT:
        // Back from a progress
        ledsShowIdle();
        tft.fillArea(0, 24, 240, 320 - 24, COLOR_BLACK);

        tft.setCharColor(COLOR_YELLOW);
        tft.setCursorSmallChar(7, 6);
        tft.printSmallChars("- / + : ");
        tft.setCharColor(COLOR_WHITE);
        tft.printSmallChars("SELECT");
        HAL_Delay(25);

        tft.setCharColor(COLOR_GRAY_LIGHT);
        tft.setCursorSmallChar(7, 8);
        tft.printSmallChars("Firmware to flash");
        HAL_Delay(25);

        tft.setCharColor(COLOR_YELLOW);
        tft.setCursorSmallChar(4, 14);
        tft.printSmallChars("Button 1 : ");
        tft.setCharColor(COLOR_WHITE);
        tft.printSmallChars("FLASH");
        HAL_Delay(25);

        tft.setCursorSmallChar(4, 16);
        tft.setCharColor(COLOR_YELLOW);
        tft.printSmallChars("Button 2 : ");
        tft.setCharColor(COLOR_WHITE);
        tft.printSmallChars("DFU Mode");
        HAL_Delay(25);

        tft.setCursorSmallChar(4, 18);
        tft.setCharColor(COLOR_YELLOW);
        tft.printSmallChars("Button 3 : ");
        tft.setCharColor(COLOR_WHITE);
        tft.printSmallChars("SD card access");
        HAL_Delay(25);

        tft.setCursorSmallChar(4, 20);
        tft.setCharColor(COLOR_YELLOW);
        tft.printSmallChars("Button 6 : ");
        tft.setCharColor(COLOR_WHITE);
        tft.printSmallChars("REBOOT");
        HAL_Delay(25);

        displayFile(fileSelect);
        HAL_Delay(25);
        state = STATE_MAIN_LOOP;
        break;
    case STATE_MAIN_LOOP:
        if ((pfm3Millis - encoderMillis) > 2) {
            encoders.checkSimpleStatus(backButton);
            // Button is set in encoder by BootloaderEncoderListener::buttonPressed

            switch (button) {
            case 8:
                if (sdError == 0 && firmwares.getNumberOfFiles() >= 2) {
                    if (fileSelect < (firmwares.getNumberOfFiles() - 1)) {
                        fileSelect++;
                    } else {
                        fileSelect = 0;
                    }
                    displayFile(fileSelect);
                }
                break;
            case 7:
                if (sdError == 0 && firmwares.getNumberOfFiles() >= 2) {
                    if (fileSelect > 0) {
                        fileSelect--;
                    } else {
                        fileSelect = firmwares.getNumberOfFiles() - 1;
                    }
                    displayFile(fileSelect);
                }
                break;
            case 0:
                if (sdError == 0 && firmwares.getNumberOfFiles() >= 1) {
                    // Button 1
                    // Flash
                    if (!isFirmwareFileForThisBoard(firmwares.getFullName(firmwares.getFile(fileSelect)->name))) {
                        popupFrame();
                        popupText("Wrong board", TITLE_Y, COLOR_RED);
                        HAL_Delay(1500);
                        state = STATE_INIT;
                        break;
                    }
                    formatFlash(firmwares.getFile(fileSelect)->size);
                    flashFirmware(firmwares.getFile(fileSelect));
                }
                break;
            case 1:
                // Button 2
                // Countdown, then reset so the ROM bootloader starts from a
                // clean state. The RGB LEDs keep their color through the reset.
                leds.reset();
                popupDfuCountdown();
                pfm3RequestDfu();
                NVIC_SystemReset();
                break;
            case 2:
                // Button 3
                SDCardAccess();
                break;
            case 5:
                // Button 4
                reboot();
                break;
            }
            resetButtonPressed();
            encoderMillis = pfm3Millis;
        }
        break;
    case STATE_FLASH:
        break;
    case STATE_REBOOT:
        break;
    }
}

void bootloaderTftTic() {
    cptMainLoop++;

    if (!readyForTFT) {
        return;
    }

    ledsIdleChaseTic();
    leds.tic();

    pfm3Millis++;
    tft.ticTimer(false);
    tft.processActions(TFT_MAX_ACTIONS_PER_LOOP);
}

void dependencyInjection() {
    encoders.insertListener(&bootloaderEncoderListener);
}

void bootJumpToApplication(uint32_t applicationAddress) {
    uint32_t jumpAddress = *(__IO uint32_t*)(applicationAddress + 4);
    pFunction jumpToApplication = (pFunction)jumpAddress;

    /* Initialize user application's Stack Pointer */
    __set_MSP(*(__IO uint32_t*)applicationAddress);
    jumpToApplication();
}

// V3 needs the V3 marker. The other boards accept everything else, so that
// older firmwares, which have no marker, still work.
static bool isMarkerForThisBoard(uint32_t marker) {
    return (marker == PFM3_BOARD_MARKER_V3) == (pfm3BoardType == PFM3_LQFP176_V3);
}

bool isFlashedFirmwareForThisBoard() {
    return isMarkerForThisBoard(*(__IO uint32_t*)(APPLICATION_ADDRESS + PFM3_BOARD_MARKER_OFFSET));
}

// A file that cannot be read is refused too.
static bool isFirmwareFileForThisBoard(const char* fullName) {
    FIL file;
    UINT byteRead = 0;
    const UINT size = PFM3_BOARD_MARKER_OFFSET + 4;
    if (f_open(&file, fullName, FA_READ) != FR_OK) {
        return false;
    }
    FRESULT res = f_read(&file, (void*)d2Buffer, size, &byteRead);
    f_close(&file);
    return res == FR_OK && byteRead == size && isMarkerForThisBoard(d2Buffer[PFM3_BOARD_MARKER_OFFSET / 4]);
}

// Tells why the bootloader menu opened by itself.
void showNoValidFirmware() {
    popupFrame();
    popupText("No valid firmware", TITLE_Y, COLOR_RED);
    HAL_Delay(1500);
}

void flashFirmware(const FirmwarePFM3File* pfm2File) {
    FIL firmwareFile;
    FRESULT fatFSResult = f_open(&firmwareFile, firmwares.getFullName(pfm2File->name), FA_READ);
    tft.setCharBackgroundColor(COLOR_BLACK);
    tft.setCharColor(COLOR_YELLOW);
    uint32_t size = pfm2File->size;
    uint32_t offset = 0;
    UINT byteRead;
    uint32_t flashAdress = 0x8020000;
    uint32_t sizeToFlash;
    uint32_t retFlash;

    if (fatFSResult == FR_OK) {
        popupFrame();
        popupText("Flashing", TITLE_Y, COLOR_WHITE);
        popupBarFrame(LED_FLASH_COLOR);
        HAL_Delay(20);

        while (offset < size) {
            float percent = offset * 100 / size;
            popupBarSet((int)percent);
            HAL_Delay(10);

            f_read(&firmwareFile, (void*)d2Buffer, BLOCK_SIZE_UINT8, &byteRead);
            sizeToFlash = ((byteRead + 3) / 4);
            retFlash = FLASH_If_Write(flashAdress, d2Buffer, sizeToFlash);
            if (retFlash != FLASHIF_OK) {
                popupError("#Error# ", (int)retFlash);
                HAL_Delay(50);
            }
            offset += byteRead;
            flashAdress += BLOCK_SIZE_UINT8;
        }

        popupBarSet(100);
        popupText("SUCCESS", TITLE_Y, COLOR_GREEN);
        HAL_Delay(1500);

        reboot();
    } else {
        popupFrame();
        popupError("#Error# ", (int)fatFSResult);
        HAL_Delay(1500);
    }
}

void formatFlash(int firmwareSize) {
    FLASH_EraseInitTypeDef pEraseInit;
    uint32_t SectorError;

    popupFrame();
    popupText("Formatting", TITLE_Y, COLOR_WHITE);
    popupBarFrame(LED_FORMAT_COLOR);
    HAL_Delay(20);

    // Erase every 128 KB sector touched by the firmware. The user area starts
    // at APPLICATION_ADDRESS (bank 1, sector 1) and may continue into bank 2.
    const uint32_t sectorSize = 131072;
    // FLASH_If_Write programs 32 bytes at a time, so the last written word may
    // extend past the file end; round up to be sure that word is erased.
    uint32_t endAddress = APPLICATION_ADDRESS + ((uint32_t)firmwareSize + 31) / 32 * 32;
    int number = (int)((endAddress - APPLICATION_ADDRESS + sectorSize - 1) / sectorSize);
    for (int k = 0; k < number; k++) {
        uint32_t sectorAddress = APPLICATION_ADDRESS + (uint32_t)k * sectorSize;
        bool bank2 = sectorAddress >= ADDR_FLASH_SECTOR_0_BANK2;
        uint32_t bankBase = bank2 ? ADDR_FLASH_SECTOR_0_BANK2 : ADDR_FLASH_SECTOR_0_BANK1;

        popupBarSet((k + 1) * 100 / number);
        HAL_Delay(30);

        HAL_FLASH_Unlock();
        FLASH_If_Init();

        pEraseInit.TypeErase = FLASH_TYPEERASE_SECTORS;
        pEraseInit.Sector = (sectorAddress - bankBase) / sectorSize;
        pEraseInit.NbSectors = 1;
        pEraseInit.VoltageRange = FLASH_VOLTAGE_RANGE_3;
        pEraseInit.Banks = bank2 ? FLASH_BANK_2 : FLASH_BANK_1;

        if (HAL_FLASHEx_Erase(&pEraseInit, &SectorError) != HAL_OK) {
            popupError("#Error# ", (int)SectorError);
            while (1)
                ;
        }

        HAL_FLASH_Lock();
    }

    HAL_Delay(5);
}

/*
 * Read FIRMWARE.CRC next to FIRMWARE.BIN and parse its hex value.
 * Returns 1 on success. The buffer is on the bootloader stack (RAM_D1),
 * which is reachable by the SPI DMA.
 */
static int readFirmwareCrc(uint32_t* crcOut) {
    char crcBuf[16];
    FIL crcFile;
    UINT byteRead = 0;
    if (f_open(&crcFile, PFM3_FIRMWARE_CRC_FILE, FA_READ) != FR_OK) {
        return 0;
    }
    FRESULT fr = f_read(&crcFile, crcBuf, sizeof(crcBuf), &byteRead);
    f_close(&crcFile);
    if (fr != FR_OK) {
        return 0;
    }
    return pfm3ParseCrcText(crcBuf, (uint32_t)byteRead, crcOut);
}

/*
 * Automatic flash triggered by an application request. Verifies FIRMWARE.BIN
 * against FIRMWARE.CRC before erasing anything, then flashes and reboots.
 * Any problem returns to the normal bootloader menu.
 */
void autoFlashFromSD() {
    FILINFO fno;
    if (sdError != 0 || f_stat(PFM3_FIRMWARE_UPDATE_FILE, &fno) != FR_OK) {
        popupFrame();
        popupText("No firmware", TITLE_Y, COLOR_RED);
        HAL_Delay(1500);
        return;
    }
    uint32_t size = (uint32_t)fno.fsize;
    if (size < 8 || size > (USER_FLASH_END_ADDRESS - APPLICATION_ADDRESS + 1)) {
        popupFrame();
        popupText("Bad size", TITLE_Y, COLOR_RED);
        HAL_Delay(1500);
        return;
    }

    FIL binFile;
    UINT byteRead = 0;
    if (f_open(&binFile, PFM3_FIRMWARE_UPDATE_FILE, FA_READ) != FR_OK) {
        popupFrame();
        popupText("Open error", TITLE_Y, COLOR_RED);
        HAL_Delay(1500);
        return;
    }

    popupFrame();
    popupText("Checking", TITLE_Y, COLOR_WHITE);
    popupBarFrame(0);

    uint32_t crc = 0xFFFFFFFFu;
    uint32_t offset = 0;
    while (offset < size) {
        if (f_read(&binFile, (void*)d2Buffer, BLOCK_SIZE_UINT8, &byteRead) != FR_OK || byteRead == 0) {
            f_close(&binFile);
            popupText("Read error", TITLE_Y, COLOR_RED);
            HAL_Delay(1500);
            return;
        }
        if (byteRead > size - offset) {
            byteRead = size - offset;
        }
        crc = pfm3Crc32Update(crc, (const uint8_t*)d2Buffer, byteRead);
        offset += byteRead;
        popupBarSet((int)(offset * 100 / size));
    }
    f_close(&binFile);
    crc ^= 0xFFFFFFFFu;

    uint32_t expected = 0;
    if (!readFirmwareCrc(&expected) || expected != crc) {
        popupText("CRC ERROR", TITLE_Y, COLOR_RED);
        HAL_Delay(1500);
        return;
    }

    if (!isFirmwareFileForThisBoard(PFM3_FIRMWARE_UPDATE_FILE)) {
        popupText("Wrong board", TITLE_Y, COLOR_RED);
        HAL_Delay(1500);
        return;
    }

    FirmwarePFM3File file;
    for (int k = 0; k < 13; k++) {
        file.name[k] = 0;
    }
    const char* base = "FIRMWARE.BIN";
    for (int k = 0; base[k] != 0 && k < 13; k++) {
        file.name[k] = base[k];
    }
    file.name[12] = 0;
    file.fileType = FILE_OK;
    file.size = size;

    formatFlash((int)size);
    flashFirmware(&file);
}

// https://community.st.com/s/article/STM32H7-bootloader-jump-from-application
// Must run before any peripheral is initialised: the ROM bootloader only
// enumerates USB from a reset-like state (see pfm3RequestDfu()).
void jumpToBootloader(void) {
    uint32_t i = 0;
    void (*SysMemBootJump)(void);

    /* Set the address of the entry point to bootloader */
    volatile uint32_t BootAddr = 0x1FF09800;

    /* Disable all interrupts */
    __disable_irq();

    /* Disable Systick timer */
    SysTick->CTRL = 0;

    /* Set the clock to the default state */
    HAL_RCC_DeInit();

    /* Clear Interrupt Enable Register & Interrupt Pending Register */
    for (i = 0; i < 5; i++) {
        NVIC->ICER[i] = 0xFFFFFFFF;
        NVIC->ICPR[i] = 0xFFFFFFFF;
    }

    HAL_PWREx_EnableUSBVoltageDetector();

    /* The ROM bootloader keeps its millisecond counter in RAM and spins on it
       in its delay loops, so its SysTick must be able to run: interrupts have
       to be enabled before the jump. */
    __enable_irq();

    /* Set up the jump to booloader address + 4 */
    SysMemBootJump = (void (*)(void))(*((uint32_t*)((BootAddr + 4))));

    /* Set the main stack pointer to the bootloader stack */
    __set_MSP(*(uint32_t*)BootAddr);

    /* Call the function to jump to bootloader location */
    SysMemBootJump();

    /* Jump is done successfully */
    while (1)
        ;
}

void reboot() {
    popupFrame();
    popupText("Rebooting...", TITLE_Y, COLOR_WHITE);
    // The RGB LEDs keep their color through the reset
    leds.reset();
    HAL_Delay(1500);
    __set_MSP(*(__IO uint32_t*)0x08000000);
    NVIC_SystemReset();
    while (1)
        ;
}

void SDCardAccess() {
    tft.fillArea(0, 24, 240, 320 - 24, COLOR_BLACK);

    // Pixel positions: with the 10x16 large font the cell-based setCursor()
    // rows (16 px apart) no longer match this layout.
    tft.setCharColor(COLOR_WHITE);
    tft.setCharBackgroundColor(COLOR_BLACK);
    tft.setCursorInPixel((TFT_WIDTH - textLen("SD CARD ACCESS") * Font_Large.stepX) / 2, 58);
    tft.print("SD CARD ACCESS");

    tft.setCharColor(COLOR_WHITE);
    tft.setCursorInPixel(20, 168);
    tft.printSmallChars("Unmount the drive on your");
    tft.setCursorInPixel(24, 180);
    tft.printSmallChars("computer before exiting.");

    tft.setCharColor(COLOR_YELLOW);
    const char* exitText = backButton ? "Press BACK to exit" : "Press MENU to exit";
    tft.setCursorInPixel((TFT_WIDTH - textLen(exitText) * Font_Large.stepX) / 2, 224);
    tft.print(exitText);

    readByteCount = 0;
    writeByteCount = 0;
    uint32_t lastReadKb = 0xFFFFFFFFu;
    uint32_t lastWriteKb = 0xFFFFFFFFu;
    uint32_t lastReadRate = 0xFFFFFFFFu;
    uint32_t lastWriteRate = 0xFFFFFFFFu;
    uint32_t lastRefreshMillis = pfm3Millis;
    uint32_t lastReadRateBytes = 0;
    uint32_t lastWriteRateBytes = 0;
    uint32_t lastRateTick = HAL_GetTick();

    printFieldText("read", STAT_READ_END, STAT_ROW_HEADER, COLOR_WHITE);
    printFieldText("write", STAT_WRITE_END, STAT_ROW_HEADER, COLOR_WHITE);
    printKbValue(0, STAT_READ_END, STAT_ROW_KB, COLOR_GREEN);
    printKbValue(0, STAT_WRITE_END, STAT_ROW_KB, COLOR_RED);
    printKbRate(0, STAT_READ_END, STAT_ROW_RATE, COLOR_GREEN);
    printKbRate(0, STAT_WRITE_END, STAT_ROW_RATE, COLOR_RED);

    usbInit();

    tft.setCharColor(COLOR_GRAY);

    // Exit when MENU or BACK is pressed
    uint32_t exitButton = (uint32_t)-1;
    while (exitButton != 6 && exitButton != BACK_BUTTON_INDEX) {
        exitButton = getButtonPressed();

        usbTask();

        if ((pfm3Millis - lastRefreshMillis) >= 200) {
            lastRefreshMillis = pfm3Millis;

            // Windowed read/write rates.
            const uint32_t nowTick = HAL_GetTick();
            const uint32_t dt = nowTick - lastRateTick;
            uint32_t readRate = 0;
            uint32_t writeRate = 0;
            if (dt > 0) {
                readRate = (uint32_t)(((uint64_t)(readByteCount - lastReadRateBytes) * 1000u) / ((uint64_t)dt * 1024u));
                writeRate = (uint32_t)(((uint64_t)(writeByteCount - lastWriteRateBytes) * 1000u) / ((uint64_t)dt * 1024u));
            }
            ledsShowActivity(readByteCount != lastReadRateBytes, writeByteCount != lastWriteRateBytes);
            lastReadRateBytes = readByteCount;
            lastWriteRateBytes = writeByteCount;
            lastRateTick = nowTick;

            const uint32_t readKb = bytesToKb(readByteCount);
            if (readKb != lastReadKb) {
                printKbValue(readKb, STAT_READ_END, STAT_ROW_KB, COLOR_GREEN);
                lastReadKb = readKb;
            }
            if (readRate != lastReadRate) {
                printKbRate(readRate, STAT_READ_END, STAT_ROW_RATE, COLOR_GREEN);
                lastReadRate = readRate;
            }

            const uint32_t writeKb = bytesToKb(writeByteCount);
            if (writeKb != lastWriteKb) {
                printKbValue(writeKb, STAT_WRITE_END, STAT_ROW_KB, COLOR_RED);
                lastWriteKb = writeKb;
            }
            if (writeRate != lastWriteRate) {
                printKbRate(writeRate, STAT_WRITE_END, STAT_ROW_RATE, COLOR_RED);
                lastWriteRate = writeRate;
            }
        }
    }

    usbDeinit();
    ledsShowActivity(false, false);

    fileSelect = 0;
    firmwares.reset();

    // Reset SD Card to make sure we see the new files in the menu
    preenfm3LibDeInitSD();
    preenfm3LibInitSD();
    // The settings file may have been changed from the computer
    readSettings();

    state = STATE_INIT;
}

/**
 * @brief Tx Transfer completed callback.
 * @param  hspi: pointer to a SPI_HandleTypeDef structure that contains
 *               the configuration information for SPI module.
 * @retval None
 */
void HAL_SPI_TxCpltCallback(SPI_HandleTypeDef* hspi) {
    // Unselect TFT as soon as the transfer is finished to avoid noise on data line
    if (hspi == &hspi1) {
        tft.pushToTftFinished();
    }
}

#ifdef __cplusplus
}
#endif
