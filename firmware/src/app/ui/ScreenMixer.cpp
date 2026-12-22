/*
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

#include "ScreenMixer.h"
#include "PersistenceMagic.h"
#include "ScreenMeter.h"
#include "SynthEngineFactory.h"
#include "SynthState.h"
#include "TftDisplay.h"
#include "Timbre.h"
#include "engine/EngineDescriptor.h"

#include <math.h>

// To access comp values
#include "preenfm3.h"

struct MixerTheme {
    TFT_COLOR screenBackground = COLOR_BLACK;

    TFT_COLOR headerBackground = COLOR_GREEN_DARK;
    TFT_COLOR headerMixTitle = COLOR_YELLOW;
    TFT_COLOR headerMixPreset = COLOR_WHITE;

    TFT_COLOR timbreNumber = COLOR_GRAY_LIGHT;
    TFT_COLOR timbreNumberSelected = COLOR_YELLOW;
    TFT_COLOR timbreMuted = COLOR_GRAY_DARK;
    TFT_COLOR mpeLabel = COLOR_GRAY_LIGHT;

    TFT_COLOR valueText = COLOR_WHITE;
    TFT_COLOR valueWarning = COLOR_RED;
    TFT_COLOR valueTitle = COLOR_GREEN;

    TFT_COLOR buttonBackground = COLOR_GREEN_VERY_DARK;
    TFT_COLOR buttonBackgroundInactive = COLOR_GREEN_DARK;
    TFT_COLOR buttonText = COLOR_YELLOW;
    TFT_COLOR buttonTextInactive = COLOR_WHITE;
    TFT_COLOR buttonIndicatorActive = COLOR_YELLOW;
    TFT_COLOR buttonIndicatorInactive = COLOR_GRAY_DARK;

    TFT_COLOR globalOptionText = COLOR_GRAY_LIGHT;
};

static const MixerTheme mixerTheme;

const char* outDisplay[] = {"1", "1-2", "  2", "3", "3-4", "  4", "5", "5-6", "  6"};
const char* compDisplay[] = {"Off", "Glue", "Punch", "Round", "Limit", "Tame", "Squash"};
const char* enableNames[] = {"Off", "On"};
const char* levelMeterWhere[] = {"Off", "Mix", "All"};
const char* scalaMapNames[] = {"keyb", "cont"};
const char* mpeOptions[] = {"No", "MPE48", "MPE36", "MPE24", "MPE12", "MPE0"};
#ifdef REVERB_ENABLED
const char* reverbPresets[] = {"XSmal1", "XSmal2", "XSmal3", "SmlDrk", "SmlWrm", "SmlBrt", "MedDrk", "MedWrm", "MedBrt", "LrgDrk",
                               "LrgWrm", "LrgBrt", "XLgDrk", "XLgWrm", "XLgBrt", "Glue",   "Hall",   "Cave",   "Aptmnt"};
const char* reverbOutput[] = {"1-2", "3-4", "5-6"};
#endif
static const char* nullNames[] = {};

const char* midiWithNone[] = {"None", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16"};
const char* midiWithAll[] = {"All", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16"};

// ======================================== MIXER ================================

// clang-format off
const struct Pfm3MixerButtonState volumeButtonState = {
      "Volume dB", MIXER_VALUE_VOLUME,
        {MIXER_VOLUME_MIN_DB, MIXER_VOLUME_MAX_DB, 85, DISPLAY_TYPE_FLOAT, nullNames},
};

const struct Pfm3MixerButtonState panButtonState = {
      "Stereo pan", MIXER_VALUE_PAN,
      {-63, 63, 127, DISPLAY_TYPE_INT, nullNames }
};

// The reverb send is preset data now (TimbreSharedParams::reverbSend, edited
// from the shared "Rev" page), so it is not a mixer row any more.
const struct Pfm3MixerButton volumeButton = {
  "Mix",
  2,
  { &volumeButtonState, &panButtonState }
};

const struct Pfm3MixerButtonState compButtonState = {
      "Compressor", MIXER_VALUE_COMPRESSOR,
        {0, 6, 7, DISPLAY_TYPE_STRINGS, compDisplay }
};


const struct Pfm3MixerButtonState outButtonState = {
      "Jack output", MIXER_VALUE_OUT,
        {0, NUMBER_OF_STEREO_OUTPUTS * 3 - 1, NUMBER_OF_STEREO_OUTPUTS * 3, DISPLAY_TYPE_STRINGS, outDisplay }
};


const struct Pfm3MixerButtonState thresholdButtonState = {
      "Threshold", MIXER_VALUE_THRESHOLD,
        {COMPRESSOR_THRESHOLD_MIN, COMPRESSOR_THRESHOLD_MAX, COMPRESSOR_THRESHOLD_MAX - COMPRESSOR_THRESHOLD_MIN + 1, DISPLAY_TYPE_INT, nullNames }
};

const struct Pfm3MixerButton outButton = {
  "Out",
  3,
  { &outButtonState, &compButtonState, &thresholdButtonState }
};

const struct Pfm3MixerButtonState voiceButtonState = {
      "Max voices", MIXER_VALUE_NUMBER_OF_VOICES,
        {0, MAX_NUMBER_OF_VOICES, MAX_NUMBER_OF_VOICES + 1, DISPLAY_TYPE_INT, nullNames}
};

const struct Pfm3MixerButtonState engineButtonState = {
      "Engine", MIXER_VALUE_ENGINE,
        {0, 0, 1, DISPLAY_TYPE_STRINGS, nullptr}
};

const struct Pfm3MixerButton engineButton = {
  "Inst",
  2,
  { &engineButtonState, &voiceButtonState }
};





// ==

const struct Pfm3MixerButtonState midiButtonState = {
      "Channel", MIXER_VALUE_MIDI_CHANNEL,
        {0, 16, 17, DISPLAY_TYPE_STRINGS, midiWithAll }
};

const struct Pfm3MixerButtonState rangeStartButtonState = {
      "First Note", MIXER_VALUE_MIDI_FIRST_NOTE,
        {0, 127, 128, DISPLAY_TYPE_INT, nullNames }
};

const struct Pfm3MixerButtonState rangeEndButtonState = {
      "Last Note", MIXER_VALUE_MIDI_LAST_NOTE,
        {0, 127, 128, DISPLAY_TYPE_INT, nullNames }
};

const struct Pfm3MixerButtonState rangeShiftButtonState = {
      "Note Shift", MIXER_VALUE_MIDI_SHIFT_NOTE,
        {-63, 64, 128, DISPLAY_TYPE_INT, nullNames }
};




const struct Pfm3MixerButton midiButton = {
  "Midi",
  4,
  { &midiButtonState, &rangeStartButtonState, &rangeEndButtonState, &rangeShiftButtonState  }
};


const struct Pfm3MixerButtonState scalaEnable = {
      "Enable", MIXER_VALUE_SCALA_ENABLE,
        {0, 1, 2, DISPLAY_TYPE_STRINGS, enableNames }
};


const struct Pfm3MixerButtonState scalaMap = {
      "Mapping", MIXER_VALUE_SCALA_MAPPING,
        {0, SCALA_MAPPING_NUMBER_OF_OPTIONS - 1, SCALA_MAPPING_NUMBER_OF_OPTIONS, DISPLAY_TYPE_STRINGS, scalaMapNames }
};

const struct Pfm3MixerButtonState scalaScale = {
      "Scale", MIXER_VALUE_SCALA_SCALE,
        {0, NUMBEROFSCALASCALEFILES-1, NUMBEROFSCALASCALEFILES, DISPLAY_TYPE_SCALA_SCALE, nullNames }
};

const struct Pfm3MixerButton scalaButton = {
  "Scala",
  3,
  { &scalaEnable, &scalaMap, &scalaScale }
};

// ==


#ifdef REVERB_ENABLED
uint8_t numberOfGlobalSettings[5] = { 5, 4, 3, 0, 0 };
#else
uint8_t numberOfGlobalSettings[5] = { 5, 4, 0, 0, 0 };
#endif
const struct Pfm3MixerButtonStateParam globalSettings[5][6] = {
    {
        { 0, 5, 6, DISPLAY_TYPE_STRINGS, mpeOptions },
        { 0, 16, 17, DISPLAY_TYPE_STRINGS, midiWithNone },
        { 0, 16, 17, DISPLAY_TYPE_STRINGS, midiWithNone },
        { 0, 1, 2, DISPLAY_TYPE_STRINGS, enableNames },
        { 420, 460, 401, DISPLAY_TYPE_FLOAT, nullNames },
        { 0, 2, 3, DISPLAY_TYPE_STRINGS, levelMeterWhere },
    },
    {
        { 0, 127, 128, DISPLAY_TYPE_INT, nullNames },
        { 0, 127, 128, DISPLAY_TYPE_INT, nullNames },
        { 0, 127, 128, DISPLAY_TYPE_INT, nullNames },
        { 0, 127, 128, DISPLAY_TYPE_INT, nullNames },
        { 0, 0, 0, DISPLAY_TYPE_FLOAT, nullNames },
        { 0, 0, 0, DISPLAY_TYPE_FLOAT, nullNames }
    },
#ifdef REVERB_ENABLED
    {
        { 0, 18, 19, DISPLAY_TYPE_STRINGS, reverbPresets },
        { 0, 1, 101, DISPLAY_TYPE_FLOAT,  nullNames},
        { 0, NUMBER_OF_STEREO_OUTPUTS - 1, NUMBER_OF_STEREO_OUTPUTS, DISPLAY_TYPE_STRINGS, reverbOutput },
        { 0, 1, 101, DISPLAY_TYPE_FLOAT, nullNames },
        { 0, 1, 101, DISPLAY_TYPE_FLOAT, nullNames },
        { 0, 1, 101, DISPLAY_TYPE_FLOAT, nullNames },
    },
#else
    {
        { 0, 0, 0, DISPLAY_TYPE_FLOAT, nullNames },
        { 0, 0, 0, DISPLAY_TYPE_FLOAT, nullNames },
        { 0, 0, 0, DISPLAY_TYPE_FLOAT, nullNames },
        { 0, 0, 0, DISPLAY_TYPE_FLOAT, nullNames },
        { 0, 0, 0, DISPLAY_TYPE_FLOAT, nullNames },
        { 0, 0, 0, DISPLAY_TYPE_FLOAT, nullNames },
    },
#endif
    {
        { 0, 1, 101, DISPLAY_TYPE_FLOAT, nullNames },
        { 0, 1, 101, DISPLAY_TYPE_FLOAT, nullNames },
        { 0, 1, 101, DISPLAY_TYPE_FLOAT, nullNames },
        { 0, 1, 101, DISPLAY_TYPE_FLOAT, nullNames },
        { 0, 1, 101, DISPLAY_TYPE_FLOAT, nullNames },
        { 0, 1, 101, DISPLAY_TYPE_FLOAT, nullNames },
    },
    {
        { 0, 1, 101, DISPLAY_TYPE_FLOAT, nullNames },
        { 0, 1, 101, DISPLAY_TYPE_FLOAT, nullNames },
        { 0, 1, 101, DISPLAY_TYPE_FLOAT, nullNames },
        { 0, 1, 101, DISPLAY_TYPE_FLOAT, nullNames },
        { 0, 1, 101, DISPLAY_TYPE_FLOAT, nullNames },
        { 0, 1, 101, DISPLAY_TYPE_FLOAT, nullNames },
    }
};


const struct Pfm3MixerButtonState globalSettingsDetect = {
      "Options",
      MIXER_VALUE_GLOBAL_SETTINGS_1,
};

const struct Pfm3MixerButtonState globalSettingsUserCC = {
      "User CC",
      MIXER_VALUE_GLOBAL_SETTINGS_2
};

#ifdef REVERB_ENABLED
const struct Pfm3MixerButtonState globalSettingsMasterFx = {
      "Reverb",
      MIXER_VALUE_GLOBAL_SETTINGS_3
};

const struct Pfm3MixerButtonState globalSettingsMasterFx2 = {
      "Reverb 2",
      MIXER_VALUE_GLOBAL_SETTINGS_4
};

const struct Pfm3MixerButtonState globalSettingsMasterFx3 = {
      "Reverb 3",
      MIXER_VALUE_GLOBAL_SETTINGS_5
};
#endif

struct Pfm3MixerButton globalButton = {
  "Global",
#ifdef REVERB_ENABLED
  5,
  { &globalSettingsDetect, &globalSettingsUserCC, &globalSettingsMasterFx, &globalSettingsMasterFx2 , &globalSettingsMasterFx3 }
#else
  2,
  { &globalSettingsDetect, &globalSettingsUserCC }
#endif
};


const struct PfmMixerMenu mixerMenu = {
      { &engineButton, &volumeButton, &outButton, &midiButton, &scalaButton, &globalButton }
};
// clang-format on

/*
 * Class methods
 */

