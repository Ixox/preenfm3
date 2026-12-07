/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "EditorTb303.h"

#ifdef IMAGE_303
#include "AcidLogo.h"
#endif
#include "ScreenEditor.h"
#include "SynthState.h"
#include "Tb303Params.h"
#include "Timbre.h"

static const char* const tb303InfoLines[] = {
    "TB-303 acid bass synth",
    "", "",
    "Open303 (MIT)",
    "by Robin Schmidt",
    "", 
    "JC-303 (GPL-3.0)",
    "by midilab",
    "", 
    "dm-Rat (GPL-3.0)",
    "by Dave Mollen",
    nullptr,
};


static const char* tb303ParamNames[TB303_PARAM_COUNT] = {
    "Cutoff", "Reso", "EnvMd", "Decay",  "Accent", "Volum", "Wave",  "Tuning", "Devil",
    "NDecay", "ADec", "FbHpf", "Attack", "Slide",  "Model", "Drive", "Mix",    "OvSmp",
};

// Fixed Y of the main-page "303" label (to the right of the centred logo).
static const int TB303_LABEL_Y = 190;

// clang-format off
static const struct EditorPageState tb303MainState = {
    "303",
    {
        BUTTON_SIMPLE_PARAM(TB303_CUTOFF),
        BUTTON_SIMPLE_PARAM(TB303_RESONANCE),
        BUTTON_SIMPLE_PARAM(TB303_ENV_MOD),
        BUTTON_SIMPLE_PARAM(TB303_DECAY),
        BUTTON_SIMPLE_PARAM(TB303_ACCENT),
        BUTTON_SIMPLE_PARAM(TB303_VOLUME)
    }
};

static const struct EditorPageState tb303DevilState = {
    "DEVIL",
    {
        BUTTON_SIMPLE_PARAM(TB303_DEVIL),
        BUTTON_SIMPLE_PARAM(TB303_NORMAL_DECAY),
        BUTTON_SIMPLE_PARAM(TB303_ACCENT_DECAY),
        BUTTON_SIMPLE_PARAM(TB303_FEEDBACK_HPF),
        BUTTON_SIMPLE_PARAM(TB303_SOFT_ATTACK),
        BUTTON_SIMPLE_PARAM(TB303_SLIDE_TIME)
    }
};

static const struct EditorPageState tb303DriveState = {
    "DRIVE",
    {
        BUTTON_SIMPLE_PARAM(TB303_DRIVE_MODEL),
        BUTTON_SIMPLE_PARAM(TB303_DRIVE),
        BUTTON_SIMPLE_PARAM(TB303_DRIVE_MIX),
        BUTTON_EMPTY(),
        BUTTON_EMPTY(),
        BUTTON_EMPTY()
    }
};

static const struct EditorPageState tb303GlobalState = {
    "GLOBAL",
    {
        BUTTON_SIMPLE_PARAM(TB303_WAVEFORM),
        BUTTON_SIMPLE_PARAM(TB303_TUNING),
        BUTTON_SIMPLE_PARAM(TB303_OVERSAMPLING),
        BUTTON_EMPTY(),
        BUTTON_EMPTY(),
        BUTTON_EMPTY()
    }
};

static const struct EditorPageButton tb303MainButton = {"303", BUTTONID_ENGINE_PAGE_1, 1, {&tb303MainState}};
static const struct EditorPageButton tb303DevilButton = {"DEVIL", BUTTONID_ENGINE_PAGE_2, 1, {&tb303DevilState}};
static const struct EditorPageButton tb303DriveButton = {"DRIVE", BUTTONID_ENGINE_PAGE_3, 1, {&tb303DriveState}};
static const struct EditorPageButton tb303GlobalButton = {"GLOBAL", BUTTONID_ENGINE_PAGE_4, 1, {&tb303GlobalState}};

static const struct EditorMenu tb303Menu = {
    "303",
    4,
    {&tb303MainButton, &tb303DevilButton, &tb303DriveButton, &tb303GlobalButton}
};
// clang-format on

static float clampf(float value, float minValue, float maxValue) {
    if (value < minValue) {
        return minValue;
    }
    if (value > maxValue) {
        return maxValue;
    }
    return value;
}

static float getTb303ParamValue(const Tb303Params* params, int paramId) {
    return tb303ParamValue(params, paramId);
}

