/*
 * Copyright 2020 Xavier Hosxe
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

#include "ScreenCoordinator.h"
#include "ScreenEditor.h"
#include "ScreenMenu.h"
#include "ScreenMeter.h"
#include "ScreenMixer.h"
#include "ScreenSequencer.h"
#include "ScreenTypes.h"
#include "SynthState.h"
#include "Timbre.h"
#include "preenfm3.h"


extern struct WaveTable waveTables[NUMBER_OF_WAVETABLES];

int getLength(const char* str) {
    int length = 0;
    for (const char* c = str; *c != '\0'; c++) {
        length++;
    }
    return length;
}

ScreenCoordinator::ScreenCoordinator() {
}

ScreenCoordinator::~ScreenCoordinator() {
}

void ScreenCoordinator::init(FirmwareTftDisplay* tft) {

    for (int w = 0; w < NUMBER_OF_WAVETABLES; w++) {
        tft->initWaveFormExt(w, waveTables[w].table, waveTables[w].max);
    }

    refreshStatus_ = 0;
    endRefreshStatus_ = 0;
    this->tft_ = tft;

    for (int k = 0; k < NUMBER_OF_TIMBRES; k++) {
        noteOnCounter_[k] = 0;
    }
    currentTimbre_ = 0;
    nextMeterTimbre_ = 0;
    clippingTicks_ = 0;
    clippingTimbre_ = -1;

    tft->clear();
}

void ScreenCoordinator::setDisplays(ScreenMixer* mixer, ScreenEditor* editor, ScreenMenu* menu, ScreenSequencer* sequencer) {
    this->mixer_ = mixer;
    this->editor_ = editor;
    this->menu_ = menu;
    this->sequencer_ = sequencer;
    this->sequencer_->setRefreshStatusPointer(&refreshStatus_, &endRefreshStatus_);
    this->mixer_->setRefreshStatusPointer(&refreshStatus_, &endRefreshStatus_);
    this->menu_->setRefreshStatusPointer(&refreshStatus_);
}

void ScreenCoordinator::afterNewMixerLoad() {
    editor_->resetAllPresetModified();
    this->refreshOscilloBG();
}

void ScreenCoordinator::refreshAllScreenByStep() {
    switch (this->synthState_->fullState_.synthMode) {
    case SYNTH_MODE_MIXER:
        mixer_->refreshMixerByStep(currentTimbre_, refreshStatus_, endRefreshStatus_);
        break;
    case SYNTH_MODE_EDITOR:
        editor_->refreshEditorByStep(refreshStatus_, endRefreshStatus_);
        break;
    case SYNTH_MODE_MENU:
        menu_->refreshMenuByStep(currentTimbre_, refreshStatus_);
        break;
    case SYNTH_MODE_SEQUENCER:
        sequencer_->refreshSequencerByStep(currentTimbre_, refreshStatus_, endRefreshStatus_);
        break;
    default:
        break;
    }

    if (refreshStatus_ > 0) {
        refreshStatus_--;
    }
    if (refreshStatus_ == 0) {
        tft_->restartRefreshTft();
    }
}

void ScreenCoordinator::forceAllMetterRedraw() {
    for (int timbre = 0; timbre < NUMBER_OF_TIMBRES; timbre++) {
        forceCompRedraw(timbre);
    }
}

void ScreenCoordinator::refreshMeter() {
    if (refreshStatus_ != 0 || tft_->getNumberOfPendingActions() > 0) {
        return;
    }

    int timbre = nextMeterTimbre_;
    nextMeterTimbre_ = (nextMeterTimbre_ + 1) % NUMBER_OF_TIMBRES;

    if (!compNeedsUiRedraw(timbre)) {
        return;
    }

    Rect rect;
    MeterColors colors;
    bool vertical = false;
    bool visible = false;
    switch (this->synthState_->fullState_.synthMode) {
    case SYNTH_MODE_MIXER:
        visible = mixer_->getMeterGeometry(timbre, rect);
        break;
    case SYNTH_MODE_EDITOR:
        visible = editor_->getMeterGeometry(timbre, rect);
        if (visible) {
            editor_->getMeterColors(timbre, colors);
            vertical = editor_->getMeterVertical(timbre);
        }
        break;
    case SYNTH_MODE_SEQUENCER:
        visible = sequencer_->getMeterGeometry(timbre, rect);
        vertical = true;
        break;
    default:
        break;
    }

    clearCompUiRedraw(timbre);
    if (!visible) {
        return;
    }

    drawTimbreMeter(tft_, synthState_, timbre, rect, colors, vertical);
}

void ScreenCoordinator::newPresetName(int timbre) {
    if (this->synthState_->getSynthMode() == SYNTH_MODE_MIXER) {
        mixer_->refreshInstrument(timbre);
    } else if (this->synthState_->getSynthMode() == SYNTH_MODE_SEQUENCER) {
        sequencer_->refreshInstrument(timbre);
    } else if (currentTimbre_ == timbre && this->synthState_->getSynthMode() == SYNTH_MODE_EDITOR) {
        editor_->displayPreset();
    }
}

void ScreenCoordinator::newTimbre(int timbre) {
    forceAllMetterRedraw();
    currentTimbre_ = timbre;
    editor_->newTimbre(timbre);

    if (this->synthState_->fullState_.synthMode == SYNTH_MODE_EDITOR) {
        // The refresh state machine does the whole redraw (header, algorithm,
        // buttons, params); just point it at the full-page step.
        refreshStatus_ = (this->synthState_->fullState_.mainPage == -1) ? 20 : 21;
        endRefreshStatus_ = 0;
    } else if (this->synthState_->fullState_.synthMode == SYNTH_MODE_MIXER) {
        refreshStatus_ = 19;
        endRefreshStatus_ = 14;
    } else if (this->synthState_->fullState_.synthMode == SYNTH_MODE_SEQUENCER) {
        sequencer_->newTimbre(timbre, refreshStatus_, endRefreshStatus_);
    }
}

void ScreenCoordinator::newMixerEdit(int oldButton, int newButton) {
    forceAllMetterRedraw();
    tft_->pauseRefresh();

    if (((oldButton == BUTTONID_MIXER_GLOBAL || newButton == BUTTONID_MIXER_GLOBAL) && (oldButton != newButton)) ||
        ((oldButton == BUTTONID_MIXER_SCALA || newButton == BUTTONID_MIXER_SCALA))) {
        tft_->clearMixerLabels();
        refreshStatus_ = 19;
    } else {
        refreshStatus_ = 12;
    }

    endRefreshStatus_ = 0;
    tft_->clearMixerValues();
}

void ScreenCoordinator::newEngineParamValue(int timbre, int paramId, int context, float oldValue, float newValue) {
    checkPresetModified(timbre);
    if (this->synthState_->getSynthMode() == SYNTH_MODE_EDITOR) {
        editor_->newEngineParamValue(refreshStatus_, timbre, paramId, context, oldValue, newValue);
    }
}

void ScreenCoordinator::newEngineParamValueFromExternal(int timbre, int paramId, int context, float oldValue, float newValue) {
    checkPresetModified(timbre);

    if (this->synthState_->getSynthMode() == SYNTH_MODE_EDITOR && this->synthState_->fullState_.mainPage != -1 &&
        timbre == currentTimbre_) {
        editor_->newEngineParamValue(refreshStatus_, timbre, paramId, context, oldValue, newValue);
    }
}

void ScreenCoordinator::newMixerValueFromExternal(int timbre, int mixerValueType, float oldValue, float newValue) {
    // Filter MIXER mode here and filter page in displayMixer
    if (this->synthState_->getSynthMode() == SYNTH_MODE_MIXER) {
        mixer_->newMixerValueFromExternal(mixerValueType, timbre, oldValue, newValue);
    }
}

/*
 * Menu Listener
 */

