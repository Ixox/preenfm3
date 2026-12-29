/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "EditorDrum909.h"

#include <string.h>

#ifdef IMAGE_909
#include "Drum909Logo.h"
#endif
#include "Drum909Params.h"
#ifdef IMAGE_909
#include "Drum909TitleLogo.h"
#endif
#include "ScreenEditor.h"
#include "SynthEngineFactory.h"
#include "SynthState.h"
#include "Timbre.h"

extern "C" {
#include "drum909.h"
}


static const char* const drum909InfoLines[] = {
    "TR-909 / TR-808 drums",
    "9W9 (GPL-3.0)",
    "by athousanddetails",
    "", 
    "X0X (GPL-3.0)",
    "by charlesvestal",
    "", 
    "ER-99 (GPL-3.0)",
    "by Matthew Cieplak",
    "",
    "808: from Plaits (MIT)",
    "by Emilie Gillet",
    nullptr,
};


static void printParamName(FirmwareTftDisplay* tft, const char* name, int width) {
    int len = (int)strlen(name);
    if (len > width) {
        len = width;
    }
    for (int i = 0; i < len; i++) {
        tft->print(name[i]);
    }
    for (int i = len; i < width; i++) {
        tft->print(' ');
    }
}

static void printValue(FirmwareTftDisplay* tft, int value) {
    tft->print(value);
    int digits = 1;
    int v = value;
    while (v >= 10) {
        v /= 10;
        digits++;
    }
    for (int i = digits; i < 5; i++) {
        tft->print(' ');
    }
}

static void printName(FirmwareTftDisplay* tft, const char* name) {
    tft->print(name);
    const int len = (int)strlen(name);
    for (int i = len; i < 5; i++) {
        tft->print(' ');
    }
}

// Short names telling apart the drums that share a Mix page.
static const char* mixParamName(int drum, const char* name, bool cowbell) {
    // Level, Pan, Rev. The third column has room for 5 characters.
    static const char* const names[][3] = {
        {"LoLvl", "LoPan", "LoRev"}, {"MidLvl", "MidPan", "MdRev"}, {"HiLvl", "HiPan", "HiRev"},
        {"RsLvl", "RsPan", "RsRev"}, {"CpLvl", "CpPan", "CpRev"},   {"ChLvl", "ChPan", "ChRev"},
        {"OhLvl", "OhPan", "OhRev"}, {"CrLvl", "CrPan", "CrRev"},   {"RdLvl", "RdPan", "RdRev"},
        {"CbLvl", "CbPan", "CbRev"},
    };
    if (drum < DR_LT || drum > DR_RD) {
        return name;
    }
    const int row = drum == DR_RD && cowbell ? drum + 1 : drum;
    return names[row - DR_LT][strcmp(name, "Pan") == 0 ? 1 : strcmp(name, "Rev") == 0 ? 2 : 0];
}

// clang-format off
#define MODEL(drum)    BUTTON_SIMPLE_PARAM(drum, DRUM909_CONTEXT_MODEL)
#define P808(id, drum) BUTTON_SIMPLE_PARAM(id, DRUM909_CONTEXT_808 + drum)

static const struct EditorPageState bd0State = {
    "Bass Drum 909",
    { MODEL(DR_BD), BUTTON_SIMPLE_PARAM(0, DR_BD), BUTTON_SIMPLE_PARAM(2, DR_BD),
      BUTTON_SIMPLE_PARAM(1, DR_BD), BUTTON_SIMPLE_PARAM(4, DR_BD), BUTTON_SIMPLE_PARAM(5, DR_BD) }
};
static const struct EditorPageState bd1State = {
    "Bass Drum 909",
    { MODEL(DR_BD), BUTTON_SIMPLE_PARAM(6, DR_BD), BUTTON_SIMPLE_PARAM(7, DR_BD),
      BUTTON_EMPTY(), BUTTON_EMPTY(), BUTTON_EMPTY() }
};
static const struct EditorPageState bd0State808 = {
    "Bass Drum 808",
    { MODEL(DR_BD), P808(D8_TUNE, DR_BD), P808(D8_DECAY, DR_BD),
      P808(D8_TONE, DR_BD), BUTTON_EMPTY(), BUTTON_EMPTY() }
};
static const struct EditorPageState bd1State808 = {
    "Bass Drum 808",
    { MODEL(DR_BD), P808(D8_DRIVE, DR_BD), P808(D8_DIST, DR_BD),
      BUTTON_EMPTY(), BUTTON_EMPTY(), BUTTON_EMPTY() }
};

