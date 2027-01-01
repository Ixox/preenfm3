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

#ifndef SCREEN_MENU
#define SCREEN_MENU

#include "Common.h"
#include "Menu.h"
#include "NameEditor.h"

class SynthState;
class TftDisplay;

class ScreenMenu {
public:
    void init(SynthState* synthState, TftDisplay* tft, Storage* storage);
    void refreshMenuByStep(int currentTimbre, int refreshStatus);
    void encoderTurned(int currentTimbre, int encoder, int ticks);
    void buttonPressed(int currentTimbre, int button);
    void buttonLongPressed(int button);
    // Inst -/+ on the preset pages: value as for setCurrentInstrument().
    void changeInstrument(int value);
    void updatePreviousChoice(uint8_t menuState);
    void newMenuState(FullState* fullState);
    void displayMenuState(FullState* fullState);
    void newMenuSelect(FullState* fullState);
    void menuBack(const MenuItem* oldMenuItem, FullState* fullState);
    void setPreviousSynthMode(int synthModeBeforeMenu);
    void setRefreshStatusPointer(int* refreshStatus) {
        refreshStatusP_ = refreshStatus;
    }

private:
    bool changePresetSelect(uint32_t* valueToChange, int ticks, int max);
    bool changePresetSelect(uint8_t* valueToChange, int ticks, int max);
    bool changePresetSelect(uint16_t* valueToChange, int ticks, int max);
    bool changePresetSelect(char* valueToChange, int ticks, int max);
    bool changeCharSelect(char* valueToChange, int ticks);
    const MenuItem* getMenuBack(int currentTimbre);
    void copyAndTransformString(char* dest, const char* source);
    int copyStringAt(char* dest, int offset, const char* source);
    void moveExtensionAtTheEnd(char* fileName);
    void backupTimbre(int timbre);
    bool restoreTimbre(int timbre);
    void suggestPresetName(int timbre);
    void drawRandomName();
    void displayBankSelect(int bankNumber, bool usable, const char* name, int y);
    void displayPatchSelect(int presetNumber, const char* name, int y);
    void displayPatchEngine(uint32_t magic, bool valid, int y);
    void displayStatusPopup(const MenuItem* item);
    void printScalaFrequency(float value);

    void handleConfigButton(int currentTimbre, int button);
    void resetConfigPage();
    void requestConfigRefresh();
    int configDisplayValue(uint8_t index);
    bool configIsEditable(uint8_t index);
    void applyConfigSideEffects(uint8_t index);
    void drawConfigRowTitle(uint8_t row);
    void drawConfigRowValue(uint8_t row);
    void drawConfigValueLine();
    void drawConfigEncoderHints();

    void beginNameEditor(FullState* fullState, const MenuItem* item);

    TftDisplay* tft_;
    SynthState* synthState_;
    Storage* storage_;
    NameEditor nameEditor_;

    // Random > Name: the name on the page, and the last one given to each
    // instrument, which the save page then prefers to the name of the slot.
    uint32_t randomName_ = 0;
    char givenNames_[NUMBER_OF_TIMBRES][13] = {};

    // Message of the next status popup; null falls back to the menu item name.
    const char* statusMessage_ = nullptr;
    // Last drawn status popup, so a page can erase it when the popup closes.
    bool statusPopupValid_ = false;
    int statusPopupX_ = 0;
    int statusPopupY_ = 0;
    int statusPopupW_ = 0;
    int statusPopupH_ = 0;

    uint8_t menuStateRow_;

    // Config page
    uint8_t configScrollOffset_;
    uint8_t configPrevSelect_;
    uint8_t configPrevOffset_;
    uint8_t configPrevValue_;
    bool configPendingClear_;
    uint8_t configPendingRows_;
    bool configPendingValue_;
    int* refreshStatusP_;

    int previousSynthMode_;
};

#endif
