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
#include "ScreenEditor.h"
#include "SynthState.h"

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