ScreenMixer::ScreenMixer() {
    for (int k = 0; k < NUMBER_OF_TIMBRES; k++) {
        valueChangedCounter_[k] = 0;
    }
}

void ScreenMixer::setReverbParamVisible(bool visible) {
#ifdef REVERB_ENABLED
    reverbParamVisible_ = visible;
    globalButton.numberOfStates = visible ? 5 : 3;
    numberOfGlobalSettings[2] = visible ? 6 : 3;
    numberOfGlobalSettings[3] = visible ? 6 : 0;
    numberOfGlobalSettings[4] = visible ? 4 : 0;
#else
    // The reverb is compiled out, so its pages cannot be shown whatever the
    // saved setting says.
    (void)visible;
    reverbParamVisible_ = false;
#endif
}

void* ScreenMixer::getValuePointer(int valueType, int encoder) {
    void* valueP = 0;
    switch (valueType) {
    case MIXER_VALUE_OUT:
        valueP = (void*)&synthState_->mixerState_.instrumentState_[encoder].out;
        break;
    case MIXER_VALUE_COMPRESSOR:
        valueP = (void*)&synthState_->mixerState_.instrumentState_[encoder].compressorType;
        break;
    case MIXER_VALUE_THRESHOLD:
        valueP = (void*)&synthState_->mixerState_.instrumentState_[encoder].thresholdDb;
        break;
    case MIXER_VALUE_PAN:
        valueP = (void*)&synthState_->mixerState_.instrumentState_[encoder].pan;
        break;
    case MIXER_VALUE_SEND:
        valueP = (void*)&synthState_->mixerState_.instrumentState_[encoder].send;
        break;
    case MIXER_VALUE_VOLUME:
        valueP = (void*)&synthState_->mixerState_.instrumentState_[encoder].volume;
        break;
    case MIXER_VALUE_NUMBER_OF_VOICES:
        valueP = (void*)&synthState_->mixerState_.instrumentState_[encoder].numberOfVoices;
        break;
    case MIXER_VALUE_ENGINE:
        valueP = (void*)&synthState_->mixerState_.instrumentState_[encoder].engine;
        break;
    case MIXER_VALUE_MIDI_CHANNEL:
        valueP = (void*)&synthState_->mixerState_.instrumentState_[encoder].midiChannel;
        break;
    case MIXER_VALUE_MIDI_FIRST_NOTE:
        valueP = (void*)&synthState_->mixerState_.instrumentState_[encoder].firstNote;
        break;
    case MIXER_VALUE_MIDI_LAST_NOTE:
        valueP = (void*)&synthState_->mixerState_.instrumentState_[encoder].lastNote;
        break;
    case MIXER_VALUE_MIDI_SHIFT_NOTE:
        valueP = (void*)&synthState_->mixerState_.instrumentState_[encoder].shiftNote;
        break;
    case MIXER_VALUE_SCALA_ENABLE:
        valueP = (void*)&synthState_->mixerState_.instrumentState_[encoder].scalaEnable;
        break;
    case MIXER_VALUE_SCALA_MAPPING:
        valueP = (void*)&synthState_->mixerState_.instrumentState_[encoder].scalaMapping;
        break;
    case MIXER_VALUE_SCALA_SCALE:
        valueP = (void*)&synthState_->mixerState_.instrumentState_[encoder].scaleScaleNumber;
        break;
    case MIXER_VALUE_GLOBAL_SETTINGS_1:
        switch (encoder) {
        case 0:
            valueP = (void*)&synthState_->mixerState_.MPE_inst1_;
            break;
        case 1:
            valueP = (void*)&synthState_->mixerState_.globalChannel_;
            break;
        case 2:
            valueP = (void*)&synthState_->mixerState_.currentChannel_;
            break;
        case 3:
            valueP = (void*)&synthState_->mixerState_.midiThru_;
            break;
        case 4:
            valueP = (void*)&synthState_->mixerState_.tuning_;
            break;
        case 5:
            valueP = (void*)&synthState_->mixerState_.levelMeterWhere_;
            break;
        case 6:
            break;
        }
        break;
    case MIXER_VALUE_GLOBAL_SETTINGS_2:
        switch (encoder) {
        case 0:
        case 1:
        case 2:
        case 3:
            valueP = (void*)&synthState_->mixerState_.userCC_[encoder];
            break;
        case 4:
        case 5:
            break;
        }
        break;
    case MIXER_VALUE_GLOBAL_SETTINGS_3:
        switch (encoder) {
        case 0:
            valueP = (void*)&synthState_->mixerState_.reverbPreset_;
            break;
        case 1:
            valueP = (void*)&synthState_->mixerState_.reverbLevel_;
            break;
        case 2:
            valueP = (void*)&synthState_->mixerState_.reverbOutput_;
            break;
        case 3:
            valueP = (void*)&synthState_->mixerState_.fxBus_.masterfxConfig_[GLOBALFX_PREDELAYTIME];
            break;
        case 4:
            valueP = (void*)&synthState_->mixerState_.fxBus_.masterfxConfig_[GLOBALFX_PREDELAYMIX];
            break;
        case 5:
            valueP = (void*)&synthState_->mixerState_.fxBus_.masterfxConfig_[GLOBALFX_NOTCHSPREAD];
            break;
        }
        break;
    case MIXER_VALUE_GLOBAL_SETTINGS_4:
        switch (encoder) {
        case 0:
            valueP = (void*)&synthState_->mixerState_.fxBus_.masterfxConfig_[GLOBALFX_INPUTBASE];
            break;
        case 1:
            valueP = (void*)&synthState_->mixerState_.fxBus_.masterfxConfig_[GLOBALFX_INPUTWIDTH];
            break;
        case 2:
            valueP = (void*)&synthState_->mixerState_.fxBus_.masterfxConfig_[GLOBALFX_LOOPHP];
            break;
        case 3:
            valueP = (void*)&synthState_->mixerState_.fxBus_.masterfxConfig_[GLOBALFX_LFODEPTH];
            break;
        case 4:
            valueP = (void*)&synthState_->mixerState_.fxBus_.masterfxConfig_[GLOBALFX_LFOSPEED];
            break;
        case 5:
            valueP = (void*)&synthState_->mixerState_.fxBus_.masterfxConfig_[GLOBALFX_DIFFUSION];
            break;
        }
        break;
    case MIXER_VALUE_GLOBAL_SETTINGS_5:
        switch (encoder) {
        case 0:
            valueP = (void*)&synthState_->mixerState_.fxBus_.masterfxConfig_[GLOBALFX_NOTCHBASE];
            break;
        case 1:
            valueP = (void*)&synthState_->mixerState_.fxBus_.masterfxConfig_[GLOBALFX_DAMPING];
            break;
        case 2:
            valueP = (void*)&synthState_->mixerState_.fxBus_.masterfxConfig_[GLOBALFX_SIZE];
            break;
        case 3:
            valueP = (void*)&synthState_->mixerState_.fxBus_.masterfxConfig_[GLOBALFX_DECAY];
            break;
        }
        break;
    }
    return valueP;
}

