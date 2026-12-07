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

// Pending visual work recorded by the MIDI ISR, serviced by mainLoopTask().
#define VISUAL_MIXER_ROW      (1u << 0) // mixer row values changed
#define VISUAL_EDITOR_PARAMS  (1u << 1) // editor parameter values changed
#define VISUAL_MODIFIED_MARK  (1u << 2) // header '*' must appear

// MIDI clock glyph: large note, right-aligned, just under the header.
#define CLOCK_GLYPH_X (240 - Font_Large.stepX)
#define CLOCK_GLYPH_Y 26
// Slow ticks the glyph stays lit after a clock event (2 x 250 ms).
#define CLOCK_TICKS 2
// Slow ticks the mixer note marker stays lit (2 x 250 ms).
#define NOTE_TICKS 2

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
    clockTicks_ = 0;
    pendingVisual_ = 0;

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
        // Audio ISR: only flag it. The display re-reads the model, so no payload
        // is needed and there is nothing to tear. mainLoopTask() repaints.
        __atomic_fetch_or(&pendingVisual_, VISUAL_EDITOR_PARAMS, __ATOMIC_RELAXED);
    }
}

void ScreenCoordinator::newMixerValueFromExternal(int timbre, int mixerValueType, float oldValue, float newValue) {
    // Filter MIXER mode here and filter page in displayMixer
    if (this->synthState_->getSynthMode() == SYNTH_MODE_MIXER) {
        // Audio ISR: only flag it. See newEngineParamValueFromExternal().
        __atomic_fetch_or(&pendingVisual_, VISUAL_MIXER_ROW, __ATOMIC_RELAXED);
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

// External MIDI clock beat. Runs in the MIDI ISR, so it only records the event:
// slowTick() draws from the main loop, in the same context as processActions().
// Drawing here raced with the main loop on the TFT action ring, and a lost erase
// left the glyph stuck on screen.
void ScreenCoordinator::midiClock(bool show) {
    clockTicks_ = show ? CLOCK_TICKS : 0;
}

// Main loop only. Mixer page only, like the note marker: every other screen
// shows nothing.
void ScreenCoordinator::drawClockGlyph(bool on) {
    if (this->synthState_->fullState_.synthMode != SYNTH_MODE_MIXER) {
        return;
    }
    tft_->setCursorInPixel(CLOCK_GLYPH_X, CLOCK_GLYPH_Y);
    tft_->setCharBackgroundColor(COLOR_BLACK);
    tft_->setCharColor(COLOR_WHITE);
    tft_->print(on ? (char)128 : ' ');
}

// Per-timbre MIDI input indicator. Only the Mixer shows it: a small dark red 'o'
// right under the big instrument number. Every other screen draws nothing.
// Per-timbre MIDI input marker. Runs in the audio ISR (MidiDecoder), so it only
// records the event: slowTick() draws it from the main loop. Drawing here raced
// with the main loop on the TFT action ring, and a lost "off" action left the
// marker stuck on screen.
void ScreenCoordinator::noteOn(int timbre, bool show) {
    const bool firstInWindow = (noteOnCounter_[timbre] == 0);
    if (show) {
        noteOnCounter_[timbre] = NOTE_TICKS;
    } else {
        noteOnCounter_[timbre] = 0;
    }
    if (likely(this->synthState_->fullState_.synthMode == SYNTH_MODE_SEQUENCER)) {
        // special case for SEQUENCER
        if (show) {
            if (firstInWindow) {
                sequencer_->noteOn(timbre, show);
            }
        } else {
            sequencer_->noteOn(timbre, show);
        }
    }
}

// Main loop only. Draws the marker under the instrument number on the Mixer
// page; every other screen shows nothing.
void ScreenCoordinator::drawNoteMarker(int timbre, bool lit) {
    if (this->synthState_->fullState_.synthMode != SYNTH_MODE_MIXER) {
        return;
    }
    tft_->setCursorInPixel(3, Y_MIXER + timbre * HEIGHT_MIXER_LINE + Font_Large.height - 1);
    tft_->setCharBackgroundColor(COLOR_BLACK);
    tft_->setCharColor(COLOR_CYAN);
    tft_->printSmallChar(lit ? (char)126 : ' ');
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

    // "TOO LOUD": 8 large chars, centred in the 116 px inner width. The bus
    // limiter keeps the output in range, so this warns about a hot instrument
    // instead of a clipped DAC.
    tft_->setCharColor(COLOR_RED);
    tft_->setCursorInPixel(80, 26);
    tft_->print("TOO LOUD");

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
        // Main loop only: the marker is drawn here, never from the MIDI ISR.
        const int c = noteOnCounter_[timbre];
        if (c <= 0) {
            continue;
        }
        if (c == NOTE_TICKS) {
            drawNoteMarker(timbre, true); // first tick after a note-on
        }
        noteOnCounter_[timbre] = c - 1;
        if (c == 1) {
            drawNoteMarker(timbre, false); // last tick: always paired with the ON
        }
    }

    // Clipping popup: erase it with a full page redraw (step 20 repaints every
    // screen), so no hardcoded background colour is needed.
    if (clippingTicks_ > 0 && --clippingTicks_ == 0) {
        clippingTimbre_ = -1;
        refreshStatus_ = 20;
    }

    // MIDI clock beat: drawn here, never from the ISR, and always paired.
    const int clock = clockTicks_;
    if (clock > 0) {
        if (clock == CLOCK_TICKS) {
            drawClockGlyph(true); // first tick after a clock event
        }
        clockTicks_ = clock - 1;
        if (clock == 1) {
            drawClockGlyph(false); // last tick: always paired with the ON
        }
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
    // Service the requests recorded by the MIDI ISR. Drawing must happen here:
    // the TFT action ring has a single producer, the main loop, and queueing from
    // the audio ISR raced with it. No payload travels with the flag because both
    // painters re-read the model, which also makes coalescing free.
    // Atomic take: a bit set between a plain read and clear would be lost.
    const uint8_t pending = __atomic_exchange_n(&pendingVisual_, 0, __ATOMIC_ACQ_REL);
    if (pending != 0) {
        if (pending & VISUAL_MIXER_ROW) {
            mixer_->refreshAllRows();
        }
        if (pending & VISUAL_EDITOR_PARAMS) {
            editor_->refreshParamValues();
        }
        if (pending & VISUAL_MODIFIED_MARK) {
            drawModifiedMark();
        }
    }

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
            // Audio ISR: only flag it, mainLoopTask() draws.
            __atomic_fetch_or(&pendingVisual_, VISUAL_MODIFIED_MARK, __ATOMIC_RELAXED);
        }
    }
}

// Main loop only: the header '*' that marks a modified preset.
void ScreenCoordinator::drawModifiedMark() {
    int length = getLength(synthState_->getTimbre(currentTimbre_)->getPresetName());
    tft_->setCursor(3 + length, 0);
    tft_->setCharBackgroundColor(editor_->editorForEngine()->getTheme().headerBackground);
    tft_->print('*');
}
