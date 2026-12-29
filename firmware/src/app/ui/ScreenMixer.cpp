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

#include "InstrumentColors.h"
#include "ScreenMixer.h"
#include "PersistenceMagic.h"
#include "ScreenMeter.h"
#include "ScreenSequencer.h"
#include "SynthEngineFactory.h"
#include "SynthState.h"
#include "TftDisplay.h"
#include "Timbre.h"
#include "EditorEngine.h"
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
    TFT_COLOR valueBox = COLOR_BLUE_VERY_DARK;
    TFT_COLOR valueBoxInactive = COLOR_GRAY_DARK;
    TFT_COLOR valueInactive = COLOR_GRAY_MEDIUM;
    TFT_COLOR name = COLOR_WHITE;
    TFT_COLOR engineName = COLOR_GREEN;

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

const struct Pfm3MixerButtonState compButtonState = {
      "Compressor", MIXER_VALUE_COMPRESSOR,
        {0, 6, 7, DISPLAY_TYPE_STRINGS, compDisplay }
};


const struct Pfm3MixerButtonState outButtonState = {
      "Jack output", MIXER_VALUE_OUT,
        {0, NUMBER_OF_STEREO_OUTPUTS * 3 - 1, NUMBER_OF_STEREO_OUTPUTS * 3, DISPLAY_TYPE_STRINGS, outDisplay }
};


const struct Pfm3MixerButtonState thresholdButtonState = {
      "Comp threshold", MIXER_VALUE_THRESHOLD,
        {COMPRESSOR_THRESHOLD_MIN, COMPRESSOR_THRESHOLD_MAX, COMPRESSOR_THRESHOLD_MAX - COMPRESSOR_THRESHOLD_MIN + 1, DISPLAY_TYPE_INT, nullNames }
};


const struct Pfm3MixerButtonState voiceButtonState = {
      "Max voices", MIXER_VALUE_NUMBER_OF_VOICES,
        {0, MAX_NUMBER_OF_VOICES, MAX_NUMBER_OF_VOICES + 1, DISPLAY_TYPE_INT, nullNames}
};

const struct Pfm3MixerButtonState engineButtonState = {
      "Engine", MIXER_VALUE_ENGINE,
        {0, 0, 1, DISPLAY_TYPE_STRINGS, nullptr}
};

const struct Pfm3MixerButtonState colorButtonState = {
      "Color", MIXER_VALUE_INSTRUMENT_COLOR,
        {0, NUMBER_OF_INSTRUMENT_COLORS - 1, NUMBER_OF_INSTRUMENT_COLORS, DISPLAY_TYPE_STRINGS, nullptr}
};

const struct Pfm3MixerButton engineButton = {
  "Inst",
  3,
  { &engineButtonState, &voiceButtonState, &colorButtonState }
};





// ==

// One setting for the six instruments.
const struct Pfm3MixerButton allButton = {
  "Mix",
  5,
  { &volumeButtonState, &panButtonState, &compButtonState, &thresholdButtonState, &outButtonState }
};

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




// The Mix page edits the selected instrument: mix settings, then MIDI settings.
const struct Pfm3MixerButton mixButton = {
  "Strip",
  2,
  { &volumeButtonState, &midiButtonState }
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
      { &allButton, &engineButton, &mixButton, &midiButton, &scalaButton, &globalButton }
};
// clang-format on

/*
 * Class methods
 */