// Every mixer value is right-aligned on this pixel column, whatever its type.
static const int MIXER_VALUE_RIGHT = 238;

// Characters written by TftDisplay::print(int): sign and digits.
static int intChars(int value) {
    int n = (value < 0) ? 2 : 1;
    if (value < 0) {
        value = -value;
    }
    while (value >= 10) {
        value /= 10;
        ++n;
    }
    return n;
}

// Characters written by TftDisplay::print(float): a leading space or '-', then
// 4 characters below 10, 5 characters from 10 up, and one more digit per
// extra power of 10.
static int floatChars(float value) {
    int n = 5;  // sign + digits + '.' + decimals, for magnitudes below 100
    float v = value < 0.0f ? -value : value;
    while (v >= 100.0f) {
        v /= 10.0f;
        ++n;
    }
    return n;
}

void ScreenMixer::displayMixerValueInteger(int timbre, int value) {
    tft_->setCursorInPixel(MIXER_VALUE_RIGHT - intChars(value) * Font_Large.stepX, Y_MIXER + timbre * HEIGHT_MIXER_LINE);
    tft_->print(value);
}

void ScreenMixer::displayMixerValue(int timbre) {
    tft_->setCharBackgroundColor(mixerTheme.screenBackground);

    const Pfm3MixerButton* currentButton = mixerMenu.mixerButton[synthState_->fullState_.mixerCurrentEdit];
    bool isGlobalSettings = currentButton->state[0]->mixerValueType == MIXER_VALUE_GLOBAL_SETTINGS_1;

    // Clear the value area only. The meter ends at x=169.
    const int valueX = isGlobalSettings ? 166 : 170;
    tft_->fillArea(valueX, Y_MIXER + timbre * HEIGHT_MIXER_LINE, 239 - valueX, 20, mixerTheme.screenBackground);

    const Pfm3MixerButtonStateParam* buttonStateParam;
    void* valueP;
    uint8_t mixerValueType;

    if (!isGlobalSettings) {
        int buttonState = synthState_->fullState_.buttonState[BUTTONID_MIXER_FIRST_BUTTON + synthState_->fullState_.mixerCurrentEdit];
        buttonStateParam = &currentButton->state[buttonState]->buttonState;
        mixerValueType = currentButton->state[buttonState]->mixerValueType;

        // Instrument 1 / MIDI MPE special case
        if (unlikely(synthState_->mixerState_.MPE_inst1_ > 0 && timbre == 0 && mixerValueType == MIXER_VALUE_MIDI_CHANNEL)) {
            int numberOfVoice = 1 + synthState_->mixerState_.instrumentState_[0].numberOfVoices;
            tft_->setCursorInPixel(MIXER_VALUE_RIGHT - (numberOfVoice >= 10 ? 4 : 3) * Font_Large.stepX, Y_MIXER);

            // RED if not poly play mode
            if (synthState_->getTimbre(timbre)->getPlayMode() == 1) {
                tft_->setCharColor(mixerTheme.timbreMuted);
            } else {
                tft_->setCharColor(mixerTheme.valueWarning);
            }
            tft_->print("1-");
            const int maxVoices = synthState_->getTimbre(timbre)->getEngineMaxVoices();
            tft_->print(numberOfVoice > maxVoices ? maxVoices : numberOfVoice);
            return;
        }
    } else {
        int globalSettingPage = synthState_->fullState_.buttonState[BUTTONID_MIXER_GLOBAL];
        if (timbre >= numberOfGlobalSettings[globalSettingPage]) {
            return;
        }
        mixerValueType = currentButton->state[globalSettingPage]->mixerValueType;
        buttonStateParam = &globalSettings[globalSettingPage][timbre];
    }
    valueP = getValuePointer(mixerValueType, timbre);

    if (mixerValueType == MIXER_VALUE_ENGINE) {
        SynthEngineType type = (SynthEngineType)(*((uint8_t*)valueP));
        if (!SynthEngineFactory::isEnabled(type)) {
            type = SynthEngineFactory::defaultType();
        }
        const char* label = SynthEngineFactory::getEngineDisplayName(type);
        const int len = getLength(label);
        tft_->setCursorInPixel(MIXER_VALUE_RIGHT - len * Font_Large.stepX, Y_MIXER + timbre * HEIGHT_MIXER_LINE);
        tft_->print(label, 7);
        return;
    }

    // Scale particular case
    if (!synthState_->mixerState_.instrumentState_[timbre].scalaEnable &&
        (mixerValueType == MIXER_VALUE_SCALA_MAPPING || mixerValueType == MIXER_VALUE_SCALA_SCALE)) {
        tft_->setCharColor(mixerTheme.timbreMuted);
        tft_->setCursorInPixel(MIXER_VALUE_RIGHT - 3 * Font_Large.stepX, Y_MIXER + timbre * HEIGHT_MIXER_LINE);
        tft_->print("N/A");
        return;
    }

    // The threshold only means something with a compressor character selected.
    if (mixerValueType == MIXER_VALUE_THRESHOLD && synthState_->mixerState_.instrumentState_[timbre].compressorType == 0) {
        tft_->setCharColor(mixerTheme.timbreMuted);
        tft_->setCursorInPixel(MIXER_VALUE_RIGHT - 3 * Font_Large.stepX, Y_MIXER + timbre * HEIGHT_MIXER_LINE);
        tft_->print("N/A");
        return;
    }

    switch (buttonStateParam->displayType) {
    case DISPLAY_TYPE_SCALA_SCALE: {
        // displayMixerValueInteger(timbre, (*((uint8_t*)valueP)));
        const char* scalaName = synthState_->getStorage()->getScalaFile()->getFile((*((uint8_t*)valueP)))->name;
        // memorize scala name
        // memcpy(synthState->mixerState.instrumentState[timbre].scalaScale, scalaName, 12); ??
        int dotIndex = 0;
        for (dotIndex = 0; dotIndex < 7 && scalaName[dotIndex] != '.'; dotIndex++)
            ;

        tft_->setCursorInPixel(MIXER_VALUE_RIGHT - dotIndex * Font_Small.stepX, Y_MIXER + timbre * HEIGHT_MIXER_LINE + 4);
        tft_->printSmallChars(scalaName, dotIndex);
        break;
    }
    case DISPLAY_TYPE_INT:

        if (unlikely(mixerValueType == MIXER_VALUE_PAN)) {
            // Stereo is 1,4,7
            int out = synthState_->mixerState_.instrumentState_[timbre].out;
            out--;
            if ((out % 3) != 0) {
                // Mono, no panning
                tft_->setCharColor(mixerTheme.timbreMuted);
                tft_->setCursorInPixel(MIXER_VALUE_RIGHT - Font_Large.stepX, Y_MIXER + timbre * HEIGHT_MIXER_LINE);
                tft_->print('-');
                return;
            }
        } else if (unlikely(mixerValueType == MIXER_VALUE_NUMBER_OF_VOICES)) {
            uint8_t numberOfVoice = *((int8_t*)valueP);
            if (numberOfVoice == 0) {
                tft_->setCharColor(mixerTheme.timbreMuted);
            }
        }

        displayMixerValueInteger(timbre, (*((int8_t*)valueP)));
        break;
    case DISPLAY_TYPE_STRINGS: {
        const char* label = buttonStateParam->valueName[(int)(*((uint8_t*)valueP))];
        int len = getLength(label);

        tft_->setCursorInPixel(MIXER_VALUE_RIGHT - len * Font_Large.stepX, Y_MIXER + timbre * HEIGHT_MIXER_LINE);
        tft_->print(label, 7);
        break;
    }
    case DISPLAY_TYPE_FLOAT: {
        float toDisplay = *((float*)valueP);
        tft_->setCursorInPixel(MIXER_VALUE_RIGHT - floatChars(toDisplay) * Font_Large.stepX, Y_MIXER + timbre * HEIGHT_MIXER_LINE);
        tft_->print(toDisplay);
        break;
    }
    case DISPLAY_TYPE_PERCENT: {
        int percent = (int)(*((float*)valueP) * 100.0f + 0.5f);
        char buf[8];
        int n = 0;
        if (percent >= 100) {
            buf[n++] = '1';
            buf[n++] = '0';
            buf[n++] = '0';
        } else if (percent >= 10) {
            buf[n++] = (char)('0' + percent / 10);
            buf[n++] = (char)('0' + percent % 10);
        } else {
            buf[n++] = (char)('0' + percent);
        }
        buf[n++] = '%';
        buf[n] = 0;
        tft_->setCursorInPixel(MIXER_VALUE_RIGHT - n * Font_Large.stepX, Y_MIXER + timbre * HEIGHT_MIXER_LINE);
        tft_->print(buf);
        break;
    }
    default:
        break;
    }
}