static const struct EditorPageState sd0State = {
    "Snare Drum 909",
    { MODEL(DR_SD), BUTTON_SIMPLE_PARAM(0, DR_SD), BUTTON_SIMPLE_PARAM(3, DR_SD),
      BUTTON_SIMPLE_PARAM(1, DR_SD), BUTTON_SIMPLE_PARAM(2, DR_SD), BUTTON_EMPTY() }
};
static const struct EditorPageState sd1State = {
    "Snare Drum 909",
    { MODEL(DR_SD), BUTTON_SIMPLE_PARAM(5, DR_SD), BUTTON_SIMPLE_PARAM(6, DR_SD),
      BUTTON_EMPTY(), BUTTON_EMPTY(), BUTTON_EMPTY() }
};
static const struct EditorPageState sd0State808 = {
    "Snare Drum 808",
    { MODEL(DR_SD), P808(D8_TUNE, DR_SD), P808(D8_TONE, DR_SD),
      P808(D8_SNAPPY, DR_SD), BUTTON_EMPTY(), BUTTON_EMPTY() }
};
static const struct EditorPageState sd1State808 = {
    "Snare Drum 808",
    { MODEL(DR_SD), P808(D8_DRIVE, DR_SD), P808(D8_DIST, DR_SD),
      BUTTON_EMPTY(), BUTTON_EMPTY(), BUTTON_EMPTY() }
};

static const struct EditorPageState lt0State = {
    "Low Tom 909",
    { MODEL(DR_LT), BUTTON_SIMPLE_PARAM(0, DR_LT), BUTTON_SIMPLE_PARAM(1, DR_LT),
      BUTTON_SIMPLE_PARAM(3, DR_LT), BUTTON_SIMPLE_PARAM(4, DR_LT), BUTTON_SIMPLE_PARAM(5, DR_LT) }
};
static const struct EditorPageState mt0State = {
    "Mid Tom 909",
    { MODEL(DR_MT), BUTTON_SIMPLE_PARAM(0, DR_MT), BUTTON_SIMPLE_PARAM(1, DR_MT),
      BUTTON_SIMPLE_PARAM(3, DR_MT), BUTTON_SIMPLE_PARAM(4, DR_MT), BUTTON_SIMPLE_PARAM(5, DR_MT) }
};
static const struct EditorPageState ht0State = {
    "High Tom 909",
    { MODEL(DR_HT), BUTTON_SIMPLE_PARAM(0, DR_HT), BUTTON_SIMPLE_PARAM(1, DR_HT),
      BUTTON_SIMPLE_PARAM(3, DR_HT), BUTTON_SIMPLE_PARAM(4, DR_HT), BUTTON_SIMPLE_PARAM(5, DR_HT) }
};
static const struct EditorPageState lt0State808 = {
    "Low Tom 808",
    { MODEL(DR_LT), P808(D8_TUNE, DR_LT), P808(D8_DECAY, DR_LT),
      P808(D8_TONE, DR_LT), P808(D8_DRIVE, DR_LT), P808(D8_DIST, DR_LT) }
};
static const struct EditorPageState lt0StateConga = {
    "Low Conga 808",
    { MODEL(DR_LT), P808(D8_TUNE, DR_LT), P808(D8_DECAY, DR_LT),
      P808(D8_DRIVE, DR_LT), P808(D8_DIST, DR_LT), BUTTON_EMPTY() }
};
static const struct EditorPageState mt0State808 = {
    "Mid Tom 808",
    { MODEL(DR_MT), P808(D8_TUNE, DR_MT), P808(D8_DECAY, DR_MT),
      P808(D8_TONE, DR_MT), P808(D8_DRIVE, DR_MT), P808(D8_DIST, DR_MT) }
};
static const struct EditorPageState mt0StateConga = {
    "Mid Conga 808",
    { MODEL(DR_MT), P808(D8_TUNE, DR_MT), P808(D8_DECAY, DR_MT),
      P808(D8_DRIVE, DR_MT), P808(D8_DIST, DR_MT), BUTTON_EMPTY() }
};
static const struct EditorPageState ht0State808 = {
    "High Tom 808",
    { MODEL(DR_HT), P808(D8_TUNE, DR_HT), P808(D8_DECAY, DR_HT),
      P808(D8_TONE, DR_HT), P808(D8_DRIVE, DR_HT), P808(D8_DIST, DR_HT) }
};
static const struct EditorPageState ht0StateConga = {
    "High Conga 808",
    { MODEL(DR_HT), P808(D8_TUNE, DR_HT), P808(D8_DECAY, DR_HT),
      P808(D8_DRIVE, DR_HT), P808(D8_DIST, DR_HT), BUTTON_EMPTY() }
};