ScreenMixer::ScreenMixer() {
    mixColumn_[0] = 0;
    mixColumn_[1] = 0;
    logoTicks_ = 0;
    logoTimbre_ = 0;
    logoSelected_ = 0;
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
    case MIXER_VALUE_INSTRUMENT_COLOR:
        valueP = (void*)&synthState_->mixerState_.instrumentState_[encoder].color;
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

// slowTick() periods a changed value stays highlighted.
static const int MIXER_CHANGED_TICKS = 4;
// The first period is already running: 1 to 1.25 s.
static const int MIXER_LOGO_TICKS = 5;
static const int MIXER_LOGO_ROWS = 3;
// Half of each line is over the next row, to touch its instrument number.
static const int MIXER_LOGO_LINE_H = 4;

// All, Inst, Midi, Scala and Global pages: the setting's name under the header,
// then six rows with a name and a value box, plus a meter for an instrument.
static const int EDIT_TITLE_Y = 27;
static const int EDIT_ROW_Y = 46;
static const int EDIT_ROW_H = 37;
static const int EDIT_NAME_X = 20;
static const int NUMBER_W = 16;
static const int EDIT_NAME_DY = 5;
static const int EDIT_METER_DY = 22;
static const int EDIT_METER_W = 142;
static const int EDIT_METER_H = 12;
static const int EDIT_BOX_X = 168;
static const int EDIT_BOX_W = 70;
static const int EDIT_BOX_DY = 3;
static const int EDIT_BOX_H = 30;
// Frame of the selected instrument.
static const int SELECTED_LINE_W = 1;

// Mix page: one compact row per instrument. The row of the selected instrument
// is opened: name, cells laid out like the sequencer's (one per encoder) and a
// wide meter.
static const int MIX_TOP_Y = 23;
static const int MIX_ROW_H = 27;
static const int MIX_OPEN_H = 109;
static const int MIX_TEXT_DY = 3;
// The number of a closed row is centred on the whole row.
static const int MIX_NUMBER_DY = 5;
// Name and engine, with the meter under them. The value column follows.
static const int MIX_NAME_X = 20;
static const int MIX_ENGINE_X = 124;
static const int MIX_VALUE_X = 158;
static const int MIX_VALUE_RIGHT = 236;
static const int MIX_VALUE_DY = 5;
// Opened row.
static const int MIX_OPEN_ENGINE_X = 206;
static const int MIX_OPEN_METER_X = 20;
static const int MIX_OPEN_METER_W = 218;
static const int MIX_OPEN_METER_DY = 93;
static const int MIX_OPEN_METER_H = 10;
static const int MIX_CELL_X = 21;
static const int MIX_CELL_DX = 74;
static const int MIX_CELL_DY = 34;
static const int MIX_CELL_W = 68;
static const int MIX_CELL_H = 32;
static const int MIX_CELL_BOX_DY = 21;
static const int MIX_CELL_VALUE_DY = 14;

// Cells of the two states of the Mix page, in encoder order. An empty cell has
// no setting.
static const Pfm3MixerButtonState* const mixCells[2][6] = {
    {&volumeButtonState, &panButtonState, nullptr, &compButtonState, &thresholdButtonState, &outButtonState},
    {&midiButtonState, nullptr, nullptr, &rangeStartButtonState, &rangeEndButtonState, &rangeShiftButtonState}};
static const char* const mixCellNames[2][6] = {{"Volume dB", "Pan", "", "Comp", "Threshold", "Output"},
                                               {"Midi ch", "", "", "First", "Last", "Shift"}};
// As written in the cells, which are too narrow for some of the names.
static const char* const mixCellLabels[2][6] = {{"Vol dB", "Pan", "", "Comp", "Thresh", "Output"},
                                                {"Midi ch", "", "", "First", "Last", "Shift"}};

static char* appendNumber(char* out, int value) {
    if (value < 0) {
        *out++ = '-';
        value = -value;
    }
    char digits[6];
    int n = 0;
    do {
        digits[n++] = (char)('0' + value % 10);
        value /= 10;
    } while (value > 0);
    while (n > 0) {
        *out++ = digits[--n];
    }
    *out = 0;
    return out;
}

static void formatDb(char* out, float db) {
    const int tenths = (int)(db * 10.0f + (db < 0 ? -0.5f : 0.5f));
    const int amount = tenths < 0 ? -tenths : tenths;
    if (tenths < 0) {
        *out++ = '-';
    }
    out = appendNumber(out, amount / 10);
    *out++ = '.';
    appendNumber(out, amount % 10);
}

static void copyTrimmed(char* out, const char* text) {
    while (*text == ' ') {
        text++;
    }
    int n = 0;
    while (text[n] != 0 && n < 9) {
        out[n] = text[n];
        n++;
    }
    out[n] = 0;
}

static char* appendText(char* out, const char* text) {
    while (*text != 0) {
        *out++ = *text++;
    }
    *out = 0;
    return out;
}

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

// The Strip page.
bool ScreenMixer::isMixPage() {
    return synthState_->fullState_.mixerCurrentEdit == BUTTONID_MIXER_MIX - BUTTONID_MIXER_FIRST_BUTTON;
}

bool ScreenMixer::isGlobalPage() {
    return synthState_->fullState_.mixerCurrentEdit == BUTTONID_MIXER_GLOBAL - BUTTONID_MIXER_FIRST_BUTTON;
}

bool ScreenMixer::isRowPage() {
    return !isMixPage() && !isGlobalPage();
}

bool ScreenMixer::isEnginePage() {
    const int button = synthState_->fullState_.mixerCurrentEdit;
    const int state = synthState_->fullState_.buttonState[BUTTONID_MIXER_FIRST_BUTTON + button];
    return isRowPage() && mixerMenu.mixerButton[button]->state[state]->mixerValueType == MIXER_VALUE_ENGINE;
}

int ScreenMixer::getMixState() {
    return synthState_->fullState_.buttonState[BUTTONID_MIXER_MIX];
}

int ScreenMixer::getTimbreRefreshEnd() {
    // The Mix page also redraws the selected instrument's cells.
    return isMixPage() ? 7 : 14;
}

int ScreenMixer::getMixRowY(int timbre) {
    const int opened = timbre > synthState_->getCurrentTimbre() ? MIX_OPEN_H - MIX_ROW_H : 0;
    return MIX_TOP_Y + timbre * MIX_ROW_H + opened;
}

// Y of the name of a cell. Its box starts 3 pixels above.
int ScreenMixer::getMixCellY(int cell) {
    return getMixRowY(synthState_->getCurrentTimbre()) + MIX_CELL_BOX_DY + 3 + (cell / 3) * MIX_CELL_DY;
}

// The instrument number, black on the instrument's colour. It turns white while
// the instrument plays.
TFT_COLOR ScreenMixer::getNumberBackground(int timbre) const {
    const bool silent = synthState_->mixerState_.instrumentState_[timbre].numberOfVoices == 0;
    return silent ? COLOR_GRAY : (TFT_COLOR)(COLOR_INSTRUMENT_1 + timbre);
}

// Around the selected row, closed on the left by its number. The first pixel is
// in the gap under the previous row, see getGapColor().
void ScreenMixer::drawSelectedFrame(int timbre, int y, int height) {
    const TFT_COLOR color = getNumberBackground(timbre);
    tft_->fillArea(0, y - 1, 240, SELECTED_LINE_W, color);
    tft_->fillArea(240 - SELECTED_LINE_W, y, SELECTED_LINE_W, height, color);
    tft_->fillArea(0, y + height - SELECTED_LINE_W, 240, SELECTED_LINE_W, color);
}

// The line of pixels under a row: the frame of the next one if it is selected.
TFT_COLOR ScreenMixer::getGapColor(int timbre) const {
    return timbre + 1 == synthState_->getCurrentTimbre() ? getNumberBackground(timbre + 1) : mixerTheme.screenBackground;
}

void ScreenMixer::drawInstrumentNumber(int timbre, bool playing) {
    if (isGlobalPage() || isUnderLogo(timbre)) {
        return;
    }
    int top, height, textY;
    if (!isMixPage()) {
        top = EDIT_ROW_Y + timbre * EDIT_ROW_H;
        height = EDIT_ROW_H - 1;
        textY = top + 10;
    } else {
        const bool opened = timbre == synthState_->getCurrentTimbre();
        top = getMixRowY(timbre);
        height = opened ? MIX_OPEN_H - 1 : MIX_ROW_H - 1;
        textY = top + (opened ? (height - Font_Large.height) / 2 : MIX_NUMBER_DY);
    }
    const TFT_COLOR background = getNumberBackground(timbre);
    const int x = (NUMBER_W - Font_Large.stepX) / 2;

    // Around the digit only, so it does not flicker when a note plays.
    tft_->fillArea(0, top, NUMBER_W, textY - top, background);
    tft_->fillArea(0, textY + Font_Large.height, NUMBER_W, top + height - textY - Font_Large.height, background);
    tft_->fillArea(0, textY, x, Font_Large.height, background);
    tft_->fillArea(x + Font_Large.stepX, textY, NUMBER_W - x - Font_Large.stepX, Font_Large.height, background);
    tft_->setCharBackgroundColor(background);
    tft_->setCharColor(playing ? COLOR_WHITE : COLOR_BLACK);
    tft_->setCursorInPixel(x, textY);
    tft_->print(timbre + 1);
    if (logoTicks_ > 0) {
        drawLogoLines();
    }
}

// Text of one setting of an instrument, at most 9 characters.
void ScreenMixer::formatValue(int timbre, int valueType, char* text, bool& warning) {
    const MixerInstrumentState& state = synthState_->mixerState_.instrumentState_[timbre];
    warning = false;

    switch (valueType) {
    case MIXER_VALUE_VOLUME:
        formatDb(text, state.volume);
        break;
    case MIXER_VALUE_PAN:
        if (((state.out - 1) % 3) != 0) {
            copyTrimmed(text, "-");
        } else {
            const int pan = state.pan;
            char* end = appendNumber(text, pan < 0 ? -pan : pan);
            if (pan != 0) {
                *end++ = pan > 0 ? 'R' : 'L';
                *end = 0;
            }
        }
        break;
    case MIXER_VALUE_MIDI_CHANNEL:
        if (synthState_->mixerState_.MPE_inst1_ > 0 && timbre == 0) {
            const int last = 1 + state.numberOfVoices;
            const int max = synthState_->getTimbre(timbre)->getEngineMaxVoices();
            appendNumber(appendText(text, "1-"), last > max ? max : last);
            // Red if not in poly play mode.
            warning = synthState_->getTimbre(timbre)->getPlayMode() != 1;
        } else {
            copyTrimmed(text, midiWithAll[state.midiChannel]);
        }
        break;
    case MIXER_VALUE_MIDI_FIRST_NOTE:
        formatNote(text, state.firstNote);
        break;
    case MIXER_VALUE_MIDI_LAST_NOTE:
        formatNote(text, state.lastNote);
        break;
    case MIXER_VALUE_MIDI_SHIFT_NOTE:
        appendNumber(text, state.shiftNote);
        break;
    case MIXER_VALUE_COMPRESSOR:
        copyTrimmed(text, compDisplay[state.compressorType]);
        break;
    case MIXER_VALUE_THRESHOLD:
        if (state.compressorType == 0) {
            copyTrimmed(text, "N/A");
        } else {
            appendNumber(text, state.thresholdDb);
        }
        break;
    case MIXER_VALUE_OUT:
        copyTrimmed(text, outDisplay[state.out]);
        break;
    case MIXER_VALUE_ENGINE: {
        SynthEngineType type = (SynthEngineType)state.engine;
        if (!SynthEngineFactory::isEnabled(type)) {
            type = SynthEngineFactory::defaultType();
        }
        copyTrimmed(text, SynthEngineFactory::getEngineDisplayName(type));
        break;
    }
    case MIXER_VALUE_NUMBER_OF_VOICES:
        appendNumber(text, state.numberOfVoices);
        break;
    case MIXER_VALUE_INSTRUMENT_COLOR:
        copyTrimmed(text, instrumentColorNames[state.color]);
        break;
    case MIXER_VALUE_SCALA_ENABLE:
        copyTrimmed(text, enableNames[state.scalaEnable]);
        break;
    case MIXER_VALUE_SCALA_MAPPING:
        copyTrimmed(text, state.scalaEnable ? scalaMapNames[state.scalaMapping] : "N/A");
        break;
    case MIXER_VALUE_SCALA_SCALE:
        if (!state.scalaEnable) {
            copyTrimmed(text, "N/A");
        } else {
            const char* name = synthState_->getStorage()->getScalaFile()->getFile(state.scaleScaleNumber)->name;
            int n = 0;
            while (n < 7 && name[n] != 0 && name[n] != '.') {
                text[n] = name[n];
                n++;
            }
            text[n] = 0;
        }
        break;
    default:
        text[0] = 0;
        break;
    }
}

TFT_COLOR ScreenMixer::getValueColor(int counterIndex, bool inactive, bool warning) {
    if (valueChangedCounter_[counterIndex] > MIXER_CHANGED_TICKS) {
        return COLOR_RED;
    }
    if (valueChangedCounter_[counterIndex] == MIXER_CHANGED_TICKS) {
        return COLOR_YELLOW;
    }
    return inactive ? mixerTheme.valueInactive : (warning ? mixerTheme.valueWarning : mixerTheme.valueText);
}

// Text centred in a fixed width. Only the margins are filled around it, so it
// can change without erasing first.
void ScreenMixer::drawCentered(int left, int y, int width, const char* text, TFT_COLOR color, TFT_COLOR background) {
    const int textWidth = getLength(text) * Font_Small.stepX;
    const int x = left + (width - textWidth) / 2;
    tft_->fillArea(left, y, x - left, Font_Small.height, background);
    tft_->fillArea(x + textWidth, y, left + width - x - textWidth, Font_Small.height, background);
    tft_->setCharBackgroundColor(background);
    tft_->setCharColor(color);
    tft_->setCursorInPixel(x, y);
    tft_->printSmallChars(text);
}

// The value in the blue box. Only the margins are filled around the text, so
// it can change without erasing first.
void ScreenMixer::drawEditRowValue(int timbre) {
    if (isUnderLogo(timbre)) {
        return;
    }
    const int button = synthState_->fullState_.mixerCurrentEdit;
    const int buttonState = synthState_->fullState_.buttonState[BUTTONID_MIXER_FIRST_BUTTON + button];
    const int type = mixerMenu.mixerButton[button]->state[buttonState]->mixerValueType;

    char value[10];
    bool warning;
    formatValue(timbre, type, value, warning);

    const int top = EDIT_ROW_Y + timbre * EDIT_ROW_H + EDIT_BOX_DY;
    // Scale file names are in the small font, and what the large one would draw
    // out of the box: its last letter is wider than its step.
    const bool small = (type == MIXER_VALUE_SCALA_SCALE && synthState_->mixerState_.instrumentState_[timbre].scalaEnable) ||
                       getLength(value) * Font_Large.stepX >= EDIT_BOX_W;
    const int height = small ? Font_Small.height : Font_Large.height;
    const int width = getLength(value) * (small ? Font_Small.stepX : Font_Large.stepX);
    const int x = EDIT_BOX_X + (EDIT_BOX_W - width) / 2;
    const int y = top + (EDIT_BOX_H - height) / 2;
    const TFT_COLOR background = mixerTheme.valueBox;
    tft_->fillArea(EDIT_BOX_X, top, EDIT_BOX_W, y - top, background);
    tft_->fillArea(EDIT_BOX_X, y + height, EDIT_BOX_W, top + EDIT_BOX_H - y - height, background);
    tft_->fillArea(EDIT_BOX_X, y, x - EDIT_BOX_X, height, background);
    tft_->fillArea(x + width, y, EDIT_BOX_X + EDIT_BOX_W - x - width, height, background);
    tft_->setCharBackgroundColor(background);
    tft_->setCharColor(getValueColor(timbre, isValueInactive(timbre, type), warning));
    tft_->setCursorInPixel(x, y);
    if (small) {
        tft_->printSmallChars(value);
    } else {
        tft_->print(value);
    }
}

// Just below the row of the instrument, or just above the last three.
int ScreenMixer::getLogoFirstRow() const {
    return logoTimbre_ < MIXER_LOGO_ROWS ? logoTimbre_ + 1 : logoTimbre_ - MIXER_LOGO_ROWS;
}

bool ScreenMixer::isUnderLogo(int timbre) const {
    return logoTicks_ > 0 && timbre >= getLogoFirstRow() && timbre < getLogoFirstRow() + MIXER_LOGO_ROWS;
}

void ScreenMixer::showEngineLogo(int timbre) {
    if (logoTicks_ > 0 && logoTimbre_ != timbre) {
        hideEngineLogo();
    }
    logoTicks_ = MIXER_LOGO_TICKS;
    logoTimbre_ = (uint8_t)timbre;
    logoSelected_ = (uint8_t)synthState_->getCurrentTimbre();

    const int index = SynthEngineFactory::indexOf((SynthEngineType)synthState_->mixerState_.instrumentState_[timbre].engine);
    if (index < 0) {
        return;
    }
    const EditorEngine* editor = SynthEngineFactory::at(index)->editor();
    const TftLogo* logo = editor->getLogo();
    const TFT_COLOR background = logo != nullptr ? COLOR_BLACK : editor->getTheme().titleBackgroundColor;
    const int y = EDIT_ROW_Y + getLogoFirstRow() * EDIT_ROW_H;
    const int height = MIXER_LOGO_ROWS * EDIT_ROW_H;
    drawLogoLines();
    tft_->fillArea(0, y + MIXER_LOGO_LINE_H / 2, 240, height - MIXER_LOGO_LINE_H, background);
    if (logo != nullptr) {
        tft_->drawLogoAt(logo, (uint8_t)((240 - logo->width) / 2), (uint16_t)(y + (height - logo->height) / 2));
        return;
    }
    const char* title = editor->getTitleText();
    tft_->setCursorInPixel(120 - getLength(title) * Font_Large.stepX / 2, y + (height - Font_Large.height) / 2);
    tft_->print(title, editor->getTheme().titleTextColor, background);
}

void ScreenMixer::drawLogoLines() {
    const TFT_COLOR line = (TFT_COLOR)(COLOR_INSTRUMENT_1 + logoTimbre_);
    const int y = EDIT_ROW_Y + getLogoFirstRow() * EDIT_ROW_H - MIXER_LOGO_LINE_H / 2;
    tft_->fillArea(0, y, 240, MIXER_LOGO_LINE_H, line);
    tft_->fillArea(0, y + MIXER_LOGO_ROWS * EDIT_ROW_H, 240, MIXER_LOGO_LINE_H, line);
}

void ScreenMixer::hideEngineLogo() {
    logoTicks_ = 0;
    refresh(19, 14);
}

void ScreenMixer::drawEditRow(int timbre, int currentTimbre) {
    if (isUnderLogo(timbre)) {
        return;
    }
    const bool selected = currentTimbre == timbre;
    const bool silent = synthState_->mixerState_.instrumentState_[timbre].numberOfVoices == 0;
    const int y = EDIT_ROW_Y + timbre * EDIT_ROW_H;

    tft_->fillArea(NUMBER_W, y, EDIT_BOX_X - NUMBER_W, EDIT_ROW_H - 1, mixerTheme.screenBackground);
    // Around the value box only, so it does not flicker.
    const int boxBottom = EDIT_BOX_DY + EDIT_BOX_H;
    const int boxRight = EDIT_BOX_X + EDIT_BOX_W;
    tft_->fillArea(EDIT_BOX_X, y, EDIT_BOX_W, EDIT_BOX_DY, mixerTheme.screenBackground);
    tft_->fillArea(EDIT_BOX_X, y + boxBottom, EDIT_BOX_W, EDIT_ROW_H - 1 - boxBottom, mixerTheme.screenBackground);
    tft_->fillArea(boxRight, y, 240 - boxRight, EDIT_ROW_H - 1, mixerTheme.screenBackground);
    tft_->fillArea(0, y + EDIT_ROW_H - 1, 240, 1, getGapColor(timbre));
    if (timbre == 0) {
        // The line of a logo or the frame may have been there.
        tft_->fillArea(0, y - 2, 240, 2, mixerTheme.screenBackground);
    } else if (timbre == NUMBER_OF_TIMBRES - 1) {
        tft_->fillArea(0, y + EDIT_ROW_H, 240, MIXER_LOGO_LINE_H / 2, mixerTheme.screenBackground);
    }
    drawInstrumentNumber(timbre, false);
    tft_->setCharBackgroundColor(mixerTheme.screenBackground);
    tft_->setCharColor(selected ? mixerTheme.timbreNumberSelected : (silent ? mixerTheme.valueInactive : mixerTheme.name));
    tft_->setCursorInPixel(EDIT_NAME_X, y + EDIT_NAME_DY);
    tft_->printSmallChars(synthState_->getTimbreName(timbre), 12);
    // Engine, right aligned with the end of the meter.
    const char* engine = SynthEngineFactory::getEngineDisplayName(
        (SynthEngineType)synthState_->mixerState_.instrumentState_[timbre].engine);
    int length = getLength(engine);
    if (length > 4) {
        length = 4;
    }
    tft_->setCharColor(silent ? mixerTheme.valueInactive : mixerTheme.engineName);
    tft_->setCursorInPixel(EDIT_NAME_X + EDIT_METER_W - length * Font_Small.stepX, y + EDIT_NAME_DY);
    tft_->printSmallChars(engine, 4);

    drawEditRowValue(timbre);

    Rect meterRect;
    if (getMeterGeometry(timbre, meterRect)) {
        drawTimbreMeter(tft_, synthState_, timbre, meterRect, MeterColors{}, false);
    }
    if (selected) {
        drawSelectedFrame(timbre, y, EDIT_ROW_H);
    }
    if (logoTicks_ > 0) {
        drawLogoLines();
    }
}

// Writes the setting shown on the page at the right of the header. The mix name
// is cut where needed to leave it room.
void ScreenMixer::drawHeaderTitle(const char* title) {
    const int titleX = 236 - getLength(title) * Font_Small.stepX;
    const int nameX = 2 + 4 * Font_Large.stepX;

    tft_->fillArea(nameX, 0, 240 - nameX, 21, mixerTheme.headerBackground);
    tft_->setCharBackgroundColor(mixerTheme.headerBackground);
    tft_->setCharColor(mixerTheme.headerMixPreset);
    tft_->setCursorInPixel(nameX, 2);
    const char* mixName = synthState_->mixerState_.mixName_;
    const int room = (titleX - 2 - nameX) / Font_Large.stepX;
    for (int k = 0; k < room && k < 12 && mixName[k] != 0; k++) {
        tft_->print(mixName[k]);
    }
    tft_->setCharColor(mixerTheme.valueTitle);
    tft_->setCursorInPixel(titleX, 4);
    tft_->printSmallChars(title);
}

// The value column shows one setting for the six instruments: the last one
// changed on this page.
void ScreenMixer::drawMixRowValue(int timbre) {
    // The cells of the opened row already show its values.
    if (timbre == synthState_->getCurrentTimbre()) {
        return;
    }
    const int type = mixCells[getMixState()][mixColumn_[getMixState()]]->mixerValueType;
    char text[10];
    bool warning;
    formatValue(timbre, type, text, warning);

    const int y = getMixRowY(timbre) + MIX_VALUE_DY;
    const int x = MIX_VALUE_RIGHT - getLength(text) * Font_Large.stepX;
    tft_->fillArea(MIX_VALUE_X, y, x - MIX_VALUE_X, Font_Large.height, mixerTheme.screenBackground);
    tft_->setCharBackgroundColor(mixerTheme.screenBackground);
    tft_->setCharColor(isValueInactive(timbre, type) ? mixerTheme.valueInactive
                                                     : (warning ? mixerTheme.valueWarning : mixerTheme.valueText));
    tft_->setCursorInPixel(x, y);
    tft_->print(text);
}

void ScreenMixer::setMixColumn(int cell) {
    const int state = getMixState();
    if (cell == mixColumn_[state]) {
        return;
    }
    const int previous = mixColumn_[state];
    mixColumn_[state] = cell;
    drawMixCellName(previous);
    drawMixCellName(cell);
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        drawMixRowValue(t);
    }
    drawHeaderTitle(mixCellNames[state][cell]);
}