void ScreenMixer::refreshMixerByStep(int currentTimbre, int& refreshStatus, int& endRefreshStatus) {
    const Pfm3MixerButton* currentButton = mixerMenu.mixerButton[synthState_->fullState_.mixerCurrentEdit];
    bool isGlobalSettings = currentButton->state[0]->mixerValueType == MIXER_VALUE_GLOBAL_SETTINGS_1;

    switch (refreshStatus) {
    case 20:
        tft_->pauseRefresh();
        tft_->clear(mixerTheme.screenBackground);
        tft_->fillArea(0, 0, 240, 21, mixerTheme.headerBackground);
        tft_->setCursorInPixel(2, 2);
        tft_->print("MIX ", mixerTheme.headerMixTitle, mixerTheme.headerBackground);
        tft_->print(synthState_->mixerState_.mixName_, mixerTheme.headerMixPreset, mixerTheme.headerBackground);
        break;
    case 19:
    case 18:
    case 17:
    case 16:
    case 15:
    case 14: {
        int timbre = 19 - refreshStatus;
        int globalSettingPage = synthState_->fullState_.buttonState[BUTTONID_MIXER_GLOBAL];

        // The level-meter setting is gone; hide its old row on the global page.
        if (isGlobalSettings && timbre >= numberOfGlobalSettings[globalSettingPage]) {
            tft_->fillArea(0, Y_MIXER + timbre * HEIGHT_MIXER_LINE, 240, HEIGHT_MIXER_LINE, mixerTheme.screenBackground);
            break;
        }

        // Number/name/meter/magic only; the value area starts at x=170.
        tft_->fillArea(0, Y_MIXER + timbre * HEIGHT_MIXER_LINE, 170, HEIGHT_MIXER_LINE, mixerTheme.screenBackground);
        tft_->setCharBackgroundColor(mixerTheme.screenBackground);

        // Big timbre number, top left.
        tft_->setCursorInPixel(2, Y_MIXER + (timbre)*HEIGHT_MIXER_LINE);
        if (currentTimbre == timbre) {
            tft_->setCharColor(mixerTheme.timbreNumberSelected);
        } else if (synthState_->mixerState_.instrumentState_[timbre].numberOfVoices == 0) {
            tft_->setCharColor(mixerTheme.timbreMuted);
        } else {
            tft_->setCharColor(mixerTheme.timbreNumber);
        }
        tft_->print(20 - refreshStatus);

        if (!isGlobalSettings) {
            // Small preset name at x=20, meter below it at x=20.
            tft_->setCursorInPixel(20, Y_MIXER + (timbre)*HEIGHT_MIXER_LINE);
            if (unlikely(timbre == 0 && synthState_->mixerState_.MPE_inst1_ > 0)) {
                tft_->printSmallChars(synthState_->getTimbreName(timbre));
                tft_->setCursoraddXY(4, 4);
                tft_->setCharColor(mixerTheme.mpeLabel);
                tft_->printSmallChars("MPE");
            } else {
                tft_->printSmallChars(synthState_->getTimbreName(timbre));
            }
            const char* engineName = SynthEngineFactory::getEngineDisplayName(
                (SynthEngineType)synthState_->mixerState_.instrumentState_[timbre].engine);
            tft_->setCharColor(COLOR_GREEN_DARK);
            const int engineLen = getLength(engineName);
            tft_->setCursorInPixel(170 - engineLen * Font_Small.stepX, Y_MIXER + (timbre)*HEIGHT_MIXER_LINE);
            tft_->printSmallChars(engineName);

            Rect meterRect;
            if (getMeterGeometry(timbre, meterRect)) {
                drawTimbreMeter(tft_, synthState_, timbre, meterRect, MeterColors{}, false);
            }
        } else {
            tft_->setCursorInPixel(22, Y_MIXER + (timbre)*HEIGHT_MIXER_LINE);
            refreshMixerRowGlobalOptions(globalSettingPage, timbre);
        }
        break;
    }
    case 12:
    case 11:
    case 10:
    case 9:
    case 8:
    case 7: {
        tft_->setCharColor(mixerTheme.valueText);
        displayMixerValue(12 - refreshStatus);
        break;
    }
    case 6: {
        uint8_t buttonState = synthState_->fullState_.buttonState[BUTTONID_MIXER_FIRST_BUTTON + synthState_->fullState_.mixerCurrentEdit];
        const char* valueTitle = mixerMenu.mixerButton[synthState_->fullState_.mixerCurrentEdit]->state[buttonState]->stateLabel;
        int len = getLength(valueTitle);
        tft_->setCursorInPixel(240 - len * Font_Large.stepX, 50);
        tft_->setCharBackgroundColor(mixerTheme.screenBackground);
        tft_->setCharColor(mixerTheme.valueTitle);
        tft_->print(valueTitle);
        // NO BREAK ....
    }
    case 5:
    case 4:
    case 3:
    case 2:
    case 1: {
        uint8_t button = 6 - refreshStatus;

        const Pfm3MixerButton* currentButton = mixerMenu.mixerButton[button];

        bool isActive = synthState_->fullState_.mixerCurrentEdit == button;
        uint8_t activeState = isActive ? synthState_->fullState_.buttonState[BUTTONID_MIXER_FIRST_BUTTON + button] + 1 : 0;
        TFT_COLOR buttonBackground = isActive ? mixerTheme.buttonBackground : mixerTheme.buttonBackgroundInactive;

        tft_->drawButton(currentButton->buttonLabel, 270, 29, button, currentButton->numberOfStates, activeState, buttonBackground,
                         mixerTheme.buttonText, mixerTheme.buttonTextInactive, mixerTheme.buttonIndicatorActive,
                         mixerTheme.buttonIndicatorInactive);

        break;
    }
    }

    if (refreshStatus == endRefreshStatus) {
        endRefreshStatus = 0;
        refreshStatus = 0;
    }
}

