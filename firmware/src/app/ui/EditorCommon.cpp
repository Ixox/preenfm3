/*
 * Copyright 2026 Xavier Hosxe
 *
 * Author: Xavier Hosxe (xavier . hosxe (at) gmail . com)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "EditorCommon.h"

#include <string.h>

#include "FirmwareTftDisplay.h"
#include "ScreenEditor.h"
#include "SynthState.h"
#include "Timbre.h"
#include "stm32h7xx_hal.h"

// clang-format off
static const EditorPageState arp1GenericState = {
    "Arpeggiator",
    {
        BUTTON_SIMPLE_PARAM((uint16_t)commonParam(CommonBlock::Arp1, 0, 0), CONTEXT_COMMON),
        BUTTON_SIMPLE_PARAM((uint16_t)commonParam(CommonBlock::Arp1, 0, 1), CONTEXT_COMMON),
        BUTTON_SIMPLE_PARAM((uint16_t)commonParam(CommonBlock::Arp1, 0, 2), CONTEXT_COMMON),
        BUTTON_SIMPLE_PARAM((uint16_t)commonParam(CommonBlock::Arp1, 0, 3), CONTEXT_COMMON),
        BUTTON_SIMPLE_PARAM((uint16_t)commonParam(CommonBlock::Arp2, 0, 1), CONTEXT_COMMON),
        BUTTON_SIMPLE_PARAM((uint16_t)commonParam(CommonBlock::Arp2, 0, 2), CONTEXT_COMMON),
    } };

static const EditorPageState arp2GenericState = {
    "Arpeggiator",
    {
        BUTTON_SIMPLE_PARAM((uint16_t)commonParam(CommonBlock::Arp2, 0, 0), CONTEXT_COMMON),
        BUTTON_SIMPLE_PARAM((uint16_t)commonParam(CommonBlock::Arp2, 0, 3), CONTEXT_COMMON),
        { EditorSlotKind::Custom, 0, (uint8_t)EditorCustomContext::ArpPattern },
        { EditorSlotKind::Custom, 1, (uint8_t)EditorCustomContext::ArpPattern },
        { EditorSlotKind::Custom, 2, (uint8_t)EditorCustomContext::ArpPattern },
        { EditorSlotKind::Custom, 3, (uint8_t)EditorCustomContext::ArpPattern },
    } };

static const EditorPageState arp3GenericState = {
    "Arp Feel",
    {
        { EditorSlotKind::Custom, 0, (uint8_t)EditorCustomContext::ArpAdvanced },
        { EditorSlotKind::Custom, 1, (uint8_t)EditorCustomContext::ArpAdvanced },
        { EditorSlotKind::Custom, 2, (uint8_t)EditorCustomContext::ArpAdvanced },
        BUTTON_EMPTY(),
        BUTTON_EMPTY(),
        BUTTON_EMPTY(),
    } };

static const EditorPageState fx1GenericState = {
    "Voice FX",
    {
        BUTTON_SIMPLE_PARAM((uint16_t)commonParam(CommonBlock::Effect1, 0, 0), CONTEXT_COMMON),
        BUTTON_SIMPLE_PARAM((uint16_t)commonParam(CommonBlock::Effect1, 0, 1), CONTEXT_COMMON),
        BUTTON_SIMPLE_PARAM((uint16_t)commonParam(CommonBlock::Effect1, 0, 2), CONTEXT_COMMON),
        BUTTON_SIMPLE_PARAM((uint16_t)commonParam(CommonBlock::Effect1, 0, 3), CONTEXT_COMMON),
        BUTTON_EMPTY(),
        BUTTON_EMPTY(),
    } };

static const EditorPageState fx2GenericState = {
    "Paraphonic FX",
    {
        BUTTON_SIMPLE_PARAM((uint16_t)commonParam(CommonBlock::Effect2, 0, 0), CONTEXT_COMMON),
        BUTTON_SIMPLE_PARAM((uint16_t)commonParam(CommonBlock::Effect2, 0, 1), CONTEXT_COMMON),
        BUTTON_SIMPLE_PARAM((uint16_t)commonParam(CommonBlock::Effect2, 0, 2), CONTEXT_COMMON),
        BUTTON_SIMPLE_PARAM((uint16_t)commonParam(CommonBlock::Effect2, 0, 3), CONTEXT_COMMON),
        BUTTON_EMPTY(),
        BUTTON_EMPTY(),
    } };
// clang-format on

EditorCommon::EditorCommon() {
}

static const struct EditorPageButton pfm3ButtonArpeggiator = {
    "Arp", BUTTONID_EDIT_ARPEGIATOR, 3, {&arp1GenericState, &arp2GenericState, &arp3GenericState}};

static const struct EditorPageButton pfm3ButtonFx1 = {"Fx1", BUTTONID_ONLY_ONE_STATE, 1, {&fx1GenericState}};

// Reverb send into the global reverb. Engine-neutral (TimbreSharedParams), so
// every engine that offers this page gets the same knob.
static const EditorPageState reverbGenericState = {
    "Send",
    {
        BUTTON_SIMPLE_PARAM((uint16_t)commonParam(CommonBlock::Reverb, 0, 0), CONTEXT_COMMON),
        BUTTON_EMPTY(),
        BUTTON_EMPTY(),
        BUTTON_EMPTY(),
        BUTTON_EMPTY(),
        BUTTON_EMPTY(),
    } };

static const struct EditorPageButton pfm3ButtonReverb = {"Rev", BUTTONID_ONLY_ONE_STATE, 1, {&reverbGenericState}};

#ifdef FX2_ENABLED
static const struct EditorPageButton pfm3ButtonFx2 = {"Fx2", BUTTONID_ONLY_ONE_STATE, 1, {&fx2GenericState}};

static const struct EditorMenu pfm3ArpFilterMenu =
    {"Arp/Fx", 4, {&pfm3ButtonArpeggiator, &pfm3ButtonFx1, &pfm3ButtonFx2, &pfm3ButtonReverb}};
#else
// FX2 compiled out: the page would edit a parameter that does nothing, so it
// is not offered at all.
static const struct EditorMenu pfm3ArpFilterMenu =
    {"Arp/Fx", 3, {&pfm3ButtonArpeggiator, &pfm3ButtonFx1, &pfm3ButtonReverb}};
#endif

// Arp only: an engine that brings its own FX chain exposes neither FX1 nor FX2.
// The shared arpeggiator still runs for every engine, so its page is worth it.
static const struct EditorMenu pfm3ArpOnlyMenu = {"Arp", 1, {&pfm3ButtonArpeggiator}};

void EditorCommon::init(ScreenEditor* parent, SynthState* synthState, FirmwareTftDisplay* tft) {
    parent_ = parent;
    synthState_ = synthState;
    tft_ = tft;
}

SynthEngineType EditorCommon::getEngineType() const {
    return SYNTH_ENGINE_INVALID;
}

const char* EditorCommon::getTitleText() const {
    return "";
}

const EditorTheme& EditorCommon::getTheme() const {
    EditorEngine* engine = parent_ != nullptr ? parent_->editorForEngine() : nullptr;
    return engine != nullptr ? engine->getTheme() : EditorEngine::getTheme();
}

const struct EditorMenu* EditorCommon::getEngineMenu(int page) const {
    (void)page;
    return nullptr;
}

const struct EditorMenu* EditorCommon::getCommonMenu(int commonPage) const {
    if (commonPage == COMMON_PAGE_ARP_FX) {
        return &pfm3ArpFilterMenu;
    }
    if (commonPage == COMMON_PAGE_ARP) {
        return &pfm3ArpOnlyMenu;
    }
    return nullptr;
}

void EditorCommon::refreshOscilloBG() {
    showPicture(true);
}

// The values can also come from MIDI, and the arpeggiator moves by itself.
void EditorCommon::mainLoopTask() {
    const uint32_t now = HAL_GetTick();
    if (now - pictureMillis_ >= 20) {
        pictureMillis_ = now;
        showPicture(false);
    }
}

static void setEffect(EffectPicture& picture, int index, const char* name, bool on, float value) {
    strncpy(picture.name[index], name, sizeof(picture.name[index]) - 1);
    // The short names are filled with spaces.
    for (int k = (int)strlen(picture.name[index]) - 1; k >= 0 && picture.name[index][k] == ' '; k--) {
        picture.name[index][k] = 0;
    }
    picture.on[index] = on;
    picture.percent[index] = (uint8_t)(value * 100.0f + 0.5f);
}

void EditorCommon::showPicture(bool force) {
    const struct EditorPageButton* page = currentPage();
    if (page == nullptr) {
        return;
    }
    const TimbreSharedParams& shared = sharedParams();

    if (page->buttonId == BUTTONID_EDIT_ARPEGIATOR) {
        const int pattern = arpPatternIndex();
        uint16_t mask = 0;
        uint16_t accent = 0;
        int length = 16;
        int modes[16];
        getArpStepDisplay(pattern, pattern < ARPEGGIATOR_PRESET_PATTERN_COUNT, mask, accent, length, modes);
        StepPicture steps;
        memset(&steps, 0, sizeof(steps));
        setArpSteps(steps, mask, accent, length, modes);
        steps.cursor = (int8_t)(isInArpPatternPage() ? patternSelect_ : -1);
        steps.played = (int8_t)synthState_->getTimbre(currentTimbre())->getArpeggiatorStep();
        tft_->oscilloBgActionSteps(steps, force);
        return;
    }

    EffectPicture effects;
    memset(&effects, 0, sizeof(effects));
    const CommonParamId fx1 = commonParam(CommonBlock::Effect1, 0, 0);
    const int type1 = (int)commonGetParam(shared, fx1);
    setEffect(effects, effects.count++, commonFullDesc(fx1).ui.valueNames[type1], type1 != FILTER_OFF,
              commonGetParam(shared, commonParam(CommonBlock::Effect1, 0, 3)));
#ifdef FX2_ENABLED
    const int type2 = (int)commonGetParam(shared, commonParam(CommonBlock::Effect2, 0, 0));
    setEffect(effects, effects.count++, fx2LongNames[type2], type2 != FILTER2_OFF,
              commonGetParam(shared, commonParam(CommonBlock::Effect2, 0, 3)));
#endif
    const float send = commonGetParam(shared, commonParam(CommonBlock::Reverb, 0, 0));
    setEffect(effects, effects.count++, "Reverb", send > 0.0f, send);
    // The first button is the arpeggiator.
    effects.selected = (uint8_t)(editPage_ - 1);
    tft_->oscilloBgActionEffects(effects, force);
}