void ScreenMixer::drawMixCellName(int cell) {
    const int x = MIX_CELL_X + (cell % 3) * MIX_CELL_DX;
    const int y = getMixCellY(cell);
    tft_->setCharBackgroundColor(mixerTheme.valueBox);
    const int state = getMixState();
    tft_->setCharColor(cell == mixColumn_[state] ? COLOR_YELLOW : COLOR_WHITE);
    tft_->setCursorInPixel(x + (MIX_CELL_W - getLength(mixCellLabels[state][cell]) * Font_Small.stepX) / 2, y);
    tft_->printSmallChars(mixCellLabels[state][cell]);
}

void ScreenMixer::drawMixRow(int timbre, int currentTimbre) {
    if (timbre == currentTimbre) {
        drawMixOpenRow(timbre);
        return;
    }
    const MixerInstrumentState& state = synthState_->mixerState_.instrumentState_[timbre];
    const bool silent = state.numberOfVoices == 0;
    const int y = getMixRowY(timbre);
    // Name and engine, centered in the row.
    const int textY = y + (MIX_ROW_H - 1 - Font_Small.height) / 2;

    tft_->fillArea(NUMBER_W, y, MIX_VALUE_X - NUMBER_W, MIX_ROW_H - 1, mixerTheme.screenBackground);
    tft_->fillArea(MIX_VALUE_X, y, 240 - MIX_VALUE_X, MIX_VALUE_DY, mixerTheme.screenBackground);
    tft_->fillArea(MIX_VALUE_X, y + MIX_VALUE_DY + Font_Large.height, 240 - MIX_VALUE_X,
                   MIX_ROW_H - 1 - MIX_VALUE_DY - Font_Large.height, mixerTheme.screenBackground);
    tft_->fillArea(MIX_VALUE_RIGHT, y + MIX_VALUE_DY, 240 - MIX_VALUE_RIGHT, Font_Large.height, mixerTheme.screenBackground);
    tft_->fillArea(0, y + MIX_ROW_H - 1, 240, 1, getGapColor(timbre));
    if (timbre == 0) {
        // The frame may have been there.
        tft_->fillArea(0, y - 1, 240, 1, mixerTheme.screenBackground);
    }
    tft_->setCharBackgroundColor(mixerTheme.screenBackground);
    drawInstrumentNumber(timbre, false);
    tft_->setCharBackgroundColor(mixerTheme.screenBackground);
    tft_->setCharColor(silent ? mixerTheme.valueInactive : mixerTheme.name);
    tft_->setCursorInPixel(MIX_NAME_X, textY);
    tft_->printSmallChars(synthState_->getTimbreName(timbre), 12);
    tft_->setCharColor(silent ? mixerTheme.valueInactive : mixerTheme.engineName);
    tft_->setCursorInPixel(MIX_ENGINE_X, textY);
    tft_->printSmallChars(SynthEngineFactory::getEngineDisplayName((SynthEngineType)state.engine), 4);

    drawMixRowValue(timbre);
}