void ScreenMixer::refreshMixerRowGlobalOptions(int page, int row) {
    tft_->setCharColor(mixerTheme.globalOptionText);

    switch (page) {
    case 0:
        switch (row) {
        case 0:
            tft_->print("MPE Inst1");
            break;
        case 1:
            tft_->print("Global midi");
            break;
        case 2:
            tft_->print("Current midi");
            break;
        case 3:
            tft_->print("Midi thru");
            break;
        case 4:
            tft_->print("Tuning");
            break;
        case 5:
            tft_->print("Level meter");
            break;
        case 6:
            break;
        }
        break;
    case 1:
        switch (row) {
        case 0:
            tft_->print("User CC 1");
            break;
        case 1:
            tft_->print("User CC 2");
            break;
        case 2:
            tft_->print("User CC 3");
            break;
        case 3:
            tft_->print("User CC 4");
            break;
        case 4:
        case 5:
            break;
        }
        break;
    case 2:
        switch (row) {
        case 0:
            tft_->print("Preset");
            break;
        case 1:
            tft_->print("Volume");
            break;
        case 2:
            tft_->print("Output");
            break;
        case 3:
            tft_->print("Pre delay");
            break;
        case 4:
            tft_->print("Pre delay Mix");
            break;
        case 5:
            tft_->print("Notch Spread");
            break;
        }
        break;
    case 3:
        switch (row) {
        case 0:
            tft_->print("Filter base");
            break;
        case 1:
            tft_->print("Filter width");
            break;
        case 2:
            tft_->print("Tank hp");
            break;
        case 3:
            tft_->print("Mod Depth");
            break;
        case 4:
            tft_->print("Mod Speed");
            break;
        case 5:
            tft_->print("Diffusion");
            break;
        }
        break;
    case 4:
        switch (row) {
        case 0:
            tft_->print("Notch Base");
            break;
        case 1:
            tft_->print("Damping");
            break;
        case 2:
            tft_->print("Size");
            break;
        case 3:
            tft_->print("Decay");
            break;
        }
        break;
    }
}