static const struct EditorPageState rs0State = {
    "Rimshot 909",
    { MODEL(DR_RS), BUTTON_SIMPLE_PARAM(1, DR_RS), BUTTON_SIMPLE_PARAM(2, DR_RS),
      BUTTON_SIMPLE_PARAM(3, DR_RS), BUTTON_EMPTY(), BUTTON_EMPTY() }
};
static const struct EditorPageState cp0State = {
    "Clap 909",
    { MODEL(DR_CP), BUTTON_SIMPLE_PARAM(1, DR_CP), BUTTON_SIMPLE_PARAM(2, DR_CP),
      BUTTON_SIMPLE_PARAM(3, DR_CP), BUTTON_SIMPLE_PARAM(4, DR_CP), BUTTON_EMPTY() }
};
static const struct EditorPageState rs0State808 = {
    "Rimshot 808",
    { MODEL(DR_RS), P808(D8_TUNE, DR_RS), P808(D8_DECAY, DR_RS),
      P808(D8_DRIVE, DR_RS), P808(D8_DIST, DR_RS), BUTTON_EMPTY() }
};
static const struct EditorPageState rs0StateClaves = {
    "Claves 808",
    { MODEL(DR_RS), P808(D8_TUNE, DR_RS), P808(D8_DECAY, DR_RS),
      P808(D8_DRIVE, DR_RS), P808(D8_DIST, DR_RS), BUTTON_EMPTY() }
};
static const struct EditorPageState cp0State808 = {
    "Clap 808",
    { MODEL(DR_CP), P808(D8_TUNE, DR_CP), P808(D8_DECAY, DR_CP),
      P808(D8_DRIVE, DR_CP), P808(D8_DIST, DR_CP), BUTTON_EMPTY() }
};
static const struct EditorPageState cp0StateMaracas = {
    "Maracas 808",
    { MODEL(DR_CP), P808(D8_TUNE, DR_CP), P808(D8_DECAY, DR_CP),
      P808(D8_DRIVE, DR_CP), P808(D8_DIST, DR_CP), BUTTON_EMPTY() }
};

