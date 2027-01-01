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
#include "Tb303Picture.h"
#include "Timbre.h"

#include <math.h>
#include <string.h>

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
    "Cutoff", "Reso", "EnvMd", "Decay",  "Accent", "Volume", "Wave",  "Tuning", "Devil",
    "VolDec", "AccDec", "FbHpf", "Attack", "Slide",  "Model", "Drive", "Mix",    "OvSmp",
};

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

// The values in their units, with the ranges of Tb303Engine.
static float cutoffHz(float value) {
    return 314.0f * powf(2394.0f / 314.0f, clampf(value, 0.0f, 1.0f));
}

static float decayMs(float value, bool devil) {
    const float low = devil ? 30.0f : 200.0f;
    const float high = devil ? 3000.0f : 2000.0f;
    return low * powf(high / low, clampf(value, 0.0f, 1.0f));
}

// Volume and accent decays, which are fixed without Devil
static float volumeDecayMs(const Tb303Params& params) {
    return params.devil >= 0.5f ? 30.0f + 2970.0f * clampf(params.normalDecay, 0.0f, 1.0f) : 1230.0f;
}

static float accentDecayMs(const Tb303Params& params) {
    return params.devil >= 0.5f ? 30.0f + 2970.0f * clampf(params.accentDecay, 0.0f, 1.0f) : 200.0f;
}

static float attackMs(const Tb303Params& params) {
    return params.devil >= 0.5f ? 0.3f * powf(3000.0f / 0.3f, clampf(params.softAttack, 0.0f, 1.0f)) : 3.0f;
}

static float slideMs(const Tb303Params& params) {
    return params.devil >= 0.5f ? 2.0f + 358.0f * clampf(params.slideTime, 0.0f, 1.0f) : 60.0f;
}

static float feedbackHighpassHz(const Tb303Params& params) {
    return params.devil >= 0.5f ? 350.0f * powf(100.0f / 350.0f, clampf(params.feedbackHpf, 0.0f, 1.0f)) : 150.0f;
}

static char* appendNumber(char* out, int number) {
    if (number >= 10) {
        out = appendNumber(out, number / 10);
    }
    *out++ = (char)('0' + number % 10);
    return out;
}

// `number` / 100, with two decimals
static char* appendHundredths(char* out, int number) {
    out = appendNumber(out, number / 100);
    *out++ = '.';
    *out++ = (char)('0' + number / 10 % 10);
    *out++ = (char)('0' + number % 10);
    return out;
}

static void setWithUnit(ParamCell& cell, char* text, char* end, const char* unit) {
    while (*unit != 0) {
        *end++ = *unit++;
    }
    *end = 0;
    cell.setText(text);
}

static void setIntUnit(ParamCell& cell, float value, const char* unit) {
    char text[10];
    char* end = text;
    int number = (int)floorf(value + 0.5f);
    if (number < 0) {
        *end++ = '-';
        number = -number;
    }
    setWithUnit(cell, text, appendNumber(end, number), unit);
}

// "0.3ms", "632ms" or "1.23s"
static void setTime(ParamCell& cell, float ms) {
    char text[10];
    if (ms >= 999.5f) {
        setWithUnit(cell, text, appendHundredths(text, (int)(ms * 0.1f + 0.5f)), "s");
    } else if (ms < 2.95f) {
        const int tenths = (int)(ms * 10.0f + 0.5f);
        char* end = appendNumber(text, tenths / 10);
        *end++ = '.';
        *end++ = (char)('0' + tenths % 10);
        setWithUnit(cell, text, end, "ms");
    } else {
        setIntUnit(cell, ms, "ms");
    }
}