void ScreenMixer::refreshAllRows() {
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        displayMixerValue(t);
    }
}

void ScreenMixer::newMixerValue(uint8_t mixerValue, uint8_t timbre, float oldValue, float newValue, int& refreshStatus) {
    if (mixerValue == MIXER_VALUE_ENGINE && oldValue != newValue) {
        synthState_->fullState_.mainPage = -1;
        // Redraw this row so the engine magic follows the new engine.
        refresh(19 - timbre, 19 - timbre);
    }
    tft_->setCharBackgroundColor(COLOR_BLACK);
    if (oldValue != newValue) {
        tft_->setCharColor(COLOR_YELLOW);
    } else {
        tft_->setCharColor(COLOR_RED);
    }
    displayMixerValue(timbre);
    valueChangedCounter_[timbre] = 4;

    // Did we change the Reverb Preset
    if (reverbParamVisible_) {
        const Pfm3MixerButton* currentButton = mixerMenu.mixerButton[synthState_->fullState_.mixerCurrentEdit];
        int buttonState = synthState_->fullState_.buttonState[BUTTONID_MIXER_FIRST_BUTTON + synthState_->fullState_.mixerCurrentEdit];
        if (currentButton->state[buttonState]->mixerValueType == MIXER_VALUE_GLOBAL_SETTINGS_3 && timbre == 0) {
            refreshStatus = 9;
        }
    }
}

