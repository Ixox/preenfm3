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

#include "EditorDx7.h"

#ifdef IMAGE_DX7
#include "Dx7Logo.h"
#endif
#include "EditorDx7Algo.h"
#include "ScreenEditor.h"

#include "Dx7Engine.h"
#include "Dx7Params.h"
#include "SynthState.h"
#include "Timbre.h"

static const char* const dx7InfoLines[] = {
    "Yamaha DX7 engine", "", "", "MSFA (Apache-2.0)", "by Google 2012", "", "Dexed (GPL-3.0)", "by P. Gauthier", nullptr,
};

/*
 * DX7 156-byte program layout (see Dx7Note::init):
 *   operator op (block index 0..5) at op * 21:
 *     [0..3]   EG rates R1..R4
 *     [4..7]   EG levels L1..L4
 *     [8]      break point
 *     [9]      left depth
 *     [10]     right depth
 *     [11]     left curve
 *     [12]     right curve
 *     [13]     rate scaling
 *     [14]     amp mod sensitivity
 *     [15]     key velocity sensitivity
 *     [16]     output level
 *     [17]     oscillator mode
 *     [18]     coarse
 *     [19]     fine
 *     [20]     detune
 *   [126..129] pitch EG rates
 *   [130..133] pitch EG levels
 *   [134]      algorithm
 *   [135]      feedback
 *   [136]      oscillator key sync
 *   [137]      LFO speed
 *   [138]      LFO delay
 *   [139]      LFO pitch mod depth
 *   [140]      LFO amp mod depth
 *   [141]      LFO key sync
 *   [142]      LFO waveform
 *   [143]      LFO pitch mod sensitivity
 *   [144..154] name
 *   [155]      operator on/off bitmask (Dexed extension)
 *
 * DX7 operator 1 (operatorNumber 0) lives in block 5, operator 6 in block 0.
 */

// clang-format off
static const struct EditorPageState dx7EngineState = {
    "Engine",
    {
        BUTTON_SIMPLE_PARAM(DX7_ALGORITHM),
        BUTTON_SIMPLE_PARAM(DX7_FEEDBACK),
        BUTTON_SIMPLE_PARAM(DX7_OSC_KEY_SYNC),
        BUTTON_EMPTY(),
        BUTTON_EMPTY(),
        BUTTON_EMPTY()
    }
};

static const struct EditorPageState dx7LfoModState = {
    "Modulation",
    {
        BUTTON_SIMPLE_PARAM(DX7_LFO_AMP_MOD_DEPTH),
        BUTTON_SIMPLE_PARAM(DX7_LFO_PITCH_MOD_DEPTH),
        BUTTON_EMPTY(),
        BUTTON_EMPTY(),
        BUTTON_EMPTY(),
        BUTTON_EMPTY()
    }
};

static const struct EditorPageState dx7LfoState = {
    "LFO",
    {
        BUTTON_SIMPLE_PARAM(DX7_LFO_SPEED),
        BUTTON_SIMPLE_PARAM(DX7_LFO_DELAY),
        BUTTON_SIMPLE_PARAM(DX7_LFO_WAVEFORM),
        BUTTON_SIMPLE_PARAM(DX7_LFO_KEY_SYNC),
        BUTTON_SIMPLE_PARAM(DX7_LFO_PITCH_MOD_SENSITIVITY),
        BUTTON_EMPTY()
    }
};

static const struct EditorPageState dx7PitchRateState = {
    "Pitch Rate",
    {
        BUTTON_SIMPLE_PARAM(DX7_PITCH_EG_RATE_1),
        BUTTON_SIMPLE_PARAM(DX7_PITCH_EG_RATE_2),
        BUTTON_SIMPLE_PARAM(DX7_PITCH_EG_RATE_3),
        BUTTON_SIMPLE_PARAM(DX7_PITCH_EG_RATE_4),
        BUTTON_EMPTY(),
        BUTTON_EMPTY()
    }
};

