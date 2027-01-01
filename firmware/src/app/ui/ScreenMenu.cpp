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

#include <string.h>
#include "ScreenMenu.h"
#include "FirmwareTftDisplay.h"
#include "PersistenceMagic.h"
#include "PreenFMFileType.h"
#include "PresetNames.h"
#include "Sequencer.h"
#include "SynthEngineFactory.h"
#include "SynthState.h"
#include "TftDisplay.h"
#include "Timbre.h"
#include "leds.h"
#include "preenfm3.h"
#include "version.h"

extern int getLength(const char* str);
extern Sequencer sequencer;

struct TimbreBackup {
    SynthEngineType engine;
    uint32_t magic;
    uint32_t size;
    uint8_t blob[ALIGNED_PATCH_SIZE - 5];
    uint8_t voices;
};

static TimbreBackup backupTimbre_ __attribute__((section(".ram_d3"), aligned(4)));

const char* enveloppeRandomizer[] = {" -- ", "perc", "pad ", "rand"};
const char* otherRandomizer[] = {" -- ", "soft", "medi", "high"};

// Random page: the boxes are at the place of their encoder.
#define RANDOM_BOX_X 2
#define RANDOM_BOX_Y 102
#define RANDOM_BOX_W 76
#define RANDOM_BOX_H 60
#define RANDOM_BOX_DX 80
#define RANDOM_BOX_DY 64
#define RANDOM_BOXES 5
#define RANDOM_MESSAGE_Y 245

static const uint8_t randomBoxEncoder[RANDOM_BOXES] = {0, 1, 3, 4, 5};

static int randomBoxX(int box) {
    return RANDOM_BOX_X + (randomBoxEncoder[box] % 3) * RANDOM_BOX_DX;
}

static int randomBoxY(int box) {
    return RANDOM_BOX_Y + (randomBoxEncoder[box] / 3) * RANDOM_BOX_DY;
}

// Config page: one group of settings at a time, one line per setting.
#define CONFIG_AREA_Y       52
#define CONFIG_AREA_H       216
#define CONFIG_HINT_Y       56
#define CONFIG_LIST_Y       72
#define CONFIG_ROW_H        26
#define CONFIG_VALUE_X      150
#define CONFIG_VISIBLE_ROWS 7
#define CONFIG_GROUPS       4

static const char* const configGroupName[CONFIG_GROUPS] = {"MIDI", "Audio", "Control", "Other"};
// First setting of each group. The last one also holds the firmware version.
static const uint8_t configGroupStart[CONFIG_GROUPS + 1] = {MIDICONFIG_USB, MIDICONFIG_USB_AUDIO, MIDICONFIG_ENCODER,
                                                            MIDICONFIG_TFT_BACKLIGHT, MIDICONFIG_SIZE + 1};

static int configGroupOf(int item) {
    int group = 0;
    while (group < CONFIG_GROUPS - 1 && item >= configGroupStart[group + 1]) {
        group++;
    }
    return group;
}

// Temporary status pages (Done / Canceled / Wait / Error) are drawn only by
// newMenuSelect(), as a centred popup: no breadcrumb, and they must not clear
// the previous page's preset/engine lines.
static bool isBlankName(const char* name) {
    while (*name == ' ') {
        name++;
    }
    return *name == 0;
}

// The name a new bank gives its slots: "Mix 05", "Seq 12".
static bool isNumberedName(const char* name, const char* prefix, int number) {
    return strncmp(name, prefix, 4) == 0 && name[4] == '0' + number / 10 && name[5] == '0' + number % 10 && isBlankName(name + 6);
}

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
    case MENU_SEQUENCER_NEW:
        return "New sequence";
    case MENU_PRESET_RANDOM_NAME:
        return "Preset renamed";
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

// Menu body, between the header and the buttons.
#define MENU_BODY_Y            22
#define MENU_BODY_H            248
#define MENU_PATH_Y            30
#define MENU_VERSION_X         54
#define MENU_CONTEXT_Y         29 // Preset pages: the instrument, above the path
#define MENU_PATH_MAX_CHARS    23
#define MENU_LIST_Y            69
#define MENU_LIST_PITCH        39

// Load and save pages: a small label, then a box holding the value. The engine
// name sits under the preset name, inside the same box.
#define PRESET_LOAD_BANK_Y     102
#define PRESET_LOAD_PRESET_Y   164
#define PRESET_VALUE_ENGINE_DY 18
#define SELECT_BOX_PAD         4
#define SELECT_BOX_X           8
#define SELECT_BOX_W           224
#define SELECT_NUMBER_X        12
#define SELECT_LABEL_DY        22
#define SELECT_HINT_Y          222
#define SELECT_NAME_X          48
#define SELECT_NAME_CHARS      18

// Name entry page: the slot being written, above the keyboard of NameEditor.
#define NAME_SLOT_Y            51
// Under it with the presets: the name of the instrument takes one more line.
#define NAME_PRESET_SLOT_Y     248
// Random > Name: the name in a box.
#define NAME_BOX_Y             124
#define NAME_TEXT_Y            132
#define NAME_HELP_Y            180

// Confirm page: a framed question.
#define CONFIRM_BOX_Y          86
#define CONFIRM_BOX_H          120

struct MenuTheme {
    // Page chrome
    TFT_COLOR screenBackground = COLOR_BLACK;
    TFT_COLOR headerVersion = COLOR_GRAY_LIGHT;
    TFT_COLOR debugText = COLOR_RED;

    // Breadcrumb / generic hints
    TFT_COLOR menuTitle = COLOR_WHITE;
    TFT_COLOR menuValue = COLOR_YELLOW;
    TFT_COLOR menuHint = COLOR_GRAY;

    // Status message
    TFT_COLOR statusError = COLOR_RED;
    TFT_COLOR statusInfo = COLOR_YELLOW;

    // Bank / preset / sequence selector
    TFT_COLOR selectorFilePreset = COLOR_WHITE;
    TFT_COLOR selectorFilePresetDisabled = COLOR_GRAY;
    TFT_COLOR selectorItemTitle = COLOR_GRAY;
    TFT_COLOR selectorItemPreset = COLOR_WHITE;
    TFT_COLOR selectorItemHelp = COLOR_GRAY_LIGHT;
    TFT_COLOR selectorBox = COLOR_BLUE_VERY_DARK;
    TFT_COLOR selectorNumber = COLOR_GRAY_LIGHT;
    TFT_COLOR replaceWarning = COLOR_ORANGE;

    // List of choices
    TFT_COLOR listNumberBox = COLOR_RED_DARK;
    TFT_COLOR listName = COLOR_WHITE;
    TFT_COLOR listDescription = COLOR_GRAY;
    TFT_COLOR separator = COLOR_GRAY_DARK;

    // Text entry
    TFT_COLOR nameChar = COLOR_WHITE;
    TFT_COLOR nameBox = COLOR_BLUE_VERY_DARK;

    // Confirm box
    TFT_COLOR confirmFrame = COLOR_RED_DARK;
    TFT_COLOR confirmQuestion = COLOR_WHITE;
    TFT_COLOR confirmName = COLOR_YELLOW;
    TFT_COLOR confirmNote = COLOR_GRAY;

    // Last line of the boxes the encoders change
    TFT_COLOR boxEdge = COLOR_BLUE_EDGE;

