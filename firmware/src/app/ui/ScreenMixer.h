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
#include "TftDisplay.h"

class SynthState;

// Mixer layout: first row Y and row pitch. Shared with ScreenCoordinator, which
// draws the per-timbre note indicator inside a row.
#define Y_MIXER           62
#define HEIGHT_MIXER_LINE 34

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
    // Last refresh step to run when the selected instrument changes.
    int getTimbreRefreshEnd();
    bool isMixPage();
    bool isGlobalPage();
    // All, Inst, Midi and Scala: one row per instrument.
    bool isRowPage();
    bool isEnginePage();
    void drawInstrumentNumber(int timbre, bool playing);
    // The logo of the engine just selected covers this row.
    bool isUnderLogo(int timbre) const;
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
        // On the Mix page the step also redraws the name of the selected instrument.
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
    void showEngineLogo(int timbre);
    void hideEngineLogo();
    void drawLogoLines();
    TFT_COLOR getNumberBackground(int timbre) const;
    TFT_COLOR getGapColor(int timbre) const;
    void drawSelectedFrame(int timbre, int y, int height);
    int getLogoFirstRow() const;
    void refreshMixerRowGlobalOptions(int page, int row);
    void editValue(int instrument, const Pfm3MixerButtonStateParam* buttonStateParam, uint8_t mixerValueType, int ticks);
    void drawMixRow(int timbre, int currentTimbre);
    void drawMixOpenRow(int timbre);
    int getMixRowY(int timbre);
    int getMixCellY(int cell);
    void drawMixCell(int cell);
    void drawMixCellValue(int cell);
    void displayMixerValueInteger(int timbre, int value);
    void drawEditRow(int timbre, int currentTimbre);
    void drawEditRowValue(int timbre);
    void drawHeaderTitle(const char* title);
    void drawMixRowValue(int timbre);
    void drawMixCellName(int cell);
    void setMixColumn(int cell);
    // 0: mix settings, 1: MIDI settings.
    int getMixState();
    void formatValue(int timbre, int valueType, char* text, bool& warning);
    TFT_COLOR getValueColor(int counterIndex, bool inactive, bool warning);
    void drawCentered(int left, int y, int width, const char* text, TFT_COLOR color, TFT_COLOR background);
    void setValueCursor(int timbre, int textWidth, int textHeight);
    bool isValueInactive(int timbre, int valueType);
    TFT_COLOR valueBoxColor_;
    TftDisplay* tft_;
    SynthState* synthState_;
    uint8_t valueChangedCounter_[NUMBER_OF_TIMBRES];
    int* refreshStatusP_;
    int* endRefreshStatusP_;
    bool reverbParamVisible_;
    // Mix page: the setting listed for the six instruments, per state.
    uint8_t mixColumn_[2];
    // Logo of the engine selected on the Engine page.
    uint8_t logoTicks_;
    uint8_t logoTimbre_;    // whose engine changed
    uint8_t logoSelected_;  // selected instrument when it appeared
};

#endif