EditorTb303::EditorTb303() {
    theme_.backgroundColor = COLOR_BLACK;

    theme_.headerBackground = COLOR_YELLOW_DARK;
    theme_.headerInstrumentColor = COLOR_BLACK;
    theme_.headerPresetName = COLOR_BLACK;

    theme_.titleBackgroundColor = COLOR_YELLOW;
    theme_.titleTextColor = COLOR_BLACK;

    theme_.pageLabelBackground = COLOR_YELLOW;
    theme_.pageLabelColor = COLOR_BLACK;

    theme_.buttonBackground = COLOR_YELLOW;
    theme_.buttonBackgroundInactive = COLOR_YELLOW_DARK;
    theme_.buttonText = COLOR_BLACK;
    theme_.buttonTextInactive = COLOR_GRAY_DARK;
    theme_.buttonIndicatorActive = COLOR_WHITE;
    theme_.buttonIndicatorInactive = COLOR_YELLOW;

    theme_.paramNameColor = COLOR_YELLOW_LIGHT;
    theme_.paramValueColor = COLOR_YELLOW_LIGHT;
    theme_.paramValueChangedColor = COLOR_RED;

    theme_.infoPopupTitle = COLOR_GREEN_LIGHT;

    theme_.oscilloX = 8;
    theme_.oscilloW = 142;

    theme_.meterVertical = true;
    theme_.meterRect.x = 216;
    theme_.meterRect.y = 160;
    theme_.meterRect.w = 16;
    theme_.meterRect.h = 100;
    theme_.meterColors = {COLOR_YELLOW, COLOR_YELLOW, COLOR_RED};
}

void EditorTb303::init(ScreenEditor* parent, SynthState* synthState, FirmwareTftDisplay* tft) {
    parent_ = parent;
    synthState_ = synthState;
    tft_ = tft;
    parent->insertEditor(this);
}

SynthEngineType EditorTb303::getEngineType() const {
    return SYNTH_ENGINE_TB303;
}

const char* EditorTb303::getTitleText() const {
    return "303";
}

const struct EditorMenu* EditorTb303::getEngineMenu(int page) const {
    if (page == 0) {
        return &tb303Menu;
    }
    return nullptr;
}

int EditorTb303::getCommonPage(int page) const {
    if (page == 1) {
        return COMMON_PAGE_ARP_FX;
    }
    return COMMON_PAGE_NONE;
}

int EditorTb303::currentTimbre() const {
    return synthState_->getCurrentTimbre();
}

Timbre* EditorTb303::timbre() {
    return synthState_->getTimbre(currentTimbre());
}

void EditorTb303::drawEditorButton(int button, const struct EditorMenu* editMenu, const struct EditorPageButton* page) {
    drawEditorButtonDefault(button, editMenu, page);
}

void EditorTb303::printParameterName(int button, const EditorSlot& slot, const struct EditorMenu* editMenu,
                                     const struct EditorPageButton* page) {
    (void)editMenu;
    (void)page;

    uint8_t x = getEncoderX(button);
    tft_->setCharBackgroundColor(getTheme().backgroundColor);
    tft_->setCharColor(getTheme().paramNameColor);
    tft_->setCursor(x, button > 2 ? LINE_PARAM_NAME2 : LINE_PARAM_NAME1);
    if (slot.kind == EditorSlotKind::Param) {
        tft_->print(tb303ParamNames[slot.id]);
    } else {
        tft_->print("     ");
    }
}

void EditorTb303::displayParamValue(int encoder, TFT_COLOR color) {
    if (color == COLOR_WHITE) {
        color = getTheme().paramValueColor;
    } else if (color == COLOR_YELLOW) {
        color = getTheme().paramValueChangedColor;
    }
    const EditorSlot slot = slotForEncoder(encoder);

    uint8_t x = getEncoderX(encoder);
    tft_->setCursor(x, encoder > 2 ? LINE_PARAM_VALUE2 : LINE_PARAM_VALUE1);
    tft_->setCharBackgroundColor(getTheme().backgroundColor);
    tft_->setCharColor(color);

    if (slot.kind != EditorSlotKind::Param) {
        tft_->print("     ");
        return;
    }

    Tb303Params* params = (Tb303Params*)timbre()->getPatchMemory();
    const float value = getTb303ParamValue(params, slot.id);

    switch (slot.id) {
    case TB303_WAVEFORM:
        tft_->printStringWithSpace(value >= 0.5f ? "Sqr" : "Saw");
        break;
    case TB303_DEVIL:
        tft_->printStringWithSpace(value >= 0.5f ? "On" : "Off");
        break;
    case TB303_DRIVE_MODEL:
        tft_->printStringWithSpace(value >= 0.5f ? "RAT" : "Soft");
        break;
    case TB303_OVERSAMPLING:
        tft_->printStringWithSpace(value < 0.5f ? "Off" : (value < 1.5f ? "2x" : "4x"));
        break;
    default:
        tft_->printValueWithSpace((int)(value * 100.0f + 0.5f));
        break;
    }
}