// Everything of the opened row but the cells. Their boxes are not erased here:
// they are repainted by their own steps.
void ScreenMixer::drawMixOpenRow(int timbre) {
    const MixerInstrumentState& state = synthState_->mixerState_.instrumentState_[timbre];
    const bool silent = state.numberOfVoices == 0;
    const int y = getMixRowY(timbre);
    const TFT_COLOR background = mixerTheme.screenBackground;

    tft_->fillArea(NUMBER_W, y, 240 - NUMBER_W, MIX_CELL_BOX_DY, background);
    drawInstrumentNumber(timbre, false);
    tft_->setCharBackgroundColor(background);
    tft_->setCharColor(mixerTheme.timbreNumberSelected);
    tft_->setCursorInPixel(MIX_NAME_X, y + MIX_TEXT_DY);
    tft_->print(synthState_->getTimbreName(timbre));
    tft_->setCharColor(silent ? mixerTheme.valueInactive : mixerTheme.engineName);
    tft_->setCursorInPixel(MIX_OPEN_ENGINE_X, y + MIX_TEXT_DY + 2);
    tft_->printSmallChars(SynthEngineFactory::getEngineDisplayName((SynthEngineType)state.engine), 4);

    // Around the two rows of boxes.
    const int boxes = y + MIX_CELL_BOX_DY;
    const int boxesEnd = boxes + MIX_CELL_DY + MIX_CELL_H;
    for (int column = 0; column < 4; column++) {
        const int x = column == 0 ? NUMBER_W : MIX_CELL_X - 1 + (column - 1) * MIX_CELL_DX + MIX_CELL_W + 2;
        const int end = column == 3 ? 240 : MIX_CELL_X - 1 + column * MIX_CELL_DX;
        tft_->fillArea(x, boxes, end - x, boxesEnd - boxes, background);
    }
    tft_->fillArea(NUMBER_W, boxes + MIX_CELL_H, 240 - NUMBER_W, MIX_CELL_DY - MIX_CELL_H, background);

    // Around the meter, and the gap closing the row.
    const int meterY = y + MIX_OPEN_METER_DY;
    tft_->fillArea(NUMBER_W, boxesEnd, 240 - NUMBER_W, meterY - boxesEnd, background);
    tft_->fillArea(NUMBER_W, meterY, MIX_OPEN_METER_X - NUMBER_W, MIX_OPEN_METER_H, background);
    tft_->fillArea(MIX_OPEN_METER_X + MIX_OPEN_METER_W, meterY, 240 - MIX_OPEN_METER_X - MIX_OPEN_METER_W, MIX_OPEN_METER_H,
                   background);
    tft_->fillArea(NUMBER_W, meterY + MIX_OPEN_METER_H, 240 - NUMBER_W, y + MIX_OPEN_H - 1 - meterY - MIX_OPEN_METER_H,
                   background);
    drawSelectedFrame(timbre, y, MIX_OPEN_H);

    Rect meterRect;
    if (getMeterGeometry(timbre, meterRect)) {
        drawTimbreMeter(tft_, synthState_, timbre, meterRect, MeterColors{}, false);
    }
}

