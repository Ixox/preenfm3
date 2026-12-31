/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "EditorFmini.h"

#include "FminiParams.h"
#include "ScreenEditor.h"
#include "SynthState.h"
#include "Timbre.h"

static const char* const fminiInfoLines[] = {
    "Minimoog emulation",
    "", "",
    "fmini-1 (GPL-3.0)",
    "by ruppert",
    "",
    "Felucca-Engines (MIT)",
    "by Hugelton",
    nullptr,
};

struct FminiParamDesc {
    const char* name;
    int16_t min;
    int16_t max;
};

// Indexed by FMINI_P_* (FminiDsp.h).
static const FminiParamDesc fminiParamDesc[FMINI_P_COUNT] = {
    {"Wave", 0, 6},   {"Detn", 0, 127}, {"Mix", 0, 127},   {"Nois", 0, 127}, {"Cut", 0, 127}, {"Res", 0, 127}, {"Drv", 0, 127},
    {"KTrk", 0, 127}, {"Type", 0, 2},   {"EnvA", -64, 63}, {"Att", 0, 127},  {"Dec", 0, 127}, {"Sus", 0, 127}, {"Rel", 0, 127},
};

static const char* fminiWaveNames[7] = {"Saw", "Squ", "Tri", "Sin", "PWM", "Syn", "Sub"};
static const char* fminiFilterNames[3] = {"LP", "BP", "HP"};

// clang-format off
static const struct EditorPageState fminiOscState = {
    "OSC",
    {
        BUTTON_SIMPLE_PARAM(FMINI_P_WAVE),
        BUTTON_SIMPLE_PARAM(FMINI_P_DTN),
        BUTTON_SIMPLE_PARAM(FMINI_P_MIX),
        BUTTON_SIMPLE_PARAM(FMINI_P_NOIS),
        BUTTON_EMPTY(),
        BUTTON_EMPTY()
    }
};

static const struct EditorPageState fminiFilterState = {
    "FLT",
    {
        BUTTON_SIMPLE_PARAM(FMINI_P_FTYPE),
        BUTTON_SIMPLE_PARAM(FMINI_P_CUT),
        BUTTON_SIMPLE_PARAM(FMINI_P_RES),
        BUTTON_SIMPLE_PARAM(FMINI_P_DRV),
        BUTTON_SIMPLE_PARAM(FMINI_P_KTR),
        BUTTON_SIMPLE_PARAM(FMINI_P_FENV)
    }
};

static const struct EditorPageState fminiEnvState = {
    "ENV",
    {
        BUTTON_SIMPLE_PARAM(FMINI_P_ATK),
        BUTTON_SIMPLE_PARAM(FMINI_P_DEC),
        BUTTON_SIMPLE_PARAM(FMINI_P_SUS),
        BUTTON_SIMPLE_PARAM(FMINI_P_REL),
        BUTTON_EMPTY(),
        BUTTON_EMPTY()
    }
};

static const struct EditorPageButton fminiOscButton = {"OSC", BUTTONID_ENGINE_PAGE_1, 1, {&fminiOscState}};
static const struct EditorPageButton fminiFilterButton = {"FLT", BUTTONID_ENGINE_PAGE_2, 1, {&fminiFilterState}};
static const struct EditorPageButton fminiEnvButton = {"ENV", BUTTONID_ENGINE_PAGE_3, 1, {&fminiEnvState}};

static const struct EditorMenu fminiMenu = {
    "FMini",
    3,
    {&fminiOscButton, &fminiFilterButton, &fminiEnvButton}
};
// clang-format on