static const struct EditorPageState ch0State = {
    "Closed Hat 909",
    { MODEL(DR_CH), BUTTON_SIMPLE_PARAM(2, DR_CH), BUTTON_SIMPLE_PARAM(0, DR_CH),
      BUTTON_SIMPLE_PARAM(3, DR_CH), BUTTON_SIMPLE_PARAM(4, DR_CH), BUTTON_EMPTY() }
};
static const struct EditorPageState ch0State808 = {
    "Closed Hat 808",
    { MODEL(DR_CH), P808(D8_TUNE, DR_CH), P808(D8_DECAY, DR_CH),
      P808(D8_TONE, DR_CH), P808(D8_DRIVE, DR_CH), P808(D8_DIST, DR_CH) }
};
static const struct EditorPageState oh0State = {
    "Open Hat 909",
    { MODEL(DR_OH), BUTTON_SIMPLE_PARAM(2, DR_OH), BUTTON_SIMPLE_PARAM(0, DR_OH),
      BUTTON_SIMPLE_PARAM(3, DR_OH), BUTTON_SIMPLE_PARAM(4, DR_OH), BUTTON_EMPTY() }
};
static const struct EditorPageState oh0State808 = {
    "Open Hat 808",
    { MODEL(DR_OH), P808(D8_TUNE, DR_OH), P808(D8_DECAY, DR_OH),
      P808(D8_TONE, DR_OH), P808(D8_DRIVE, DR_OH), P808(D8_DIST, DR_OH) }
};

#ifndef DRUM909_NO_RIDE_NO_CRASH
static const struct EditorPageState cr0State = {
    "Crash 909",
    { MODEL(DR_CR), BUTTON_SIMPLE_PARAM(0, DR_CR), BUTTON_SIMPLE_PARAM(2, DR_CR),
      BUTTON_SIMPLE_PARAM(3, DR_CR), BUTTON_SIMPLE_PARAM(4, DR_CR), BUTTON_EMPTY() }
};
static const struct EditorPageState cr0State808 = {
    "Cymbal 808",
    { MODEL(DR_CR), P808(D8_TUNE, DR_CR), P808(D8_DECAY, DR_CR),
      P808(D8_TONE, DR_CR), P808(D8_DRIVE, DR_CR), P808(D8_DIST, DR_CR) }
};
static const struct EditorPageState rd0State = {
    "Ride 909",
    { MODEL(DR_RD), BUTTON_SIMPLE_PARAM(0, DR_RD), BUTTON_SIMPLE_PARAM(2, DR_RD),
      BUTTON_SIMPLE_PARAM(3, DR_RD), BUTTON_SIMPLE_PARAM(4, DR_RD), BUTTON_EMPTY() }
};
static const struct EditorPageState rd0State808 = {
    "Cowbell 808",
    { MODEL(DR_RD), P808(D8_TUNE, DR_RD), P808(D8_DECAY, DR_RD),
      P808(D8_DRIVE, DR_RD), P808(D8_DIST, DR_RD), BUTTON_EMPTY() }
};
#endif

static const struct EditorPageState kitState = {
    "Kit properties",
    { BUTTON_SIMPLE_PARAM(0, DR_KIT), BUTTON_SIMPLE_PARAM(1, DR_KIT), BUTTON_EMPTY(),
      BUTTON_EMPTY(), BUTTON_EMPTY(), BUTTON_EMPTY() }
};