    // Buttons
    TFT_COLOR buttonColor = COLOR_RED_LIGHT;
    TFT_COLOR confirmButtonText = COLOR_YELLOW;
    TFT_COLOR previousChoiceText = COLOR_GRAY_LIGHT;

    // Config rows
    TFT_COLOR configRowTitle = COLOR_GRAY;
    TFT_COLOR configRowTitleSelected = COLOR_YELLOW;
    TFT_COLOR configRowValue = COLOR_GRAY;
    TFT_COLOR configRowValueSelected = COLOR_WHITE;
    TFT_COLOR configValueBox = COLOR_BLUE_VERY_DARK;
    TFT_COLOR configEncoderHint = COLOR_RED;
};

static const MenuTheme menuTheme;

// A box, or its lower part, with the thin line at the bottom.
static void fillBoxBottom(TftDisplay* tft, int x, int y, int width, int height, TFT_COLOR color) {
    tft->fillArea(x, y, width, height - 1, color);
    tft->fillArea(x, y + height - 1, width, 1, menuTheme.boxEdge);
}

static const char* menuDescription(MenuState state) {
    switch (state) {
    case MENU_MIXER:
        return "Load, save, boot mix";
    case MENU_PRESET:
        return "Sounds of one instrument";
    case MENU_SEQUENCER:
        return "Load, save, boot, new";
    case MENU_SD:
        return "Create, rename";
    case MENU_CONFIG_SETTINGS:
        return "MIDI, audio, screen";
    case MENU_MIXER_LOAD_SELECT:
        return "Load a mix";
    case MENU_MIXER_SAVE_SELECT:
        return "Save the current mix";
    case MENU_DEFAULT_MIXER:
        return "Mix loaded at startup";
    case MENU_PRESET_LOAD_SELECT:
        return "From a preenFM bank";
    case MENU_PRESET_SAVE_SELECT:
        return "To a bank slot";
    case MENU_PRESET_LOAD_SELECT_DX7_BANK:
        return "Load a DX7 voice";
    case MENU_PRESET_RANDOM:
        return "A sound or a name";
    case MENU_PRESET_RANDOMIZER:
        return "Randomize the sound";
    case MENU_PRESET_RANDOM_NAME:
        return "Suggest a name";
    case MENU_PRESET_NEW:
        return "Start from scratch";
    case MENU_SEQUENCER_LOAD_SELECT:
        return "Load a sequence";
    case MENU_SEQUENCER_SAVE_SELECT:
        return "Save the sequence";
    case MENU_SEQUENCER_NEW:
        return "Clear all sequences";
    case MENU_DEFAULT_SEQUENCER:
        return "Seq loaded at startup";
    case MENU_DEFAULT_MIXER_LOAD:
        return "Back to the startup mix";
    case MENU_DEFAULT_MIXER_SAVE:
        return "Keep this mix for startup";
    case MENU_DEFAULT_MIXER_DELETE:
        return "Forget the startup mix";
    case MENU_DEFAULT_SEQUENCER_LOAD:
        return "Back to the startup seq";
    case MENU_DEFAULT_SEQUENCER_SAVE:
        return "Keep this seq for startup";
    case MENU_DEFAULT_SEQUENCER_DELETE:
        return "Forget the startup seq";
    case MENU_SD_CREATE:
        return "New bank file";
    case MENU_SD_RENAME:
        return "Rename a bank file";
    case MENU_SD_CREATE_MIXER_FILE:
    case MENU_SD_RENAME_MIXER_SELECT_FILE:
        return "Mixer bank";
    case MENU_SD_CREATE_PRESET_FILE:
    case MENU_SD_RENAME_PRESET_SELECT_FILE:
        return "Preset bank";
    case MENU_SD_CREATE_SEQUENCE_FILE:
    case MENU_SD_RENAME_SEQUENCE_SELECT_FILE:
        return "Sequence file";
    default:
        return "";
    }
}

static bool isPresetMenuState(MenuState state) {
    switch (state) {
    case MENU_PRESET:
    case MENU_PRESET_LOAD_SELECT:
    case MENU_PRESET_LOAD_SELECT_DX7_BANK:
    case MENU_PRESET_SAVE_SELECT:
    case MENU_PRESET_SAVE_ENTER_NAME:
    case MENU_PRESET_RANDOM:
    case MENU_PRESET_RANDOMIZER:
    case MENU_PRESET_RANDOM_NAME:
    case MENU_PRESET_NEW:
        return true;
    default:
        return false;
    }
}

// Above the path: the number of the current instrument on its colour, its preset
// name and its engine. Filled around the texts only, not to flicker.
static void drawMenuContext(TftDisplay* tft, SynthState* synthState) {
    if (!isPresetMenuState(synthState->fullState_.currentMenuItem->menuState)) {
        return;
    }
    const int timbre = synthState->getCurrentTimbre();
    const TFT_COLOR color = (TFT_COLOR)(COLOR_INSTRUMENT_1 + timbre);
    const TFT_COLOR background = menuTheme.screenBackground;
    const char* name = synthState->getTimbre(timbre)->getPresetName();
    int length = 0;
    while (length < 12 && name[length] != 0) {
        length++;
    }

    const int y = MENU_CONTEXT_Y;
    // The number block is 1 pixel larger than the text on every side, against
    // the left edge of the screen.
    const int boxX = 0;
    const int boxW = 18;
    const int digitX = boxX + (boxW - Font_Large.stepX) / 2;
    const int nameX = boxX + boxW + 6;
    const int nameEnd = nameX + length * Font_Large.stepX;
    const int engineEnd = 240 - 8;
    const int engineX = engineEnd - 4 * Font_Small.stepX;
    const int engineY = y + (Font_Large.height - Font_Small.height) / 2;

    tft->fillArea(boxX, y - 1, boxW, 1, color);
    tft->fillArea(boxX, y + Font_Large.height, boxW, 1, color);
    tft->fillArea(boxX, y, digitX - boxX, Font_Large.height, color);
    tft->fillArea(digitX + Font_Large.stepX, y, boxX + boxW - digitX - Font_Large.stepX, Font_Large.height, color);
    tft->fillArea(boxX + boxW, y, nameX - boxX - boxW, Font_Large.height, background);
    tft->fillArea(nameEnd, y, engineX - nameEnd, Font_Large.height, background);
    tft->fillArea(engineX, y, engineEnd - engineX, engineY - y, background);
    tft->fillArea(engineX, engineY + Font_Small.height, engineEnd - engineX, y + Font_Large.height - engineY - Font_Small.height,
                  background);
    tft->fillArea(engineEnd, y, 240 - engineEnd, Font_Large.height, background);

    tft->setCharBackgroundColor(color);
    tft->setCharColor(COLOR_BLACK);
    tft->setCursorInPixel(digitX, y);
    tft->print((char)('1' + timbre));
    tft->setCharBackgroundColor(background);
    tft->setCharColor(menuTheme.menuValue);
    tft->setCursorInPixel(nameX, y);
    for (int k = 0; k < length; k++) {
        tft->print(name[k]);
    }
    tft->setCharColor(COLOR_GREEN);
    tft->setCursorInPixel(engineX, engineY);
    tft->printSmallChars(SynthEngineFactory::getEngineDisplayName((SynthEngineType)synthState->mixerState_.instrumentState_[timbre].engine),
                         4);
}

