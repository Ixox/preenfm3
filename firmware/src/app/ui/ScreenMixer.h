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

#ifndef SCREEN_MIXER
#define SCREEN_MIXER

#include "Common.h"
#include "ScreenTypes.h"

class SynthState;
class TftDisplay;

// Mixer layout: first row Y and row pitch. Shared with ScreenCoordinator, which
// draws the per-timbre note indicator inside a row.
#define Y_MIXER           80
#define HEIGHT_MIXER_LINE 28

// Mixer struct

struct Pfm3MixerButtonStateParam {
    float minValue;
    float maxValue;
    float numberOfValues;
    ParameterDisplayType displayType;
    const char** valueName;
};

struct Pfm3MixerButtonState {
    const char* stateLabel;
    enum MixerValueType mixerValueType;
    struct Pfm3MixerButtonStateParam buttonState;
};

struct Pfm3MixerButton {
    const char* buttonLabel;
    int numberOfStates;
    const Pfm3MixerButtonState* state[];
};

struct PfmMixerMenu {
    const Pfm3MixerButton* mixerButton[6];
};

class ScreenMixer {
public:
    ScreenMixer();

    void init(SynthState* synthState, TftDisplay* tft) {
        synthState_ = synthState;
        tft_ = tft;
    }

    void setReverbParamVisible(bool visible);

    void displayMixerValue(int timbre);
    // Main loop only: repaint every row's value from the mixer state.
    void refreshAllRows();
    bool getMeterGeometry(int timbre, Rect& rect);
    void refreshMixerByStep(int currentTimbre, int& refreshStatus, int& endRefreshStatus);
    void slowTick();
    void newMixerValue(uint8_t valueType, uint8_t timbre, float oldValue, float newValue, int& refreshStatus);
    void newMixerValueFromExternal(uint8_t valueType, uint8_t timbre, float oldValue, float newValue);
    void encoderTurned(int encoder, int ticks);
    void encoderTurnedWhileButtonPressed(int encoder, int ticks, int button);
    void buttonPressed(int button);
    void* getValuePointer(int valueType, int encoder);
    void setRefreshStatusPointer(int* refreshStatus, int* endRefreshStatus) {
        refreshStatusP_ = refreshStatus;
        endRefreshStatusP_ = endRefreshStatus;
    }

    void refreshInstrument(int instrument) {
        refresh(19 - instrument, 19 - instrument);
    }

    void refresh(int startRefreshStatus, int endRefreshStatus) {
        // if we're already refreshing we keep the endRefreshStatus
        int rs = *refreshStatusP_;
        int ers = *endRefreshStatusP_;
        if (unlikely(rs != 0)) {
            *endRefreshStatusP_ = MIN(ers, endRefreshStatus);
        } else {
            *endRefreshStatusP_ = endRefreshStatus;
        }
        *refreshStatusP_ = startRefreshStatus;
    }

private:
    void refreshMixerRowGlobalOptions(int page, int row);
    void displayMixerValueInteger(int timbre, int value);
    TftDisplay* tft_;
    SynthState* synthState_;
    uint8_t valueChangedCounter_[NUMBER_OF_TIMBRES];
    int* refreshStatusP_;
    int* endRefreshStatusP_;
    bool reverbParamVisible_;
};

#endif