// The value line of one Mix page cell.
void ScreenMixer::drawMixCellValue(int cell) {
    const int timbre = synthState_->getCurrentTimbre();
    if (mixCells[getMixState()][cell] == nullptr) {
        return;
    }
    const int type = mixCells[getMixState()][cell]->mixerValueType;
    char text[10];
    bool warning;
    formatValue(timbre, type, text, warning);
    drawCentered(MIX_CELL_X + (cell % 3) * MIX_CELL_DX, getMixCellY(cell) + MIX_CELL_VALUE_DY, MIX_CELL_W,
                 text, getValueColor(cell, isValueInactive(timbre, type), warning), mixerTheme.valueBox);
}

void ScreenMixer::drawMixCell(int cell) {
    const int x = MIX_CELL_X + (cell % 3) * MIX_CELL_DX;
    const int y = getMixCellY(cell);
    tft_->fillArea(x - 1, y - 3, MIX_CELL_W + 2, MIX_CELL_H, mixerTheme.valueBox);
    if (mixCells[getMixState()][cell] == nullptr) {
        return;
    }
    drawMixCellName(cell);
    drawMixCellValue(cell);
}

// Paints the box around a centred text and places the cursor. Only the margins
// are filled: erasing under the text would flicker.
void ScreenMixer::setValueCursor(int timbre, int textWidth, int textHeight) {
    const int boxHeight = EDIT_BOX_H;
    const int top = EDIT_ROW_Y + timbre * EDIT_ROW_H + EDIT_BOX_DY;
    const int width = textWidth < EDIT_BOX_W ? textWidth : EDIT_BOX_W;
    const int x = EDIT_BOX_X + (EDIT_BOX_W - width) / 2;
    const int y = top + (boxHeight - textHeight) / 2;

    tft_->fillArea(EDIT_BOX_X, top, EDIT_BOX_W, y - top, valueBoxColor_);
    tft_->fillArea(EDIT_BOX_X, y + textHeight, EDIT_BOX_W, top + boxHeight - y - textHeight, valueBoxColor_);
    if (x > EDIT_BOX_X) {
        tft_->fillArea(EDIT_BOX_X, y, x - EDIT_BOX_X, textHeight, valueBoxColor_);
    }
    if (x + width < EDIT_BOX_X + EDIT_BOX_W) {
        tft_->fillArea(x + width, y, EDIT_BOX_X + EDIT_BOX_W - x - width, textHeight, valueBoxColor_);
    }
    tft_->setCharBackgroundColor(valueBoxColor_);
    tft_->setCursorInPixel(x, y);
}