void ScreenCoordinator::newSynthMode(FullState* fullState) {
    tft_->setOscilloEnabled(fullState->synthMode == SYNTH_MODE_EDITOR);
    forceAllMetterRedraw();
    endRefreshStatus_ = 0;

    // Reset the sequencer screen on any mode change: leaving it must drop the
    // half-entered step chord and put the page back on TRACK, otherwise the
    // next visit reuses a stale page.
    sequencer_->cleanCurrentState();

    switch (fullState->synthMode) {
    case SYNTH_MODE_MIXER:
        refreshStatus_ = 21;
        break;
    case SYNTH_MODE_EDITOR:
        refreshStatus_ = 21;
        refreshOscilloBG();
        break;
    case SYNTH_MODE_MENU:
        menu_->setPreviousSynthMode(fullState->synthModeBeforeMenu);
        refreshStatus_ = 21;
        break;
    case SYNTH_MODE_SEQUENCER:
        refreshStatus_ = 21;
        break;
    default:
        break;
    }
}

int ScreenCoordinator::rowInc(MenuState menuState) {
    switch (menuState) {
    case MENU_MIXER_SAVE_ENTER_NAME:
    case MENU_SEQUENCER_SAVE_ENTER_NAME:
    case MENU_PRESET_SAVE_ENTER_NAME:
    case MAIN_MENU:
    case MENU_SD_RENAME_MIXER_ENTER_NAME:
    case MENU_SD_RENAME_PRESET_ENTER_NAME:
    case MENU_SD_RENAME_SEQUENCE_ENTER_NAME:
        return 0;
    default:
        break;
    }
    return 1;
}

