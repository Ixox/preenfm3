/*
 * Copyright 2019 Xavier Hosxe
 *
 * Author: Xavier Hosxe (xavier . hosxe (at) gmail . com)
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

#ifndef SCREEN_COORDINATOR_H_
#define SCREEN_COORDINATOR_H_

#include "FirmwareTftDisplay.h"
#include "Menu.h"
#include "Storage.h"
#include "SynthStateAware.h"
#include "VisualInfo.h"

class ScreenEditor;
class ScreenMixer;
class ScreenMenu;
class ScreenSequencer;

class ScreenCoordinator : public SynthParamListener, public SynthMenuListener, public SynthStateAware, public VisualInfo {
public:
    ScreenCoordinator();
    ~ScreenCoordinator();
    void init(FirmwareTftDisplay* tft);
    void setDisplays(ScreenMixer* mixer, ScreenEditor* editor, ScreenMenu* menu, ScreenSequencer* sequencer);
    void customCharsInit();

    void updateEncoderValue(int refreshStatus);
    void updateCCValue(int refreshStatus);
    void newTimbre(int timbre);

    // VisualInfo
    void midiClock(bool show);
    void noteOn(int timbre, bool show);
    void slowTick();
    // Main-loop (non-ISR) work forwarded to the active screen/editor.
    void mainLoopTask();

    bool needRefresh() {
        return refreshStatus_ != 0;
    }


    void refreshAllScreenByStep();
    void refreshMeter();
    void displayInstrumentNumber();

    void checkPresetModified(int timbre);

    int rowInc(MenuState menuState);
    void newSynthMode(FullState* fullState);
    void newMenuState(FullState* fullState);
    void newMenuSelect(FullState* fullState);
    void newScreenPage(FullState* fullState);
    void menuBack(const MenuItem* oldMenuItem, FullState* fullState);
    void refreshOscilloBG();

    void newMixerValueFromExternal(int timbre, int mixerValueType, float oldValue, float newValue);
    void newEngineParamValue(int timbre, int paramId, int context, float oldValue, float newValue);
    void newEngineParamValueFromExternal(int timbre, int paramId, int context, float oldValue, float newValue);
    void newMixerValue(uint8_t valueType, uint8_t timbre, float oldValue, float newValue);
    void newMixerEdit(int oldButton, int newButton);

    void newPresetName(int timbre);

    void beforeNewParamsLoad(int timbre) {
    }

    void afterNewParamsLoad(int timbre);

    void afterNewMixerLoad();

    // Overide SynthParamListener
    void playNote(int timbre, char note, char velocity);
    void stopNote(int timbre, char note);

    // Full refresh: runs from `refreshStatus` down to 0.
    void setRefreshStatus(int refreshStatus) {
        refreshStatus_ = refreshStatus;
        endRefreshStatus_ = 0;
    }
    // Partial refresh: stops when the step machine reaches `endRefreshStatus`.
    void setRefreshStatus(int refreshStatus, int endRefreshStatus) {
        refreshStatus_ = refreshStatus;
        endRefreshStatus_ = endRefreshStatus;
    }

    // Clipping warning: a centred popup naming the timbre that clips. `timbre`
    // is 0-based; the popup shows it 1-based like the rest of the UI.
    void showClipping(int timbre);

private:
    FirmwareTftDisplay* tft_;
    int refreshStatus_;
    int endRefreshStatus_;

    // Local value preset modified to know whether it's currently showing up
    int currentTimbre_;
    // Next timbre to check when refreshing level meters.
    int nextMeterTimbre_;

    void forceAllMetterRedraw();
    // Midi info. Written from the MIDI ISR (noteOn/midiClock), consumed and drawn
    // by slowTick() in the main loop.
    volatile int noteOnCounter_[NUMBER_OF_TIMBRES];
    void drawNoteMarker(int timbre, bool lit);

    // Clipping popup: slow ticks left before erasing, and the timbre it names
    // (-1 = no popup on screen).
    uint8_t clippingTicks_;
    int clippingTimbre_;

    // MIDI clock beat: slow ticks left before clearing the glyph. Written by the
    // MIDI ISR, consumed by slowTick().
    volatile uint8_t clockTicks_;
    void drawClockGlyph(bool on);

    // Requests recorded by the MIDI ISR and serviced by mainLoopTask(): the TFT
    // action ring must only ever be fed from the main loop. One bitmask, no
    // payload — the painters re-read the model.
    volatile uint8_t pendingVisual_;
    void drawModifiedMark();

    // One Display class per main page
    ScreenMixer* mixer_;
    ScreenMenu* menu_;
    ScreenEditor* editor_;
    ScreenSequencer* sequencer_;
};

#endif /* SCREEN_COORDINATOR_H_ */