// Not const: selectModelPages() picks the 909 or the 808 pages.
static struct EditorPageButton bdButton = {
    "BD", BUTTONID_ENGINE_PAGE_1, 2, { &bd0State, &bd1State }
};
static struct EditorPageButton sdButton = {
    "Snare", BUTTONID_ENGINE_PAGE_2, 2, { &sd0State, &sd1State }
};
static struct EditorPageButton tomButton = {
    "Tom", BUTTONID_ENGINE_PAGE_3, 3, { &lt0State, &mt0State, &ht0State }
};
static struct EditorPageButton percButton = {
    "Perc", BUTTONID_ENGINE_PAGE_4, 2, { &rs0State, &cp0State }
};
static struct EditorPageButton hatButton = {
    "Hat", BUTTONID_ENGINE_PAGE_5, 2, { &ch0State, &oh0State }
};
static const struct EditorPageButton kitButton = {
    "Kit", BUTTONID_ENGINE_PAGE_6, 1, { &kitState }
};
#ifndef DRUM909_NO_RIDE_NO_CRASH
static struct EditorPageButton cymbalButton = {
    "Cymbal", BUTTONID_ENGINE_PAGE_7, 2, { &cr0State, &rd0State }
};
static const struct EditorMenu drum909Menu = {
    "Parts",
    6,
    { &bdButton, &sdButton, &tomButton, &percButton, &hatButton, &cymbalButton }
};
#else
static const struct EditorMenu drum909Menu = {
    "Parts",
    5,
    { &bdButton, &sdButton, &tomButton, &percButton, &hatButton }
};
#endif
// Mix pages: one drum per row, level, pan and reverb send.
static const struct EditorPageState mixBdState = {
    "Bass Drum Mix",
    { BUTTON_SIMPLE_PARAM(3, DR_BD), BUTTON_SIMPLE_PARAM(10, DR_BD), BUTTON_SIMPLE_PARAM(8, DR_BD),
      BUTTON_EMPTY(), BUTTON_EMPTY(), BUTTON_EMPTY() }
};
static const struct EditorPageState mixSdState = {
    "Snare Mix",
    { BUTTON_SIMPLE_PARAM(4, DR_SD), BUTTON_SIMPLE_PARAM(9, DR_SD), BUTTON_SIMPLE_PARAM(7, DR_SD),
      BUTTON_EMPTY(), BUTTON_EMPTY(), BUTTON_EMPTY() }
};
static const struct EditorPageState mixTom0State = {
    "Tom Mix 1/2",
    { BUTTON_SIMPLE_PARAM(2, DR_LT), BUTTON_SIMPLE_PARAM(8, DR_LT), BUTTON_SIMPLE_PARAM(6, DR_LT),
      BUTTON_SIMPLE_PARAM(2, DR_MT), BUTTON_SIMPLE_PARAM(8, DR_MT), BUTTON_SIMPLE_PARAM(6, DR_MT) }
};
static const struct EditorPageState mixTom1State = {
    "Tom Mix 2/2",
    { BUTTON_SIMPLE_PARAM(2, DR_HT), BUTTON_SIMPLE_PARAM(8, DR_HT), BUTTON_SIMPLE_PARAM(6, DR_HT),
      BUTTON_EMPTY(), BUTTON_EMPTY(), BUTTON_EMPTY() }
};
static const struct EditorPageState mixPercState = {
    "Perc Mix",
    { BUTTON_SIMPLE_PARAM(0, DR_RS), BUTTON_SIMPLE_PARAM(6, DR_RS), BUTTON_SIMPLE_PARAM(4, DR_RS),
      BUTTON_SIMPLE_PARAM(0, DR_CP), BUTTON_SIMPLE_PARAM(7, DR_CP), BUTTON_SIMPLE_PARAM(5, DR_CP) }
};
static const struct EditorPageState mixHatState = {
    "Hat Mix",
    { BUTTON_SIMPLE_PARAM(1, DR_CH), BUTTON_SIMPLE_PARAM(7, DR_CH), BUTTON_SIMPLE_PARAM(5, DR_CH),
      BUTTON_SIMPLE_PARAM(1, DR_OH), BUTTON_SIMPLE_PARAM(7, DR_OH), BUTTON_SIMPLE_PARAM(5, DR_OH) }
};
#ifndef DRUM909_NO_RIDE_NO_CRASH
static const struct EditorPageState mixCymbalState = {
    "Cymbal Mix",
    { BUTTON_SIMPLE_PARAM(1, DR_CR), BUTTON_SIMPLE_PARAM(7, DR_CR), BUTTON_SIMPLE_PARAM(5, DR_CR),
      BUTTON_SIMPLE_PARAM(1, DR_RD), BUTTON_SIMPLE_PARAM(7, DR_RD), BUTTON_SIMPLE_PARAM(5, DR_RD) }
};
#endif