void ScreenCoordinator::newMenuState(FullState* fullState) {
    menu_->newMenuState(fullState);
    refreshStatus_ = 6;
}

void ScreenCoordinator::newMenuSelect(FullState* fullState) {
    menu_->newMenuSelect(fullState);
}

void ScreenCoordinator::menuBack(const MenuItem* oldMenuItem, FullState* fullState) {
    menu_->menuBack(oldMenuItem, fullState);
    refreshStatus_ = 6;
}

// VisualInfo

void ScreenCoordinator::midiClock(bool show) {
    int x = 240 - 4 * Font_Small.stepX;
    int y = 1;
    tft_->setCursorInPixel(x, y);
    switch (this->synthState_->fullState_.synthMode) {
    case SYNTH_MODE_MIXER:
        tft_->setCharBackgroundColor(COLOR_GREEN_DARK);
        break;
    case SYNTH_MODE_MENU:
        tft_->setCharBackgroundColor(COLOR_RED_DARK);
        break;
    case SYNTH_MODE_EDITOR:
        tft_->setCharBackgroundColor(COLOR_BLUE_DARK);
        break;
    case SYNTH_MODE_SEQUENCER:
        tft_->setCharBackgroundColor(COLOR_YELLOW_DARK);
        break;
    default:
        break;
    }
    tft_->setCharColor(COLOR_WHITE);
    if (show) {
        // The led in preenfm3 shows up when the sequencer is activated
        // HAL_GPIO_WritePin(LED_CONTROL_GPIO_Port, LED_CONTROL_Pin, GPIO_PIN_SET);
        tft_->printSmallChar('*');
    } else {
        // HAL_GPIO_WritePin(LED_CONTROL_GPIO_Port, LED_CONTROL_Pin, GPIO_PIN_RESET);
        tft_->printSmallChar(' ');
    }
    tft_->setCharBackgroundColor(COLOR_BLACK);
}

void ScreenCoordinator::noteOn(int timbre, bool show) {
    int x = 240 - (3 - (timbre % 3)) * Font_Small.stepX;
    int y = 1 + (timbre / 3) * Font_Small.stepY;
    tft_->setCursorInPixel(x, y);
    switch (this->synthState_->fullState_.synthMode) {
    case SYNTH_MODE_MIXER:
        tft_->setCharBackgroundColor(COLOR_GREEN_DARK);
        break;
    case SYNTH_MODE_MENU:
        tft_->setCharBackgroundColor(COLOR_RED_DARK);
        break;
    case SYNTH_MODE_EDITOR:
        tft_->setCharBackgroundColor(COLOR_BLUE_DARK);
        break;
    case SYNTH_MODE_SEQUENCER:
        tft_->setCharBackgroundColor(COLOR_YELLOW_DARK);
        break;
    default:
        break;
    }
    tft_->setCharColor(COLOR_WHITE);

    if (show) {
        if (noteOnCounter_[timbre] == 0) {
            tft_->printSmallChar((char)('0' + timbre + 1));
        }
        noteOnCounter_[timbre] = 2;
    } else {
        tft_->printSmallChar(' ');
    }
    if (likely(this->synthState_->fullState_.synthMode == SYNTH_MODE_SEQUENCER)) {
        // special case for SEQUENCER
        if (show) {
            if (noteOnCounter_[timbre] == 0) {
                sequencer_->noteOn(timbre, show);
            }
            noteOnCounter_[timbre] = 2;
        } else {
            sequencer_->noteOn(timbre, show);
        }
    }
}

