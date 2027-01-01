/*
 * Copyright 2013 Xavier Hosxe
 *
 * Author: Xavier Hosxe (xavier <dot> hosxe (at) g m a i l <dot> com)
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

#include "InstrumentColors.h"
#include "SynthState.h"
#include "ScreenEditor.h"
#include "ScreenMenu.h"
#include "ScreenMixer.h"
#include "ScreenSequencer.h"
#include "Synth.h"
#include "SynthEngineFactory.h"
#include "engine/EngineDescriptor.h"
#include "Timbre.h"
#include "leds.h"
#include "preenfm3.h"

extern Synth synth;
extern RNG_HandleTypeDef hrng;

SynthState::SynthState() {
    operatorNumber_ = 0;

    // First default preset
    fullState_.synthMode = SYNTH_MODE_MIXER;
    fullState_.preenFMBankNumber = 0;
    fullState_.preenFMPresetNumber = 0;
    fullState_.preenFMMixerNumber = 0;
    fullState_.preenFMMixerPresetNumber = 0;
    fullState_.dx7BankNumber = 0;
    fullState_.dx7PresetNumber = 0;
    // Default pfm3 edit page
    fullState_.mainPage = -1;

    // https://en.wikipedia.org/wiki/C_(musical_note)
    // Frequency of note 60 C4 :
    fullState_.midiConfigValue[MIDICONFIG_USB] = 2;
    fullState_.midiConfigValue[MIDICONFIG_USB_AUDIO] = 1;
    fullState_.midiConfigValue[MIDICONFIG_USB_AUDIO_OUT] = 0;
    fullState_.midiConfigValue[MIDICONFIG_RECEIVES] = 3;
    fullState_.midiConfigValue[MIDICONFIG_SENDS] = 1;
    fullState_.midiConfigValue[MIDICONFIG_PROGRAM_CHANGE] = 1;
    fullState_.midiConfigValue[MIDICONFIG_TEST_NOTE] = 60;
    fullState_.midiConfigValue[MIDICONFIG_TEST_VELOCITY] = 120;
    fullState_.midiConfigValue[MIDICONFIG_ENCODER] = 1;
    fullState_.midiConfigValue[MIDICONFIG_CPU_USAGE] = 0;
    fullState_.midiConfigValue[MIDICONFIG_TFT_BACKLIGHT] = 100;
    fullState_.midiConfigValue[MIDICONFIG_ENCODER_PUSH] = 0;
    fullState_.midiConfigValue[MIDICONFIG_REVERB_PARAMS] = 0;
    fullState_.midiConfigValue[MIDICONFIG_BACK_BUTTON] = 0;
    fullState_.midiConfigValue[MIDICONFIG_RGB_LEDS] = 0;
    // Init randomizer values to 1
    fullState_.randomizer.Oper = 1;
    fullState_.randomizer.EnvT = 1;
    fullState_.randomizer.IM = 1;
    fullState_.randomizer.Modl = 1;
    fullState_.randomizer.Effects = 1;

    // Mixer
    fullState_.mixerCurrentEdit = 0;
    fullState_.menuCurrentEdit = 0;
    fullState_.temporaryReturnState = LAST_MENU;

    for (int k = 0; k < 12; k++) {
        fullState_.name[k] = 0;
    }

    // edit with timbre 0
    currentTimbre_ = 0;

    isPlayingNote_ = false;

    // Init mixer state with default values
    char mixerStateChars[sizeof(mixerState_)];
    uint32_t size;
    mixerState_.getFullDefaultState(mixerStateChars, &size, 0);
    mixerState_.restoreFullState(mixerStateChars);

    for (int b = 0; b < NUMBER_OF_BUTTONIDS; b++) {
        fullState_.buttonState[b] = 0;
    }
}

void SynthState::init(ScreenMixer* displayMixer, ScreenEditor* displayEditor, ScreenMenu* displayMenu, ScreenSequencer* displaySequencer) {
    this->displayMixer_ = displayMixer;
    this->displayEditor_ = displayEditor;
    this->displayMenu_ = displayMenu;
    this->displaySequencer_ = displaySequencer;

    mixerState_.fxBus_.init();
}

void SynthState::twoButtonsPressed(int button1, int button2) {
    // SEQ combos, and MENU or BACK + button 5 (undo).
    const bool menuUndo = (button1 == BUTTON_SWITCH_MENU || button1 == BUTTON_BACK) && button2 == BUTTON_SWITCH_5;
    if (fullState_.synthMode == SYNTH_MODE_SEQUENCER && (button1 == BUTTON_SWITCH_2 || menuUndo)) {
        displaySequencer_->twoButtonsPressed(button1, button2);
        return;
    }
    if (fullState_.synthMode == SYNTH_MODE_EDITOR && button1 <= BUTTON_SWITCH_6) {
        displayEditor_->twoButtonsPressed(button1, button2);
        return;
    }

    switch (button1) {
    case BUTTON_SWITCH_MENU:
        switch (button2) {
        case BUTTON_SWITCH_1:
            propagateNoteOn(-2);
            break;
        case BUTTON_SWITCH_2:
            propagateNoteOn(0);
            break;
        case BUTTON_SWITCH_3:
            propagateNoteOn(2);
            break;
        case BUTTON_SWITCH_4:
            propagateNoteOn(-14);
            break;
        case BUTTON_SWITCH_5:
            propagateNoteOn(-12);
            break;
        case BUTTON_SWITCH_6:
            propagateNoteOn(-10);
            break;
        case BUTTON_SWITCH_MIXER:
            break;
        }
        break;
    case BUTTON_NEXT_INSTRUMENT:
        if (button2 == BUTTON_PREVIOUS_INSTRUMENT) {
            propagateNoteOff();
            for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
                propagateBeforeNewParamsLoad(t);
            }
            propagateAfterNewMixerLoad();
        }
        break;
    case BUTTON_PREVIOUS_INSTRUMENT:
        if (button2 == BUTTON_NEXT_INSTRUMENT) {
            propagateNoteOff();
            for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
                propagateBeforeNewParamsLoad(t);
            }
            propagateAfterNewMixerLoad();
        }
        break;
    }

#ifdef DEBUG__KO
    if (button1 == BUTTON_LFO) {
        if (button2 == BUTTON_MATRIX) {
            synth.debugVoice();
        }
        if (button2 == BUTTON_BACK) {
            synth.showCycles();
        }
        if (button2 == BUTTON_MENUSELECT) {
            storage->getPatchBank()->testMemoryPreset();
        }
    }
#endif
}

void SynthState::encoderTurnedWhileButtonPressed(int encoder, int ticks, int button) {
    if (button == BUTTON_NEXT_INSTRUMENT) {
        encoderTurned(encoder, ticks * 10);
        return;
    }

    if (fullState_.synthMode == SYNTH_MODE_EDITOR) {
        displayEditor_->encoderTurnedWhileButtonPressed(encoder, ticks, button);
    } else if (fullState_.synthMode == SYNTH_MODE_MIXER) {
        displayMixer_->encoderTurnedWhileButtonPressed(encoder, ticks, button);
    } else if (fullState_.synthMode == SYNTH_MODE_SEQUENCER) {
        displaySequencer_->encoderTurnedWhileButtonPressed(encoder, ticks, button);
    }
}

bool SynthState::newRandomizerValue(int encoder, int ticks) {
    int8_t oldValue = 0;
    int8_t newValue = 0;
    switch (encoder) {
    case 0:
        oldValue = fullState_.randomizer.Oper;
        fullState_.randomizer.Oper += (ticks > 0 ? 1 : -1);
        fullState_.randomizer.Oper = fullState_.randomizer.Oper > 3 ? 3 : fullState_.randomizer.Oper;
        fullState_.randomizer.Oper = fullState_.randomizer.Oper < 0 ? 0 : fullState_.randomizer.Oper;
        newValue = fullState_.randomizer.Oper;
        break;
    case 1:
        oldValue = fullState_.randomizer.EnvT;
        fullState_.randomizer.EnvT += (ticks > 0 ? 1 : -1);
        fullState_.randomizer.EnvT = fullState_.randomizer.EnvT > 3 ? 3 : fullState_.randomizer.EnvT;
        fullState_.randomizer.EnvT = fullState_.randomizer.EnvT < 0 ? 0 : fullState_.randomizer.EnvT;
        newValue = fullState_.randomizer.EnvT;
        break;
    case 3:
        oldValue = fullState_.randomizer.IM;
        fullState_.randomizer.IM += (ticks > 0 ? 1 : -1);
        fullState_.randomizer.IM = fullState_.randomizer.IM > 3 ? 3 : fullState_.randomizer.IM;
        fullState_.randomizer.IM = fullState_.randomizer.IM < 0 ? 0 : fullState_.randomizer.IM;
        newValue = fullState_.randomizer.IM;
        break;
    case 4:
        oldValue = fullState_.randomizer.Modl;
        fullState_.randomizer.Modl += (ticks > 0 ? 1 : -1);
        fullState_.randomizer.Modl = fullState_.randomizer.Modl > 3 ? 3 : fullState_.randomizer.Modl;
        fullState_.randomizer.Modl = fullState_.randomizer.Modl < 0 ? 0 : fullState_.randomizer.Modl;
        newValue = fullState_.randomizer.Modl;
        break;
    case 5:
        oldValue = fullState_.randomizer.Effects;
        fullState_.randomizer.Effects += (ticks > 0 ? 1 : -1);
        fullState_.randomizer.Effects = fullState_.randomizer.Effects > 3 ? 3 : fullState_.randomizer.Effects;
        fullState_.randomizer.Effects = fullState_.randomizer.Effects < 0 ? 0 : fullState_.randomizer.Effects;
        newValue = fullState_.randomizer.Effects;
        break;
    }
    return newValue != oldValue;
}

void SynthState::encoderTurned(int encoder, int ticks) {
    switch (fullState_.synthMode) {
    case SYNTH_MODE_EDITOR:
        displayEditor_->encoderTurned(encoder, ticks);
        break;
    case SYNTH_MODE_MENU:
        displayMenu_->encoderTurned(currentTimbre_, encoder, ticks);
        break;
    case SYNTH_MODE_MIXER:
        displayMixer_->encoderTurned(encoder, ticks);
        break;
    case SYNTH_MODE_SEQUENCER: {
        displaySequencer_->encoderTurned(currentTimbre_, encoder, ticks);
        break;
    }
    default:
        break;
    }
}

void SynthState::configValueChanged() {
    displayMixer_->setReverbParamVisible(fullState_.midiConfigValue[MIDICONFIG_REVERB_PARAMS] > 0);
}

void SynthState::initNewPreset(int timbre) {
    storeTestNote();
    propagateNoteOff();
    propagateBeforeNewParamsLoad(timbre);
    timbres_[timbre].initNewPreset();
    propagateAfterNewParamsLoad(timbre);
    restoreTestNote();
}

// A preset changed the engine: same number of voices as with the Mixer.
static void setVoicesOfNewEngine(SynthState* synthState, int timbre) {
    synthState->propagateNewMixerValueFromExternal(timbre, MIXER_VALUE_NUMBER_OF_VOICES,
                                                   (float)synthState->mixerState_.instrumentState_[timbre].numberOfVoices,
                                                   (float)synthState->getTimbre(timbre)->getEngineInitialVoices());
}

bool SynthState::loadPreset(int timbre, PFM3File const* bank, int patchNumber) {
    // Refused before anything is touched: the page auditions a preset as soon as
    // its slot is selected, and a preset whose engine already runs on another
    // timbre would silently take that engine's runtime away from it.
    uint32_t magic = 0;
    if (storage_->getPatchBank()->loadPatchMagic(bank, patchNumber, magic)) {
        const SynthEngineType type = SynthEngineFactory::engineTypeForStorageMagic(magic);
        if (type != SYNTH_ENGINE_INVALID && !canSelectEngine(type, timbre)) {
            return false;
        }
    }

    storeTestNote();
    propagateNoteOff();
    propagateBeforeNewParamsLoad(timbre);

    const SynthEngineType oldEngine = timbres_[timbre].getEngine();
    bool loaded = storage_->getPatchBank()->loadPatch(bank, patchNumber, &timbres_[timbre]);

    if (loaded) {
        mixerState_.instrumentState_[timbre].engine = timbres_[timbre].getEngine();
        if (timbres_[timbre].getEngine() != oldEngine) {
            setVoicesOfNewEngine(this, timbre);
        }
    }

    propagateAfterNewParamsLoad(timbre);
    restoreTestNote();
    return loaded;
}

bool SynthState::canSelectEngine(SynthEngineType type, int timbre) const {
    // Keeping the engine already assigned is always allowed: it is what happens
    // in a build with no alternative engine, where the limit cannot be enforced.
    if (mixerState_.instrumentState_[timbre].engine == (uint8_t)type) {
        return true;
    }
    const int max = SynthEngineFactory::maxInstances(type);
    if (max <= 0) {
        return true;
    }
    return mixerState_.engineInstanceCount((uint8_t)type, timbre) < max;
}

// An engine whose runtime is unique (maxInstances) cannot be shared by two
// timbres. A loaded mixer may name it on several, so the extras are moved to an
// engine that still has room: the default one first, then any other enabled
// engine. When no engine has room (a build with a single engine) the timbre is
// left as it is: there is nothing better to fall back to.
void SynthState::enforceEngineInstances() {
    for (int i = 0; i < SynthEngineFactory::count(); ++i) {
        const SynthEngineType type = SynthEngineFactory::at(i)->type;
        const int max = SynthEngineFactory::maxInstances(type);
        if (max <= 0) {
            continue;
        }
        int used = 0;
        for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
            if (mixerState_.instrumentState_[t].engine != (uint8_t)type) {
                continue;
            }
            used++;
            if (used <= max) {
                continue;
            }
            SynthEngineType fallback = SYNTH_ENGINE_INVALID;
            const SynthEngineType defaultType = SynthEngineFactory::defaultType();
            if (defaultType != type && canSelectEngine(defaultType, t)) {
                fallback = defaultType;
            } else {
                for (int k = 0; k < SynthEngineFactory::count(); ++k) {
                    const SynthEngineType candidate = SynthEngineFactory::at(k)->type;
                    if (candidate != type && canSelectEngine(candidate, t)) {
                        fallback = candidate;
                        break;
                    }
                }
            }
            if (fallback == SYNTH_ENGINE_INVALID) {
                continue;
            }
            mixerState_.instrumentState_[t].engine = (uint8_t)fallback;
            timbres_[t].setEngine(fallback);
            const uint8_t voices = timbres_[t].getEngineInitialVoices();
            mixerState_.instrumentState_[t].numberOfVoices = voices;
            timbres_[t].numberOfVoicesChanged(voices);
        }
    }
}

void SynthState::savePreset(int timbre, PFM3File const* bank, int patchNumber) {
    storage_->getPatchBank()->savePatch(bank, patchNumber, &timbres_[timbre]);
}

void SynthState::loadDx7Patch(int timbre, PFM3File const* bank, int patchNumber) {
    storeTestNote();
    propagateNoteOff();
    propagateBeforeNewParamsLoad(timbre);

    uint8_t* packed = storage_->getDX7SysexFile()->dx7LoadPatch(bank, patchNumber);
    if (packed != nullptr) {
        // DX7 patches switch to the DX7 engine when it is built; otherwise the
        // shared import converts them to a PFM3 patch.
        SynthEngineType type = SynthEngineFactory::engineTypeForStorageMagic(PRESET_DX7);
        if (type == SYNTH_ENGINE_INVALID) {
            type = SynthEngineFactory::defaultType();
        }
        const SynthEngineType oldEngine = timbres_[timbre].getEngine();
        mixerState_.instrumentState_[timbre].engine = (uint8_t)type;
        timbres_[timbre].setEngine(type);
        timbres_[timbre].loadDx7Patch(packed);
        if (type != oldEngine) {
            setVoicesOfNewEngine(this, timbre);
        }
    }

    propagateAfterNewParamsLoad(timbre);
    restoreTestNote();
}

void SynthState::loadMixer(PFM3File const* bank, int patchNumber) {
    propagateBeforeNewParamsLoad(currentTimbre_);
    storage_->getMixerBank()->loadMixer(bank, patchNumber);
    // Update and clean all timbres
    this->currentTimbre_ = 0;
    enforceEngineInstances();
    propagateNewTimbre(currentTimbre_);
    propagateAfterNewMixerLoad();
}

void SynthState::loadPresetFromMidi(int timbre, int bank, int bankLSB, int patchNumber) {
    switch (bank) {
    case 0: {
        PFM3File const* bank = storage_->getPatchBank()->getFile(bankLSB);
        if (bank->fileType != FILE_EMPTY) {
            fullState_.preenFMBankNumber = bankLSB;
            fullState_.preenFMPresetNumber = patchNumber;
            loadPreset(timbre, bank, patchNumber);
        }
        break;
    }
    case 1: {
        PFM3File const* bank = storage_->getMixerBank()->getFile(bankLSB);
        if (bank->fileType != FILE_EMPTY) {
            fullState_.preenFMMixerNumber = bankLSB;
            fullState_.preenFMMixerPresetNumber = patchNumber;
            loadMixer(bank, patchNumber);
        }
        break;
    }
    case 2:
    case 3:
    case 4: {
        int dx7bank = bank - 2;
        PFM3File const* bank = storage_->getDX7SysexFile()->getFile(bankLSB + dx7bank * 128);
        if (bank->fileType != FILE_EMPTY) {
            fullState_.dx7BankNumber = bankLSB;
            fullState_.dx7PresetNumber = patchNumber;
            loadDx7Patch(timbre, bank, patchNumber);
        }
        break;
    }
    }
}

void SynthState::setCurrentInstrument(int value) {
    if (value == -1) {
        currentTimbre_ = currentTimbre_ - 1;
        if (unlikely(currentTimbre_ < 0)) {
            currentTimbre_ = NUMBER_OF_TIMBRES - 1;
        }
    } else if (value == 0) {
        currentTimbre_ = (currentTimbre_ + 1) % NUMBER_OF_TIMBRES;
    } else if (value <= (NUMBER_OF_TIMBRES + 1)) {
        currentTimbre_ = value - 1;
    } else {
        return;
    }
    propagateNewTimbre(currentTimbre_);
}

void SynthState::buttonLongPressed(int button) {
    if (button == BUTTON_BACK) {
        return;
    }

    switch (fullState_.synthMode) {
    case SYNTH_MODE_SEQUENCER:
        displaySequencer_->buttonLongPressed(currentTimbre_, button);
        break;
    case SYNTH_MODE_EDITOR:
        displayEditor_->buttonLongPressed(currentTimbre_, button);
        break;
    case SYNTH_MODE_MENU:
        displayMenu_->buttonLongPressed(button);
        break;
    default:
        break;
    }
}

bool SynthState::buttonHeld(int button) {
    switch (fullState_.synthMode) {
    case SYNTH_MODE_SEQUENCER:
        return displaySequencer_->buttonHeld(button);
    case SYNTH_MODE_EDITOR:
        return displayEditor_->buttonHeld(button);
    default:
        return false;
    }
}

// To every screen: the mode can change while the button is held.
void SynthState::buttonReleased(int button) {
    displaySequencer_->buttonReleased(button);
    displayEditor_->buttonReleased(button);
}

void SynthState::buttonPressed(int button) {
    if (button == BUTTON_BACK) {
        if (fullState_.synthMode == SYNTH_MODE_EDITOR) {
            displayEditor_->buttonPressed(button);
        } else if (fullState_.synthMode == SYNTH_MODE_MENU) {
            displayMenu_->buttonPressed(currentTimbre_, button);
        }
        return;
    }

    SynthEditMode oldSynthMode = fullState_.synthMode;

    bool swithToMenuIfBackButtonPressed = true;

    if (fullState_.synthMode == SYNTH_MODE_EDITOR) {
        if (fullState_.mainPage != -1 && !fullState_.midiConfigValue[MIDICONFIG_BACK_BUTTON]) {
            // Without a Back button, MENU first goes back to the main page
            swithToMenuIfBackButtonPressed = false;
        }
        displayEditor_->buttonPressed(button);
    } else if (fullState_.synthMode == SYNTH_MODE_MENU) {
        displayMenu_->buttonPressed(currentTimbre_, button);
        swithToMenuIfBackButtonPressed = false;
    } else if (fullState_.synthMode == SYNTH_MODE_MIXER) {
        displayMixer_->buttonPressed(button);
    } else if (fullState_.synthMode == SYNTH_MODE_SEQUENCER) {
        displaySequencer_->buttonPressed(currentTimbre_, button);
    }

    // Anywhere these are main functions !!!!
    switch (button) {
    case BUTTON_SWITCH_EDIT:
        fullState_.synthMode = SYNTH_MODE_EDITOR;
        break;
    case BUTTON_SWITCH_SEQUENCER:
        fullState_.synthMode = SYNTH_MODE_SEQUENCER;
        break;
    case BUTTON_SWITCH_MIXER:
        fullState_.synthMode = SYNTH_MODE_MIXER;
        break;
    case BUTTON_SWITCH_MENU:
        if (swithToMenuIfBackButtonPressed) {
            if (fullState_.synthModeBeforeMenu != SYNTH_MODE_MENU) {
                fullState_.synthModeBeforeMenu = fullState_.synthMode;
            }
            // Make sure to propagate synth mode
            oldSynthMode = SYNTH_MODE_EDITOR;
            fullState_.synthMode = SYNTH_MODE_MENU;
            // Reopen on the list page the menu was left from.
            fullState_.currentMenuItem = MenuItemUtil::getMenuItem((MenuState)fullState_.lastMenuList);
            switch (fullState_.lastMenuList) {
            case MENU_MIXER:
                fullState_.previousChoice = fullState_.previousMenuChoice.mixer;
                break;
            case MENU_PRESET:
                fullState_.previousChoice = fullState_.previousMenuChoice.preset;
                break;
            case MENU_PRESET_RANDOM:
                fullState_.previousChoice = fullState_.previousMenuChoice.random;
                break;
            case MENU_SEQUENCER:
                fullState_.previousChoice = fullState_.previousMenuChoice.sequencer;
                break;
            case MENU_DEFAULT_MIXER:
                fullState_.previousChoice = fullState_.previousMenuChoice.defltMix;
                break;
            case MENU_DEFAULT_SEQUENCER:
                fullState_.previousChoice = fullState_.previousMenuChoice.defltSeq;
                break;
            default:
                fullState_.previousChoice = fullState_.previousMenuChoice.main;
                break;
            }
            propagateNewSynthMode();
            return;
        }
        break;
    case BUTTON_PREVIOUS_INSTRUMENT:
        // select next instrument as current one
        if (fullState_.synthMode != SYNTH_MODE_MENU) {
            setCurrentInstrument(-1);
        } else {
            displayMenu_->changeInstrument(-1);
        }
        break;
    case BUTTON_NEXT_INSTRUMENT:
        // select next instrument as current one
        if (fullState_.synthMode != SYNTH_MODE_MENU) {
            setCurrentInstrument(0);
        } else {
            displayMenu_->changeInstrument(0);
        }
        break;
    case BUTTON_ENCODER_1:
    case BUTTON_ENCODER_2:
    case BUTTON_ENCODER_3:
    case BUTTON_ENCODER_4:
    case BUTTON_ENCODER_5:
    case BUTTON_ENCODER_6:
        setCurrentInstrument(button - BUTTON_ENCODER_1 + 1);
        break;
    }

    if (oldSynthMode != fullState_.synthMode) {
        propagateNewSynthMode();
        return;
    }
}

void SynthState::propagateAfterNewParamsLoad(int timbre) {
    for (SynthParamListener* listener = firstParamListener_; listener != 0; listener = listener->nextListener_) {
        listener->afterNewParamsLoad(timbre);
    }
}

void SynthState::propagateAfterNewMixerLoad() {
    for (SynthParamListener* listener = firstParamListener_; listener != 0; listener = listener->nextListener_) {
        listener->afterNewMixerLoad();
    }
    updateInstrumentLeds();
}

// REC armed in the Sequencer: full red, brighter than the red instrument
#define INSTRUMENT_LED_REC_COLOR 0x200000
#define INSTRUMENT_LED_MUTE_REC_COLOR 0x080000

void SynthState::updateInstrumentLeds() {
    // The arm is exclusive and follows the current instrument
    const bool inSequencer = fullState_.synthMode == SYNTH_MODE_SEQUENCER && displaySequencer_ != nullptr;
    const bool recArmed = inSequencer && displaySequencer_->isRecordArmed();
    const bool muted = inSequencer && displaySequencer_->isCurrentMuted();
    const InstrumentColor& instrumentColor = instrumentColors[mixerState_.instrumentState_[currentTimbre_].color];
    uint32_t color = muted ? instrumentColor.ledMute : instrumentColor.led;
    if (recArmed) {
        color = muted ? INSTRUMENT_LED_MUTE_REC_COLOR : INSTRUMENT_LED_REC_COLOR;
    }
    for (int timbre = 0; timbre < NUMBER_OF_TIMBRES; timbre++) {
        const uint8_t led = (uint8_t)(timbre + 1);
        if (timbre == currentTimbre_) {
            leds.setColor(led, color);
            leds.on(led);
        } else {
            leds.off(led);
        }
    }
}

void SynthState::propagateNewTimbre(int timbre) {
    propagateNoteOff();
    for (SynthParamListener* listener = firstParamListener_; listener != 0; listener = listener->nextListener_) {
        listener->newTimbre(timbre);
    }
    // After the listeners: the Sequencer moves its REC arm to the new instrument
    updateInstrumentLeds();
}

void SynthState::slowTick() {
    if (fullState_.synthMode == SYNTH_MODE_MENU) {
        if (fullState_.currentMenuItem->menuType == MENUTYPE_TEMPORARY) {
            if (doneClick_ > 4) {
                if (fullState_.temporaryReturnState != LAST_MENU) {
                    // Some actions report their error on the page they came
                    // from instead of closing the menu.
                    fullState_.currentMenuItem = MenuItemUtil::getMenuItem(fullState_.temporaryReturnState);
                    fullState_.temporaryReturnState = LAST_MENU;
                    doneClick_ = 0;
                    propagateNewMenuState();
                    propagateNewMenuSelect();
                } else {
                    fullState_.synthMode = fullState_.synthModeBeforeMenu;
                    propagateNewSynthMode();
                }
            }
            doneClick_++;
        }
    } else {
        doneClick_ = 0;
    }
}

void SynthState::randomizePreset() {
    timbres_[currentTimbre_].randomizePreset(fullState_.randomizer.Oper, fullState_.randomizer.EnvT, fullState_.randomizer.IM,
                                             fullState_.randomizer.Modl);
    timbres_[currentTimbre_].randomizeEffects(fullState_.randomizer.Effects);
}

Timbre* SynthState::getTimbre(int timbre) {
    return &timbres_[timbre];
}

char* SynthState::getTimbreName(int t) {
    return timbres_[t].getPresetName();
}

/*
 * When a scala scale file does not exist anymore ?
 * If both number and name are wrong, scala is disable
 */
bool SynthState::scalaSettingsChanged(int timbre) {
    if (!mixerState_.instrumentState_[timbre].scalaEnable) {
        mixerState_.instrumentState_[timbre].scaleFrequencies = diatonicScaleFrequency;
    } else {
        const struct PFM3File* scalaFile = storage_->getScalaFile()->getFile(mixerState_.instrumentState_[timbre].scaleScaleNumber);
        if (scalaFile->fileType == FILE_EMPTY) {
            // Lest file
            return false;
        }
        // Let's fill scala Name (used in loadScalaScale)
        for (int c = 0; c < 12; c++) {
            mixerState_.instrumentState_[timbre].scalaScaleFileName[c] = scalaFile->name[c];
        }
        float* newScaleFrequencies = storage_->getScalaFile()->loadScalaScale(&mixerState_, timbre);
        if (newScaleFrequencies != 0) {
            mixerState_.instrumentState_[timbre].scaleFrequencies = newScaleFrequencies;
        } else {
            return false;
        }
    }
    return true;
}

const char* SynthState::getSequenceName() {
    return displaySequencer_->getSequenceName();
}