// Instrument without voice, or a value that does not apply to it.
bool ScreenMixer::isValueInactive(int timbre, int valueType) {
    const MixerInstrumentState& state = synthState_->mixerState_.instrumentState_[timbre];
    if (state.numberOfVoices == 0) {
        return true;
    }
    switch (valueType) {
    case MIXER_VALUE_PAN:
        return ((state.out - 1) % 3) != 0;
    case MIXER_VALUE_SCALA_MAPPING:
    case MIXER_VALUE_SCALA_SCALE:
        return !state.scalaEnable;
    case MIXER_VALUE_THRESHOLD:
        return state.compressorType == 0;
    default:
        return false;
    }
}

void ScreenMixer::displayMixerValueInteger(int timbre, int value) {
    setValueCursor(timbre, intChars(value) * Font_Large.stepX, Font_Large.height);
    tft_->print(value);
}

void ScreenMixer::displayMixerValue(int timbre) {
    if (isRowPage()) {
        drawEditRowValue(timbre);
        return;
    }

    const Pfm3MixerButton* currentButton = mixerMenu.mixerButton[synthState_->fullState_.mixerCurrentEdit];
    const int globalSettingPage = synthState_->fullState_.buttonState[BUTTONID_MIXER_GLOBAL];
    if (timbre >= numberOfGlobalSettings[globalSettingPage]) {
        return;
    }
    const uint8_t mixerValueType = currentButton->state[globalSettingPage]->mixerValueType;
    const Pfm3MixerButtonStateParam* buttonStateParam = &globalSettings[globalSettingPage][timbre];
    void* valueP = getValuePointer(mixerValueType, timbre);
    valueBoxColor_ = mixerTheme.valueBox;

    switch (buttonStateParam->displayType) {
    case DISPLAY_TYPE_INT:
        displayMixerValueInteger(timbre, (*((int8_t*)valueP)));
        break;
    case DISPLAY_TYPE_STRINGS: {
        const char* label = buttonStateParam->valueName[(int)(*((uint8_t*)valueP))];
        int len = getLength(label);

        setValueCursor(timbre, len * Font_Large.stepX, Font_Large.height);
        tft_->print(label, 7);
        break;
    }
    case DISPLAY_TYPE_FLOAT: {
        float toDisplay = *((float*)valueP);
        setValueCursor(timbre, floatChars(toDisplay) * Font_Large.stepX, Font_Large.height);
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
        setValueCursor(timbre, n * Font_Large.stepX, Font_Large.height);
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

    // Another instrument was selected.
    if (logoTicks_ > 0 && currentTimbre != logoSelected_ && refreshStatus == 19) {
        logoTicks_ = 0;
    }

    switch (refreshStatus) {
    case 20:
        logoTicks_ = 0;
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
        if (isMixPage()) {
            drawMixRow(timbre, currentTimbre);
            break;
        }
        if (!isGlobalSettings) {
            drawEditRow(timbre, currentTimbre);
            break;
        }
        int globalSettingPage = synthState_->fullState_.buttonState[BUTTONID_MIXER_GLOBAL];

        // Same rows as the other pages: encoder number and option name, without
        // a meter. A page with fewer options leaves its last rows empty.
        const int rowTop = EDIT_ROW_Y + timbre * EDIT_ROW_H;
        const bool used = timbre < numberOfGlobalSettings[globalSettingPage];
        tft_->fillArea(0, rowTop, used ? EDIT_BOX_X : 240, EDIT_ROW_H - 1, mixerTheme.screenBackground);
        tft_->fillArea(0, rowTop + EDIT_ROW_H - 1, 240, 1, mixerTheme.screenBackground);
        if (!used) {
            break;
        }
        tft_->setCharBackgroundColor(mixerTheme.screenBackground);
        tft_->setCharColor(mixerTheme.timbreNumber);
        tft_->setCursorInPixel(2, rowTop + 10);
        tft_->print(timbre + 1);
        tft_->setCursorInPixel(EDIT_NAME_X, rowTop + 12);
        refreshMixerRowGlobalOptions(globalSettingPage, timbre);
        break;
    }
    case 12:
    case 11:
    case 10:
    case 9:
    case 8:
    case 7: {
        if (isMixPage()) {
            drawMixCell(12 - refreshStatus);
        } else if (isGlobalPage()) {
            tft_->setCharColor(mixerTheme.valueText);
            displayMixerValue(12 - refreshStatus);
        }
        break;
    }
    case 6: {
        if (isMixPage()) {
            // The rows need the room: the title sits in the header.
            drawHeaderTitle(mixCellNames[getMixState()][mixColumn_[getMixState()]]);
        } else {
            uint8_t buttonState = synthState_->fullState_.buttonState[BUTTONID_MIXER_FIRST_BUTTON + synthState_->fullState_.mixerCurrentEdit];
            const char* valueTitle = mixerMenu.mixerButton[synthState_->fullState_.mixerCurrentEdit]->state[buttonState]->stateLabel;
            tft_->fillArea(0, EDIT_TITLE_Y, 240, Font_Large.height, mixerTheme.screenBackground);
            tft_->setCursorInPixel(240 - 6 - getLength(valueTitle) * Font_Large.stepX, EDIT_TITLE_Y);
            tft_->setCharBackgroundColor(mixerTheme.screenBackground);
            tft_->setCharColor(mixerTheme.valueTitle);
            tft_->print(valueTitle);
        }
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
            tft_->printSmallChars("MPE Inst1");
            break;
        case 1:
            tft_->printSmallChars("Global midi");
            break;
        case 2:
            tft_->printSmallChars("Current midi");
            break;
        case 3:
            tft_->printSmallChars("Midi thru");
            break;
        case 4:
            tft_->printSmallChars("Tuning");
            break;
        case 5:
            tft_->printSmallChars("Level meter");
            break;
        case 6:
            break;
        }
        break;
    case 1:
        switch (row) {
        case 0:
            tft_->printSmallChars("User CC 1");
            break;
        case 1:
            tft_->printSmallChars("User CC 2");
            break;
        case 2:
            tft_->printSmallChars("User CC 3");
            break;
        case 3:
            tft_->printSmallChars("User CC 4");
            break;
        case 4:
        case 5:
            break;
        }
        break;
    case 2:
        switch (row) {
        case 0:
            tft_->printSmallChars("Preset");
            break;
        case 1:
            tft_->printSmallChars("Volume");
            break;
        case 2:
            tft_->printSmallChars("Output");
            break;
        case 3:
            tft_->printSmallChars("Pre delay");
            break;
        case 4:
            tft_->printSmallChars("Pre delay Mix");
            break;
        case 5:
            tft_->printSmallChars("Notch Spread");
            break;
        }
        break;
    case 3:
        switch (row) {
        case 0:
            tft_->printSmallChars("Filter base");
            break;
        case 1:
            tft_->printSmallChars("Filter width");
            break;
        case 2:
            tft_->printSmallChars("Tank hp");
            break;
        case 3:
            tft_->printSmallChars("Mod Depth");
            break;
        case 4:
            tft_->printSmallChars("Mod Speed");
            break;
        case 5:
            tft_->printSmallChars("Diffusion");
            break;
        }
        break;
    case 4:
        switch (row) {
        case 0:
            tft_->printSmallChars("Notch Base");
            break;
        case 1:
            tft_->printSmallChars("Damping");
            break;
        case 2:
            tft_->printSmallChars("Size");
            break;
        case 3:
            tft_->printSmallChars("Decay");
            break;
        }
        break;
    }
}

void ScreenMixer::refreshAllRows() {
    if (isMixPage()) {
        for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
            drawMixCellValue(t);
            drawMixRowValue(t);
        }
        return;
    }
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        displayMixerValue(t);
    }
}

