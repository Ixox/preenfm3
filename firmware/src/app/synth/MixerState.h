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

#ifndef SYNTH_MIXERSTATE_H_
#define SYNTH_MIXERSTATE_H_

#include "Common.h"
#include "FxBus.h"

enum MIXER_BANK_VERSION {
    MIXER_BANK_VERSION1 = 1,
    // Pan
    MIXER_BANK_VERSION2,
    // Compressor
    MIXER_BANK_VERSION3,
    // User CC
    MIXER_BANK_VERSION4,
    // MPE
    MIXER_BANK_VERSION5,
    // REVERB
    MIXER_BANK_VERSION6,
    // Synth engine per timbre
    MIXER_BANK_VERSION7,
    // Per timbre compressor threshold
    MIXER_BANK_VERSION8,
    // Per timbre volume in dB
    MIXER_BANK_VERSION9,
    // Version 10 adds the instrument colors
    MIXER_BANK_VERSION10
};

#define MIXER_BANK_CURRENT_VERSION MIXER_BANK_VERSION10

// Compressor threshold default, the value the old fixed profiles used.
#define DEFAULT_COMPRESSOR_THRESHOLD (-12)
#define COMPRESSOR_THRESHOLD_MIN (-30)
#define COMPRESSOR_THRESHOLD_MAX (0)

// Per timbre volume, in dB. The audio path converts it to a linear gain.
#define MIXER_VOLUME_MIN_DB (-30.0f)
#define MIXER_VOLUME_MAX_DB (12.0f)

struct MixerInstrumentState {
    uint8_t out;
    uint8_t compressorType;
    // Compressor threshold in dBFS (-30..0), shared by all the profiles.
    int8_t thresholdDb;
    uint8_t midiChannel;
    uint8_t firstNote, lastNote;
    int8_t shiftNote;
    uint8_t numberOfVoices;
    // Scala tuning is based on MixerState.tuning
    uint8_t scalaEnable;
    uint8_t scalaMapping;
    uint16_t scaleScaleNumber;
    char scalaScaleFileName[13];
    float volume;
    float* scaleFrequencies;
    int8_t pan;
    float send;
    uint8_t engine;
    // Index in instrumentColors[]
    uint8_t color;
};

class MixerState {
public:
    MixerState();
    virtual ~MixerState();

    void getFullState(char* buffer, uint32_t* size);
    // Number of timbres that have selected `engine`. `exceptTimbre` is skipped
    // so the timbre being edited does not count against its own limit.
    int engineInstanceCount(uint8_t engine, int exceptTimbre) const;
    void getFullDefaultState(char* buffer, uint32_t* size, uint8_t mixNumber);
    void restoreFullState(char* buffer);
    static char* getMixNameFromFile(char* buffer);

    char mixName_[13];
    uint8_t currentChannel_;
    uint8_t globalChannel_;
    uint8_t midiThru_;
    float tuning_;
    uint8_t levelMeterWhere_;
    uint8_t reverbPreset_;
    uint8_t reverbOutput_;
    float reverbLevel_;
    struct MixerInstrumentState instrumentState_[NUMBER_OF_TIMBRES];
    uint8_t userCC_[4];
    uint8_t MPE_inst1_;
    FxBus fxBus_;

private:
    void restoreFullStateVersion1(char* buffer);
    void restoreFullStateVersion2(char* buffer);
    void restoreFullStateVersion3(char* buffer);
    void restoreFullStateVersion4(char* buffer);
    void restoreFullStateVersion5(char* buffer);
    void restoreFullStateVersion6(char* buffer);
    void restoreFullStateVersion7(char* buffer);
    void restoreFullStateVersion8(char* buffer);
    void restoreFullStateVersion9(char* buffer);
    // Old mixers stored a linear 0..4 gain: convert it to dB in place.
    void migrateVolumeToDb();
    void setDefaultValues();
};

#endif /* SYNTH_MIXERSTATE_H_ */