// Second header line: where we are, such as "Preset > Load".
static void drawMenuPath(TftDisplay* tft, SynthState* synthState) {
    const MenuItem* item = synthState->fullState_.currentMenuItem;

    if (item->menuState == MAIN_MENU) {
        tft->setCharBackgroundColor(menuTheme.screenBackground);
        tft->setCharColor(menuTheme.menuTitle);
        tft->setCursorInPixel(4, MENU_PATH_Y);
        tft->print('>');
#ifdef DEBUG
        tft->setCharColor(menuTheme.debugText);
        tft->setCursorInPixel(196, 30);
        tft->printSmallChars("DEBUG");
#endif
        return;
    }

    // On the Preset pages the instrument takes the first line.
    const int pathY = isPresetMenuState(item->menuState) ? MENU_PATH_Y + 19 : MENU_PATH_Y;

    const char* parts[5];
    int count = 0;
    if (item->menuState == MENU_CONFIG_SETTINGS) {
        parts[count++] = configGroupName[configGroupOf(synthState->fullState_.menuSelect)];
        parts[count++] = item->name;
    } else {
        for (const MenuItem* m = item; m != nullptr && m->menuState != MAIN_MENU && count < 5;
             m = MenuItemUtil::getParentMenuItem(m->menuState)) {
            parts[count++] = m->name;
        }
    }

    // parts[] runs from the page back to the root: drop the root side until it fits.
    // The line starts with "> ".
    int length = 2;
    int shown = 0;
    while (shown < count) {
        const int next = length + getLength(parts[shown]) + (shown > 0 ? 3 : 0);
        if (next > MENU_PATH_MAX_CHARS) {
            break;
        }
        length = next;
        shown++;
    }

    tft->setCharBackgroundColor(menuTheme.screenBackground);
    tft->setCharColor(menuTheme.menuTitle);
    tft->setCursorInPixel(4, pathY);
    tft->print("> ");
    for (int k = shown - 1; k >= 0; k--) {
        tft->print(parts[k]);
        if (k > 0) {
            tft->print(" > ");
        }
    }
    const int end = 4 + length * Font_Large.stepX;
    tft->fillArea(end, pathY, 240 - end, Font_Large.height, menuTheme.screenBackground);
}

// Some engines have no randomizer.
static bool isMenuChoiceAvailable(SynthState* synthState, MenuState state) {
    if (state != MENU_PRESET_RANDOMIZER) {
        return true;
    }
    return synthState->getTimbre(synthState->getCurrentTimbre())->getRandomizerNames() != nullptr;
}

// One line of the list of choices, numbered like its button.
static void drawMenuListRow(TftDisplay* tft, const MenuItem* menu, int row, bool available) {
    const MenuItem* item = MenuItemUtil::getMenuItem(menu->subMenu[row]);
    const int y = MENU_LIST_Y + row * MENU_LIST_PITCH;

    tft->fillArea(0, y, 22, 34, menuTheme.listNumberBox);
    tft->setCharBackgroundColor(menuTheme.listNumberBox);
    tft->setCharColor(available ? menuTheme.listName : menuTheme.listDescription);
    tft->setCursorInPixel(6, y + 10);
    tft->print((char)('1' + row));

    tft->setCharBackgroundColor(menuTheme.screenBackground);
    tft->setCursorInPixel(32, y + 3);
    tft->print(item->name);
    tft->setCharColor(menuTheme.listDescription);
    tft->setCursorInPixel(32, y + 21);
    tft->printSmallChars(menuDescription(item->menuState));
    tft->fillArea(0, y + 36, 240, 1, menuTheme.separator);
    if (row == 0) {
        tft->fillArea(0, MENU_LIST_Y - 2, 240, 1, menuTheme.separator);
    }
}

static void drawSelectLabel(TftDisplay* tft, int boxTextY, const char* label) {
    tft->setCharBackgroundColor(menuTheme.screenBackground);
    tft->setCharColor(menuTheme.selectorItemTitle);
    tft->setCursorInPixel(4, boxTextY - SELECT_LABEL_DY);
    tft->printSmallChars(label);
}

static void drawSelectHint(TftDisplay* tft, const char* text, TFT_COLOR color) {
    tft->setCharBackgroundColor(menuTheme.screenBackground);
    tft->setCharColor(color);
    tft->setCursorInPixel((240 - getLength(text) * Font_Small.stepX) / 2, SELECT_HINT_Y);
    tft->printSmallChars(text);
}

static void drawCentred(TftDisplay* tft, int y, const char* text, TFT_COLOR color, bool large) {
    const int width = getLength(text) * (large ? Font_Large.stepX : Font_Small.stepX);
    tft->setCharBackgroundColor(menuTheme.screenBackground);
    tft->setCharColor(color);
    tft->setCursorInPixel((240 - width) / 2, y);
    if (large) {
        tft->print(text);
    } else {
        tft->printSmallChars(text);
    }
}

static void drawConfirmBox(TftDisplay* tft, const char* question, const char* name, const char* note1, const char* note2) {
    tft->fillArea(8, CONFIRM_BOX_Y, 224, CONFIRM_BOX_H, menuTheme.confirmFrame);
    tft->fillArea(10, CONFIRM_BOX_Y + 2, 220, CONFIRM_BOX_H - 4, menuTheme.screenBackground);
    drawCentred(tft, CONFIRM_BOX_Y + 18, question, menuTheme.confirmQuestion, true);
    if (name != nullptr) {
        drawCentred(tft, CONFIRM_BOX_Y + 50, name, menuTheme.confirmName, true);
    }
    drawCentred(tft, CONFIRM_BOX_Y + 80, note1, menuTheme.confirmNote, false);
    drawCentred(tft, CONFIRM_BOX_Y + 96, note2, menuTheme.confirmNote, false);
}

// The line around the keyboard, which NameEditor draws.
// `slot` is the number inside the file, or -1 when the page is about a file.
static void drawNamePage(TftDisplay* tft, const char* title, const char* file, const char* slotName, int slot,
                         int y = NAME_SLOT_Y) {
    tft->setCharBackgroundColor(menuTheme.screenBackground);
    tft->setCharColor(menuTheme.selectorItemTitle);
    tft->setCursorInPixel(8, y);
    tft->printSmallChars(title);
    if (file != nullptr) {
        tft->printSmallChar(' ');
        // Before a slot, without its extension: the line holds 29 characters.
        for (const char* c = file; *c != 0 && (slot < 0 || *c != '.'); c++) {
            tft->printSmallChar(*c);
        }
    }
    if (slot >= 0) {
        tft->printSmallChar(' ');
        tft->printSmallChars(slotName);
        tft->printSmallChar(' ');
        tft->printSmallChar(slot + 1);
    }
}