static const struct EditorPageButton mixBdButton = {
    "BD", BUTTONID_ENGINE_PAGE_8, 1, { &mixBdState }
};
static const struct EditorPageButton mixSdButton = {
    "Snare", BUTTONID_ENGINE_PAGE_9, 1, { &mixSdState }
};
static const struct EditorPageButton mixTomButton = {
    "Tom", BUTTONID_ENGINE_PAGE_10, 2, { &mixTom0State, &mixTom1State }
};
static const struct EditorPageButton mixPercButton = {
    "Perc", BUTTONID_ENGINE_PAGE_11, 1, { &mixPercState }
};
static const struct EditorPageButton mixHatButton = {
    "Hat", BUTTONID_ENGINE_PAGE_12, 1, { &mixHatState }
};
#ifndef DRUM909_NO_RIDE_NO_CRASH
static const struct EditorPageButton mixCymbalButton = {
    "Cymbal", BUTTONID_ENGINE_PAGE_13, 1, { &mixCymbalState }
};
static const struct EditorMenu drum909MixMenu = {
    "Mix",
    6,
    { &mixBdButton, &mixSdButton, &mixTomButton, &mixPercButton, &mixHatButton, &mixCymbalButton }
};
#else
static const struct EditorMenu drum909MixMenu = {
    "Mix",
    5,
    { &mixBdButton, &mixSdButton, &mixTomButton, &mixPercButton, &mixHatButton }
};
#endif
static const struct EditorMenu drum909KitMenu = {
    "Kit",
    1,
    { &kitButton }
};
// clang-format on

static const struct EditorPageState* pick(int model, const struct EditorPageState* p909, const struct EditorPageState* p808,
                                          const struct EditorPageState* other) {
    return model == 0 ? p909 : model == 1 ? p808 : other;
}

static void selectModelPages(const Drum909Params& params) {
    const uint8_t* model = params.model;
    bdButton.states[0] = model[DR_BD] ? &bd0State808 : &bd0State;
    bdButton.states[1] = model[DR_BD] ? &bd1State808 : &bd1State;
    sdButton.states[0] = model[DR_SD] ? &sd0State808 : &sd0State;
    sdButton.states[1] = model[DR_SD] ? &sd1State808 : &sd1State;
    tomButton.states[0] = pick(model[DR_LT], &lt0State, &lt0State808, &lt0StateConga);
    tomButton.states[1] = pick(model[DR_MT], &mt0State, &mt0State808, &mt0StateConga);
    tomButton.states[2] = pick(model[DR_HT], &ht0State, &ht0State808, &ht0StateConga);
    percButton.states[0] = pick(model[DR_RS], &rs0State, &rs0State808, &rs0StateClaves);
    percButton.states[1] = pick(model[DR_CP], &cp0State, &cp0State808, &cp0StateMaracas);
    hatButton.states[0] = model[DR_CH] ? &ch0State808 : &ch0State;
    hatButton.states[1] = model[DR_OH] ? &oh0State808 : &oh0State;
#ifndef DRUM909_NO_RIDE_NO_CRASH
    cymbalButton.states[0] = model[DR_CR] ? &cr0State808 : &cr0State;
    cymbalButton.states[1] = model[DR_RD] ? &rd0State808 : &rd0State;
#endif
}

EditorDrum909::EditorDrum909() {
    theme_.headerBackground = COLOR_ORANGE;
    theme_.headerInstrumentColor = COLOR_BLACK;
    theme_.headerPresetName = COLOR_BLACK;

    theme_.titleBackgroundColor = COLOR_ORANGE;
    theme_.titleTextColor = COLOR_BLACK;

    theme_.infoPopupTitle = COLOR_ORANGE;

    theme_.pageLabelColor = COLOR_ORANGE;
    theme_.buttonBackground = COLOR_ORANGE;
    theme_.buttonBackgroundInactive = COLOR_ORANGE;
    theme_.buttonText = COLOR_BLACK;
    theme_.buttonTextInactive = COLOR_GRAY_DARK;
    theme_.buttonIndicatorActive = COLOR_WHITE;
    theme_.buttonIndicatorInactive = COLOR_BLACK;


#ifdef IMAGE_909
    // Logo starts at 17,145 and is 206x120
    theme_.oscilloX = 17 + 50;
    theme_.oscilloY = 145 + 37;
    theme_.oscilloW = 112;
    theme_.oscilloH = 48;

    theme_.meterRect.x = 17 + 170;
    theme_.meterRect.y = 145 + 12;
    theme_.meterRect.w = 14;
    theme_.meterRect.h = 52;
#else
//    tft_->fillArea(25, 147, 184, 113, COLOR_BLACK);
    theme_.oscilloX = 40;
    theme_.oscilloY = 160;
    theme_.oscilloW = 124;
    theme_.oscilloH = 80;

    theme_.meterRect.x = 170;
    theme_.meterRect.y = 160;
    theme_.meterRect.w = 15;
    theme_.meterRect.h = 80;
#endif
    theme_.meterVertical = true;
    theme_.meterColors = {COLOR_ORANGE_DARK, COLOR_ORANGE, COLOR_RED};
    theme_.oscilloTraceColor = COLOR_ORANGE;
}