static const struct EditorPageState dx7PitchLevelState = {
    "Pitch Level",
    {
        BUTTON_SIMPLE_PARAM(DX7_PITCH_EG_LEVEL_1),
        BUTTON_SIMPLE_PARAM(DX7_PITCH_EG_LEVEL_2),
        BUTTON_SIMPLE_PARAM(DX7_PITCH_EG_LEVEL_3),
        BUTTON_SIMPLE_PARAM(DX7_PITCH_EG_LEVEL_4),
        BUTTON_EMPTY(),
        BUTTON_EMPTY()
    }
};

static const struct EditorPageState dx7AmpState = {
    "Amp",
    {
        BUTTON_SIMPLE_PARAM(DX7_OPERATOR_ENABLED),
        BUTTON_SIMPLE_PARAM(DX7_OPERATOR_OUTPUT_LEVEL),
        BUTTON_SIMPLE_PARAM(DX7_KEY_VELOCITY_SENSITIVITY),
        BUTTON_SIMPLE_PARAM(DX7_AMPLITUDE_MOD_SENSITIVITY),
        BUTTON_EMPTY(),
        BUTTON_EMPTY()
    }
};

static const struct EditorPageState dx7ScalState = {
    "Scaling",
    {
        BUTTON_SIMPLE_PARAM(DX7_LEVEL_SCALING_BREAK_POINT),
        BUTTON_SIMPLE_PARAM(DX7_LEVEL_SCALING_LEFT_DEPTH),
        BUTTON_SIMPLE_PARAM(DX7_LEVEL_SCALING_RIGHT_DEPTH),
        BUTTON_SIMPLE_PARAM(DX7_LEVEL_SCALING_LEFT_CURVE),
        BUTTON_SIMPLE_PARAM(DX7_LEVEL_SCALING_RIGHT_CURVE),
        BUTTON_SIMPLE_PARAM(DX7_RATE_SCALING)
    }
};

static const struct EditorPageState dx7FreqState = {
    "Frequency",
    {
        BUTTON_SIMPLE_PARAM(DX7_OSCILLATOR_MODE),
        BUTTON_SIMPLE_PARAM(DX7_COARSE_FREQUENCY),
        BUTTON_SIMPLE_PARAM(DX7_FINE_FREQUENCY),
        BUTTON_SIMPLE_PARAM(DX7_DETUNE),
        BUTTON_EMPTY(),
        BUTTON_EMPTY()
    }
};

static const struct EditorPageState dx7EgRateState = {
    "Rate",
    {
        BUTTON_SIMPLE_PARAM(DX7_EG_RATE_1),
        BUTTON_SIMPLE_PARAM(DX7_EG_RATE_2),
        BUTTON_SIMPLE_PARAM(DX7_EG_RATE_3),
        BUTTON_SIMPLE_PARAM(DX7_EG_RATE_4),
        BUTTON_EMPTY(),
        BUTTON_EMPTY()
    }
};

static const struct EditorPageState dx7EgLevelState = {
    "Level",
    {
        BUTTON_SIMPLE_PARAM(DX7_EG_LEVEL_1),
        BUTTON_SIMPLE_PARAM(DX7_EG_LEVEL_2),
        BUTTON_SIMPLE_PARAM(DX7_EG_LEVEL_3),
        BUTTON_SIMPLE_PARAM(DX7_EG_LEVEL_4),
        BUTTON_EMPTY(),
        BUTTON_EMPTY()
    }
};

static const struct EditorPageButton dx7ButtonEngine = {
    "Engine",
    BUTTONID_ENGINE_PAGE_1,
    1,
    { &dx7EngineState }
};

static const struct EditorPageButton dx7ButtonLfo = {
    "LFO",
    BUTTONID_ENGINE_PAGE_2,
    2,
    { &dx7LfoModState, &dx7LfoState }
};

static const struct EditorPageButton dx7ButtonPitchEnv = {
    "Pitch",
    BUTTONID_ENGINE_PAGE_3,
    2,
    { &dx7PitchRateState, &dx7PitchLevelState }
};

static const struct EditorPageButton dx7ButtonLevel = {
    "Level",
    BUTTONID_ENGINE_PAGE_4,
    2,
    { &dx7AmpState, &dx7ScalState }
};