void ScreenMixer::newMixerValueFromExternal(uint8_t valueType, uint8_t timbre, float oldValue, float newValue) {
    const Pfm3MixerButton* currentButton = mixerMenu.mixerButton[synthState_->fullState_.mixerCurrentEdit];
    int buttonState = synthState_->fullState_.buttonState[BUTTONID_MIXER_FIRST_BUTTON + synthState_->fullState_.mixerCurrentEdit];

    if (currentButton->state[buttonState]->mixerValueType == valueType) {
        int dummyRefreshState;
        newMixerValue(valueType, timbre, oldValue, newValue, dummyRefreshState);
    }
}

bool ScreenMixer::getMeterGeometry(int timbre, Rect& rect) {
    const Pfm3MixerButton* currentButton = mixerMenu.mixerButton[synthState_->fullState_.mixerCurrentEdit];
    bool isGlobalSettings = currentButton->state[0]->mixerValueType == MIXER_VALUE_GLOBAL_SETTINGS_1;
    if (isGlobalSettings) {
        return false;
    }

    // Preset name at x=20, meter at x=20..169.
    rect.x = 20;
    rect.y = Y_MIXER + timbre * HEIGHT_MIXER_LINE + 14;
    rect.w = 150;
    rect.h = 8;
    return true;
}

void ScreenMixer::slowTick() {
    for (int timbre = 0; timbre < NUMBER_OF_TIMBRES; timbre++) {
        if (valueChangedCounter_[timbre] > 0) {
            valueChangedCounter_[timbre]--;
            if (valueChangedCounter_[timbre] == 0) {
                tft_->setCharBackgroundColor(COLOR_BLACK);
                tft_->setCharColor(COLOR_WHITE);
                displayMixerValue(timbre);
            }
        }
    }
}