// A numbered name inside its box. Every pixel is written once, so turning an
// encoder does not flicker. closed is false when the box goes on below the name.
static void drawSelectBox(TftDisplay* tft, int y, int number, const char* name, bool stripExtension, TFT_COLOR color, bool closed) {
    tft->fillArea(SELECT_BOX_X, y - SELECT_BOX_PAD, SELECT_BOX_W, SELECT_BOX_PAD, menuTheme.selectorBox);
    if (closed) {
        fillBoxBottom(tft, SELECT_BOX_X, y + Font_Large.height, SELECT_BOX_W, SELECT_BOX_PAD, menuTheme.selectorBox);
    } else {
        tft->fillArea(SELECT_BOX_X, y + Font_Large.height, SELECT_BOX_W, SELECT_BOX_PAD, menuTheme.selectorBox);
    }
    if (name == nullptr) {
        tft->fillArea(SELECT_BOX_X, y, SELECT_BOX_W, Font_Large.height, menuTheme.selectorBox);
        return;
    }

    tft->fillArea(SELECT_BOX_X, y, SELECT_NUMBER_X - SELECT_BOX_X, Font_Large.height, menuTheme.selectorBox);
    tft->setCharBackgroundColor(menuTheme.selectorBox);
    tft->setCharColor(menuTheme.selectorNumber);
    tft->setCursorInPixel(SELECT_NUMBER_X, y);
    if (number < 100) {
        tft->print(' ');
    }
    if (number < 10) {
        tft->print(' ');
    }
    tft->print(number);
    tft->fillArea(SELECT_NUMBER_X + 3 * Font_Large.stepX, y, SELECT_NAME_X - SELECT_NUMBER_X - 3 * Font_Large.stepX, Font_Large.height, menuTheme.selectorBox);

    int length = getLength(name);
    if (stripExtension) {
        for (int k = length - 1; k > 0; k--) {
            if (name[k] == '.') {
                length = k;
                break;
            }
        }
    }
    tft->setCharColor(color);
    tft->setCursorInPixel(SELECT_NAME_X, y);
    for (int k = 0; k < SELECT_NAME_CHARS; k++) {
        tft->print(k < length ? name[k] : ' ');
    }
    const int end = SELECT_NAME_X + SELECT_NAME_CHARS * Font_Large.stepX;
    tft->fillArea(end, y, SELECT_BOX_X + SELECT_BOX_W - end, Font_Large.height, menuTheme.selectorBox);
}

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
    backupTimbre_.voices = synthState_->mixerState_.instrumentState_[timbre].numberOfVoices;
}

bool ScreenMenu::restoreTimbre(int timbre) {
    if (backupTimbre_.size == 0) {
        return false;
    }
    Timbre* t = synthState_->getTimbre(timbre);
    if (!t->loadStorageBlob(backupTimbre_.blob, backupTimbre_.size, backupTimbre_.engine, backupTimbre_.magic)) {
        return false;
    }
    MixerInstrumentState& instrument = synthState_->mixerState_.instrumentState_[timbre];
    instrument.engine = (uint8_t)t->getEngine();
    synthState_->propagateNewMixerValueFromExternal(timbre, MIXER_VALUE_NUMBER_OF_VOICES, (float)instrument.numberOfVoices,
                                                    (float)backupTimbre_.voices);
    return true;
}