static const struct EditorPageButton dx7ButtonOsc = {
    "Osc",
    BUTTONID_ENGINE_PAGE_6,
    1,
    { &dx7FreqState }
};

static const struct EditorPageButton dx7ButtonEnv = {
    "Env",
    BUTTONID_ENGINE_PAGE_7,
    2,
    { &dx7EgRateState, &dx7EgLevelState }
};

static const struct EditorMenu dx7GlobalMenu = {
    "Global",
    3,
    { &dx7ButtonEngine, &dx7ButtonLfo, &dx7ButtonPitchEnv }
};

static const struct EditorMenu dx7OperMenu = {
    "Oper",
    3,
    { &dx7ButtonLevel, &dx7ButtonOsc, &dx7ButtonEnv }
};
// clang-format on

EditorDx7::EditorDx7() {
    copyOperatorValid_ = false;

    theme_.titleBackgroundColor = COLOR_GRAY_DARK;
    theme_.titleTextColor = COLOR_WHITE;

    theme_.pageLabelBackground = COLOR_GRAY_LIGHT;
    theme_.pageLabelColor = COLOR_BLACK;

    theme_.buttonColor = COLOR_GRAY_LIGHT;


    theme_.infoPopupTitle = COLOR_WHITE;


    theme_.algoColor = COLOR_GRAY_LIGHT;

    theme_.oscilloX = 3;
    theme_.oscilloY = 156;
    theme_.oscilloW = 136;
    theme_.oscilloH = 106;

    theme_.algoX = 146;
    theme_.algoY = 156;

    theme_.meterVertical = true;
    theme_.meterRect.x = 221;
    theme_.meterRect.y = 159;
    theme_.meterRect.w = 16;
    theme_.meterRect.h = 100;
    theme_.meterColors = {COLOR_GRAY_LIGHT, COLOR_YELLOW, COLOR_RED};
    theme_.oscilloTraceColor = COLOR_RED_LIGHT;
}

void EditorDx7::init(ScreenEditor* parent, SynthState* synthState, FirmwareTftDisplay* tft) {
    parent_ = parent;
    synthState_ = synthState;
    tft_ = tft;
    parent->insertEditor(this);
}

SynthEngineType EditorDx7::getEngineType() const {
    return SYNTH_ENGINE_DX7;
}

const char* EditorDx7::getTitleText() const {
    return "DX7 / MSFA";
}

const struct EditorMenu* EditorDx7::getEngineMenu(int page) const {
    if (page == 0) {
        return &dx7GlobalMenu;
    }
    if (page == 1) {
        return &dx7OperMenu;
    }
    return nullptr;
}

int EditorDx7::getCommonPage(int page) const {
    if (page == 2) {
        return COMMON_PAGE_ARP_FX;
    }
    return COMMON_PAGE_NONE;
}

void EditorDx7::printPageHeader() {
    if (synthState_->fullState_.mainPage == 1) {
        tft_->print("Op ");
        tft_->print(operatorNumber_ + 1);
        tft_->print(" ");
    }
}

void EditorDx7::preparePage() {
    if (synthState_->fullState_.mainPage == 1) {
        tft_->clearAlgoFG();
        tft_->highlightOperator(operatorNumber_);
    }
}

int EditorDx7::currentTimbre() const {
    return synthState_->getCurrentTimbre();
}

Timbre* EditorDx7::timbre() {
    return synthState_->getTimbre(currentTimbre());
}

void EditorDx7::readParamCell(int encoder, ParamCell& cell) {
    const EditorSlot slot = slotForEncoder(encoder);
    if (slot.id == DX7_NONE) {
        return;
    }
    const struct Dx7ParamDesc* d = &dx7Params[slot.id];
    const int value = getDx7ParamValue(timbre()->getPatchMemory(), slot.id, operatorNumber_);

    cell.setName(d->name);
    switch (d->displayType) {
    case DX7_DISPLAY_STRINGS:
        cell.setText(d->valueNames[value]);
        cell.setChoice(value, d->maxValue + 1);
        break;
    case DX7_DISPLAY_ALGO:
        cell.setInt(value + 1);
        cell.setChoice(value, d->maxValue + 1);
        break;
    case DX7_DISPLAY_DETUNE:
        cell.setInt(value - 7);
        cell.setRange(value - 7, -7, 7);
        break;
    case DX7_DISPLAY_INT:
    default:
        cell.setInt(value);
        cell.setRange(value, d->minValue, d->maxValue);
        break;
    }
}