// The cutoff and its envelopes, with the ranges of Tb303Engine and the formulas
// of rosic::Open303.
static void setFilterPicture(FilterPicture& picture, const Tb303Params& params) {
    const bool devil = params.devil >= 0.5f;
    const float cutoffPosition = clampf(params.cutoff, 0.0f, 1.0f);
    const float cutoff = cutoffHz(params.cutoff);
    const float envMod = clampf(params.envMod, 0.0f, 1.0f);
    // Open303::calculateEnvModScalerAndOffset()
    const float scaler = (1.0f - cutoffPosition) * (3.773996f * envMod + 0.736966f) + cutoffPosition * (4.194549f * envMod + 0.864345f);
    const float offset = 0.048293f * cutoffPosition + 0.294391f;

    picture.restHz = cutoff * exp2f(-scaler * offset);
    picture.envOctaves = scaler;
    picture.accentOctaves = clampf(params.accent, 0.0f, 1.0f);
    picture.resonance = clampf(params.resonance, 0.0f, 1.0f);
    picture.attackMs = attackMs(params);
    picture.decayMs = decayMs(params.decay, devil);
    picture.accentDecayMs = accentDecayMs(params);
    picture.feedbackHighpassHz = feedbackHighpassHz(params);
    picture.volumeDecayMs = volumeDecayMs(params);
}

// Ignored by the engine without Devil
static bool isDevilParam(int paramId) {
    return paramId >= TB303_NORMAL_DECAY && paramId <= TB303_SLIDE_TIME;
}