EditorFmini::EditorFmini() {
    theme_.backgroundColor = COLOR_BLACK;

    theme_.titleBackgroundColor = COLOR_BROWN_DARK;
    theme_.titleTextColor = COLOR_WHITE;

    theme_.pageLabelBackground = COLOR_BROWN;
    theme_.pageLabelColor = COLOR_BLACK;

    theme_.buttonColor = COLOR_BROWN_LIGHT;


    theme_.infoPopupTitle = COLOR_BROWN_LIGHT;

    theme_.oscilloX = 60;
    theme_.oscilloW = 160;

    theme_.meterVertical = true;
    theme_.meterRect.x = 20;
    theme_.meterRect.y = 160;
    theme_.meterRect.w = 20;
    theme_.meterRect.h = 100;
    theme_.meterColors = {COLOR_GREEN, COLOR_ORANGE, COLOR_RED};
}

void EditorFmini::init(ScreenEditor* parent, SynthState* synthState, FirmwareTftDisplay* tft) {
    parent_ = parent;
    synthState_ = synthState;
    tft_ = tft;
    parent->insertEditor(this);
}

SynthEngineType EditorFmini::getEngineType() const {
    return SYNTH_ENGINE_FMINI;
}

const char* EditorFmini::getTitleText() const {
    return "FMini";
}

const struct EditorMenu* EditorFmini::getEngineMenu(int page) const {
    if (page == 0) {
        return &fminiMenu;
    }
    return nullptr;
}

int EditorFmini::getCommonPage(int page) const {
    if (page == 1) {
        return COMMON_PAGE_ARP_FX;
    }
    return COMMON_PAGE_NONE;
}

int EditorFmini::currentTimbre() const {
    return synthState_->getCurrentTimbre();
}

Timbre* EditorFmini::timbre() {
    return synthState_->getTimbre(currentTimbre());
}

void EditorFmini::drawEditorButton(int button, const struct EditorMenu* editMenu, const struct EditorPageButton* page) {
    drawEditorButtonDefault(button, editMenu, page);
}

void EditorFmini::readParamCell(int encoder, ParamCell& cell) {
    const EditorSlot slot = slotForEncoder(encoder);
    if (slot.kind != EditorSlotKind::Param) {
        return;
    }

    const FminiParams* params = (const FminiParams*)timbre()->getPatchMemory();
    const FminiParamDesc& desc = fminiParamDesc[slot.id];
    const int value = ((const int16_t*)params)[slot.id];
    const int choice = value < 0 ? 0 : (value > desc.max ? desc.max : value);

    cell.setName(desc.name);
    switch (slot.id) {
    case FMINI_P_WAVE:
        cell.setText(fminiWaveNames[choice]);
        cell.setChoice(choice, desc.max + 1);
        break;
    case FMINI_P_FTYPE:
        cell.setText(fminiFilterNames[choice]);
        cell.setChoice(choice, desc.max + 1);
        break;
    default:
        cell.setInt(value);
        cell.setRange(value, desc.min, desc.max);
        break;
    }
}

void EditorFmini::encoderTurned(int encoder, int ticks) {
    const EditorSlot slot = slotForEncoder(encoder);
    if (slot.kind != EditorSlotKind::Param) {
        return;
    }

    const FminiParams* params = (const FminiParams*)timbre()->getPatchMemory();
    const FminiParamDesc& desc = fminiParamDesc[slot.id];
    const int oldValue = ((const int16_t*)params)[slot.id];

    int newValue = oldValue + ticks;
    if (newValue < desc.min) {
        newValue = desc.min;
    } else if (newValue > desc.max) {
        newValue = desc.max;
    }

    if (newValue != oldValue) {
        synthState_->propagateNewEngineParamValue(currentTimbre(), slot.id, 0, (float)oldValue, (float)newValue);
    }
}

void EditorFmini::buttonPressed(int button) {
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

void EditorFmini::slowTick() {
}


static const EditorInfo fminiInfo = {
    "FMini",
    fminiInfoLines,
};

EditorInfo EditorFmini::getInfo() const {
    return fminiInfo;
}

void EditorFmini::refreshOscilloBG() {
    tft_->oscilloBgActionClear();
}