// The amount of the links of the algorithm, from the output level of the
// operator that modulates: nothing up to 40, then the red range above 85.
static void showModulationLevels(FirmwareTftDisplay* tft, const uint8_t* program) {
    uint8_t levels[6][6];
    for (int source = 0; source < 6; source++) {
        const bool on = (program[155] >> (5 - source)) & 1;
        const int output = program[(5 - source) * 21 + 16];
        int level = 0;
        if (on && output > 85) {
            level = 128 + ((output > 99 ? 99 : output) - 85) * 127 / 14;
        } else if (on && output > 40) {
            level = 1 + (output - 40) * 127 / 45;
        }
        for (int destination = 0; destination < 6; destination++) {
            levels[source][destination] = (uint8_t)level;
        }
    }
    // The feedback loop has its own amount, from 0 to 7.
    // Red at 6 and 7.
    const int amount = program[135] & 7;
    const uint8_t feedback = (uint8_t)(amount > 5 ? (amount == 6 ? 192 : 255) : amount * 128 / 5);
    for (int op = 0; op < 6; op++) {
        levels[op][op] = ((program[155] >> (5 - op)) & 1) ? feedback : 0;
    }
    uint8_t source = 0;
    uint8_t destination = 0;
    if (EditorDx7Algo::getFeedback(program[134], source, destination)) {
        levels[source - 1][destination - 1] = ((program[155] >> (6 - source)) & 1) ? feedback : 0;
    }
    tft->setAlgoLinkLevels(levels);
}

void EditorDx7::drawAlgorithm() {
    showModulationLevels(tft_, timbre()->getPatchMemory());
    tft_->drawAlgoTable(EditorDx7Algo::table(timbre()->getPatchMemory()[134]));
}

const TftLogo* EditorDx7::getLogo() const {
#ifdef IMAGE_DX7
    return &dx7Logo;
#else
    return nullptr;
#endif
}

void EditorDx7::displayEditorTitle() {
#ifdef IMAGE_DX7
    // 240x104 asset centred in the free title band (y=21..159).
    tft_->drawLogoAt(&dx7Logo, 0, 38);
#else
    EditorEngine::displayEditorTitle();
#endif
}

EditorSelectorKind EditorDx7::selectorKind(int button) const {
    if (synthState_->fullState_.mainPage == 1 && button >= 3 && button <= 5) {
        return EditorSelectorKind::Operator;
    }
    return EditorSelectorKind::None;
}

void EditorDx7::drawEditorButton(int button, const struct EditorMenu* editMenu, const struct EditorPageButton* page) {
    if (selectorKind(button) == EditorSelectorKind::Operator) {
        drawOperatorSelector(button, 5);
        return;
    }
    drawEditorButtonDefault(button, editMenu, page);
}

void EditorDx7::encoderTurned(int encoder, int ticks) {
    struct FullState* fullState = &synthState_->fullState_;

    if (fullState->mainPage < 0) {
        return;
    }

    const struct EditorPageButton* page = currentPage();
    if (page == nullptr) {
        return;
    }
    const EditorSlot slot = page->states[getButtonState(page)]->slots[encoder];

    if (slot.id == DX7_NONE) {
        return;
    }

    const struct Dx7ParamDesc* d = &dx7Params[slot.id];
    const int operatorNumber = operatorNumber_;
    uint8_t oldValue = getDx7ParamValue(timbre()->getPatchMemory(), slot.id, operatorNumber);
    int newValue = oldValue;

    if (d->displayType == DX7_DISPLAY_STRINGS) {
        ticks = ticks > 0 ? 1 : -1;
    }

    newValue += ticks;
    if (newValue > d->maxValue) {
        newValue = d->maxValue;
    }
    if (newValue < d->minValue) {
        newValue = d->minValue;
    }
    if (newValue == oldValue) {
        return;
    }

    synthState_->propagateNewEngineParamValue(currentTimbre(), slot.id, operatorNumber, oldValue, newValue);
}