void ScreenMixer::newMixerValue(uint8_t mixerValue, uint8_t timbre, float oldValue, float newValue, int& refreshStatus) {
    if (mixerValue == MIXER_VALUE_INSTRUMENT_COLOR && oldValue != newValue) {
        const uint8_t color = synthState_->mixerState_.instrumentState_[timbre].color;
        tft_->setPaletteColor(COLOR_INSTRUMENT_1 + timbre, instrumentColors[color].screen);
        synthState_->updateInstrumentLeds();
        drawInstrumentNumber(timbre, false);
        if (timbre == synthState_->getCurrentTimbre()) {
            drawSelectedFrame(timbre, EDIT_ROW_Y + timbre * EDIT_ROW_H, EDIT_ROW_H);
        }
    }
    if (mixerValue == MIXER_VALUE_ENGINE && oldValue != newValue) {
        synthState_->fullState_.mainPage = -1;
        // Redraw this row so the engine magic follows the new engine. A refresh
        // in flight keeps the rows it still has to draw.
        if (isEnginePage()) {
            showEngineLogo(timbre);
        }
        const int row = 19 - timbre;
        refresh(*refreshStatusP_ > row ? *refreshStatusP_ : row, row);
    }
    if (isMixPage()) {
        const int shown = mixCells[getMixState()][mixColumn_[getMixState()]]->mixerValueType;
        // Pan depends on the output, the threshold on the compressor.
        if (mixerValue == shown || (mixerValue == MIXER_VALUE_OUT && shown == MIXER_VALUE_PAN) ||
            (mixerValue == MIXER_VALUE_COMPRESSOR && shown == MIXER_VALUE_THRESHOLD)) {
            drawMixRowValue(timbre);
        }
        if (timbre != synthState_->getCurrentTimbre()) {
            return;
        }
        for (int cell = 0; cell < 6; cell++) {
            if (mixCells[getMixState()][cell] != nullptr && mixCells[getMixState()][cell]->mixerValueType == mixerValue) {
                valueChangedCounter_[cell] = oldValue != newValue ? MIXER_CHANGED_TICKS : MIXER_CHANGED_TICKS + 1;
                drawMixCellValue(cell);
            }
        }
        // Pan depends on the output, the threshold on the compressor.
        if (mixerValue == MIXER_VALUE_OUT) {
            drawMixCellValue(1);
        } else if (mixerValue == MIXER_VALUE_COMPRESSOR) {
            drawMixCellValue(4);
        }
        return;
    }
    if (isRowPage()) {
        valueChangedCounter_[timbre] = oldValue != newValue ? MIXER_CHANGED_TICKS : MIXER_CHANGED_TICKS + 1;
        drawEditRowValue(timbre);
        return;
    }
    if (oldValue != newValue) {
        tft_->setCharColor(COLOR_YELLOW);
    } else {
        tft_->setCharColor(COLOR_RED);
    }
    valueChangedCounter_[timbre] = MIXER_CHANGED_TICKS;
    displayMixerValue(timbre);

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

    if (!isGlobalPage() || currentButton->state[buttonState]->mixerValueType == valueType) {
        int dummyRefreshState;
        newMixerValue(valueType, timbre, oldValue, newValue, dummyRefreshState);
    }
}