void EditorDrum909::init(ScreenEditor* parent, SynthState* synthState, FirmwareTftDisplay* tft) {
    parent_ = parent;
    synthState_ = synthState;
    tft_ = tft;
    parent->insertEditor(this);
}

SynthEngineType EditorDrum909::getEngineType() const {
    return SYNTH_ENGINE_DRUM909;
}

const char* EditorDrum909::getTitleText() const {
    return "909";
}

const struct EditorMenu* EditorDrum909::getEngineMenu(int page) const {
    if (page == 0) {
        // At every call: the instrument or its preset may have changed.
        selectModelPages(params());
        return &drum909Menu;
    }
    if (page == 1) {
        return &drum909MixMenu;
    }
    if (page == 2) {
        return &drum909KitMenu;
    }
    return nullptr;
}

int EditorDrum909::getCommonPage(int page) const {
    if (page == 3) {
        return COMMON_PAGE_ARP_FX;
    }
    return COMMON_PAGE_NONE;
}

const Drum909Params& EditorDrum909::params() const {
    return *(const Drum909Params*)SynthEngineFactory::get(SYNTH_ENGINE_DRUM909, currentTimbre())->getPatchMemory();
}

void EditorDrum909::drawAlgorithm() {
#ifdef IMAGE_909
    tft_->drawLogoAt(&drum909BgLogo, 17, 145);
#else
    tft_->fillArea(17, 145, 200, 117, COLOR_BROWN);
    tft_->fillArea(25, 147, 184, 113, COLOR_BLACK);
#endif
}

const TftLogo* EditorDrum909::getLogo() const {
#ifdef IMAGE_909
    return &drum909TitleLogo;
#else
    return nullptr;
#endif
}

void EditorDrum909::displayEditorTitle() {
#ifdef IMAGE_909
    // 240x104 asset centred in the free title band (y=21..145).
    tft_->drawLogoAt(&drum909TitleLogo, 0, 31);
#else
    EditorEngine::displayEditorTitle();
#endif
}

void EditorDrum909::drawEditorButton(int button, const struct EditorMenu* editMenu, const struct EditorPageButton* page) {
    drawEditorButtonDefault(button, editMenu, page);
}

void EditorDrum909::printParameterName(int button, const EditorSlot& slot, const struct EditorMenu* editMenu,
                                       const struct EditorPageButton* page) {
    (void)page;

    tft_->setCharBackgroundColor(getTheme().backgroundColor);
    tft_->setCharColor(getTheme().paramNameColor);
    setRowCursor(button, false);

    // The third column starts at pixel 176; only 5 big chars fit before 240.
    const int width = (button % 3 == 2) ? 5 : 7;
    const x0x_param_t* desc = slot.kind == EditorSlotKind::Param ? drum909ParamDesc(slot.id, slot.context) : nullptr;
    if (desc != nullptr) {
        printParamName(tft_, editMenu == &drum909MixMenu ? mixParamName(slot.context, desc->name, params().model[DR_RD] != 0) : desc->name, width);
    } else {
        for (int i = 0; i < width; i++) {
            tft_->print(' ');
        }
    }
}