// Clipping warning, in the style of the copy/paste popup: a centred box naming
// the timbre that clips. Re-armed on every clipped block, but only drawn when it
// is not already showing that timbre, so a sustained clip costs nothing.
void ScreenCoordinator::showClipping(int timbre) {
    clippingTicks_ = 3; // 3 slow ticks (750 ms) after the last clipped block
    if (clippingTimbre_ == timbre) {
        return;
    }
    clippingTimbre_ = timbre;

    // Just under the header bar (0..20): border 22..57, inner 24..55.
    tft_->fillArea(60, 22, 120, 36, COLOR_RED);   // border
    tft_->fillArea(62, 24, 116, 32, COLOR_BLACK); // inner
    tft_->setCharBackgroundColor(COLOR_BLACK);

    // "CLIPPING": 8 large chars, centred in the 116 px inner width.
    tft_->setCharColor(COLOR_RED);
    tft_->setCursorInPixel(80, 26);
    tft_->print("CLIPPING");

    // "Instrument n" in the small font, centred below.
    char buf[16];
    int n = 0;
    const char* prefix = "Instrument ";
    while (*prefix != 0) {
        buf[n++] = *prefix++;
    }
    const int number = timbre + 1;
    if (number >= 10) {
        buf[n++] = (char)('0' + number / 10);
    }
    buf[n++] = (char)('0' + number % 10);
    buf[n] = 0;

    tft_->setCharColor(COLOR_WHITE);
    tft_->setCursorInPixel((uint8_t)(60 + (120 - n * Font_Small.stepX) / 2), 42);
    tft_->printSmallChars(buf);
}

void ScreenCoordinator::slowTick() {
    for (int timbre = 0; timbre < NUMBER_OF_TIMBRES; timbre++) {
        if (noteOnCounter_[timbre] > 0) {
            noteOnCounter_[timbre]--;
            if (noteOnCounter_[timbre] == 0) {
                noteOn(timbre, false);
            }
        }
    }

    // Clipping popup: erase it with a full page redraw (step 20 repaints every
    // screen), so no hardcoded background colour is needed.
    if (clippingTicks_ > 0 && --clippingTicks_ == 0) {
        clippingTimbre_ = -1;
        refreshStatus_ = 20;
    }

    if (this->synthState_->fullState_.synthMode == SYNTH_MODE_MIXER) {
        mixer_->slowTick();
    } else if (this->synthState_->fullState_.synthMode == SYNTH_MODE_EDITOR) {
        editor_->slowTick();
    } else if (this->synthState_->fullState_.synthMode == SYNTH_MODE_SEQUENCER) {
        sequencer_->slowTick();
    }
}

void ScreenCoordinator::mainLoopTask() {
    if (this->synthState_->fullState_.synthMode == SYNTH_MODE_EDITOR) {
        editor_->mainLoopTask();
    }
}

void ScreenCoordinator::afterNewParamsLoad(int timbre) {
    editor_->setPresetModified(timbre, false);

    if (currentTimbre_ == timbre && this->synthState_->fullState_.synthMode == SYNTH_MODE_EDITOR) {
        refreshStatus_ = 20;
    } else if (this->synthState_->fullState_.synthMode == SYNTH_MODE_MIXER) {
        tft_->clearMixerLabels();
        refreshStatus_ = 19;
        endRefreshStatus_ = 14;
    }
}

void ScreenCoordinator::newMixerValue(uint8_t valueType, uint8_t timbre, float oldValue, float newValue) {
    mixer_->newMixerValue(valueType, timbre, oldValue, newValue, refreshStatus_);
}

void ScreenCoordinator::newScreenPage(FullState* fullState) {
    forceAllMetterRedraw();
    if (unlikely(fullState->synthMode == SYNTH_MODE_REINIT_TFT)) {
        tft_->reset();
    } else {
        refreshStatus_ = 20;
        this->refreshOscilloBG();
    }
}

void ScreenCoordinator::refreshOscilloBG() {
    for (int w = 0; w < NUMBER_OF_WAVETABLES; w++) {
        tft_->initWaveFormExt(w, waveTables[w].table, waveTables[w].max);
    }
    editor_->refreshOscilloBG();
}

// Overide SynthParamListener
// Note icons were drawn at a fixed spot that overlapped the parameter label band.
// The MIDI input indicator is the per-timbre 'o' on the Mixer page (noteOn()).
void ScreenCoordinator::playNote(int timbre, char note, char velocity) {
    (void)timbre;
    (void)note;
    (void)velocity;
}

void ScreenCoordinator::stopNote(int timbre, char note) {
    (void)timbre;
    (void)note;
}

void ScreenCoordinator::checkPresetModified(int timbre) {
    if (!editor_->isPresetModifed(timbre)) {
        editor_->setPresetModified(timbre, true);
        if (this->synthState_->fullState_.synthMode == SYNTH_MODE_EDITOR && timbre == currentTimbre_) {
            int length = getLength(synthState_->getTimbre(currentTimbre_)->getPresetName());
            tft_->setCursor(3 + length, 0);
            tft_->setCharBackgroundColor(editor_->editorForEngine()->getTheme().headerBackground);
            tft_->print('*');
        }
    }
}