void ScreenMixer::encoderTurned(int encoder, int ticks) {

    const Pfm3MixerButton* currentButton = mixerMenu.mixerButton[synthState_->fullState_.mixerCurrentEdit];
    bool isGlobalSettings = currentButton->state[0]->mixerValueType == MIXER_VALUE_GLOBAL_SETTINGS_1;
    bool isScalaButton = currentButton->state[0]->mixerValueType == MIXER_VALUE_SCALA_ENABLE;

    const Pfm3MixerButtonStateParam* buttonStateParam;
    void* valueP;
    uint8_t mixerValueType;

    if (!isGlobalSettings) {
        int buttonState = synthState_->fullState_.buttonState[BUTTONID_MIXER_FIRST_BUTTON + synthState_->fullState_.mixerCurrentEdit];
        buttonStateParam = &currentButton->state[buttonState]->buttonState;
        mixerValueType = currentButton->state[buttonState]->mixerValueType;

        // Instrument 1 / MIDI MPE special case
        if (unlikely(synthState_->mixerState_.MPE_inst1_ > 0 && encoder == 0 && mixerValueType == MIXER_VALUE_MIDI_CHANNEL)) {
            return;
        }
    } else {
        int globalSettingPage = synthState_->fullState_.buttonState[BUTTONID_MIXER_GLOBAL];
        if (encoder >= numberOfGlobalSettings[globalSettingPage]) {
            return;
        }
        mixerValueType = currentButton->state[globalSettingPage]->mixerValueType;
        buttonStateParam = &globalSettings[globalSettingPage][encoder];
    }
    valueP = getValuePointer(mixerValueType, encoder);

    if (mixerValueType == MIXER_VALUE_ENGINE) {
        const int oldType = *((uint8_t*)valueP);
        const int count = SynthEngineFactory::count();
        if (count <= 0) {
            return;
        }
        int index = SynthEngineFactory::indexOf((SynthEngineType)oldType);
        if (index < 0) {
            index = 0;
        }
        // Walk one selectable engine per tick: an engine already used by its
        // maximum number of timbres is skipped rather than offered.
        const int step = ticks > 0 ? 1 : -1;
        for (int n = ticks > 0 ? ticks : -ticks; n > 0; n--) {
            int next = index + step;
            while (next >= 0 && next < count &&
                   !synthState_->canSelectEngine(SynthEngineFactory::at(next)->type, encoder)) {
                next += step;
            }
            if (next < 0 || next >= count) {
                break;
            }
            index = next;
        }
        const int newType = (int)SynthEngineFactory::at(index)->type;
        if (oldType != newType) {
            *((uint8_t*)valueP) = (uint8_t)newType;
        }
        synthState_->propagateNewMixerValue(mixerValueType, encoder, (float)oldType, (float)newType);
        return;
    }

    switch (buttonStateParam->displayType) {
    case DISPLAY_TYPE_INT:
    case DISPLAY_TYPE_STRINGS:
    case DISPLAY_TYPE_SCALA_SCALE: {
        int8_t oldValue = *((int8_t*)valueP);
        int newValue = oldValue + ticks;

        float maxValue;
        if (mixerValueType == MIXER_VALUE_NUMBER_OF_VOICES) {
            maxValue = synthState_->getTimbre(encoder)->getEngineMaxVoices();
        } else {
            maxValue = buttonStateParam->maxValue;
        }

        if (unlikely(newValue > maxValue)) {
            newValue = maxValue;
        } else if (unlikely(newValue < buttonStateParam->minValue)) {
            newValue = buttonStateParam->minValue;
        }

        if (oldValue != newValue) {
            if (isScalaButton) {
                *((uint8_t*)valueP) = (uint8_t)newValue;
                if (!synthState_->scalaSettingsChanged(encoder)) {
                    *((uint8_t*)valueP) = (uint8_t)oldValue;
                    newValue = oldValue;
                }
            } else {
                *((int8_t*)valueP) = (int8_t)newValue;
            }

            // If we arrive to 0 voice or leave 0 voice, let's redraw the timbre names
            if (unlikely(mixerValueType == MIXER_VALUE_NUMBER_OF_VOICES)) {
                if (oldValue == 0.0f || newValue == 0.0f) {
                    refresh(19, 14);
                }
            }
        }
        synthState_->propagateNewMixerValue(mixerValueType, encoder, oldValue, newValue);

        break;
    }
    case DISPLAY_TYPE_PERCENT:
    case DISPLAY_TYPE_FLOAT: {
        float oldValue = *((float*)valueP);
        float inc = (buttonStateParam->maxValue - buttonStateParam->minValue) / (buttonStateParam->numberOfValues - 1);
        float newValue = oldValue + ticks * inc;

        // Snap to the step grid measured from minValue. Rounding each step on its
        // own drifted: the old hundredth rounding truncated toward zero, so every
        // negative step lost 0.01 and the .5 dB steps were lost after -30 dB.
        float steps = floorf((newValue - buttonStateParam->minValue) / inc + 0.5f);
        newValue = buttonStateParam->minValue + steps * inc;

        if (unlikely(newValue > buttonStateParam->maxValue)) {
            newValue = buttonStateParam->maxValue;
        } else if (unlikely(newValue < buttonStateParam->minValue)) {
            newValue = buttonStateParam->minValue;
        }

        if (oldValue != newValue) {
            *((float*)valueP) = (float)newValue;
        }
        synthState_->propagateNewMixerValue(mixerValueType, encoder, oldValue, newValue);
        break;
    }
    default:
        break;
    }
}

/**
 * Mixer volume : ENCODER + MENU => modify volumes of all instruments on same DAC
 */
void ScreenMixer::encoderTurnedWhileButtonPressed(int encoder, int ticks, int button) {

    switch (button) {
    case BUTTON_SWITCH_MENU: {
        const Pfm3MixerButton* currentButton = mixerMenu.mixerButton[synthState_->fullState_.mixerCurrentEdit];
        if (currentButton->state[0]->mixerValueType == MIXER_VALUE_VOLUME) {
            if (synthState_->fullState_.buttonState[BUTTONID_MIXER_MIX] == 0) {
                // We're modifying volume
                // We verify output/3 because each DAC can have 3 values (DAC 1 : 1, 1-2, 2)
                int output = synthState_->mixerState_.instrumentState_[encoder].out / 3;
                for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
                    if ((synthState_->mixerState_.instrumentState_[i].out / 3) == output) {
                        this->encoderTurned(i, ticks);
                    }
                }
            }
        }
    }
    }
}

void ScreenMixer::buttonPressed(int button) {
    struct FullState* fullState = &synthState_->fullState_;

    if (button >= BUTTON_SWITCH_1 && button <= BUTTON_SWITCH_6) {
        if (fullState->mixerCurrentEdit != button) {
            synthState_->propagateNewMixerEdit(fullState->mixerCurrentEdit, button);
            fullState->mixerCurrentEdit = button;
        } else {
            int numberOfStates = mixerMenu.mixerButton[synthState_->fullState_.mixerCurrentEdit]->numberOfStates;

            if (numberOfStates > 1) {
                fullState->buttonState[BUTTONID_MIXER_FIRST_BUTTON + button]++;
                if (fullState->buttonState[BUTTONID_MIXER_FIRST_BUTTON + button] >= numberOfStates) {
                    fullState->buttonState[BUTTONID_MIXER_FIRST_BUTTON + button] = 0;
                }
                synthState_->propagateNewMixerEdit(button, button);
            }
        }
    }
}