void EditorDrum909::displayParamValueImpl(int encoder, bool changed) {
    const EditorSlot slot = slotForEncoder(encoder);
    const bool isModel = slot.kind == EditorSlotKind::Param && slot.context == DRUM909_CONTEXT_MODEL;
    const TFT_COLOR color = isModel && !changed ? COLOR_ORANGE : themeValueColor(changed);

    setRowCursor(encoder, true);
    tft_->setCharBackgroundColor(getTheme().backgroundColor);
    tft_->setCharColor(color);

    const x0x_param_t* desc = slot.kind == EditorSlotKind::Param ? drum909ParamDesc(slot.id, slot.context) : nullptr;
    if (desc == nullptr) {
        tft_->print("     ");
        return;
    }

    const int value = drum909ParamValue(params(), slot.id, slot.context);
    if (desc->names != nullptr) {
        printName(tft_, desc->names[value]);
    } else {
        printValue(tft_, value);
    }
}

void EditorDrum909::encoderTurned(int encoder, int ticks) {
    const EditorSlot slot = slotForEncoder(encoder);
    if (slot.kind != EditorSlotKind::Param) {
        return;
    }
    const x0x_param_t* desc = drum909ParamDesc(slot.id, slot.context);
    if (desc == nullptr) {
        return;
    }

    const int oldValue = drum909ParamValue(params(), slot.id, slot.context);
    int newValue = oldValue + ticks;
    if (newValue < 0) {
        newValue = 0;
    } else if (newValue > (int)desc->max) {
        newValue = (int)desc->max;
    }
    if (newValue != oldValue) {
        synthState_->propagateNewEngineParamValue(currentTimbre(), slot.id, slot.context, (float)oldValue, (float)newValue);
    }
}

void EditorDrum909::newEngineParamValue(int& refreshStatus, int timbre, int paramId, int context, float oldValue, float newValue) {
    (void)timbre;
    (void)oldValue;
    (void)newValue;

    // The model decides the parameters of the page: draw it again.
    if (context == DRUM909_CONTEXT_MODEL && synthState_->fullState_.mainPage == 0) {
        refreshStatus = 20;
        return;
    }

    for (int e = 0; e < NUMBER_OF_ENCODERS; e++) {
        const EditorSlot slot = slotForEncoder(e);
        if (slot.kind == EditorSlotKind::Param && (int)slot.context == context && (int)slot.id == paramId) {
            displayParamValue(e);
        }
    }
}

void EditorDrum909::buttonPressed(int button) {
    struct FullState* fullState = &synthState_->fullState_;
    int mainPage = fullState->mainPage;
    const struct EditorMenu* editMenu = currentEditMenu();
    const struct EditorPageButton* page = currentPage();
    if (editMenu == nullptr || page == nullptr) {
        return;
    }

    switch (button) {
    case BUTTON_SWITCH_EDIT:
    case BUTTON_SWITCH_MENU:
        fullState->mainPage = -1;
        break;
    case BUTTON_SWITCH_1:
    case BUTTON_SWITCH_2:
    case BUTTON_SWITCH_3:
    case BUTTON_SWITCH_4:
    case BUTTON_SWITCH_5:
    case BUTTON_SWITCH_6:
        if (editPage_ == button) {
            if (page->stateCount > 0) {
                uint8_t& state = buttonStateRef(page->buttonId);
                state = (state + 1) % page->stateCount;
            }
        } else if (button < editMenu->buttonCount) {
            if (editMenu->buttons[button]->stateCount > 0) {
                setEditPageSelected(mainPage, button);
                editPage_ = button;
            }
        }
        break;
    }

    synthState_->propagateNewScreenPage();
}

void EditorDrum909::slowTick() {
}


static const EditorInfo drum909Info = {
    "909",
    drum909InfoLines,
};

EditorInfo EditorDrum909::getInfo() const {
    return drum909Info;
}

void EditorDrum909::refreshOscilloBG() {
    tft_->oscilloBgActionClear();
}
