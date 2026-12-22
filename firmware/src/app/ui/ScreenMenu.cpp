/*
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

#include "ScreenMenu.h"
#include "PersistenceMagic.h"
#include "PreenFMFileType.h"
#include "SynthState.h"
#include "TftDisplay.h"
#include "Timbre.h"
#include "leds.h"
#include "preenfm3.h"
#include "version.h"

extern int getLength(const char* str);

struct TimbreBackup {
    SynthEngineType engine;
    uint32_t magic;
    uint32_t size;
    uint8_t blob[ALIGNED_PATCH_SIZE - 5];
};

static TimbreBackup backupTimbre_ __attribute__((section(".ram_d3"), aligned(4)));

const char* enveloppeRandomizer[] = {" -- ", "perc", "pad ", "rand"};
const char* otherRandomizer[] = {" -- ", "soft", "medi", "high"};

#define CONFIG_VALUE_AREA_Y 64
#define CONFIG_VALUE_AREA_H 52
#define CONFIG_TITLE_Y      66
#define CONFIG_VALUE_Y      80
#define CONFIG_LIST_Y       120
#define CONFIG_ROW_H        20
#define CONFIG_VISIBLE_ROWS 7
#define CONFIG_AREA_H       196

// Temporary status pages (Done / Canceled / Wait / Error) are drawn only by
// newMenuSelect(), as a centred popup: no breadcrumb, and they must not clear
// the previous page's preset/engine lines.
static bool isStatusMenuState(MenuState ms) {
    return ms == MENU_DONE || ms == MENU_CANCEL || ms == MENU_ERROR || ms == MENU_IN_PROGRESS;
}

// Status popup: wider messages wrap onto a second line at the last space. The
// DMA2D glyph blend writes 12 columns per character (10 visible + 2
// transparent), so a line of n chars spans n * stepX + 2 pixels.
#define STATUS_POPUP_MAX_W     200
#define STATUS_POPUP_MIN_W     120
#define STATUS_POPUP_TEXT_PAD  6
#define STATUS_POPUP_GLYPH_PAD 2

// Message shown by the status popup for the action that just completed.
static const char* statusDoneMessage(MenuState state) {
    switch (state) {
    case MENU_PRESET_SAVE_ENTER_NAME:
        return "Preset saved";
    case MENU_MIXER_SAVE_ENTER_NAME:
        return "Mixer saved";
    case MENU_SEQUENCER_SAVE_ENTER_NAME:
        return "Sequence saved";
    case MENU_PRESET_LOAD_SELECT:
        return "Preset loaded";
    case MENU_PRESET_LOAD_SELECT_DX7_BANK:
        return "DX7 patch loaded";
    case MENU_MIXER_LOAD_SELECT:
        return "Mixer loaded";
    case MENU_SEQUENCER_LOAD_SELECT:
        return "Sequence loaded";
    case MENU_PRESET_NEW:
        return "New preset";
    case MENU_CONFIG_SETTINGS:
        return "Settings saved";
    case MENU_DEFAULT_MIXER_SAVE:
        return "Default mixer saved";
    case MENU_DEFAULT_MIXER_LOAD:
        return "Default mixer loaded";
    case MENU_DEFAULT_MIXER_DELETE:
        return "Default mixer cleared";
    case MENU_DEFAULT_SEQUENCER_SAVE:
        return "Default seq saved";
    case MENU_DEFAULT_SEQUENCER_LOAD:
        return "Default seq loaded";
    case MENU_DEFAULT_SEQUENCER_DELETE:
        return "Default seq cleared";
    case MENU_SD_CREATE_MIXER_FILE:
        return "Mixer created";
    case MENU_SD_CREATE_PRESET_FILE:
        return "Bank created";
    case MENU_SD_CREATE_SEQUENCE_FILE:
        return "Sequence created";
    case MENU_SD_RENAME_MIXER_ENTER_NAME:
        return "Mixer renamed";
    case MENU_SD_RENAME_PRESET_ENTER_NAME:
        return "Bank renamed";
    case MENU_SD_RENAME_SEQUENCE_ENTER_NAME:
        return "Sequence renamed";
    default:
        return nullptr;
    }
}

static const char* statusErrorMessage(MenuState state) {
    switch (state) {
    case MENU_PRESET_LOAD_SELECT:
        return "No engine available";
    case MENU_SD_CREATE_MIXER_FILE:
    case MENU_SD_CREATE_PRESET_FILE:
    case MENU_SD_CREATE_SEQUENCE_FILE:
        return "File exists";
    case MENU_SD_RENAME_MIXER_ENTER_NAME:
    case MENU_SD_RENAME_PRESET_ENTER_NAME:
    case MENU_SD_RENAME_SEQUENCE_ENTER_NAME:
        return "Rename failed";
    case MENU_SD_RENAME_MIXER_SELECT_FILE:
    case MENU_SD_RENAME_PRESET_SELECT_FILE:
    case MENU_SD_RENAME_SEQUENCE_SELECT_FILE:
        return "No file";
    default:
        return nullptr;
    }
}

// Preset load pages: each block is a small hint line followed by its value, and
// the engine name sits under the preset value.
#define PRESET_LOAD_BANK_Y     102
#define PRESET_NAME_VALUE_DY   18
#define PRESET_LOAD_PRESET_Y   150
#define PRESET_VALUE_ENGINE_DY 20

struct MenuTheme {
    // Page chrome
    TFT_COLOR screenBackground = COLOR_BLACK;
    TFT_COLOR headerBackground = COLOR_RED_DARK;
    TFT_COLOR headerTitle = COLOR_YELLOW;
    TFT_COLOR headerVersion = COLOR_GRAY_LIGHT;
    TFT_COLOR debugText = COLOR_RED;

    // Breadcrumb / generic hints
    TFT_COLOR menuTitle = COLOR_RED;
    TFT_COLOR menuValue = COLOR_YELLOW;
    TFT_COLOR menuHint = COLOR_GRAY;
    TFT_COLOR defaultActionHint = COLOR_GRAY_LIGHT;

    // Status message
    TFT_COLOR statusError = COLOR_RED;
    TFT_COLOR statusInfo = COLOR_YELLOW;

    // Bank / preset / sequence selector
    TFT_COLOR selectorFileTitle = COLOR_GRAY;
    TFT_COLOR selectorFilePreset = COLOR_WHITE;
    TFT_COLOR selectorFilePresetDisabled = COLOR_GRAY;
    TFT_COLOR selectorItemTitle = COLOR_GRAY;
    TFT_COLOR selectorItemPreset = COLOR_WHITE;
    TFT_COLOR selectorItemHelp = COLOR_RED_DARK;

    // Text entry
    TFT_COLOR nameChar = COLOR_WHITE;
    TFT_COLOR nameCharSelected = COLOR_RED;

    // Buttons
    TFT_COLOR buttonBackground = COLOR_RED_DARK;
    TFT_COLOR buttonText = COLOR_WHITE;
    TFT_COLOR buttonTextInactive = COLOR_GRAY;
    TFT_COLOR secondaryButtonText = COLOR_RED;
    TFT_COLOR mutedButtonText = COLOR_GRAY;
    TFT_COLOR confirmButtonText = COLOR_YELLOW;
    TFT_COLOR previousChoiceText = COLOR_GRAY_LIGHT;

    // Config headers
    TFT_COLOR configValueTitle = COLOR_GRAY;
    TFT_COLOR configValue = COLOR_WHITE;
    // Config the rows
    TFT_COLOR configRowTitle = COLOR_GRAY;
    TFT_COLOR configRowTitleSelected = COLOR_YELLOW;
    TFT_COLOR configRowValue = COLOR_GRAY;
    TFT_COLOR configRowValueSelected = COLOR_YELLOW;
    TFT_COLOR configEncoderHint = COLOR_RED;
};

static const MenuTheme menuTheme;

void ScreenMenu::init(SynthState* synthState, TftDisplay* tft, Storage* storage) {
    synthState_ = synthState;
    tft_ = tft;
    storage_ = storage;
    menuStateRow_ = 3;

    configScrollOffset_ = 0;
    configPrevSelect_ = 0xFF;
    configPrevOffset_ = 0;
    configPrevValue_ = 0;
    configPendingClear_ = false;
    configPendingRows_ = 0;
    configPendingValue_ = false;
}

void ScreenMenu::backupTimbre(int timbre) {
    Timbre* t = synthState_->getTimbre(timbre);
    backupTimbre_.engine = t->getEngine();
    backupTimbre_.magic = t->getStorageMagic();
    backupTimbre_.size = t->getStorageBlob(backupTimbre_.blob, sizeof(backupTimbre_.blob));
}

bool ScreenMenu::restoreTimbre(int timbre) {
    if (backupTimbre_.size == 0) {
        return false;
    }
    Timbre* t = synthState_->getTimbre(timbre);
    if (!t->loadStorageBlob(backupTimbre_.blob, backupTimbre_.size, backupTimbre_.engine, backupTimbre_.magic)) {
        return false;
    }
    synthState_->mixerState_.instrumentState_[timbre].engine = (uint8_t)t->getEngine();
    return true;
}

void ScreenMenu::refreshMenuByStep(int currentTimbre, int refreshStatus) {

    // Config list is drawn one small chunk per step so that the 128-entry
    // TFT action queue never overflows.
    if (synthState_->fullState_.currentMenuItem->menuState == MENU_CONFIG_SETTINGS && refreshStatus >= 1 && refreshStatus <= 6) {
        if (configPendingClear_) {
            tft_->fillArea(0, CONFIG_VALUE_AREA_Y, 240, CONFIG_AREA_H, menuTheme.screenBackground);
            configPendingClear_ = false;
            if (refreshStatusP_ != nullptr) {
                *refreshStatusP_ = 7;
            }
            return;
        }
        if (configPendingRows_ != 0) {
            uint8_t row = 0;
            while ((configPendingRows_ & (1 << row)) == 0) {
                row++;
            }
            configPendingRows_ &= (uint8_t)~(1 << row);
            drawConfigRowTitle(row);
            drawConfigRowValue(row);
            if (refreshStatusP_ != nullptr) {
                *refreshStatusP_ = 7;
            }
            return;
        }
        if (configPendingValue_) {
            drawConfigValueLine();
            configPendingValue_ = false;
            if (refreshStatusP_ != nullptr) {
                *refreshStatusP_ = 7;
            }
            return;
        }
    }

    // We just pressed the menu button, pre select the first menu
    // Because of "return" in this method we must have the test here
    // We do that when refreshStatus ==6 so that we get the correct button

    switch (refreshStatus) {
    case 20:
        tft_->pauseRefresh();
        tft_->clear(menuTheme.screenBackground);
        tft_->fillArea(0, 0, 240, 21, menuTheme.headerBackground);
        tft_->setCursorInPixel(2, 2);
        tft_->print("M E N U", menuTheme.headerTitle, menuTheme.headerBackground);

        tft_->setCharBackgroundColor(menuTheme.screenBackground);
        tft_->setCharColor(menuTheme.headerVersion);
        tft_->setCursorInPixel(240 - Font_Small.stepX * PFM3_FIRMWARE_VERSION_STRLEN - 1, 25);
        tft_->printSmallChars(PFM3_FIRMWARE_VERSION);

#ifdef DEBUG
        tft_->setCharColor(menuTheme.debugText);
        tft_->setCursorInPixel(5, 25);
        tft_->printSmallChars("DEBUG");
#endif
        break;
    case 6:
    case 5:
    case 4:
    case 3:
    case 2:
    case 1: {
        int button = 6 - refreshStatus;

        switch (synthState_->fullState_.currentMenuItem->menuType) {

        case MENUTYPE_WITHSUBMENU:
            if (button < synthState_->fullState_.currentMenuItem->maxValue) {
                const char* name = MenuItemUtil::getMenuItem(synthState_->fullState_.currentMenuItem->subMenu[button])->name;
                tft_->drawButton(name, 270, 29, button, 0, 1, menuTheme.buttonBackground, menuTheme.buttonText,
                                 menuTheme.buttonTextInactive);
                return;
            }
            break;
        case MENUTYPE_ENTERNAME:
            nameEditor_.drawButton(tft_, button);
            return;
        case MENUTYPE_FILESELECT_LOAD:
        case MENUTYPE_FILESELECT_SAVE:
            if (button == 0) {
                tft_->drawButton(synthState_->fullState_.currentMenuItem->menuType == MENUTYPE_FILESELECT_LOAD ? "Load" : "Select", 270, 29,
                                 button, 0, 1, menuTheme.buttonBackground, menuTheme.buttonText, menuTheme.buttonTextInactive);
                return;
            }
            break;
        case MENUTYPE_RANDOMIZER:
            switch (button) {
            case 0:
                tft_->drawButton("Apply", 270, 29, button, 0, 1, menuTheme.buttonBackground, menuTheme.buttonText,
                                 menuTheme.buttonTextInactive);
                return;
            case 1:
                tft_->drawSimpleButton("Rand", 270, 29, button, menuTheme.secondaryButtonText, menuTheme.buttonBackground);
                return;
            }
            break;
        case MENUTYPE_SETTINGS:
            switch (button) {
            case BUTTON_SWITCH_5:
                tft_->drawButton("Exit", 270, 29, button, 0, 0, menuTheme.buttonBackground, menuTheme.buttonText);
                return;
            case BUTTON_SWITCH_6:
                tft_->drawButton("Save", 270, 29, button, 0, 0, menuTheme.buttonBackground, menuTheme.buttonText);
                return;
            default:
                // Edit/OK/Cancel slots are gone: keep 1-4 as empty buttons.
                tft_->drawButton("", 270, 29, button, 0, 0, menuTheme.buttonBackground, menuTheme.buttonText);
                return;
            }
        case MENUTYPE_CONFIRM:
            if (button == 0) {
                // Default Empty button
                tft_->drawSimpleButton("Yes", 270, 29, button, menuTheme.confirmButtonText, menuTheme.buttonBackground);
                return;
            }
            break;
        default:
            break;
        }

        if (button == 5) {
            switch (synthState_->fullState_.currentMenuItem->menuState) {
            case MAIN_MENU:
            case MENU_MIXER:
            case MENU_SEQUENCER:
            case MENU_PRESET:
            case MENU_DEFAULT_SEQUENCER:
            case MENU_DEFAULT_MIXER: {
                const char* name =
                    MenuItemUtil::getMenuItem(synthState_->fullState_.currentMenuItem->subMenu[synthState_->fullState_.previousChoice])
                        ->name;
                tft_->drawSimpleBorderButton(name, 270, 29, button, menuTheme.previousChoiceText, menuTheme.buttonBackground);
                break;
            }
            default:
                // Default Empty button
                tft_->drawSimpleButton("", 270, 29, button, menuTheme.secondaryButtonText, menuTheme.buttonBackground);
                break;
            }
        } else {
            // Default Empty button
            tft_->drawButton("", 270, 29, button, 0, 1, menuTheme.buttonBackground, menuTheme.buttonText, menuTheme.buttonTextInactive);
        }

        break;
    }
    }
}

void ScreenMenu::encoderTurned(int currentTimbre, int encoder, int ticks) {
    struct FullState* fullState = &synthState_->fullState_;

    switch (fullState->currentMenuItem->menuState) {
    case MENU_CONFIG_SETTINGS:
        if (encoder == 0) {
            if (changePresetSelect(&fullState->menuSelect, ticks, MIDICONFIG_SIZE)) {
                synthState_->propagateNewMenuSelect();
            }
        } else if (encoder == 1 || encoder == 3) {
            uint8_t sel = (uint8_t)fullState->menuSelect;
            if (configIsEditable(sel)) {
                int max = (int)midiConfig[sel].maxValue - 1;
                int newValue = (int)fullState->midiConfigValue[sel] + ticks;
                if (newValue < 0) {
                    newValue = 0;
                } else if (newValue > max) {
                    newValue = max;
                }
                if (newValue != (int)fullState->midiConfigValue[sel]) {
                    fullState->midiConfigValue[sel] = (uint8_t)newValue;
                    applyConfigSideEffects(sel);
                    synthState_->propagateNewMenuSelect();
                }
            }
        }
        return;
    case MENU_PRESET_LOAD_SELECT:
        if (encoder == 0) {
            // Did we really change bank?
            if (changePresetSelect(&fullState->preenFMBankNumber, ticks, (int)fullState->currentMenuItem->maxValue - 1)) {
                fullState->preenFMPresetNumber = 0;
                fullState->preenFMBank = synthState_->getStorage()->getPatchBank()->getFile(fullState->preenFMBankNumber);
                synthState_->loadPreset(currentTimbre, fullState->preenFMBank, fullState->preenFMPresetNumber);
            }
        } else if (encoder == 3) {
            if (changePresetSelect(&fullState->preenFMPresetNumber, ticks, 127)) {
                synthState_->loadPreset(currentTimbre, fullState->preenFMBank, fullState->preenFMPresetNumber);
            }
        }
        break;
    case MENU_PRESET_LOAD_SELECT_DX7_BANK:
        if (encoder == 0) {
            // Did we really change bank?
            if (changePresetSelect(&fullState->dx7BankNumber, ticks, (int)fullState->currentMenuItem->maxValue - 1)) {
                fullState->preenFMBank = synthState_->getStorage()->getDX7SysexFile()->getFile(fullState->dx7BankNumber);
                fullState->dx7PresetNumber = 0;
                synthState_->loadDx7Patch(currentTimbre, fullState->preenFMBank, fullState->dx7PresetNumber);
            }
        } else if (encoder == 3) {
            if (changePresetSelect(&fullState->dx7PresetNumber, ticks, 31)) {
                synthState_->loadDx7Patch(currentTimbre, fullState->preenFMBank, fullState->dx7PresetNumber);
            }
        }
        break;
    case MENU_SD_RENAME_MIXER_SELECT_FILE:
    case MENU_MIXER_SAVE_SELECT:
    case MENU_MIXER_LOAD_SELECT:
        if (encoder == 0) {
            // Did we really change bank?
            if (changePresetSelect(&fullState->preenFMMixerNumber, ticks, (int)fullState->currentMenuItem->maxValue - 1)) {
                fullState->preenFMMixerPresetNumber = 0;
                fullState->preenFMMixer = synthState_->getStorage()->getMixerBank()->getFile(fullState->preenFMMixerNumber);
                synthState_->propagateAfterNewMixerLoad();
            }
        } else if (encoder == 3) {
            changePresetSelect(&fullState->preenFMMixerPresetNumber, ticks, NUMBER_OF_MIXERS_PER_BANK - 1);
        }
        break;
    case MENU_SD_RENAME_PRESET_SELECT_FILE:
    case MENU_PRESET_SAVE_SELECT:
        if (encoder == 0) {
            // Did we really change bank?
            if (changePresetSelect(&fullState->preenFMBankNumber, ticks, (int)fullState->currentMenuItem->maxValue - 1)) {
                fullState->preenFMPresetNumber = 0;
                fullState->preenFMBank = synthState_->getStorage()->getPatchBank()->getFile(fullState->preenFMBankNumber);
            }
        } else if (encoder == 3) {
            changePresetSelect(&fullState->preenFMPresetNumber, ticks, 127);
        }
        break;
    case MENU_SD_RENAME_SEQUENCE_SELECT_FILE:
    case MENU_SEQUENCER_SAVE_SELECT:
    case MENU_SEQUENCER_LOAD_SELECT:
        if (encoder == 0) {
            // Did we really change bank?
            if (changePresetSelect(&fullState->preenFMSeqBankNumber, ticks, (int)fullState->currentMenuItem->maxValue - 1)) {
                fullState->preenFMSeqSequencerNumber = 0;
                fullState->preenFMSequence = synthState_->getStorage()->getSequenceBank()->getFile(fullState->preenFMSeqBankNumber);
            }
        } else if (encoder == 3) {
            changePresetSelect(&fullState->preenFMSeqSequencerNumber, ticks, NUMBER_OF_SEQUENCES_PER_BANK - 1);
        }
        break;
    case MENU_SD_CREATE_PRESET_FILE:
    case MENU_SD_CREATE_MIXER_FILE:
    case MENU_SD_CREATE_SEQUENCE_FILE:
    case MENU_SD_RENAME_MIXER_ENTER_NAME:
    case MENU_SD_RENAME_PRESET_ENTER_NAME:
    case MENU_SD_RENAME_SEQUENCE_ENTER_NAME:
    case MENU_MIXER_SAVE_ENTER_NAME:
    case MENU_PRESET_SAVE_ENTER_NAME:
    case MENU_SEQUENCER_SAVE_ENTER_NAME:
        if (encoder == 0 || encoder == 3) {
            nameEditor_.encoderTurned(encoder, ticks);
            fullState->menuSelect = nameEditor_.cursor();
        }
        break;
    case MENU_PRESET_RANDOMIZER:
        if (synthState_->newRandomizerValue(encoder, ticks)) {
            // Only propagate if value really changed
            synthState_->propagateNewMenuSelect();
        }
        return;
        break;
    default:
        break;
    }

    synthState_->propagateNewMenuSelect();
}

bool ScreenMenu::changeCharSelect(char* valueToChange, int ticks) {
    int oldPresetSelect = *valueToChange;
    int newPresetSelect = oldPresetSelect + ticks;
    if (newPresetSelect > 127) {
        newPresetSelect = 127;
    } else if (newPresetSelect < 32) {
        newPresetSelect = 32;
    }
    *valueToChange = (char)newPresetSelect;
    return oldPresetSelect != newPresetSelect;
}

bool ScreenMenu::changePresetSelect(uint8_t* valueToChange, int ticks, int max) {
    int oldPresetSelect = *valueToChange;
    int newPresetSelect = oldPresetSelect + ticks;
    if (newPresetSelect > max) {
        newPresetSelect = max;
    } else if (newPresetSelect < 0) {
        newPresetSelect = 0;
    }
    *valueToChange = (uint8_t)newPresetSelect;
    return oldPresetSelect != newPresetSelect;
}

bool ScreenMenu::changePresetSelect(char* valueToChange, int ticks, int max) {
    int oldPresetSelect = *valueToChange;
    int newPresetSelect = oldPresetSelect + ticks;
    if (newPresetSelect > max) {
        newPresetSelect = max;
    } else if (newPresetSelect < 0) {
        newPresetSelect = 0;
    }
    *valueToChange = (char)newPresetSelect;
    return oldPresetSelect != newPresetSelect;
}

bool ScreenMenu::changePresetSelect(uint16_t* valueToChange, int ticks, int max) {
    int oldPresetSelect = *valueToChange;
    int newPresetSelect = oldPresetSelect + ticks;
    if (newPresetSelect > max) {
        newPresetSelect = max;
    } else if (newPresetSelect < 0) {
        newPresetSelect = 0;
    }
    *valueToChange = (uint16_t)newPresetSelect;
    return oldPresetSelect != newPresetSelect;
}

bool ScreenMenu::changePresetSelect(uint32_t* valueToChange, int ticks, int max) {
    int oldPresetSelect = *valueToChange;
    int newPresetSelect = oldPresetSelect + ticks;
    if (newPresetSelect > max) {
        newPresetSelect = max;
    } else if (newPresetSelect < 0) {
        newPresetSelect = 0;
    }
    *valueToChange = (uint32_t)newPresetSelect;
    return oldPresetSelect != newPresetSelect;
}

void ScreenMenu::buttonPressed(int currentTimbre, int button) {
    struct FullState* fullState = &synthState_->fullState_;
    int32_t length;
    // Page to go back to after the status popup; LAST_MENU closes the menu.
    MenuState temporaryReturn = LAST_MENU;
    // Set when the failure needs a message of its own, not the per-page one.
    const char* errorMessage = nullptr;

    // With a Back button, MENU jumps to the main menu page
    if (button == BUTTON_SWITCH_MENU && fullState->midiConfigValue[MIDICONFIG_BACK_BUTTON]) {
        if (fullState->currentMenuItem->menuState != MAIN_MENU && fullState->currentMenuItem->menuType != MENUTYPE_TEMPORARY) {
            while (fullState->currentMenuItem->menuState != MAIN_MENU) {
                fullState->currentMenuItem = getMenuBack(currentTimbre);
            }
            updatePreviousChoice(MAIN_MENU);
            synthState_->propagateNewSynthMode();
        }
        return;
    }

    if (button == BUTTON_SWITCH_MENU || button == BUTTON_BACK) {
        if (fullState->currentMenuItem->menuState != MAIN_MENU) {
            const MenuItem* oldMenuItem = fullState->currentMenuItem;
            fullState->currentMenuItem = getMenuBack(currentTimbre);
            updatePreviousChoice(fullState->currentMenuItem->menuState);
            synthState_->propagateMenuBack(oldMenuItem);
        }
        return;
    }

    if (fullState->currentMenuItem->menuState == MENU_CONFIG_SETTINGS && button >= BUTTON_SWITCH_1 && button <= BUTTON_SWITCH_6) {
        handleConfigButton(currentTimbre, button);
        return;
    }

    if (button < BUTTON_SWITCH_1 || button > BUTTON_SWITCH_6) {
        return;
    }

    // Do not do anythin in the following case
    if (fullState->currentMenuItem->menuType == MENUTYPE_FILESELECT_SAVE ||
        fullState->currentMenuItem->menuType == MENUTYPE_FILESELECT_LOAD) {
        // Seq
        if (fullState->currentMenuItem->menuState == MENU_SEQUENCER_SAVE_SELECT && fullState->preenFMSequence->fileType != FILE_OK) {
            return;
        }
        if (fullState->currentMenuItem->menuState == MENU_SEQUENCER_LOAD_SELECT && fullState->preenFMSequence->fileType == FILE_EMPTY) {
            return;
        }
        // Mixer
        if (fullState->currentMenuItem->menuState == MENU_MIXER_SAVE_SELECT && fullState->preenFMMixer->fileType != FILE_OK) {
            return;
        }
        if (fullState->currentMenuItem->menuState == MENU_MIXER_LOAD_SELECT && fullState->preenFMMixer->fileType == FILE_EMPTY) {
            return;
        }
        // Preset
        if (fullState->currentMenuItem->menuState == MENU_PRESET_SAVE_SELECT && fullState->preenFMBank->fileType != FILE_OK) {
            return;
        }
        if (fullState->currentMenuItem->menuState == MENU_PRESET_LOAD_SELECT && fullState->preenFMBank->fileType == FILE_EMPTY) {
            return;
        }
    }

    // Special treatment for Randomizer
    if (unlikely(fullState->currentMenuItem->menuState == MENU_PRESET_RANDOMIZER)) {
        if (button == 1) {
            synthState_->storeTestNote();
            synthState_->propagateNoteOff();
            synthState_->propagateBeforeNewParamsLoad(currentTimbre);
            synthState_->randomizePreset();
            synthState_->propagateAfterNewParamsLoad(currentTimbre);
            synthState_->restoreTestNote();
            return;
        }
    }

    // Enter name ? Buttons 1..5 edit, button 0 (Save) falls through to the
    // commit switch below.
    if (fullState->currentMenuItem->menuType == MENUTYPE_ENTERNAME && button <= BUTTON_SWITCH_6) {
        if (button == 0) {
            nameEditor_.cancel();
        } else {
            nameEditor_.buttonPressed(button);
            fullState->menuSelect = nameEditor_.cursor();
            synthState_->propagateNewMenuSelect();
            return;
        }
    }

    // Next menu
    MenuState oldMenu = fullState->currentMenuItem->menuState;

    if (button == 5) {
        // restore previous choice
        switch (oldMenu) {
        case MAIN_MENU:
            button = fullState->previousMenuChoice.main;
            break;
        case MENU_MIXER:
            button = fullState->previousMenuChoice.mixer;
            break;
        case MENU_PRESET:
            button = fullState->previousMenuChoice.preset;
            break;
        case MENU_SEQUENCER:
            button = fullState->previousMenuChoice.sequencer;
            break;
        case MENU_DEFAULT_MIXER:
            button = fullState->previousMenuChoice.defltMix;
            break;
        case MENU_DEFAULT_SEQUENCER:
            button = fullState->previousMenuChoice.defltSeq;
            break;
        default:
            break;
        }
    }

    // Don't do anything if no button
    int maxButton;
    switch (fullState->currentMenuItem->menuType) {
    case MENUTYPE_WITHSUBMENU:
        maxButton = fullState->currentMenuItem->maxValue - 1;
        break;
    case MENUTYPE_RANDOMIZER:
        maxButton = 1;
        break;
    case MENUTYPE_TEMPORARY:
        maxButton = -1;
        break;
    default:
        // only button 1
        maxButton = 0;
        break;
    }
    if (button > maxButton) {
        return;
    }

    if (button < 5) {
        // store previous choice
        switch (oldMenu) {
        case MAIN_MENU:
            fullState->previousMenuChoice.main = button;
            break;
        case MENU_MIXER:
            fullState->previousMenuChoice.mixer = button;
            break;
        case MENU_PRESET:
            fullState->previousMenuChoice.preset = button;
            break;
        case MENU_SEQUENCER:
            fullState->previousMenuChoice.sequencer = button;
            break;
        case MENU_DEFAULT_MIXER:
            fullState->previousMenuChoice.defltMix = button;
            break;
        case MENU_DEFAULT_SEQUENCER:
            fullState->previousMenuChoice.defltSeq = button;
            break;
        default:
            break;
        }
    }

    const MenuItem* nextMenu = MenuItemUtil::getMenuItem(fullState->currentMenuItem->subMenu[button]);

    // If Previous state was the following we have some action to do
    if (nextMenu->menuState == MENU_DONE) {
        switch (oldMenu) {
        case MENU_PRESET_SAVE_ENTER_NAME:
            // Let save the preset !
            for (length = 12; fullState->name[length - 1] == 0 || fullState->name[length - 1] == ' '; length--)
                ;
            fullState->name[length] = '\0';
            synthState_->getTimbre(currentTimbre)->setPresetName(fullState->name);
            synthState_->savePreset(currentTimbre, fullState->preenFMBank, fullState->preenFMPresetNumber);
            break;
        case MENU_MIXER_SAVE_ENTER_NAME:
            // Let save the mixer !
            for (length = 12; fullState->name[length - 1] == 0 || fullState->name[length - 1] == ' '; length--)
                ;
            fullState->name[length] = '\0';
            synthState_->getStorage()->getMixerBank()->saveMixer(fullState->preenFMMixer, fullState->preenFMMixerPresetNumber,
                                                                 fullState->name);
            break;
        case MENU_SEQUENCER_SAVE_ENTER_NAME:
            // Let save the sequence !
            for (length = 12; fullState->name[length - 1] == 0 || fullState->name[length - 1] == ' '; length--)
                ;
            fullState->name[length] = '\0';
            synthState_->getStorage()->getSequenceBank()->saveSequence(fullState->preenFMSequence, fullState->preenFMSeqSequencerNumber,
                                                                       fullState->name);
            break;
        case MENU_MIXER_LOAD_SELECT:
            synthState_->loadMixer(fullState->preenFMMixer, fullState->preenFMMixerPresetNumber);
            break;
        case MENU_PRESET_LOAD_SELECT: {
            // The preset is auditioned on entering the page; only Load confirms
            // it. The slot may hold an engine that is not part of this build, or
            // one whose runtime is already taken by another timbre.
            uint32_t magic = 0;
            if (storage_->getPatchBank()->loadPatchMagic(fullState->preenFMBank, fullState->preenFMPresetNumber, magic)) {
                const PresetMagicInfo* info = presetMagicInfo(magic);
                if (info == nullptr) {
                    nextMenu = MenuItemUtil::getMenuItem(MENU_ERROR);
                    temporaryReturn = MENU_PRESET_LOAD_SELECT;
                    errorMessage = "No engine available";
                } else if (!synthState_->canSelectEngine(info->engine, currentTimbre)) {
                    nextMenu = MenuItemUtil::getMenuItem(MENU_ERROR);
                    temporaryReturn = MENU_PRESET_LOAD_SELECT;
                    errorMessage = "Engine already in use";
                }
            }
            break;
        }
        case MENU_SEQUENCER_LOAD_SELECT:
            synthState_->getStorage()->getSequenceBank()->loadSequence(fullState->preenFMSequence, fullState->preenFMSeqSequencerNumber);
            break;
        case MENU_CONFIG_SETTINGS:
            // Let save the preset !
            synthState_->getStorage()->getConfigurationFile()->saveConfig(fullState->midiConfigValue);
            break;
        case MENU_SD_CREATE_MIXER_FILE:
            // Must create the mixer here....
            for (length = 8; fullState->name[length - 1] == 0 || fullState->name[length - 1] == ' '; length--)
                ;
            length += copyStringAt(fullState->name, length, ".mix");
            fullState->name[length] = '\0';

            if (!synthState_->getStorage()->getMixerBank()->nameExists(fullState->name)) {
                fullState->currentMenuItem = MenuItemUtil::getMenuItem(MENU_IN_PROGRESS);
                // display "Wait"
                synthState_->propagateNewMenuSelect();
                synthState_->getStorage()->getMixerBank()->createMixerBank(fullState->name);
            } else {
                nextMenu = MenuItemUtil::getMenuItem(MENU_ERROR);
            }
            break;
        case MENU_SD_CREATE_SEQUENCE_FILE:
            // Must create the sequence file here....
            for (length = 8; fullState->name[length - 1] == 0 || fullState->name[length - 1] == ' '; length--)
                ;
            length += copyStringAt(fullState->name, length, ".seq");
            fullState->name[length] = '\0';

            if (!synthState_->getStorage()->getSequenceBank()->nameExists(fullState->name)) {
                fullState->currentMenuItem = MenuItemUtil::getMenuItem(MENU_IN_PROGRESS);
                // display "Wait"
                synthState_->propagateNewMenuSelect();
                synthState_->getStorage()->getSequenceBank()->createSequenceFile(fullState->name);
            } else {
                nextMenu = MenuItemUtil::getMenuItem(MENU_ERROR);
            }
            break;
        case MENU_SD_CREATE_PRESET_FILE:
            // Must create the bank here....
            for (length = 8; fullState->name[length - 1] == 0 || fullState->name[length - 1] == ' '; length--)
                ;
            length += copyStringAt(fullState->name, length, ".bnk");
            fullState->name[length] = '\0';

            if (!synthState_->getStorage()->getPatchBank()->nameExists(fullState->name)) {
                fullState->currentMenuItem = MenuItemUtil::getMenuItem(MENU_IN_PROGRESS);
                // display "Wait"
                synthState_->propagateNewMenuSelect();
                synthState_->getStorage()->getPatchBank()->createPatchBank(fullState->name);
            } else {
                nextMenu = MenuItemUtil::getMenuItem(MENU_ERROR);
            }
            break;
        case MENU_SD_RENAME_MIXER_ENTER_NAME:

            for (length = 8; fullState->name[length - 1] == 0 || fullState->name[length - 1] == ' '; length--)
                ;
            length += copyStringAt(fullState->name, length, ".mix");
            fullState->name[length] = '\0';

            if (synthState_->getStorage()->getMixerBank()->renameFile(fullState->preenFMMixer, fullState->name) > 0) {
                nextMenu = MenuItemUtil::getMenuItem(MENU_ERROR);
            }
            break;
        case MENU_SD_RENAME_PRESET_ENTER_NAME:

            for (length = 8; fullState->name[length - 1] == 0 || fullState->name[length - 1] == ' '; length--)
                ;
            length += copyStringAt(fullState->name, length, ".bnk");
            fullState->name[length] = '\0';

            if (synthState_->getStorage()->getPatchBank()->renameFile(fullState->preenFMBank, fullState->name) > 0) {
                nextMenu = MenuItemUtil::getMenuItem(MENU_ERROR);
            }
            break;
        case MENU_SD_RENAME_SEQUENCE_ENTER_NAME:
            for (length = 8; fullState->name[length - 1] == 0 || fullState->name[length - 1] == ' '; length--)
                ;
            length += copyStringAt(fullState->name, length, ".seq");
            fullState->name[length] = '\0';

            if (synthState_->getStorage()->getSequenceBank()->renameFile(fullState->preenFMSequence, fullState->name) > 0) {
                nextMenu = MenuItemUtil::getMenuItem(MENU_ERROR);
            }
            break;
            break;
        case MENU_DEFAULT_MIXER_SAVE:
            synthState_->getStorage()->getMixerBank()->saveDefaultMixer();
            break;
        case MENU_DEFAULT_MIXER_DELETE:
            synthState_->getStorage()->getMixerBank()->removeDefaultMixer();
            break;
        case MENU_DEFAULT_MIXER_LOAD:
            synthState_->getStorage()->getMixerBank()->loadDefaultMixer();
            synthState_->enforceEngineInstances();
            synthState_->propagateAfterNewMixerLoad();
            break;
        case MENU_DEFAULT_SEQUENCER_SAVE:
            synthState_->getStorage()->getSequenceBank()->saveDefaultSequence();
            break;
        case MENU_DEFAULT_SEQUENCER_DELETE:
            synthState_->getStorage()->getSequenceBank()->removeDefaultSequence();
            break;
        case MENU_DEFAULT_SEQUENCER_LOAD:
            synthState_->getStorage()->getSequenceBank()->loadDefaultSequence();
            break;
        case MENU_PRESET_NEW:
            synthState_->loadNewPreset(currentTimbre);
            break;
        default:
            break;
        }
    }

    // Action depending on Next menu
    updatePreviousChoice(nextMenu->menuState);

    switch (nextMenu->menuState) {
    case MENU_PRESET_LOAD_SELECT:
        backupTimbre(currentTimbre);
        fullState->preenFMBank = synthState_->getStorage()->getPatchBank()->getFile(fullState->preenFMBankNumber);
        synthState_->loadPreset(currentTimbre, fullState->preenFMBank, fullState->preenFMPresetNumber);
        break;
    case MENU_PRESET_LOAD_SELECT_DX7_BANK:
        backupTimbre(currentTimbre);
        fullState->preenFMBank = synthState_->getStorage()->getDX7SysexFile()->getFile(fullState->dx7BankNumber);
        synthState_->loadDx7Patch(currentTimbre, fullState->preenFMBank, fullState->dx7PresetNumber);
        break;
    case MENU_SD_RENAME_MIXER_SELECT_FILE:
    case MENU_MIXER_LOAD_SELECT:
    case MENU_MIXER_SAVE_SELECT:
        fullState->preenFMMixer = synthState_->getStorage()->getMixerBank()->getFile(fullState->preenFMMixerNumber);
        synthState_->propagateAfterNewMixerLoad();
        break;
    case MENU_SD_RENAME_PRESET_SELECT_FILE:
    case MENU_PRESET_SAVE_SELECT:
        fullState->preenFMBank = synthState_->getStorage()->getPatchBank()->getFile(fullState->preenFMBankNumber);
        break;
    case MENU_SD_RENAME_SEQUENCE_SELECT_FILE:
    case MENU_SEQUENCER_SAVE_SELECT:
    case MENU_SEQUENCER_LOAD_SELECT:
        fullState->preenFMSequence = synthState_->getStorage()->getSequenceBank()->getFile(fullState->preenFMSeqBankNumber);
        break;
    case MENU_PRESET_SAVE_ENTER_NAME:
        copyAndTransformString(fullState->name, synthState_->getTimbre(currentTimbre)->getPresetName());
        break;
    case MENU_MIXER_SAVE_ENTER_NAME:
        copyAndTransformString(fullState->name, synthState_->mixerState_.mixName_);
        break;
    case MENU_SEQUENCER_SAVE_ENTER_NAME:
        copyAndTransformString(fullState->name, synthState_->getSequenceName());
        break;
    case MENU_SD_RENAME_PRESET_ENTER_NAME:
        if (fullState->preenFMBank->fileType == FILE_OK) {
            copyAndTransformString(fullState->name, fullState->preenFMBank->name);
            moveExtensionAtTheEnd(fullState->name);
        } else {
            nextMenu = MenuItemUtil::getMenuItem(MENU_ERROR);
        }
        break;
    case MENU_SD_RENAME_MIXER_ENTER_NAME:
        if (fullState->preenFMMixer->fileType == FILE_OK) {
            copyAndTransformString(fullState->name, fullState->preenFMMixer->name);
            moveExtensionAtTheEnd(fullState->name);
        } else {
            nextMenu = MenuItemUtil::getMenuItem(MENU_ERROR);
        }
        break;
    case MENU_SD_RENAME_SEQUENCE_ENTER_NAME:
        if (fullState->preenFMSequence->fileType == FILE_OK) {
            copyAndTransformString(fullState->name, fullState->preenFMSequence->name);
            moveExtensionAtTheEnd(fullState->name);
        } else {
            nextMenu = MenuItemUtil::getMenuItem(MENU_ERROR);
        }
        break;
    case MENU_PRESET_RANDOMIZER:
        backupTimbre(currentTimbre);
        break;
    case MENU_SD_CREATE_PRESET_FILE:
        copyAndTransformString(fullState->name, "Bank");
        break;
    case MENU_SD_CREATE_MIXER_FILE:
        copyAndTransformString(fullState->name, "Mixer");
        break;
    case MENU_SD_CREATE_SEQUENCE_FILE:
        copyAndTransformString(fullState->name, "Seq");
        break;
    default:
        break;
    }

    if (nextMenu->menuState == MENU_DONE) {
        statusMessage_ = statusDoneMessage(oldMenu);
    } else if (nextMenu->menuState == MENU_ERROR) {
        statusMessage_ = errorMessage != nullptr ? errorMessage : statusErrorMessage(oldMenu);
    } else {
        statusMessage_ = nullptr;
    }
    fullState->temporaryReturnState = temporaryReturn;

    fullState->currentMenuItem = nextMenu;
    if (nextMenu->menuType == MENUTYPE_ENTERNAME) {
        beginNameEditor(fullState, nextMenu);
    } else {
        nameEditor_.cancel();
    }
    synthState_->propagateNewMenuState();
    synthState_->propagateNewMenuSelect();
}

// Editable length depends on the state: create-file names are 8 characters,
// save names 12. Renames edit 8 characters and show the extension after them.
void ScreenMenu::beginNameEditor(FullState* fullState, const MenuItem* item) {
    uint8_t editable = 12;
    uint8_t visible = 12;
    switch (item->menuState) {
    case MENU_SD_CREATE_PRESET_FILE:
    case MENU_SD_CREATE_MIXER_FILE:
    case MENU_SD_CREATE_SEQUENCE_FILE:
        editable = 8;
        visible = 8;
        break;
    case MENU_SD_RENAME_MIXER_ENTER_NAME:
    case MENU_SD_RENAME_PRESET_ENTER_NAME:
    case MENU_SD_RENAME_SEQUENCE_ENTER_NAME:
        editable = 8;
        visible = 12;
        break;
    default:
        break;
    }

    NameEditorTheme theme;
    theme.background = menuTheme.screenBackground;
    theme.text = menuTheme.nameChar;
    theme.selectedText = menuTheme.nameCharSelected;
    theme.selectedBackground = menuTheme.screenBackground;
    theme.buttonBackground = menuTheme.buttonBackground;
    theme.buttonText = menuTheme.buttonText;
    theme.secondaryButtonText = menuTheme.secondaryButtonText;
    theme.x = 4;
    theme.y = 9;
    theme.pixelCursor = false;
    theme.buttonY = 270;
    theme.buttonDy = 29;

    nameEditor_.begin(fullState->name, editable, NameEditorMode::Text, theme);
    nameEditor_.setVisibleLength(visible);
    fullState->menuSelect = nameEditor_.cursor();
}

void ScreenMenu::updatePreviousChoice(uint8_t menuState) {
    struct FullState* fullState = &synthState_->fullState_;

    switch (menuState) {
    case MAIN_MENU:
        fullState->previousChoice = fullState->previousMenuChoice.main;
        break;
    case MENU_MIXER:
        fullState->previousChoice = fullState->previousMenuChoice.mixer;
        break;
    case MENU_PRESET:
        fullState->previousChoice = fullState->previousMenuChoice.preset;
        break;
    case MENU_SEQUENCER:
        fullState->previousChoice = fullState->previousMenuChoice.sequencer;
        break;
    case MENU_DEFAULT_MIXER:
        fullState->previousChoice = fullState->previousMenuChoice.defltMix;
        break;
    case MENU_DEFAULT_SEQUENCER:
        fullState->previousChoice = fullState->previousMenuChoice.defltSeq;
        break;
    default:
        break;
    }
}

const MenuItem* ScreenMenu::getMenuBack(int currentTimbre) {
    struct FullState* fullState = &synthState_->fullState_;

    const MenuItem* rMenuItem = 0;

    if (fullState->currentMenuItem->menuState == MENU_CONFIG_SETTINGS) {
        resetConfigPage();
    }

    // default menuSelect value
    fullState->menuSelect = 0; // MenuItemUtil::getParentMenuSelect(fullState->currentMenuItem->menuState);

    switch (fullState->currentMenuItem->menuState) {
    case MENU_PRESET_RANDOMIZER:
        // Put back original preset
        synthState_->propagateNoteOff();
        synthState_->propagateBeforeNewParamsLoad(currentTimbre);
        restoreTimbre(currentTimbre);
        synthState_->propagateAfterNewParamsLoad(currentTimbre);
        break;
    case MENU_PRESET_LOAD_SELECT:
    case MENU_PRESET_LOAD_SELECT_DX7_BANK:
        synthState_->propagateNoteOff();
        synthState_->propagateBeforeNewParamsLoad(currentTimbre);
        // Put back original preset
        restoreTimbre(currentTimbre);
        synthState_->propagateAfterNewParamsLoad(currentTimbre);
        break;
    default:
        break;
    }
    rMenuItem = MenuItemUtil::getParentMenuItem(fullState->currentMenuItem->menuState);
    return rMenuItem;
}

void ScreenMenu::moveExtensionAtTheEnd(char* fileName) {
    int length = getLength(fileName);
    int extSize = 0;
    char extension[8];
    do {
        length--;
        extSize++;
    } while (fileName[length] != '.');

    for (int i = 0; i < extSize; i++) {
        extension[i] = fileName[length + i];
    }

    for (int i = 0; i < extSize; i++) {
        fileName[8 + i] = extension[i];
    }

    while (length < 8) {
        fileName[length++] = ' ';
    }
}

void ScreenMenu::copyAndTransformString(char* dest, const char* source) {
    for (int k = 0; k < 12; k++) {
        dest[k] = ' ';
    }
    for (int k = 0; k < 12 && source[k] != 0; k++) {
        dest[k] = source[k];
    }
}

int ScreenMenu::copyStringAt(char* dest, int offset, const char* source) {
    int o = 0;
    while (source[o] != '\0') {
        dest[offset + o] = source[o];
        o++;
    }
    return o;
}

void ScreenMenu::newMenuState(FullState* fullState) {
    tft_->pauseRefresh();

    if (isStatusMenuState(fullState->currentMenuItem->menuState)) {
        // The status page is drawn by newMenuSelect() as a centred popup; the
        // stale menu row would land on the preset name.
        return;
    }

    if (statusPopupValid_) {
        // Back from a status popup: erase it. The page title is still on screen
        // at the right row, so it is not drawn again.
        tft_->fillArea(statusPopupX_, statusPopupY_, statusPopupW_, statusPopupH_, menuTheme.screenBackground);
        statusPopupValid_ = false;
        return;
    }

    if (fullState->currentMenuItem->menuState == MENU_CONFIG_SETTINGS) {
        fullState->menuSelect = 0;
        configScrollOffset_ = 0;
        configPrevSelect_ = 0xFF;
        configPrevOffset_ = 0;
        configPrevValue_ = 0;
        configPendingClear_ = false;
        configPendingRows_ = 0;
        configPendingValue_ = false;
    }

    if (MenuItemUtil::getParentMenuItem(synthState_->fullState_.currentMenuItem->menuState)->menuState == MAIN_MENU) {
        menuStateRow_ = 1;
    }

    menuStateRow_++;

    tft_->setCharBackgroundColor(menuTheme.screenBackground);
    tft_->setCharColor(menuTheme.menuTitle);

    tft_->setCursor((menuStateRow_ - 1), menuStateRow_);
    if (synthState_->fullState_.currentMenuItem->menuState == MENU_CONFIG_SETTINGS) {
        tft_->print("Settings");
    } else {
        tft_->print(synthState_->fullState_.currentMenuItem->name);
    }
    switch (synthState_->fullState_.currentMenuItem->menuState) {
    case MENU_PRESET_LOAD_SELECT:
        tft_->setCharColor(menuTheme.menuValue);
        tft_->print(" in I");
        tft_->print(synthState_->getCurrentTimbre() + 1);
        tft_->setCharColor(menuTheme.menuTitle);
        break;
    case MENU_PRESET_SAVE_SELECT:
    case MENU_PRESET_RANDOMIZER:
        tft_->print(" ");
        tft_->setCharColor(menuTheme.menuValue);
        tft_->print(synthState_->getTimbre(synthState_->getCurrentTimbre())->getPresetName());
        tft_->setCharColor(menuTheme.menuTitle);
        break;

    case MENU_DEFAULT_MIXER_LOAD:
        tft_->setCharColor(menuTheme.defaultActionHint);
        tft_->setCursor(0, 12);
        tft_->print("Load default Mixer");
        break;
    case MENU_DEFAULT_MIXER_SAVE:
        tft_->setCharColor(menuTheme.defaultActionHint);
        tft_->setCursor(0, 12);
        tft_->print("Save default Mixer");
        break;
    case MENU_DEFAULT_MIXER_DELETE:
        tft_->setCharColor(menuTheme.defaultActionHint);
        tft_->setCursor(0, 12);
        tft_->print("Clear default Mixer");
        break;
    case MENU_DEFAULT_SEQUENCER_LOAD:
        tft_->setCharColor(menuTheme.defaultActionHint);
        tft_->setCursor(0, 12);
        tft_->print("Load default Sequencer");
        break;
    case MENU_DEFAULT_SEQUENCER_SAVE:
        tft_->setCharColor(menuTheme.defaultActionHint);
        tft_->setCursor(0, 12);
        tft_->print("Save default Sequencer");
        break;
    case MENU_DEFAULT_SEQUENCER_DELETE:
        tft_->setCharColor(menuTheme.defaultActionHint);
        tft_->setCursor(0, 12);
        tft_->print("Clear deflt Sequencer");
        break;

    default:
        break;
    }
    displayMenuState(fullState);
}

void ScreenMenu::displayMenuState(FullState* fullState) {

    tft_->setCharBackgroundColor(menuTheme.screenBackground);
    tft_->setCharColor(menuTheme.menuHint);
    switch (synthState_->fullState_.currentMenuItem->menuState) {
    case MENU_PRESET_LOAD_SELECT:
        tft_->setCharColor(menuTheme.selectorFileTitle);
        tft_->setCursorInPixel(1 * Font_Large.stepX, PRESET_LOAD_BANK_Y);
        tft_->printSmallChars("a - bank");
        tft_->setCharColor(menuTheme.selectorItemTitle);
        tft_->setCursorInPixel(1 * Font_Large.stepX, PRESET_LOAD_PRESET_Y);
        tft_->printSmallChars("d - preset");
        break;
    case MENU_PRESET_SAVE_SELECT:
        tft_->setCharColor(menuTheme.selectorFileTitle);
        tft_->setCursorInPixel(1 * Font_Large.stepX, 6 * Font_Large.stepY + 6);
        tft_->printSmallChars("a - save in file");
        tft_->setCharColor(menuTheme.selectorItemTitle);
        tft_->setCursorInPixel(1 * Font_Large.stepX, 8 * Font_Large.stepY + 6);
        tft_->printSmallChars("d - save in preset");
        break;
    case MENU_SEQUENCER_SAVE_SELECT:
        tft_->setCharColor(menuTheme.selectorFileTitle);
        tft_->setCursorInPixel(1 * Font_Large.stepX, 6 * Font_Large.stepY + 6);
        tft_->printSmallChars("a - save in file");
        tft_->setCharColor(menuTheme.selectorItemTitle);
        tft_->setCursorInPixel(1 * Font_Large.stepX, 8 * Font_Large.stepY + 6);
        tft_->printSmallChars("d - save in sequence");
        break;
    case MENU_SEQUENCER_LOAD_SELECT:
        tft_->setCharColor(menuTheme.selectorFileTitle);
        tft_->setCursorInPixel(1 * Font_Large.stepX, 6 * Font_Large.stepY + 6);
        tft_->printSmallChars("a - load from file");
        tft_->setCharColor(menuTheme.selectorItemTitle);
        tft_->setCursorInPixel(1 * Font_Large.stepX, 8 * Font_Large.stepY + 6);
        tft_->printSmallChars("d - sequence");
        break;
    case MENU_MIXER_LOAD_SELECT:
        tft_->setCharColor(menuTheme.selectorFileTitle);
        tft_->setCursorInPixel(1 * Font_Large.stepX, 6 * Font_Large.stepY + 6);
        tft_->printSmallChars("a - mixer file");
        tft_->setCharColor(menuTheme.selectorItemTitle);
        tft_->setCursorInPixel(1 * Font_Large.stepX, 8 * Font_Large.stepY + 6);
        tft_->printSmallChars("d - mixer");
        break;
    case MENU_MIXER_SAVE_SELECT:
        tft_->setCharColor(menuTheme.selectorFileTitle);
        tft_->setCursorInPixel(1 * Font_Large.stepX, 6 * Font_Large.stepY + 6);
        tft_->printSmallChars("a - save in mixer file");
        tft_->setCharColor(menuTheme.selectorItemTitle);
        tft_->setCursorInPixel(1 * Font_Large.stepX, 8 * Font_Large.stepY + 6);
        tft_->printSmallChars("d - save in mixer");
        break;
    case MENU_PRESET_LOAD_SELECT_DX7_BANK:
        tft_->setCharColor(menuTheme.selectorFileTitle);
        tft_->setCursorInPixel(1 * Font_Large.stepX, PRESET_LOAD_BANK_Y);
        tft_->printSmallChars("a - dx7 sysex file");
        tft_->setCharColor(menuTheme.selectorItemTitle);
        tft_->setCursorInPixel(1 * Font_Large.stepX, PRESET_LOAD_PRESET_Y);
        tft_->printSmallChars("d - preset");
        break;
    case MENU_PRESET_SAVE_ENTER_NAME:
        tft_->setCursorInPixel(1 * Font_Large.stepX, 6 * Font_Large.stepY + 6);
        tft_->printSmallChars("    save in file");
        tft_->setCursorInPixel(1 * Font_Large.stepX, 8 * Font_Large.stepY + 6);
        tft_->printSmallChars("a - move    d - change char");
        break;
    case MENU_MIXER_SAVE_ENTER_NAME:
        tft_->setCursorInPixel(1 * Font_Large.stepX, 6 * Font_Large.stepY + 6);
        tft_->printSmallChars("    save in mixer file");
        tft_->setCursorInPixel(1 * Font_Large.stepX, 8 * Font_Large.stepY + 6);
        tft_->printSmallChars("a - move    d - change char");
        break;
    case MENU_SEQUENCER_SAVE_ENTER_NAME:
        tft_->setCursorInPixel(1 * Font_Large.stepX, 6 * Font_Large.stepY + 6);
        tft_->printSmallChars("    save in sequence file");
        tft_->setCursorInPixel(1 * Font_Large.stepX, 8 * Font_Large.stepY + 6);
        tft_->printSmallChars("a - move    d - change char");
        break;
    case MENU_PRESET_RANDOMIZER:
        tft_->setCharBackgroundColor(menuTheme.screenBackground);
        tft_->setCharColor(menuTheme.selectorItemTitle);
        tft_->setCursor(1, 7);
        tft_->print("Operator  Envelope");
        tft_->setCursor(1, 9);
        tft_->print("Indices   Modulation");
        break;
    case MENU_SD_CREATE_PRESET_FILE:
        tft_->setCursorInPixel(1 * Font_Large.stepX, 7 * Font_Large.stepY + 6);
        tft_->printSmallChars("    Create preset bank");
        tft_->setCursorInPixel(1 * Font_Large.stepX, 8 * Font_Large.stepY + 6);
        tft_->printSmallChars("a - move    d - change char");
        break;
    case MENU_SD_CREATE_MIXER_FILE:
        tft_->setCursorInPixel(1 * Font_Large.stepX, 7 * Font_Large.stepY + 6);
        tft_->printSmallChars("    Create mixer bank");
        tft_->setCursorInPixel(1 * Font_Large.stepX, 8 * Font_Large.stepY + 6);
        tft_->printSmallChars("a - move    d - change char");
        break;
    case MENU_SD_CREATE_SEQUENCE_FILE:
        tft_->setCursorInPixel(1 * Font_Large.stepX, 7 * Font_Large.stepY + 6);
        tft_->printSmallChars("    Create sequence file");
        tft_->setCursorInPixel(1 * Font_Large.stepX, 8 * Font_Large.stepY + 6);
        tft_->printSmallChars("a - move    d - change char");
        break;
    case MENU_SD_RENAME_MIXER_ENTER_NAME:
    case MENU_SD_RENAME_PRESET_ENTER_NAME:
    case MENU_SD_RENAME_SEQUENCE_ENTER_NAME:
        tft_->setCursorInPixel(1 * Font_Large.stepX, 8 * Font_Large.stepY + 6);
        tft_->printSmallChars("a - move    d - change char");
        break;
    default:
        break;
    }
}

void ScreenMenu::newMenuSelect(FullState* fullState) {

    const MenuState menuState = fullState->currentMenuItem->menuState;
    if (menuState != MENU_CONFIG_SETTINGS && !isStatusMenuState(menuState)) {
        displayPatchEngine(0, false, 10 * Font_Large.stepY);
    }

    switch (fullState->currentMenuItem->menuState) {
    case MENU_PRESET_LOAD_SELECT_DX7_BANK:
        displayBankSelect(fullState->dx7BankNumber, (fullState->preenFMBank->fileType != FILE_EMPTY), fullState->preenFMBank->name,
                          PRESET_LOAD_BANK_Y + PRESET_NAME_VALUE_DY);
        if (fullState->preenFMBank->fileType != FILE_EMPTY) {
            displayPatchSelect(fullState->dx7PresetNumber, synthState_->getTimbre(synthState_->getCurrentTimbre())->getPresetName(),
                               PRESET_LOAD_PRESET_Y + PRESET_NAME_VALUE_DY);
        } else {
            displayPatchSelect(0, 0, PRESET_LOAD_PRESET_Y + PRESET_NAME_VALUE_DY);
        }
        displayPatchEngine(0, false, PRESET_LOAD_PRESET_Y + PRESET_NAME_VALUE_DY + PRESET_VALUE_ENGINE_DY);
        break;
    case MENU_PRESET_LOAD_SELECT: {
        displayBankSelect(fullState->preenFMBankNumber, (fullState->preenFMBank->fileType != FILE_EMPTY), fullState->preenFMBank->name,
                          PRESET_LOAD_BANK_Y + PRESET_NAME_VALUE_DY);
        if (fullState->preenFMBank->fileType != FILE_EMPTY) {
            // Read the slot itself: a preset refused by loadPreset() never
            // reaches PatchBank::loadPatch, so its "last magic" would be stale.
            uint32_t magic = 0;
            bool magicValid = storage_->getPatchBank()->loadPatchMagic(fullState->preenFMBank, fullState->preenFMPresetNumber, magic);
            const PresetMagicInfo* info = magicValid ? presetMagicInfo(magic) : nullptr;
            const bool used = info != nullptr && !synthState_->canSelectEngine(info->engine, synthState_->getCurrentTimbre());
            const char* presetName = "Not supported";
            if (info != nullptr) {
                presetName = used ? "Already used"
                                  : storage_->getPatchBank()->loadPatchName(fullState->preenFMBank, fullState->preenFMPresetNumber, magic);
            }
            displayPatchSelect(fullState->preenFMPresetNumber, presetName, PRESET_LOAD_PRESET_Y + PRESET_NAME_VALUE_DY);
            displayPatchEngine(magic, magicValid, PRESET_LOAD_PRESET_Y + PRESET_NAME_VALUE_DY + PRESET_VALUE_ENGINE_DY);
        } else {
            displayPatchSelect(0, 0, PRESET_LOAD_PRESET_Y + PRESET_NAME_VALUE_DY);
            displayPatchEngine(0, false, PRESET_LOAD_PRESET_Y + PRESET_NAME_VALUE_DY + PRESET_VALUE_ENGINE_DY);
        }
        break;
    }
    case MENU_MIXER_LOAD_SELECT:
    case MENU_MIXER_SAVE_SELECT:
        displayBankSelect(fullState->preenFMMixerNumber, (fullState->preenFMMixer->fileType != FILE_EMPTY), fullState->preenFMMixer->name,
                          7 * Font_Large.stepY);
        if (fullState->preenFMMixer->fileType != FILE_EMPTY) {
            displayPatchSelect(fullState->preenFMMixerPresetNumber,
                               storage_->getMixerBank()->loadMixerName(fullState->preenFMMixer, fullState->preenFMMixerPresetNumber),
                               9 * Font_Large.stepY);
        } else {
            displayPatchSelect(0, 0, 9 * Font_Large.stepY);
        }
        break;
    case MENU_ERROR:
    case MENU_CANCEL:
    case MENU_IN_PROGRESS:
    case MENU_DONE: {
        displayStatusPopup(fullState->currentMenuItem);
        break;
    }
    case MENU_PRESET_SAVE_SELECT: {
        displayBankSelect(fullState->preenFMBankNumber, (fullState->preenFMBank->fileType != FILE_EMPTY), fullState->preenFMBank->name,
                          7 * Font_Large.stepY);
        if (fullState->preenFMBank->fileType != FILE_EMPTY) {
            uint32_t magic = 0;
            bool magicValid = storage_->getPatchBank()->loadPatchMagic(fullState->preenFMBank, fullState->preenFMPresetNumber, magic);
            bool known = magicValid && presetMagicInfo(magic) != nullptr;
            displayPatchSelect(fullState->preenFMPresetNumber, known ? storage_->getPatchBank()->loadPatchName(
                                                                           fullState->preenFMBank, fullState->preenFMPresetNumber, magic)
                                                                     : "Not supported",
                               9 * Font_Large.stepY);
            displayPatchEngine(magic, magicValid, 10 * Font_Large.stepY);
        } else {
            displayPatchSelect(0, 0, 9 * Font_Large.stepY);
            displayPatchEngine(0, false, 10 * Font_Large.stepY);
        }
        break;
    }
    case MENU_SEQUENCER_SAVE_SELECT:
        displayBankSelect(fullState->preenFMSeqBankNumber, (fullState->preenFMSequence->fileType == FILE_OK),
                          fullState->preenFMSequence->name, 7 * Font_Large.stepY);
        if (fullState->preenFMSequence->fileType == FILE_OK) {
            displayPatchSelect(fullState->preenFMSeqSequencerNumber, storage_->getSequenceBank()->loadSequenceName(
                                                                         fullState->preenFMSequence, fullState->preenFMSeqSequencerNumber),
                               9 * Font_Large.stepY);
        } else {
            displayPatchSelect(0, 0, 9 * Font_Large.stepY);
        }
        break;
    case MENU_SEQUENCER_LOAD_SELECT:
        displayBankSelect(fullState->preenFMSeqBankNumber, (fullState->preenFMSequence->fileType != FILE_EMPTY),
                          fullState->preenFMSequence->name, 7 * Font_Large.stepY);
        if (fullState->preenFMSequence->fileType != FILE_EMPTY) {
            displayPatchSelect(fullState->preenFMSeqSequencerNumber, storage_->getSequenceBank()->loadSequenceName(
                                                                         fullState->preenFMSequence, fullState->preenFMSeqSequencerNumber),
                               9 * Font_Large.stepY);
        } else {
            displayPatchSelect(0, 0, 9 * Font_Large.stepY);
        }
        break;

    case MENU_SD_CREATE_PRESET_FILE:
    case MENU_SD_CREATE_MIXER_FILE:
    case MENU_SD_CREATE_SEQUENCE_FILE:
    case MENU_SD_RENAME_MIXER_ENTER_NAME:
    case MENU_SD_RENAME_SEQUENCE_ENTER_NAME:
    case MENU_SD_RENAME_PRESET_ENTER_NAME:
    case MENU_MIXER_SAVE_ENTER_NAME:
    case MENU_PRESET_SAVE_ENTER_NAME:
    case MENU_SEQUENCER_SAVE_ENTER_NAME:
        nameEditor_.drawName(tft_);
        break;
    case MENU_PRESET_RANDOMIZER:
        tft_->setCharBackgroundColor(menuTheme.screenBackground);
        tft_->setCharColor(menuTheme.selectorItemPreset);
        tft_->setCursor(3, 8);
        tft_->print(otherRandomizer[(int)fullState->randomizer.Oper]);
        tft_->setCursor(13, 8);
        tft_->print(enveloppeRandomizer[(int)fullState->randomizer.EnvT]);
        tft_->setCursor(3, 10);
        tft_->print(otherRandomizer[(int)fullState->randomizer.IM]);
        tft_->setCursor(13, 10);
        tft_->print(otherRandomizer[(int)fullState->randomizer.Modl]);
        break;
    case MENU_CONFIG_SETTINGS: {
        uint16_t sel = fullState->menuSelect;
        if (sel > MIDICONFIG_SIZE) {
            sel = MIDICONFIG_SIZE;
        }
        fullState->menuSelect = sel;

        const uint8_t maxOffset = (MIDICONFIG_SIZE + 1 > CONFIG_VISIBLE_ROWS) ? (uint8_t)(MIDICONFIG_SIZE + 1 - CONFIG_VISIBLE_ROWS) : 0;
        if (sel < configScrollOffset_) {
            configScrollOffset_ = (uint8_t)sel;
        } else if (sel >= configScrollOffset_ + CONFIG_VISIBLE_ROWS) {
            configScrollOffset_ = (uint8_t)(sel - CONFIG_VISIBLE_ROWS + 1);
        }
        if (configScrollOffset_ > maxOffset) {
            configScrollOffset_ = maxOffset;
        }

        const bool entry = (configPrevSelect_ == 0xFF);
        const bool offsetChanged = (configScrollOffset_ != configPrevOffset_);
        const bool selChanged = (sel != configPrevSelect_);
        const int value = configDisplayValue((uint8_t)sel);
        const bool valueChanged = (value != (int)configPrevValue_);

        if (entry || offsetChanged) {
            configPendingClear_ = true;
            configPendingRows_ = 0x7F;
            configPendingValue_ = true;
        } else {
            if (selChanged) {
                int oldRow = (int)configPrevSelect_ - (int)configScrollOffset_;
                int newRow = (int)sel - (int)configScrollOffset_;
                if (oldRow >= 0 && oldRow < CONFIG_VISIBLE_ROWS) {
                    configPendingRows_ |= (uint8_t)(1 << oldRow);
                }
                if (newRow >= 0 && newRow < CONFIG_VISIBLE_ROWS) {
                    configPendingRows_ |= (uint8_t)(1 << newRow);
                }
                configPendingValue_ = true;
            }
            if (valueChanged) {
                int row = (int)sel - (int)configScrollOffset_;
                if (row >= 0 && row < CONFIG_VISIBLE_ROWS) {
                    configPendingRows_ |= (uint8_t)(1 << row);
                }
                configPendingValue_ = true;
            }
        }

        configPrevSelect_ = (uint8_t)sel;
        configPrevOffset_ = configScrollOffset_;
        configPrevValue_ = (uint8_t)configDisplayValue((uint8_t)sel);

        requestConfigRefresh();
        break;
    }

    case MENU_SD_RENAME_PRESET_SELECT_FILE:
        displayBankSelect(fullState->preenFMBankNumber, (fullState->preenFMBank->fileType != FILE_EMPTY), fullState->preenFMBank->name,
                          7 * Font_Large.stepY);
        break;
    case MENU_SD_RENAME_MIXER_SELECT_FILE:
        displayBankSelect(fullState->preenFMMixerNumber, (fullState->preenFMMixer->fileType != FILE_EMPTY), fullState->preenFMMixer->name,
                          7 * Font_Large.stepY);
        break;
    case MENU_SD_RENAME_SEQUENCE_SELECT_FILE:
        displayBankSelect(fullState->preenFMSeqBankNumber, (fullState->preenFMSequence->fileType != FILE_EMPTY),
                          fullState->preenFMSequence->name, 7 * Font_Large.stepY);
        break;
    default:
        break;
    }
}

void ScreenMenu::menuBack(const MenuItem* oldMenuItem, FullState* fullState) {

    int y = menuStateRow_ * Font_Large.stepY;
    tft_->fillArea(0, y, 240, 260 - y, menuTheme.screenBackground);

    menuStateRow_--;

    displayMenuState(fullState);
    newMenuSelect(fullState);
}

void ScreenMenu::displayBankSelect(int bankNumber, bool usable, const char* name, int y) {

    bankNumber++;

    tft_->setCharBackgroundColor(menuTheme.screenBackground);
    tft_->setCharColor(usable ? menuTheme.selectorFilePreset : menuTheme.selectorFilePresetDisabled);
    tft_->setCursorInPixel(0, y);
    if (bankNumber < 100) {
        tft_->print(' ');
    }
    if (bankNumber < 10) {
        tft_->print(' ');
    }
    tft_->print(bankNumber);
    tft_->print(' ');
    tft_->print(name);
    tft_->printSpaceTillEndOfLine();
}

void ScreenMenu::displayPatchSelect(int presetNumber, const char* name, int y) {
    presetNumber++;

    if (name != 0) {
        tft_->setCharBackgroundColor(menuTheme.screenBackground);
        tft_->setCharColor(menuTheme.selectorItemPreset);
        tft_->setCursorInPixel(0, y);
        if (presetNumber < 100) {
            tft_->print(' ');
        }
        if (presetNumber < 10) {
            tft_->print(' ');
        }
        tft_->print(presetNumber);
        tft_->print(' ');
        tft_->print(name);
        tft_->printSpaceTillEndOfLine();
    } else {
        tft_->fillArea(0, y, 240, Font_Large.stepY, menuTheme.screenBackground);
    }
}

void ScreenMenu::displayPatchEngine(uint32_t magic, bool valid, int y) {
    tft_->fillArea(0, y, 240, Font_Large.stepY, menuTheme.screenBackground);

    if (!valid) {
        return;
    }

    tft_->setCharBackgroundColor(menuTheme.screenBackground);
    tft_->setCharColor(menuTheme.selectorItemHelp);
    tft_->setCursorInPixel(4 * Font_Large.stepX, y);
    const char* engineName = presetEngineName(magic);
    tft_->print(engineName != nullptr ? engineName : "Unknown");
}

// Transient page message, drawn like the editor/sequencer popups (coloured
// frame, theme background inside) and centred on the whole screen. A message
// that does not fit on one line is cut at its last space and the tail is
// centred on a second line.
void ScreenMenu::displayStatusPopup(const MenuItem* item) {
    const bool isError = item->menuState == MENU_ERROR || item->menuState == MENU_CANCEL;
    const TFT_COLOR color = isError ? menuTheme.statusError : menuTheme.statusInfo;

    const char* message = item->name;
    if (statusMessage_ != nullptr && (item->menuState == MENU_DONE || item->menuState == MENU_ERROR)) {
        message = statusMessage_;
    }

    char text[48];
    int length = 0;
    while (message[length] != '\0' && length < (int)sizeof(text) - 1) {
        text[length] = message[length];
        length++;
    }
    text[length] = '\0';

    const int maxChars = (STATUS_POPUP_MAX_W - 2 * STATUS_POPUP_TEXT_PAD - STATUS_POPUP_GLYPH_PAD) / Font_Large.stepX;
    int firstLength = length;
    int secondStart = -1;
    while (firstLength > maxChars) {
        if (secondStart >= 0) {
            // Undo the previous cut so the two tails join again.
            text[firstLength] = ' ';
        }
        int space = firstLength;
        while (space > 0 && text[space - 1] != ' ') {
            space--;
        }
        if (space <= 1) {
            // Single word too wide for the box: cut it.
            text[maxChars] = '\0';
            firstLength = maxChars;
            break;
        }
        text[space - 1] = '\0';
        secondStart = space;
        firstLength = space - 1;
    }
    if (secondStart >= 0 && length - secondStart > maxChars) {
        text[secondStart + maxChars] = '\0';
    }

    const int line1W = firstLength * Font_Large.stepX + STATUS_POPUP_GLYPH_PAD;
    const int line2W = secondStart >= 0 ? getLength(&text[secondStart]) * Font_Large.stepX + STATUS_POPUP_GLYPH_PAD : 0;
    const int nLines = secondStart >= 0 ? 2 : 1;
    const int textW = line1W > line2W ? line1W : line2W;
    const int textH = nLines * Font_Large.stepY;

    int w = textW + 2 * STATUS_POPUP_TEXT_PAD;
    if (w < STATUS_POPUP_MIN_W) {
        w = STATUS_POPUP_MIN_W;
    } else if (w > STATUS_POPUP_MAX_W) {
        w = STATUS_POPUP_MAX_W;
    }
    const int h = textH + 2 * STATUS_POPUP_TEXT_PAD + 8;
    const int x = (TFT_WIDTH - w) / 2;
    const int y = (TFT_HEIGHT - h) / 2;

    tft_->fillArea(x, y, w, h, color);
    tft_->fillArea(x + 2, y + 2, w - 4, h - 4, menuTheme.screenBackground);
    statusPopupValid_ = true;
    statusPopupX_ = x;
    statusPopupY_ = y;
    statusPopupW_ = w;
    statusPopupH_ = h;
    tft_->setCharBackgroundColor(menuTheme.screenBackground);
    tft_->setCharColor(color);

    const int textY = y + (h - textH) / 2;
    tft_->setCursorInPixel(x + (w - line1W) / 2, textY);
    tft_->print(text);
    if (secondStart >= 0) {
        tft_->setCursorInPixel(x + (w - line2W) / 2, textY + Font_Large.stepY);
        tft_->print(&text[secondStart]);
    }
}

bool ScreenMenu::configIsEditable(uint8_t index) {
    return index < MIDICONFIG_SIZE && midiConfig[index].maxValue > 1;
}

int ScreenMenu::configDisplayValue(uint8_t index) {
    return synthState_->fullState_.midiConfigValue[index];
}

void ScreenMenu::applyConfigSideEffects(uint8_t index) {
    if (index == MIDICONFIG_TFT_BACKLIGHT) {
        uint8_t tft_bl = synthState_->fullState_.midiConfigValue[MIDICONFIG_TFT_BACKLIGHT];
        TIM1->CCR2 = tft_bl < 10 ? 10 : tft_bl;
    } else if (index == MIDICONFIG_REVERB_PARAMS) {
        synthState_->configValueChanged();
    } else if (index == MIDICONFIG_RGB_LEDS) {
        leds.setRgb(synthState_->fullState_.midiConfigValue[MIDICONFIG_RGB_LEDS] != 0);
        synthState_->updateInstrumentLeds();
    }
}

void ScreenMenu::handleConfigButton(int currentTimbre, int button) {
    struct FullState* fullState = &synthState_->fullState_;

    switch (button) {
    case BUTTON_SWITCH_5: {
        const MenuItem* oldMenuItem = fullState->currentMenuItem;
        fullState->currentMenuItem = getMenuBack(currentTimbre);
        updatePreviousChoice(fullState->currentMenuItem->menuState);
        synthState_->propagateMenuBack(oldMenuItem);
        break;
    }
    case BUTTON_SWITCH_6: {
        storage_->getConfigurationFile()->saveConfig(fullState->midiConfigValue);
        // Same temporary "Done" page as the other save actions; slowTick()
        // leaves the menu afterwards.
        statusMessage_ = statusDoneMessage(MENU_CONFIG_SETTINGS);
        fullState->temporaryReturnState = LAST_MENU;
        fullState->currentMenuItem = MenuItemUtil::getMenuItem(MENU_DONE);
        synthState_->propagateNewMenuState();
        synthState_->propagateNewMenuSelect();
        break;
    }
    default:
        break;
    }
}

void ScreenMenu::resetConfigPage() {
    configScrollOffset_ = 0;
    configPrevSelect_ = 0xFF;
    configPrevOffset_ = 0;
    configPrevValue_ = 0;
    configPendingClear_ = false;
    configPendingRows_ = 0;
    configPendingValue_ = false;
}

void ScreenMenu::requestConfigRefresh() {
    if (refreshStatusP_ != nullptr && *refreshStatusP_ == 0) {
        *refreshStatusP_ = 6;
    }
}

void ScreenMenu::drawConfigRowTitle(uint8_t row) {
    int y = CONFIG_LIST_Y + row * CONFIG_ROW_H;
    tft_->fillArea(0, y, 240, CONFIG_ROW_H, menuTheme.screenBackground);

    int item = configScrollOffset_ + row;
    if (item > MIDICONFIG_SIZE) {
        return;
    }

    bool selected = (item == synthState_->fullState_.menuSelect);
    tft_->setCharBackgroundColor(menuTheme.screenBackground);
    tft_->setCharColor(selected ? menuTheme.configRowTitleSelected : menuTheme.configRowTitle);
    tft_->setCursorInPixel(2, y);
    tft_->print(midiConfig[item].title);
}

void ScreenMenu::drawConfigRowValue(uint8_t row) {
    int y = CONFIG_LIST_Y + row * CONFIG_ROW_H;
    int item = configScrollOffset_ + row;
    if (item > MIDICONFIG_SIZE) {
        return;
    }

    int value = configDisplayValue((uint8_t)item);
    const char* valueName = midiConfig[item].valueName != nullptr ? midiConfig[item].valueName[value] : nullptr;

    int length;
    if (valueName != nullptr) {
        length = getLength(valueName);
    } else {
        length = 1;
        int v = value;
        while (v >= 10) {
            v /= 10;
            length++;
        }
    }

    int x = 240 - 2 - length * Font_Small.stepX;
    if (x < 0) {
        x = 0;
    }

    bool selected = (item == synthState_->fullState_.menuSelect);
    tft_->setCharBackgroundColor(menuTheme.screenBackground);
    tft_->setCharColor(selected ? menuTheme.configRowValueSelected : menuTheme.configRowValue);
    tft_->setCursorInPixel(x, y + 5);
    if (valueName != nullptr) {
        tft_->printSmallChars(valueName);
    } else {
        tft_->printSmallChar(value);
    }
}

void ScreenMenu::drawConfigValueLine() {
    tft_->fillArea(0, CONFIG_VALUE_AREA_Y, 240, CONFIG_VALUE_AREA_H, menuTheme.screenBackground);

    int item = synthState_->fullState_.menuSelect;
    if (item > MIDICONFIG_SIZE) {
        return;
    }

    tft_->setCharBackgroundColor(menuTheme.screenBackground);

    tft_->setCharColor(menuTheme.configValueTitle);
    int titleLength = getLength(midiConfig[item].title);
    int titleX = (240 - titleLength * Font_Small.stepX) / 2;
    if (titleX < 0) {
        titleX = 0;
    }
    tft_->setCursorInPixel(titleX, CONFIG_TITLE_Y);
    tft_->printSmallChars(midiConfig[item].title);

    int value = configDisplayValue((uint8_t)item);
    const char* valueName = midiConfig[item].valueName != nullptr ? midiConfig[item].valueName[value] : nullptr;
    tft_->setCharColor(menuTheme.configValue);

    if (valueName != nullptr) {
        int length = getLength(valueName);
        int x = (240 - length * Font_Large.stepX) / 2;
        if (x < 0) {
            x = 0;
        }
        tft_->setCursorInPixel(x, CONFIG_VALUE_Y);
        tft_->print(valueName);
    } else {
        int length = 1;
        int v = value;
        while (v >= 10) {
            v /= 10;
            length++;
        }
        int x = (240 - length * Font_Large.stepX) / 2;
        tft_->setCursorInPixel(x, CONFIG_VALUE_Y);
        tft_->print(value);
    }

    drawConfigEncoderHints();
}

void ScreenMenu::drawConfigEncoderHints() {
    const int y = CONFIG_LIST_Y - Font_Small.stepY - 4;
    tft_->setCharBackgroundColor(menuTheme.screenBackground);
    tft_->setCharColor(menuTheme.configEncoderHint);

    tft_->setCursorInPixel(4, y);
    tft_->printSmallChars("enc 1");

    const char* encValue = "enc 2/4";
    int x = 236 - getLength(encValue) * Font_Small.stepX;
    tft_->setCursorInPixel(x, y);
    tft_->printSmallChars(encValue);
}

void ScreenMenu::printScalaFrequency(float value) {
    int integer = (int)(value + .0005f);
    tft_->print(integer);
    tft_->print('.');
    value -= integer;
    tft_->print((int)(value * 10 + .0005f));
}

void ScreenMenu::setPreviousSynthMode(int synthModeBeforeMenu) {
    previousSynthMode_ = synthModeBeforeMenu;
    // The screen is cleared on entry, so no popup is left to erase.
    statusPopupValid_ = false;
}