void ScreenMenu::refreshMenuByStep(int currentTimbre, int refreshStatus) {

    // Config list is drawn one small chunk per step so that the 128-entry
    // TFT action queue never overflows.
    if (synthState_->fullState_.currentMenuItem->menuState == MENU_CONFIG_SETTINGS && refreshStatus >= 1 && refreshStatus <= 6) {
        if (configPendingClear_) {
            tft_->fillArea(0, CONFIG_AREA_Y, 240, CONFIG_AREA_H, menuTheme.screenBackground);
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
        tft_->drawHeader(menuTheme.buttonColor);
        tft_->setCursorInPixel(2, 2);
        tft_->print("MENU", menuTheme.buttonColor, COLOR_BUTTON);
        // In the header, clear of the CPU box: the body is redrawn on every page.
        tft_->setCharBackgroundColor(COLOR_BUTTON);
        tft_->setCharColor(menuTheme.headerVersion);
        tft_->setCursorInPixel(MENU_VERSION_X, 5);
        tft_->printSmallChars(PFM3_FIRMWARE_VERSION);
        break;
    case 6:
    case 5:
    case 4:
    case 3:
    case 2:
    case 1: {
        int button = 6 - refreshStatus;
        const MenuItem* menu = synthState_->fullState_.currentMenuItem;

        // The body is drawn along with the buttons, one piece per step.
        if (!isStatusMenuState(menu->menuState)) {
            if (button == 0) {
                drawMenuPath(tft_, synthState_);
                drawMenuContext(tft_, synthState_);
            }
            if (menu->menuType == MENUTYPE_WITHSUBMENU && button < menu->maxValue) {
                drawMenuListRow(tft_, menu, button, isMenuChoiceAvailable(synthState_, menu->subMenu[button]));
            }
        }

        switch (synthState_->fullState_.currentMenuItem->menuType) {

        case MENUTYPE_WITHSUBMENU:
            if (button < synthState_->fullState_.currentMenuItem->maxValue) {
                const char* name = MenuItemUtil::getMenuItem(synthState_->fullState_.currentMenuItem->subMenu[button])->name;
                const bool available = isMenuChoiceAvailable(synthState_, synthState_->fullState_.currentMenuItem->subMenu[button]);
                tft_->drawButton(button, available ? BUTTON_TYPE_TAB : BUTTON_TYPE_DISABLED, name, menuTheme.buttonColor);
                return;
            }
            break;
        case MENUTYPE_ENTERNAME:
            nameEditor_.drawButton(tft_, button, menuTheme.buttonColor);
            return;
        case MENUTYPE_FILESELECT_LOAD:
        case MENUTYPE_FILESELECT_SAVE:
            if (button == 0) {
                tft_->drawButton(button, BUTTON_TYPE_ACTION,
                                 synthState_->fullState_.currentMenuItem->menuType == MENUTYPE_FILESELECT_LOAD ? "Load" : "Select",
                                 menuTheme.buttonColor);
                return;
            }
            break;
        case MENUTYPE_RANDOMIZER:
            switch (button) {
            case 0:
                tft_->drawButton(button, BUTTON_TYPE_ACTION, "Apply", menuTheme.buttonColor);
                return;
            case 1:
                tft_->drawButton(button, BUTTON_TYPE_ACTION, "Shuffle", menuTheme.buttonColor);
                return;
            }
            break;
        case MENUTYPE_SETTINGS:
            switch (button) {
            case BUTTON_SWITCH_5:
                tft_->drawButton(button, BUTTON_TYPE_ACTION, "Exit", menuTheme.buttonColor);
                return;
            case BUTTON_SWITCH_6:
                tft_->drawButton(button, BUTTON_TYPE_ACTION, "Save", menuTheme.buttonColor);
                return;
            default: {
                // 1-4 open a group.
                const bool current = configGroupOf(synthState_->fullState_.menuSelect) == button;
                tft_->drawButton(button, current ? BUTTON_TYPE_TAB_SELECTED : BUTTON_TYPE_TAB, configGroupName[button], menuTheme.buttonColor);
                return;
            }
            }
        case MENUTYPE_CONFIRM:
            if (button == 0) {
                tft_->drawButton(button, BUTTON_TYPE_ACTION, "Yes", menuTheme.buttonColor, 0, 0, menuTheme.confirmButtonText);
                return;
            }
            if (button == 1) {
                tft_->drawButton(button, BUTTON_TYPE_ACTION, "No", menuTheme.buttonColor);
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
                tft_->drawButton(button, BUTTON_TYPE_ACTION, name, menuTheme.buttonColor, 0, 0, menuTheme.previousChoiceText);
                break;
            }
            default:
                tft_->drawButton(button, BUTTON_TYPE_EMPTY, "", menuTheme.buttonColor);
                break;
            }
        } else {
            tft_->drawButton(button, BUTTON_TYPE_EMPTY, "", menuTheme.buttonColor);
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
    {
        const bool blank = nameEditor_.isBlank();
        nameEditor_.encoderTurned(encoder, ticks);
        if (blank != nameEditor_.isBlank()) {
            nameEditor_.drawButton(tft_, 0, menuTheme.buttonColor);
        }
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
    case MENU_PRESET_RANDOM_NAME:
        if (encoder != 0) {
            return;
        }
        randomName_ += ticks > 0 ? 1 : -1;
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

void ScreenMenu::suggestPresetName(int timbre) {
    copyAndTransformString(synthState_->fullState_.name, synthState_->getTimbre(timbre)->getPresetName());
}

void ScreenMenu::changeInstrument(int value) {
    struct FullState* fullState = &synthState_->fullState_;
    const MenuState state = fullState->currentMenuItem->menuState;
    if (!isPresetMenuState(state)) {
        return;
    }
    const bool loading = state == MENU_PRESET_LOAD_SELECT || state == MENU_PRESET_LOAD_SELECT_DX7_BANK;
    const bool preview = loading || state == MENU_PRESET_RANDOMIZER;

    // A sound not confirmed does not stay on the instrument we leave.
    if (preview) {
        const int previous = synthState_->getCurrentTimbre();
        synthState_->propagateNoteOff();
        synthState_->propagateBeforeNewParamsLoad(previous);
        restoreTimbre(previous);
        synthState_->propagateAfterNewParamsLoad(previous);
    }

    synthState_->setCurrentInstrument(value);
    const int timbre = synthState_->getCurrentTimbre();

    if (preview) {
        backupTimbre(timbre);
    }
    if (state == MENU_PRESET_LOAD_SELECT) {
        synthState_->loadPreset(timbre, fullState->preenFMBank, fullState->preenFMPresetNumber);
    } else if (state == MENU_PRESET_LOAD_SELECT_DX7_BANK) {
        synthState_->loadDx7Patch(timbre, fullState->preenFMBank, fullState->dx7PresetNumber);
    } else if (state == MENU_PRESET_RANDOMIZER && !isMenuChoiceAvailable(synthState_, state)) {
        fullState->currentMenuItem = MenuItemUtil::getMenuItem(MENU_PRESET_RANDOM);
        fullState->menuSelect = 0;
    } else if (state == MENU_PRESET_SAVE_ENTER_NAME) {
        suggestPresetName(timbre);
        beginNameEditor(fullState, fullState->currentMenuItem);
    }

    synthState_->propagateNewMenuState();
    synthState_->propagateNewMenuSelect();
}

void ScreenMenu::buttonLongPressed(int button) {
    FullState* fullState = &synthState_->fullState_;
    if (fullState->currentMenuItem->menuType == MENUTYPE_ENTERNAME && nameEditor_.buttonLongPressed(button)) {
        nameEditor_.drawButton(tft_, 0, menuTheme.buttonColor);
        fullState->menuSelect = nameEditor_.cursor();
        synthState_->propagateNewMenuSelect();
    }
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

    const bool answeredNo = fullState->currentMenuItem->menuType == MENUTYPE_CONFIRM && button == BUTTON_SWITCH_2;

    if (button == BUTTON_SWITCH_MENU || button == BUTTON_BACK || answeredNo) {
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

            // Confirmation, erased by the display queue after a short wait.
            tft_->setCharBackgroundColor(menuTheme.screenBackground);
            tft_->setCharColor(COLOR_GREEN);
            tft_->setCursorInPixel(120 - 9 * Font_Large.stepX / 2, RANDOM_MESSAGE_Y);
            tft_->print("New sound");
            tft_->waitCycle(500);
            tft_->fillArea(60, RANDOM_MESSAGE_Y, 120, Font_Large.height, menuTheme.screenBackground);
            return;
        }
    }

    if (fullState->currentMenuItem->menuState == MENU_PRESET_RANDOM_NAME && button == 1) {
        randomName_++;
        synthState_->propagateNewMenuSelect();
        return;
    }

    // Enter name ? Buttons 1..5 edit, button 0 (Save) falls through to the
    // commit switch below.
    if (fullState->currentMenuItem->menuType == MENUTYPE_ENTERNAME && button <= BUTTON_SWITCH_6) {
        if (button == 0) {
            // A file or a slot needs a name.
            if (nameEditor_.isBlank()) {
                return;
            }
            nameEditor_.cancel();
        } else {
            nameEditor_.buttonPressed(button);
            // No Save without a name.
            nameEditor_.drawButton(tft_, 0, menuTheme.buttonColor);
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
        case MENU_PRESET_RANDOM:
            button = fullState->previousMenuChoice.random;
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
    if (fullState->currentMenuItem->menuType == MENUTYPE_WITHSUBMENU
        && !isMenuChoiceAvailable(synthState_, fullState->currentMenuItem->subMenu[button])) {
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
        case MENU_PRESET_RANDOM:
            fullState->previousMenuChoice.random = button;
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
        case MENU_SEQUENCER_NEW:
            sequencer.newSequence();
            synthState_->updateInstrumentLeds();
            break;
        case MENU_PRESET_RANDOM_NAME:
            presetNameOf(randomName_, givenNames_[currentTimbre]);
            synthState_->getTimbre(currentTimbre)->setPresetName(givenNames_[currentTimbre]);
            // Where Save is.
            temporaryReturn = MENU_PRESET;
            updatePreviousChoice(MENU_PRESET);
            break;
        case MENU_PRESET_NEW:
            synthState_->initNewPreset(currentTimbre);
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
    // Saving suggests the name of the overwritten slot, or the current name
    // when that slot was never used.
    case MENU_PRESET_SAVE_ENTER_NAME:
        suggestPresetName(currentTimbre);
        break;
    case MENU_MIXER_SAVE_ENTER_NAME: {
        const char* slotName = "";
        if (fullState->preenFMMixer->fileType == FILE_OK) {
            slotName = storage_->getMixerBank()->loadMixerName(fullState->preenFMMixer, fullState->preenFMMixerPresetNumber);
        }
        const bool unused = isBlankName(slotName) || isNumberedName(slotName, "Mix ", fullState->preenFMMixerPresetNumber + 1);
        copyAndTransformString(fullState->name, unused ? synthState_->mixerState_.mixName_ : slotName);
        break;
    }
    case MENU_SEQUENCER_SAVE_ENTER_NAME: {
        const char* slotName = "";
        if (fullState->preenFMSequence->fileType == FILE_OK) {
            slotName = storage_->getSequenceBank()->loadSequenceName(fullState->preenFMSequence, fullState->preenFMSeqSequencerNumber);
        }
        const bool unused = isBlankName(slotName) || strcmp(slotName, "##") == 0 ||
                            isNumberedName(slotName, "Seq ", fullState->preenFMSeqSequencerNumber + 1);
        copyAndTransformString(fullState->name, unused ? synthState_->getSequenceName() : slotName);
        break;
    }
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
    case MENU_PRESET_RANDOM_NAME:
        // The time of the press is different each time.
        randomName_ = HAL_GetTick();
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
    theme.accent = menuTheme.buttonColor;

    nameEditor_.begin(fullState->name, editable, NameEditorMode::Text, theme);
    nameEditor_.setVisibleLength(visible);
    fullState->menuSelect = nameEditor_.cursor();
}

void ScreenMenu::updatePreviousChoice(uint8_t menuState) {
    struct FullState* fullState = &synthState_->fullState_;

    // Called on every move through the menu, forward and back.
    if (MenuItemUtil::getMenuItem((MenuState)menuState)->menuType == MENUTYPE_WITHSUBMENU) {
        fullState->lastMenuList = menuState;
    }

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
    case MENU_PRESET_RANDOM:
        fullState->previousChoice = fullState->previousMenuChoice.random;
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

    if (statusPopupValid_ && fullState->currentMenuItem->menuType != MENUTYPE_WITHSUBMENU) {
        // Back from a status popup to the same page: erase it and what it covered of the labels.
        tft_->fillArea(statusPopupX_, statusPopupY_, statusPopupW_, statusPopupH_, menuTheme.screenBackground);
        statusPopupValid_ = false;
        displayMenuState(fullState);
        return;
    }

    statusPopupValid_ = false;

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

    tft_->fillArea(0, MENU_BODY_Y, 240, MENU_BODY_H, menuTheme.screenBackground);
    tft_->setCharBackgroundColor(menuTheme.screenBackground);

    displayMenuState(fullState);
}

void ScreenMenu::displayMenuState(FullState* fullState) {

    tft_->setCharBackgroundColor(menuTheme.screenBackground);
    tft_->setCharColor(menuTheme.menuHint);
    if (fullState->currentMenuItem->menuType == MENUTYPE_ENTERNAME) {
        nameEditor_.drawPage(static_cast<FirmwareTftDisplay*>(tft_));
    }
    switch (synthState_->fullState_.currentMenuItem->menuState) {
    case MENU_PRESET_LOAD_SELECT:
        drawSelectLabel(tft_, PRESET_LOAD_BANK_Y, "Enc 1: Bank");
        drawSelectLabel(tft_, PRESET_LOAD_PRESET_Y, "Enc 4: Preset");
        drawSelectHint(tft_, "Enc 4: listen, BACK: cancel", menuTheme.menuHint);
        break;
    case MENU_PRESET_SAVE_SELECT:
        drawSelectLabel(tft_, PRESET_LOAD_BANK_Y, "Enc 1: Bank");
        drawSelectLabel(tft_, PRESET_LOAD_PRESET_Y, "Enc 4: Save over");
        drawSelectHint(tft_, "This preset will be replaced", menuTheme.replaceWarning);
        break;
    case MENU_SEQUENCER_SAVE_SELECT:
        drawSelectLabel(tft_, PRESET_LOAD_BANK_Y, "Enc 1: File");
        drawSelectLabel(tft_, PRESET_LOAD_PRESET_Y, "Enc 4: Save over");
        drawSelectHint(tft_, "This sequence will be replaced", menuTheme.replaceWarning);
        break;
    case MENU_SEQUENCER_LOAD_SELECT:
        drawSelectLabel(tft_, PRESET_LOAD_BANK_Y, "Enc 1: File");
        drawSelectLabel(tft_, PRESET_LOAD_PRESET_Y, "Enc 4: Sequence");
        drawCentred(tft_, SELECT_HINT_Y, "Changes not saved in", menuTheme.replaceWarning, false);
        drawCentred(tft_, SELECT_HINT_Y + 16, "the current seq are lost.", menuTheme.replaceWarning, false);
        break;
    case MENU_MIXER_LOAD_SELECT:
        drawSelectLabel(tft_, PRESET_LOAD_BANK_Y, "Enc 1: File");
        drawSelectLabel(tft_, PRESET_LOAD_PRESET_Y, "Enc 4: Mixer");
        drawCentred(tft_, SELECT_HINT_Y, "Changes not saved in", menuTheme.replaceWarning, false);
        drawCentred(tft_, SELECT_HINT_Y + 16, "the current mix are lost.", menuTheme.replaceWarning, false);
        break;
    case MENU_MIXER_SAVE_SELECT:
        drawSelectLabel(tft_, PRESET_LOAD_BANK_Y, "Enc 1: File");
        drawSelectLabel(tft_, PRESET_LOAD_PRESET_Y, "Enc 4: Save over");
        drawSelectHint(tft_, "This mixer will be replaced", menuTheme.replaceWarning);
        break;
    case MENU_PRESET_LOAD_SELECT_DX7_BANK:
        drawSelectLabel(tft_, PRESET_LOAD_BANK_Y, "Enc 1: Sysex file");
        drawSelectLabel(tft_, PRESET_LOAD_PRESET_Y, "Enc 4: Preset");
        drawSelectHint(tft_, "Enc 4: listen, BACK: cancel", menuTheme.menuHint);
        break;
    case MENU_PRESET_SAVE_ENTER_NAME:
        drawNamePage(tft_, "Save in", fullState->preenFMBank->name, "preset", fullState->preenFMPresetNumber, NAME_PRESET_SLOT_Y);
        break;
    case MENU_MIXER_SAVE_ENTER_NAME:
        drawNamePage(tft_, "Save in", fullState->preenFMMixer->name, "mix", fullState->preenFMMixerPresetNumber);
        break;
    case MENU_SEQUENCER_SAVE_ENTER_NAME:
        drawNamePage(tft_, "Save in", fullState->preenFMSequence->name, "seq", fullState->preenFMSeqSequencerNumber);
        break;
    case MENU_SD_CREATE_PRESET_FILE:
        drawNamePage(tft_, "Create preset bank", nullptr, nullptr, -1);
        break;
    case MENU_SD_CREATE_MIXER_FILE:
        drawNamePage(tft_, "Create mixer bank", nullptr, nullptr, -1);
        break;
    case MENU_SD_CREATE_SEQUENCE_FILE:
        drawNamePage(tft_, "Create sequence file", nullptr, nullptr, -1);
        break;
    case MENU_SD_RENAME_PRESET_ENTER_NAME:
        drawNamePage(tft_, "Rename", fullState->preenFMBank->name, nullptr, -1);
        break;
    case MENU_SD_RENAME_MIXER_ENTER_NAME:
        drawNamePage(tft_, "Rename", fullState->preenFMMixer->name, nullptr, -1);
        break;
    case MENU_SD_RENAME_SEQUENCE_ENTER_NAME:
        drawNamePage(tft_, "Rename", fullState->preenFMSequence->name, nullptr, -1);
        break;
    case MENU_DEFAULT_MIXER_SAVE:
        drawConfirmBox(tft_, "Save for startup?", synthState_->mixerState_.mixName_, "It will load each time", "the preenFM starts.");
        break;
    case MENU_DEFAULT_MIXER_LOAD:
        drawConfirmBox(tft_, "Reload startup mix?", nullptr, "Changes not saved in", "the current mix are lost.");
        break;
    case MENU_DEFAULT_MIXER_DELETE:
        drawConfirmBox(tft_, "Clear startup mix?", nullptr, "The preenFM will start", "with the default mix.");
        break;
    case MENU_DEFAULT_SEQUENCER_SAVE:
        drawConfirmBox(tft_, "Save for startup?", synthState_->getSequenceName(), "It will load each time", "the preenFM starts.");
        break;
    case MENU_DEFAULT_SEQUENCER_LOAD:
        drawConfirmBox(tft_, "Reload startup seq?", nullptr, "Changes not saved in", "the current seq are lost.");
        break;
    case MENU_DEFAULT_SEQUENCER_DELETE:
        drawConfirmBox(tft_, "Clear startup seq?", nullptr, "The preenFM will start", "without a startup seq.");
        break;
    case MENU_SEQUENCER_NEW:
        drawConfirmBox(tft_, "New sequence?", synthState_->getSequenceName(), "All 32 sequences and", "patterns are cleared.");
        break;
    case MENU_PRESET_NEW:
        drawConfirmBox(tft_, "Start from scratch?", synthState_->getTimbre(synthState_->getCurrentTimbre())->getPresetName(),
                       "This preset is replaced", "by a new one.");
        break;
    case MENU_PRESET_RANDOM_NAME:
        fillBoxBottom(tft_, 8, NAME_BOX_Y, 224, 32, menuTheme.nameBox);
        drawCentred(tft_, NAME_HELP_Y, "Enc 1: previous, next", menuTheme.menuHint, false);
        break;
    case MENU_PRESET_RANDOMIZER: {
        const char* const* names = synthState_->getTimbre(synthState_->getCurrentTimbre())->getRandomizerNames();
        if (names == nullptr) {
            break;
        }
        for (int k = 0; k < RANDOM_BOXES; k++) {
            const char* name = k < 4 ? names[k] : "Effects";
            const int x = randomBoxX(k);
            const int y = randomBoxY(k);
            fillBoxBottom(tft_, x, y, RANDOM_BOX_W, RANDOM_BOX_H, menuTheme.selectorBox);
            tft_->setCharBackgroundColor(menuTheme.selectorBox);
            tft_->setCharColor(COLOR_YELLOW);
            tft_->setCursorInPixel(x + (RANDOM_BOX_W - (int)strlen(name) * Font_Small.stepX) / 2, y + 10);
            tft_->printSmallChars(name);
        }
        break;
    }
    default:
        break;
    }
}

// In the middle of the box. Every pixel is written once.
void ScreenMenu::drawRandomName() {
    char name[13];
    presetNameOf(randomName_, name);
    const int width = getLength(name) * Font_Large.stepX;
    const int x = (240 - width) / 2;
    tft_->fillArea(8, NAME_TEXT_Y, x - 8, Font_Large.height, menuTheme.nameBox);
    tft_->setCharBackgroundColor(menuTheme.nameBox);
    tft_->setCharColor(menuTheme.nameChar);
    tft_->setCursorInPixel(x, NAME_TEXT_Y);
    tft_->print(name);
    tft_->fillArea(x + width, NAME_TEXT_Y, 232 - x - width, Font_Large.height, menuTheme.nameBox);
}

void ScreenMenu::newMenuSelect(FullState* fullState) {

    // The preset name follows what is being auditioned.
    if (!isStatusMenuState(fullState->currentMenuItem->menuState)) {
        drawMenuContext(tft_, synthState_);
    }

    switch (fullState->currentMenuItem->menuState) {
    case MENU_PRESET_LOAD_SELECT_DX7_BANK:
        displayBankSelect(fullState->dx7BankNumber, (fullState->preenFMBank->fileType != FILE_EMPTY), fullState->preenFMBank->name,
                          PRESET_LOAD_BANK_Y);
        if (fullState->preenFMBank->fileType != FILE_EMPTY) {
            displayPatchSelect(fullState->dx7PresetNumber, synthState_->getTimbre(synthState_->getCurrentTimbre())->getPresetName(),
                               PRESET_LOAD_PRESET_Y);
        } else {
            displayPatchSelect(0, 0, PRESET_LOAD_PRESET_Y);
        }
        displayPatchEngine(0, false, PRESET_LOAD_PRESET_Y + PRESET_VALUE_ENGINE_DY);
        break;
    case MENU_PRESET_LOAD_SELECT: {
        displayBankSelect(fullState->preenFMBankNumber, (fullState->preenFMBank->fileType != FILE_EMPTY), fullState->preenFMBank->name,
                          PRESET_LOAD_BANK_Y);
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
            displayPatchSelect(fullState->preenFMPresetNumber, presetName, PRESET_LOAD_PRESET_Y);
            displayPatchEngine(magic, magicValid, PRESET_LOAD_PRESET_Y + PRESET_VALUE_ENGINE_DY);
        } else {
            displayPatchSelect(0, 0, PRESET_LOAD_PRESET_Y);
            displayPatchEngine(0, false, PRESET_LOAD_PRESET_Y + PRESET_VALUE_ENGINE_DY);
        }
        break;
    }
    case MENU_MIXER_LOAD_SELECT:
    case MENU_MIXER_SAVE_SELECT:
        displayBankSelect(fullState->preenFMMixerNumber, (fullState->preenFMMixer->fileType != FILE_EMPTY), fullState->preenFMMixer->name,
                          PRESET_LOAD_BANK_Y);
        if (fullState->preenFMMixer->fileType != FILE_EMPTY) {
            displayPatchSelect(fullState->preenFMMixerPresetNumber,
                               storage_->getMixerBank()->loadMixerName(fullState->preenFMMixer, fullState->preenFMMixerPresetNumber),
                               PRESET_LOAD_PRESET_Y);
        } else {
            displayPatchSelect(0, 0, PRESET_LOAD_PRESET_Y);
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
                          PRESET_LOAD_BANK_Y);
        if (fullState->preenFMBank->fileType != FILE_EMPTY) {
            uint32_t magic = 0;
            bool magicValid = storage_->getPatchBank()->loadPatchMagic(fullState->preenFMBank, fullState->preenFMPresetNumber, magic);
            bool known = magicValid && presetMagicInfo(magic) != nullptr;
            displayPatchSelect(fullState->preenFMPresetNumber, known ? storage_->getPatchBank()->loadPatchName(
                                                                           fullState->preenFMBank, fullState->preenFMPresetNumber, magic)
                                                                     : "Not supported",
                               PRESET_LOAD_PRESET_Y);
            displayPatchEngine(magic, magicValid, PRESET_LOAD_PRESET_Y + PRESET_VALUE_ENGINE_DY);
        } else {
            displayPatchSelect(0, 0, PRESET_LOAD_PRESET_Y);
            displayPatchEngine(0, false, PRESET_LOAD_PRESET_Y + PRESET_VALUE_ENGINE_DY);
        }
        break;
    }
    case MENU_SEQUENCER_SAVE_SELECT:
        displayBankSelect(fullState->preenFMSeqBankNumber, (fullState->preenFMSequence->fileType == FILE_OK),
                          fullState->preenFMSequence->name, PRESET_LOAD_BANK_Y);
        if (fullState->preenFMSequence->fileType == FILE_OK) {
            displayPatchSelect(fullState->preenFMSeqSequencerNumber, storage_->getSequenceBank()->loadSequenceName(
                                                                         fullState->preenFMSequence, fullState->preenFMSeqSequencerNumber),
                               PRESET_LOAD_PRESET_Y);
        } else {
            displayPatchSelect(0, 0, PRESET_LOAD_PRESET_Y);
        }
        break;
    case MENU_SEQUENCER_LOAD_SELECT:
        displayBankSelect(fullState->preenFMSeqBankNumber, (fullState->preenFMSequence->fileType != FILE_EMPTY),
                          fullState->preenFMSequence->name, PRESET_LOAD_BANK_Y);
        if (fullState->preenFMSequence->fileType != FILE_EMPTY) {
            displayPatchSelect(fullState->preenFMSeqSequencerNumber, storage_->getSequenceBank()->loadSequenceName(
                                                                         fullState->preenFMSequence, fullState->preenFMSeqSequencerNumber),
                               PRESET_LOAD_PRESET_Y);
        } else {
            displayPatchSelect(0, 0, PRESET_LOAD_PRESET_Y);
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
        nameEditor_.drawEdit(static_cast<FirmwareTftDisplay*>(tft_));
        break;
    case MENU_PRESET_RANDOM_NAME:
        drawRandomName();
        break;
    case MENU_PRESET_RANDOMIZER: {
        const char* values[] = {otherRandomizer[(int)fullState->randomizer.Oper], enveloppeRandomizer[(int)fullState->randomizer.EnvT],
                                otherRandomizer[(int)fullState->randomizer.IM], otherRandomizer[(int)fullState->randomizer.Modl],
                                otherRandomizer[(int)fullState->randomizer.Effects]};
        tft_->setCharBackgroundColor(menuTheme.selectorBox);
        tft_->setCharColor(COLOR_WHITE);
        for (int k = 0; k < RANDOM_BOXES; k++) {
            // All values are 4 characters long: each one covers the previous.
            tft_->setCursorInPixel(randomBoxX(k) + (RANDOM_BOX_W - 4 * Font_Large.stepX) / 2, randomBoxY(k) + 30);
            tft_->print(values[k]);
        }
        break;
    }
    case MENU_CONFIG_SETTINGS: {
        uint16_t sel = fullState->menuSelect;
        if (sel > MIDICONFIG_SIZE) {
            sel = MIDICONFIG_SIZE;
        }
        fullState->menuSelect = sel;

        // The list shows the group holding the selection.
        configScrollOffset_ = configGroupStart[configGroupOf(sel)];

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
                          PRESET_LOAD_BANK_Y);
        break;
    case MENU_SD_RENAME_MIXER_SELECT_FILE:
        displayBankSelect(fullState->preenFMMixerNumber, (fullState->preenFMMixer->fileType != FILE_EMPTY), fullState->preenFMMixer->name,
                          PRESET_LOAD_BANK_Y);
        break;
    case MENU_SD_RENAME_SEQUENCE_SELECT_FILE:
        displayBankSelect(fullState->preenFMSeqBankNumber, (fullState->preenFMSequence->fileType != FILE_EMPTY),
                          fullState->preenFMSequence->name, PRESET_LOAD_BANK_Y);
        break;
    default:
        break;
    }
}

void ScreenMenu::menuBack(const MenuItem* oldMenuItem, FullState* fullState) {

    tft_->fillArea(0, MENU_BODY_Y, 240, MENU_BODY_H, menuTheme.screenBackground);

    displayMenuState(fullState);
    newMenuSelect(fullState);
}

void ScreenMenu::displayBankSelect(int bankNumber, bool usable, const char* name, int y) {
    drawSelectBox(tft_, y, bankNumber + 1, name, true, usable ? menuTheme.selectorFilePreset : menuTheme.selectorFilePresetDisabled,
                  true);
}

void ScreenMenu::displayPatchSelect(int presetNumber, const char* name, int y) {
    const MenuState state = synthState_->fullState_.currentMenuItem->menuState;
    const bool replaces =
        state == MENU_PRESET_SAVE_SELECT || state == MENU_MIXER_SAVE_SELECT || state == MENU_SEQUENCER_SAVE_SELECT;
    // On these pages displayPatchEngine() draws the end of the box.
    const bool engineBelow =
        state == MENU_PRESET_LOAD_SELECT || state == MENU_PRESET_LOAD_SELECT_DX7_BANK || state == MENU_PRESET_SAVE_SELECT;
    drawSelectBox(tft_, y, presetNumber + 1, name, false, replaces ? menuTheme.replaceWarning : menuTheme.selectorItemPreset, !engineBelow);
}

void ScreenMenu::displayPatchEngine(uint32_t magic, bool valid, int y) {
    const char* engineName = nullptr;
    if (valid) {
        engineName = presetEngineName(magic);
        if (engineName == nullptr) {
            engineName = "Unknown";
        }
    }

    // Lower part of the preset box, under the name.
    const int length = engineName != nullptr ? getLength(engineName) : 0;
    const int end = SELECT_NAME_X + length * Font_Large.stepX;
    tft_->fillArea(SELECT_BOX_X, y, SELECT_NAME_X - SELECT_BOX_X, Font_Large.height, menuTheme.selectorBox);
    tft_->fillArea(end, y, SELECT_BOX_X + SELECT_BOX_W - end, Font_Large.height, menuTheme.selectorBox);
    fillBoxBottom(tft_, SELECT_BOX_X, y + Font_Large.height, SELECT_BOX_W, SELECT_BOX_PAD, menuTheme.selectorBox);
    if (engineName != nullptr) {
        tft_->setCharBackgroundColor(menuTheme.selectorBox);
        tft_->setCharColor(menuTheme.selectorItemHelp);
        tft_->setCursorInPixel(SELECT_NAME_X, y);
        tft_->print(engineName);
    }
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
    case BUTTON_SWITCH_1:
    case BUTTON_SWITCH_2:
    case BUTTON_SWITCH_3:
    case BUTTON_SWITCH_4:
        fullState->menuSelect = configGroupStart[button - BUTTON_SWITCH_1];
        synthState_->propagateNewMenuSelect();
        break;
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
    if (item >= configGroupStart[configGroupOf(configScrollOffset_) + 1]) {
        return;
    }

    bool selected = (item == synthState_->fullState_.menuSelect);
    tft_->setCharBackgroundColor(menuTheme.screenBackground);
    tft_->setCharColor(selected ? menuTheme.configRowTitleSelected : menuTheme.configRowTitle);
    tft_->setCursorInPixel(4, y + 5);
    tft_->print(midiConfig[item].title);
    tft_->fillArea(0, y + CONFIG_ROW_H - 1, 240, 1, menuTheme.separator);
}

void ScreenMenu::drawConfigRowValue(uint8_t row) {
    int y = CONFIG_LIST_Y + row * CONFIG_ROW_H;
    int item = configScrollOffset_ + row;
    if (item >= configGroupStart[configGroupOf(configScrollOffset_) + 1]) {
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

    bool selected = (item == synthState_->fullState_.menuSelect);
    // Blue marks what the value encoders change.
    const bool editable = selected && configIsEditable((uint8_t)item);
    const TFT_COLOR background = editable ? menuTheme.configValueBox : menuTheme.screenBackground;
    if (editable) {
        fillBoxBottom(tft_, CONFIG_VALUE_X, y, 240 - CONFIG_VALUE_X, CONFIG_ROW_H - 1, background);
    } else {
        tft_->fillArea(CONFIG_VALUE_X, y, 240 - CONFIG_VALUE_X, CONFIG_ROW_H - 1, background);
    }

    int x = CONFIG_VALUE_X + (240 - CONFIG_VALUE_X - length * Font_Small.stepX) / 2;
    tft_->setCharBackgroundColor(background);
    tft_->setCharColor(selected ? menuTheme.configRowValueSelected : menuTheme.configRowValue);
    tft_->setCursorInPixel(x, y + 7);
    if (valueName != nullptr) {
        tft_->printSmallChars(valueName);
    } else {
        tft_->printSmallChar(value);
    }
}

// Everything on the page that does not belong to a row.
void ScreenMenu::drawConfigValueLine() {
    drawConfigEncoderHints();
}

void ScreenMenu::drawConfigEncoderHints() {
    const int y = CONFIG_HINT_Y;
    tft_->setCharBackgroundColor(menuTheme.screenBackground);
    tft_->setCharColor(menuTheme.configEncoderHint);

    tft_->setCursorInPixel(4, y);
    tft_->printSmallChars("Enc 1");

    const char* encValue = "Enc 2/4";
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