bool ScreenMixer::getMeterGeometry(int timbre, Rect& rect) {
    if (isGlobalPage() || isUnderLogo(timbre)) {
        return false;
    }
    if (isMixPage()) {
        // Only the opened row has a meter.
        if (timbre != synthState_->getCurrentTimbre()) {
            return false;
        }
        rect.x = MIX_OPEN_METER_X;
        rect.y = getMixRowY(timbre) + MIX_OPEN_METER_DY;
        rect.w = MIX_OPEN_METER_W;
        rect.h = MIX_OPEN_METER_H;
        return true;
    }
    rect.x = EDIT_NAME_X;
    rect.y = EDIT_ROW_Y + timbre * EDIT_ROW_H + EDIT_METER_DY;
    rect.w = EDIT_METER_W;
    rect.h = EDIT_METER_H;
    return true;
}

void ScreenMixer::slowTick() {
    if (logoTicks_ > 0 && --logoTicks_ == 0) {
        hideEngineLogo();
    }
    // Indexed by row, or by cell on the Mix page.
    for (int timbre = 0; timbre < NUMBER_OF_TIMBRES; timbre++) {
        if (valueChangedCounter_[timbre] > 0) {
            valueChangedCounter_[timbre]--;
            if (valueChangedCounter_[timbre] == 0) {
                if (isMixPage()) {
                    drawMixCellValue(timbre);
                } else {
                    tft_->setCharColor(COLOR_WHITE);
                    displayMixerValue(timbre);
                }
            }
        }
    }
}

void ScreenMixer::encoderTurned(int encoder, int ticks) {

    const Pfm3MixerButton* currentButton = mixerMenu.mixerButton[synthState_->fullState_.mixerCurrentEdit];
    bool isGlobalSettings = currentButton->state[0]->mixerValueType == MIXER_VALUE_GLOBAL_SETTINGS_1;

    const Pfm3MixerButtonStateParam* buttonStateParam;
    uint8_t mixerValueType;
    // One encoder per instrument, except on the Mix page.
    int instrument = encoder;

    if (isMixPage()) {
        const Pfm3MixerButtonState* cell = mixCells[getMixState()][encoder];
        if (cell == nullptr) {
            return;
        }
        buttonStateParam = &cell->buttonState;
        mixerValueType = cell->mixerValueType;
        instrument = synthState_->getCurrentTimbre();
        setMixColumn(encoder);
    } else if (!isGlobalSettings) {
        int buttonState = synthState_->fullState_.buttonState[BUTTONID_MIXER_FIRST_BUTTON + synthState_->fullState_.mixerCurrentEdit];
        buttonStateParam = &currentButton->state[buttonState]->buttonState;
        mixerValueType = currentButton->state[buttonState]->mixerValueType;
    } else {
        int globalSettingPage = synthState_->fullState_.buttonState[BUTTONID_MIXER_GLOBAL];
        if (encoder >= numberOfGlobalSettings[globalSettingPage]) {
            return;
        }
        mixerValueType = currentButton->state[globalSettingPage]->mixerValueType;
        buttonStateParam = &globalSettings[globalSettingPage][encoder];
    }
    editValue(instrument, buttonStateParam, mixerValueType, ticks);
}

void ScreenMixer::editValue(int instrument, const Pfm3MixerButtonStateParam* buttonStateParam, uint8_t mixerValueType, int ticks) {
    // Instrument 1 / MIDI MPE special case
    if (unlikely(synthState_->mixerState_.MPE_inst1_ > 0 && instrument == 0 && mixerValueType == MIXER_VALUE_MIDI_CHANNEL)) {
        return;
    }
    void* valueP = getValuePointer(mixerValueType, instrument);
    const bool isScalaButton = mixerValueType == MIXER_VALUE_SCALA_ENABLE || mixerValueType == MIXER_VALUE_SCALA_MAPPING ||
        mixerValueType == MIXER_VALUE_SCALA_SCALE;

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
                   !synthState_->canSelectEngine(SynthEngineFactory::at(next)->type, instrument)) {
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
        synthState_->propagateNewMixerValue(mixerValueType, instrument, (float)oldType, (float)newType);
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
            maxValue = synthState_->getTimbre(instrument)->getEngineMaxVoices();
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
                if (!synthState_->scalaSettingsChanged(instrument)) {
                    *((uint8_t*)valueP) = (uint8_t)oldValue;
                    newValue = oldValue;
                }
            } else {
                *((int8_t*)valueP) = (int8_t)newValue;
            }

            // If we arrive to 0 voice or leave 0 voice, let's redraw the timbre names
            if (unlikely(mixerValueType == MIXER_VALUE_NUMBER_OF_VOICES)) {
                if (oldValue == 0.0f || newValue == 0.0f) {
                    refresh(19, 7);
                }
            }
        }
        synthState_->propagateNewMixerValue(mixerValueType, instrument, oldValue, newValue);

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
        synthState_->propagateNewMixerValue(mixerValueType, instrument, oldValue, newValue);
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
        // Volume of every instrument on the same output.
        const bool mixVolume = isMixPage() && getMixState() == 0 && encoder == 0;
        const bool allVolume =
            synthState_->fullState_.mixerCurrentEdit == BUTTONID_MIXER_ALL - BUTTONID_MIXER_FIRST_BUTTON &&
            synthState_->fullState_.buttonState[BUTTONID_MIXER_ALL] == 0;
        if (mixVolume) {
            setMixColumn(0);
        }
        if (mixVolume || allVolume) {
            const int source = mixVolume ? synthState_->getCurrentTimbre() : encoder;
            // We verify output/3 because each DAC can have 3 values (DAC 1 : 1, 1-2, 2)
            const int output = synthState_->mixerState_.instrumentState_[source].out / 3;
            for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
                if ((synthState_->mixerState_.instrumentState_[i].out / 3) == output) {
                    editValue(i, &volumeButtonState.buttonState, MIXER_VALUE_VOLUME, ticks);
                }
            }
        }
    }
    }
}

void ScreenMixer::buttonPressed(int button) {
    struct FullState* fullState = &synthState_->fullState_;

    if (logoTicks_ > 0) {
        hideEngineLogo();
    }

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