void EditorDx7::newEngineParamValue(int& refreshStatus, int timbre, int paramId, int context, float oldValue, float newValue) {
    (void)refreshStatus;
    (void)timbre;
    (void)context;
    (void)oldValue;

    showModulationLevels(tft_, this->timbre()->getPatchMemory());

    struct FullState* fullState = &synthState_->fullState_;
    if (fullState->mainPage < 0 || fullState->mainPage > 1 || paramId <= DX7_NONE || paramId >= DX7_PARAM_COUNT) {
        return;
    }
    const struct EditorPageButton* page = currentPage();
    if (page == nullptr) {
        return;
    }

    if (paramId >= DX7_EG_RATE_1 && paramId <= DX7_EG_LEVEL_4) {
        refreshOscillatorOperatorEnvelope();
    }
    if (paramId == DX7_ALGORITHM) {
        tft_->drawAlgoTable(EditorDx7Algo::table((int)newValue));
    }
}

void EditorDx7::encoderTurnedWhileButtonPressed(int encoder, int ticks, int button) {
    // DX7 has no multiple-operator edition yet.
}

void EditorDx7::buttonPressed(int button) {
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
        if (selectorKind(button) == EditorSelectorKind::Operator) {
            selectOperator(button, 5);
        } else if (editPage_ == button) {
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

void EditorDx7::buttonLongPressed(int instrument, int button) {
    int mainPage = synthState_->fullState_.mainPage;

    if (mainPage != 1) {
        return;
    }

    uint8_t* program = timbre()->getPatchMemory();
    int block = (5 - operatorNumber_) * 21;

    if (button == BUTTON_PREVIOUS_INSTRUMENT) {
        for (int i = 0; i < 21; i++) {
            copyOperator_[i] = program[block + i];
        }
        copyOperatorValid_ = true;
        parent_->displayPopup(COLOR_GREEN, "Copy Op", 7);
    } else if (button == BUTTON_NEXT_INSTRUMENT) {
        if (copyOperatorValid_) {
            for (int i = 0; i < 21; i++) {
                program[block + i] = copyOperator_[i];
            }
            applyProgramChange();
            parent_->setPresetModified(currentTimbre(), true);
            parent_->displayPopup(COLOR_GREEN, "Paste Op", 8);
        } else {
            parent_->displayPopup(COLOR_RED, "Cannot", 6);
        }
    }
}

static const EditorInfo dx7Info = {
    "DX7",
    dx7InfoLines,
};

EditorInfo EditorDx7::getInfo() const {
    return dx7Info;
}

void EditorDx7::refreshOscilloBG() {
    if (synthState_->fullState_.mainPage == 1) {
        refreshOscillatorOperatorEnvelope();
    } else {
        tft_->oscilloBgActionClear();
    }
}

void EditorDx7::refreshOscillatorOperatorEnvelope() {
    int op = operatorNumber_;
    Dx7EnvelopeDisplay env;
    getDx7EnvelopeDisplay(timbre()->getPatchMemory(), op, &env);

    tft_->oscilloBgSetEnvelope(env.time[0], env.time[1], env.time[2], env.time[3], env.level[0], env.level[1], env.level[2], env.level[3],
                               CURVE_TYPE_LIN, CURVE_TYPE_LIN, CURVE_TYPE_LIN, CURVE_TYPE_LIN);
    tft_->oscilloBgActionEnvelope();
}

void EditorDx7::slowTick() {
    // Changes that have no cell on this page, from MIDI for example
    showModulationLevels(tft_, timbre()->getPatchMemory());
}

void EditorDx7::applyProgramChange() {
    timbre()->patchMemoryChanged();
}