void EditorTb303::encoderTurned(int encoder, int ticks) {
    const EditorSlot slot = slotForEncoder(encoder);
    if (slot.kind != EditorSlotKind::Param) {
        return;
    }

    Tb303Params* params = (Tb303Params*)timbre()->getPatchMemory();
    const float oldValue = getTb303ParamValue(params, slot.id);

    float step;
    float maxValue = 1.0f;
    switch (slot.id) {
    case TB303_WAVEFORM:
    case TB303_DEVIL:
    case TB303_DRIVE_MODEL:
        step = 1.0f;
        break;
    case TB303_OVERSAMPLING:
        step = 1.0f;
        maxValue = 2.0f;
        break;
    default:
        step = 0.02f;
        break;
    }

    const float newValue = clampf(oldValue + (float)ticks * step, 0.0f, maxValue);
    if (newValue != oldValue) {
        synthState_->propagateNewEngineParamValue(currentTimbre(), slot.id, 0, oldValue, newValue);
    }
}

void EditorTb303::newEngineParamValue(int& refreshStatus, int timbre, int paramId, int context, float oldValue, float newValue) {
    (void)refreshStatus;
    (void)timbre;
    (void)context;
    (void)oldValue;
    (void)newValue;

    const struct EditorPageButton* page = currentPage();
    if (page == nullptr) {
        return;
    }

    for (int e = 0; e < NUMBER_OF_ENCODERS; e++) {
        const EditorSlot slot = page->states[getButtonState(page)]->slots[e];
        if (slot.kind == EditorSlotKind::Param && (int)slot.id == paramId) {
            displayParamValue(e, COLOR_WHITE);
        }
    }
}

void EditorTb303::buttonPressed(int button) {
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

void EditorTb303::displayEditorTitle() {
#ifdef IMAGE_303
    // 70x70 asset centred in the free title band (like the preenFM3 logo).
    tft_->drawLogoAt(&acidLogo, (TFT_WIDTH - acidLogo.width) / 2, 55);
#else
    EditorEngine::displayEditorTitle();
#endif
}

// Static "303" label on the main page, to the right of the centred logo, at a
// fixed Y. Only the colour changes (follows the BYOS "Your/Synth/Here" pattern:
// drawn from drawAlgorithm(), re-tinted from slowTick()).
void EditorTb303::drawAlgorithm() {
    static const TFT_COLOR colors[] = {COLOR_YELLOW, COLOR_YELLOW_LIGHT, COLOR_YELLOW_DARK};

    const int regionX = theme_.oscilloX + theme_.oscilloW + 2; // right of the oscillo
    const int regionW = 60;
    const int textW = 3 * Font_Large.stepX;
    const int x = regionX + (regionW - textW) / 2;
    const int y = TB303_LABEL_Y;

    // Clear only the label rect so the logo to the left is untouched.
    tft_->fillArea(x, y, textW, Font_Large.stepY, getTheme().backgroundColor);
    tft_->setCharBackgroundColor(getTheme().backgroundColor);
    tft_->setCharColor(colors[algoColorPhase_ % 3]);
    tft_->setCursorInPixel(x, y);
    tft_->print("303");
}

void EditorTb303::slowTick() {
    algoColorPhase_ = (algoColorPhase_ + 1) % 3;
    drawAlgorithm();
}

static const EditorInfo tb303Info = {
    "303",
    tb303InfoLines,
};

EditorInfo EditorTb303::getInfo() const {
    return tb303Info;
}

void EditorTb303::refreshOscilloBG() {
    tft_->oscilloBgActionClear();
}