EditorTb303::EditorTb303() {
    theme_.backgroundColor = COLOR_BLACK;

    theme_.titleBackgroundColor = COLOR_YELLOW;
    theme_.titleTextColor = COLOR_BLACK;

    theme_.pageLabelBackground = COLOR_YELLOW;
    theme_.pageLabelColor = COLOR_BLACK;

    theme_.buttonColor = COLOR_YELLOW;


    theme_.infoPopupTitle = COLOR_GREEN_LIGHT;

    // Same gap on the sides of the oscilloscope and of the meter.
    theme_.oscilloX = 16;
    theme_.oscilloW = 176;

    theme_.meterVertical = true;
    theme_.meterRect.x = 208;
    theme_.meterRect.y = 160;
    theme_.meterRect.w = 16;
    theme_.meterRect.h = 100;
    theme_.meterColors = {COLOR_YELLOW, COLOR_ORANGE, COLOR_RED};
    theme_.oscilloTraceColor = COLOR_YELLOW;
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

void EditorTb303::readParamCell(int encoder, ParamCell& cell) {
    const EditorSlot slot = slotForEncoder(encoder);
    if (slot.kind != EditorSlotKind::Param) {
        return;
    }

    Tb303Params* params = (Tb303Params*)timbre()->getPatchMemory();
    const float value = getTb303ParamValue(params, slot.id);
    const int choice = (int)(value + 0.5f);

    cell.setName(tb303ParamNames[slot.id]);
    if (params->devil < 0.5f && isDevilParam(slot.id)) {
        cell.setReadOnly();
    }
    switch (slot.id) {
    case TB303_WAVEFORM:
        cell.setText(choice ? "Sqr" : "Saw");
        cell.setChoice(choice, 2);
        break;
    case TB303_DEVIL:
        cell.setText(choice ? "On" : "Off");
        cell.setChoice(choice, 2);
        break;
    case TB303_DRIVE_MODEL:
        cell.setText(choice ? "RAT" : "Soft");
        cell.setChoice(choice, 2);
        break;
    case TB303_OVERSAMPLING:
        cell.setText(choice == 0 ? "Off" : (choice == 1 ? "2x" : "4x"));
        cell.setChoice(choice, 3);
        break;
    case TB303_CUTOFF: {
        char text[10];
        setWithUnit(cell, text, appendHundredths(text, (int)(cutoffHz(value) * 0.1f + 0.5f)), "kHz");
        cell.setRange(value, 0.0f, 1.0f);
        break;
    }
    case TB303_DECAY:
    case TB303_NORMAL_DECAY:
    case TB303_ACCENT_DECAY:
    case TB303_SOFT_ATTACK:
    case TB303_SLIDE_TIME:
        setTime(cell, slot.id == TB303_DECAY          ? decayMs(value, params->devil >= 0.5f)
                      : slot.id == TB303_NORMAL_DECAY ? volumeDecayMs(*params)
                      : slot.id == TB303_ACCENT_DECAY ? accentDecayMs(*params)
                      : slot.id == TB303_SOFT_ATTACK  ? attackMs(*params)
                                                      : slideMs(*params));
        cell.setRange(value, 0.0f, 1.0f);
        break;
    case TB303_FEEDBACK_HPF:
        setIntUnit(cell, feedbackHighpassHz(*params), "Hz");
        cell.setRange(value, 0.0f, 1.0f);
        break;
    case TB303_TUNING:
        setIntUnit(cell, 400.0f + 80.0f * value, "Hz");
        cell.setRange(value, 0.0f, 1.0f);
        break;
    case TB303_VOLUME:
        setIntUnit(cell, -60.0f + 60.0f * value, "dB");
        cell.setRange(value, 0.0f, 1.0f);
        break;
    default:
        cell.setInt((int)(value * 100.0f + 0.5f));
        cell.setRange(value, 0.0f, 1.0f);
        break;
    }
}

void EditorTb303::encoderTurned(int encoder, int ticks) {
    const EditorSlot slot = slotForEncoder(encoder);
    if (slot.kind != EditorSlotKind::Param) {
        return;
    }

    Tb303Params* params = (Tb303Params*)timbre()->getPatchMemory();
    if (params->devil < 0.5f && isDevilParam(slot.id)) {
        return;
    }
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

    sweepView_ = false;
    synthState_->propagateNewScreenPage();
}

const TftLogo* EditorTb303::getLogo() const {
#ifdef IMAGE_303
    return &acidLogo;
#else
    return nullptr;
#endif
}

void EditorTb303::displayEditorTitle() {
#ifdef IMAGE_303
    // 240x104 drawing of a TB-303, centred above the oscilloscope.
    tft_->drawLogoAt(&acidLogo, (TFT_WIDTH - acidLogo.width) / 2, 38);
#else
    EditorEngine::displayEditorTitle();
#endif
}

void EditorTb303::slowTick() {
    // Changes by MIDI: drawn again only when the picture is different.
    if (synthState_->fullState_.mainPage == 0) {
        showFilter(false, -1, 0.0f);
    }
}

static const EditorInfo tb303Info = {
    "303",
    tb303InfoLines,
};

EditorInfo EditorTb303::getInfo() const {
    return tb303Info;
}

void EditorTb303::showFilter(bool force, int changedId, float newValue) {
    Tb303Params params = *(const Tb303Params*)timbre()->getPatchMemory();
    if (changedId >= 0) {
        // The engine may not have stored it yet
        tb303SetParamValue(&params, changedId, newValue);
    }

    FilterPicture picture;
    memset(&picture, 0, sizeof(picture));
    setFilterPicture(picture, params);
    picture.sweep = sweepView_ ? 1 : 0;
    static_assert(sizeof(FilterPicture) <= OSCILLO_PICTURE_BYTES, "FilterPicture is too big");
    tft_->oscilloBgActionPicture(paintTb303Filter, &picture, sizeof(picture), force);
}

void EditorTb303::refreshOscilloBG() {
    // The main page only shows the live sound
    if (synthState_->fullState_.mainPage == 0) {
        showFilter(true, -1, 0.0f);
    } else {
        tft_->oscilloBgActionClear();
    }
}

void EditorTb303::newEngineParamValue(int& refreshStatus, int timbre, int paramId, int context, float oldValue, float newValue) {
    (void)refreshStatus;
    (void)context;
    (void)oldValue;

    if (synthState_->fullState_.mainPage != 0 || timbre != currentTimbre()) {
        return;
    }
    // The knobs of only one view switch to it, the others keep the current one.
    const bool devil = ((const Tb303Params*)this->timbre()->getPatchMemory())->devil >= 0.5f;
    switch (paramId) {
    case TB303_CUTOFF:
    case TB303_RESONANCE:
        sweepView_ = false;
        break;
    case TB303_DECAY:
    case TB303_DEVIL:
        sweepView_ = true;
        break;
    case TB303_FEEDBACK_HPF:
        // Ignored by the engine without Devil, as the ones below
        if (devil) {
            sweepView_ = false;
        }
        break;
    case TB303_NORMAL_DECAY:
    case TB303_ACCENT_DECAY:
    case TB303_SOFT_ATTACK:
        if (devil) {
            sweepView_ = true;
        }
        break;
    }
    showFilter(true, paramId, newValue);

    // The other knobs of the page are greyed out or back
    if (paramId == TB303_DEVIL) {
        for (int e = 0; e < NUMBER_OF_ENCODERS; e++) {
            displayParamValue(e);
        }
    }
}

void EditorTb303::newTimbre() {
    sweepView_ = false;
}
