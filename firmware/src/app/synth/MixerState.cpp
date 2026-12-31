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

#include "MixerState.h"
#include "FxBus.h"
#include "SynthEngineFactory.h"
#include "engine/EngineDescriptor.h"
#include "InstrumentColors.h"

#include <math.h>

MixerState::MixerState() {
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        instrumentState_[t].color = defaultInstrumentColor[t];
    }
}

MixerState::~MixerState() {
}

// Rounded, so that a value does not move when it is loaded and saved again.
static char toPercent(float value) {
    return (char)(value * 100.0f + 0.5f);
}

void MixerState::getFullState(char* buffer, uint32_t* size) {
    uint32_t index = 0;

    buffer[index++] = MIXER_BANK_CURRENT_VERSION;
    for (int i = 0; i < 12; i++) {
        buffer[index++] = mixName_[i];
    }
    buffer[index++] = MPE_inst1_;
    buffer[index++] = currentChannel_;
    buffer[index++] = globalChannel_;
    buffer[index++] = midiThru_;

    uint8_t* tuningUint8 = (uint8_t*)&tuning_;
    buffer[index++] = tuningUint8[0];
    buffer[index++] = tuningUint8[1];
    buffer[index++] = tuningUint8[2];
    buffer[index++] = tuningUint8[3];

    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        buffer[index++] = instrumentState_[t].out;
        buffer[index++] = instrumentState_[t].midiChannel;
        buffer[index++] = instrumentState_[t].firstNote;
        buffer[index++] = instrumentState_[t].lastNote;
        buffer[index++] = instrumentState_[t].shiftNote;
        buffer[index++] = instrumentState_[t].numberOfVoices;
        buffer[index++] = instrumentState_[t].scalaEnable;
        buffer[index++] = instrumentState_[t].scalaMapping;
        buffer[index++] = instrumentState_[t].scaleScaleNumber >> 8;
        buffer[index++] = (instrumentState_[t].scaleScaleNumber & 0xff);
        for (int s = 0; s < 12; s++) {
            buffer[index++] = instrumentState_[t].scalaScaleFileName[s];
        }
        uint8_t* volumeUint8 = (uint8_t*)&instrumentState_[t].volume;
        buffer[index++] = volumeUint8[0];
        buffer[index++] = volumeUint8[1];
        buffer[index++] = volumeUint8[2];
        buffer[index++] = volumeUint8[3];
        // Pan
        buffer[index++] = instrumentState_[t].pan;
        // Compressor
        buffer[index++] = instrumentState_[t].compressorType;
        // FX send
        buffer[index++] = toPercent(instrumentState_[t].send);
        // Synth engine
        buffer[index++] = instrumentState_[t].engine;
        // Compressor threshold
        buffer[index++] = instrumentState_[t].thresholdDb;
    }

    // levelMetter: default mixer only
    buffer[index++] = levelMeterWhere_;

    // User CC
    for (int u = 0; u < 4; u++) {
        buffer[index++] = userCC_[u];
    }

    // reverb preset, output, volume
    buffer[index++] = reverbPreset_;
    buffer[index++] = reverbOutput_;
    buffer[index++] = toPercent(reverbLevel_);

    buffer[index++] = toPercent(fxBus_.masterfxConfig_[GLOBALFX_PREDELAYTIME]);
    buffer[index++] = toPercent(fxBus_.masterfxConfig_[GLOBALFX_DECAY]);
    buffer[index++] = toPercent(fxBus_.masterfxConfig_[GLOBALFX_PREDELAYMIX]);
    buffer[index++] = toPercent(fxBus_.masterfxConfig_[GLOBALFX_SIZE]);
    buffer[index++] = toPercent(fxBus_.masterfxConfig_[GLOBALFX_DIFFUSION]);
    buffer[index++] = toPercent(fxBus_.masterfxConfig_[GLOBALFX_DAMPING]);
    buffer[index++] = toPercent(fxBus_.masterfxConfig_[GLOBALFX_LFODEPTH]);
    buffer[index++] = toPercent(fxBus_.masterfxConfig_[GLOBALFX_LFOSPEED]);
    buffer[index++] = toPercent(fxBus_.masterfxConfig_[GLOBALFX_INPUTBASE]);
    buffer[index++] = toPercent(fxBus_.masterfxConfig_[GLOBALFX_INPUTWIDTH]);
    buffer[index++] = toPercent(fxBus_.masterfxConfig_[GLOBALFX_LOOPHP]);
    buffer[index++] = toPercent(fxBus_.masterfxConfig_[GLOBALFX_NOTCHBASE]);
    buffer[index++] = toPercent(fxBus_.masterfxConfig_[GLOBALFX_NOTCHSPREAD]);

    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        buffer[index++] = instrumentState_[t].color;
    }

    *size = index;
}

int MixerState::engineInstanceCount(uint8_t engine, int exceptTimbre) const {
    int count = 0;
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        if (t != exceptTimbre && instrumentState_[t].engine == engine) {
            count++;
        }
    }
    return count;
}

void MixerState::getFullDefaultState(char* buffer, uint32_t* size, uint8_t mixNumber) {
    // == Default mixer for new bank
    char defaultMixName[13] = "Mix \0\0\0\0\0\0\0\0";
    if (mixNumber > 99) {
        mixNumber = 99;
    }
    uint8_t dizaine = mixNumber / 10;
    defaultMixName[4] = (char)('0' + dizaine);
    defaultMixName[5] = (char)('0' + (mixNumber - dizaine * 10));
    uint32_t index = 0;
    buffer[index++] = MIXER_BANK_CURRENT_VERSION;
    for (int i = 0; i < 12; i++) {
        buffer[index++] = defaultMixName[i];
    }
    buffer[index++] = 0;
    buffer[index++] = 0;
    buffer[index++] = 0;
    buffer[index++] = 0;

    float defaultTuning = 440.0f;
    uint8_t* tuningUint8 = (uint8_t*)&defaultTuning;
    buffer[index++] = tuningUint8[0];
    buffer[index++] = tuningUint8[1];
    buffer[index++] = tuningUint8[2];
    buffer[index++] = tuningUint8[3];

    // Default engines: each timbre takes the first engine, in EngineList
    // order, that still has room for it. A capped engine (maxInstances) gets
    // that many timbres at most; a shared voice pool (sharedVoicePool) is given
    // whole to the first timbre that takes it, the next ones skip it. Every
    // other engine gets the full polyphony: the timbres then share the global
    // voice pool, which is what the mixer shows and the user can edit.
    uint8_t engines[NUMBER_OF_TIMBRES];
    uint8_t voices[NUMBER_OF_TIMBRES];
    const SynthEngineType fallbackType = SynthEngineFactory::defaultType();
    // When no engine has room left, the fallback keeps the engine but starts
    // with whatever that engine can give: a shared-pool engine with all its
    // voices taken gives 0, not the global maximum (which the boot clamp would
    // then collapse in timbre order, leaving the pool on the last timbre).
    const EngineDescriptor* fallback = nullptr;
    for (int e = 0; e < SynthEngineFactory::count(); e++) {
        if (SynthEngineFactory::at(e)->type == fallbackType) {
            fallback = SynthEngineFactory::at(e);
            break;
        }
    }
    const uint8_t fallbackVoices =
        (fallback != nullptr && fallback->sharedVoicePool > 0) ? 0 : (uint8_t)MAX_NUMBER_OF_VOICES;
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        engines[t] = (uint8_t)fallbackType;
        voices[t] = fallbackVoices;
        for (int e = 0; e < SynthEngineFactory::count(); e++) {
            const EngineDescriptor* descriptor = SynthEngineFactory::at(e);
            if (descriptor->maxInstances > 0) {
                int used = 0;
                for (int k = 0; k < t; k++) {
                    if (engines[k] == (uint8_t)descriptor->type) {
                        used++;
                    }
                }
                if (used >= (int)descriptor->maxInstances) {
                    continue;
                }
            }
            int pool = descriptor->sharedVoicePool;
            if (pool > 0) {
                for (int k = 0; k < t; k++) {
                    if (engines[k] == (uint8_t)descriptor->type) {
                        pool -= voices[k];
                    }
                }
                if (pool <= 0) {
                    continue;
                }
            }
            engines[t] = (uint8_t)descriptor->type;
            voices[t] = pool > 0 ? (uint8_t)pool : (uint8_t)MAX_NUMBER_OF_VOICES;
            break;
        }
    }

    uint8_t outs[] = {1, 1, 4, 4, 6, 8};
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        buffer[index++] = outs[t];
        buffer[index++] = 1 + t;
        buffer[index++] = 0;
        buffer[index++] = 127;
        buffer[index++] = 0;
        buffer[index++] = voices[t];
        buffer[index++] = 0;
        buffer[index++] = 0;
        buffer[index++] = 0;
        buffer[index++] = 0;
        for (int s = 0; s < 12; s++) {
            buffer[index++] = 0;
        }
        float defaultVolume = 0.0f;
        uint8_t* volumeUint8 = (uint8_t*)&defaultVolume;
        buffer[index++] = volumeUint8[0];
        buffer[index++] = volumeUint8[1];
        buffer[index++] = volumeUint8[2];
        buffer[index++] = volumeUint8[3];
        // Pan
        buffer[index++] = 0;
        // Compressor (instrument 0 has a medium default comp)
        buffer[index++] = (t == 0 ? 2 : 0);
        // FX send
        buffer[index++] = 0;
        // Synth engine
        buffer[index++] = engines[t];
        // Compressor threshold
        buffer[index++] = DEFAULT_COMPRESSOR_THRESHOLD;
    }
    // levelMetter: default mixer only
    buffer[index++] = 1;

    // User CC
    for (int u = 0; u < 4; u++) {
        buffer[index++] = 34 + u;
    }

    // reverb preset, output, volume
    buffer[index++] = 7;
    buffer[index++] = 0;
    buffer[index++] = 100;

    // Reverb values of preset 7 (MedWrm), in the order of the GLOBALFX_ enum
    static const uint8_t reverb[GLOBALFX_PARAMS_SIZE] = {54, 18, 35, 46, 57, 40, 28, 57, 36, 46, 30, 22, 69};
    for (int p = 0; p < GLOBALFX_PARAMS_SIZE; p++) {
        buffer[index++] = reverb[p];
    }

    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        buffer[index++] = defaultInstrumentColor[t];
    }

    *size = index;
}

// Older firmwares saved MedWrm with other values, whose decay is much longer: the ones
// of the start of the synth, or the same ones in a wrong order (default mixers).
static void repairReverb(FxBus& fxBus, int preset) {
    // In the order of the GLOBALFX_ enum.
    static const uint8_t wrong[2][GLOBALFX_PARAMS_SIZE] = {{54, 74, 35, 41, 84, 63, 28, 69, 36, 46, 34, 50, 69},
                                                           {54, 35, 41, 84, 63, 74, 28, 69, 36, 46, 50, 69, 34}};
    if (preset != 7) {
        return;
    }
    for (const uint8_t* values : wrong) {
        int same = 0;
        for (int p = 0; p < GLOBALFX_PARAMS_SIZE; p++) {
            // Each save could remove 1 %.
            const float removed = values[p] - fxBus.masterfxConfig_[p] * 100.0f;
            same += removed > -0.5f && removed < 3.5f;
        }
        if (same == GLOBALFX_PARAMS_SIZE) {
            fxBus.presetChanged(preset);
            return;
        }
    }
}

void MixerState::restoreFullState(char* buffer) {
    uint8_t version = buffer[0];
    setDefaultValues();
    switch (version) {
    case MIXER_BANK_VERSION1:
        restoreFullStateVersion1(buffer);
        break;
    case MIXER_BANK_VERSION2:
        restoreFullStateVersion2(buffer);
        break;
    case MIXER_BANK_VERSION3:
        restoreFullStateVersion3(buffer);
        break;
    case MIXER_BANK_VERSION4:
        restoreFullStateVersion4(buffer);
        break;
    case MIXER_BANK_VERSION5:
        restoreFullStateVersion5(buffer);
        break;
    case MIXER_BANK_VERSION6:
        restoreFullStateVersion6(buffer);
        break;
    case MIXER_BANK_VERSION7:
        restoreFullStateVersion7(buffer);
        break;
    case MIXER_BANK_VERSION8:
        restoreFullStateVersion8(buffer);
        break;
    case MIXER_BANK_VERSION9:
    case MIXER_BANK_VERSION10:
        restoreFullStateVersion9(buffer);
        break;
    }
    repairReverb(fxBus_, reverbPreset_);
    // Older mixers stored a linear gain: bring it to dB.
    if (version < MIXER_BANK_VERSION9) {
        migrateVolumeToDb();
    }
#if NUMBER_OF_STEREO_OUTPUTS < 3
    // No outputs 5-6 on this board: use 3-4.
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        if (instrumentState_[t].out >= 6) {
            instrumentState_[t].out -= 3;
        }
    }
    if (reverbOutput_ >= 2) {
        reverbOutput_ = 1;
    }
#endif
}

void MixerState::setDefaultValues() {
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        instrumentState_[t].pan = 0;
        instrumentState_[t].send = 0;
        instrumentState_[t].compressorType = 0;
        instrumentState_[t].thresholdDb = DEFAULT_COMPRESSOR_THRESHOLD;
        instrumentState_[t].volume = 0.0f;
        instrumentState_[t].engine = SynthEngineFactory::defaultType();
        instrumentState_[t].color = defaultInstrumentColor[t];
    }
    // Let's set instrument 1 to Medium comp by default
    instrumentState_[0].compressorType = 2;
    levelMeterWhere_ = 1;
    // User CC
    for (int u = 0; u < 4; u++) {
        userCC_[u] = 34 + u;
    }
    MPE_inst1_ = 0;

    reverbPreset_ = 7;
    reverbLevel_ = 1.0f;
    // Default output = 1&2
    reverbOutput_ = 0;

    fxBus_.presetChanged(reverbPreset_);
}

void MixerState::restoreFullStateVersion1(char* buffer) {
    int index = 0;
    index++; // version

    for (int i = 0; i < 12; i++) {
        mixName_[i] = buffer[index++];
    }
    currentChannel_ = buffer[index++];
    globalChannel_ = buffer[index++];
    midiThru_ = buffer[index++];

    uint8_t* tuningUint8 = (uint8_t*)&tuning_;
    tuningUint8[0] = buffer[index++];
    tuningUint8[1] = buffer[index++];
    tuningUint8[2] = buffer[index++];
    tuningUint8[3] = buffer[index++];

    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        instrumentState_[t].out = buffer[index++];
        instrumentState_[t].midiChannel = buffer[index++];
        instrumentState_[t].firstNote = buffer[index++];
        instrumentState_[t].lastNote = buffer[index++];
        instrumentState_[t].shiftNote = buffer[index++];
        instrumentState_[t].numberOfVoices = buffer[index++];
        instrumentState_[t].scalaEnable = buffer[index++];
        instrumentState_[t].scalaMapping = buffer[index++];
        instrumentState_[t].scaleScaleNumber = buffer[index++] << 8;
        instrumentState_[t].scaleScaleNumber += buffer[index++];
        for (int s = 0; s < 12; s++) {
            instrumentState_[t].scalaScaleFileName[s] = buffer[index++];
        }
        uint8_t* volumeUint8 = (uint8_t*)&instrumentState_[t].volume;
        volumeUint8[0] = buffer[index++];
        volumeUint8[1] = buffer[index++];
        volumeUint8[2] = buffer[index++];
        volumeUint8[3] = buffer[index++];
    }
}

/*
 * Version 2 has pan
 */
void MixerState::restoreFullStateVersion2(char* buffer) {
    int index = 0;
    index++; // version

    for (int i = 0; i < 12; i++) {
        mixName_[i] = buffer[index++];
    }
    currentChannel_ = buffer[index++];
    globalChannel_ = buffer[index++];
    midiThru_ = buffer[index++];

    uint8_t* tuningUint8 = (uint8_t*)&tuning_;
    tuningUint8[0] = buffer[index++];
    tuningUint8[1] = buffer[index++];
    tuningUint8[2] = buffer[index++];
    tuningUint8[3] = buffer[index++];

    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        instrumentState_[t].out = buffer[index++];
        instrumentState_[t].midiChannel = buffer[index++];
        instrumentState_[t].firstNote = buffer[index++];
        instrumentState_[t].lastNote = buffer[index++];
        instrumentState_[t].shiftNote = buffer[index++];
        instrumentState_[t].numberOfVoices = buffer[index++];
        instrumentState_[t].scalaEnable = buffer[index++];
        instrumentState_[t].scalaMapping = buffer[index++];
        instrumentState_[t].scaleScaleNumber = buffer[index++] << 8;
        instrumentState_[t].scaleScaleNumber += buffer[index++];
        for (int s = 0; s < 12; s++) {
            instrumentState_[t].scalaScaleFileName[s] = buffer[index++];
        }
        uint8_t* volumeUint8 = (uint8_t*)&instrumentState_[t].volume;
        volumeUint8[0] = buffer[index++];
        volumeUint8[1] = buffer[index++];
        volumeUint8[2] = buffer[index++];
        volumeUint8[3] = buffer[index++];
        instrumentState_[t].pan = buffer[index++];
    }
}

/*
 * Version 3 has compressor
 */
void MixerState::restoreFullStateVersion3(char* buffer) {
    int index = 0;
    index++; // version

    for (int i = 0; i < 12; i++) {
        mixName_[i] = buffer[index++];
    }
    currentChannel_ = buffer[index++];
    globalChannel_ = buffer[index++];
    midiThru_ = buffer[index++];

    uint8_t* tuningUint8 = (uint8_t*)&tuning_;
    tuningUint8[0] = buffer[index++];
    tuningUint8[1] = buffer[index++];
    tuningUint8[2] = buffer[index++];
    tuningUint8[3] = buffer[index++];

    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        instrumentState_[t].out = buffer[index++];
        instrumentState_[t].midiChannel = buffer[index++];
        instrumentState_[t].firstNote = buffer[index++];
        instrumentState_[t].lastNote = buffer[index++];
        instrumentState_[t].shiftNote = buffer[index++];
        instrumentState_[t].numberOfVoices = buffer[index++];
        instrumentState_[t].scalaEnable = buffer[index++];
        instrumentState_[t].scalaMapping = buffer[index++];
        instrumentState_[t].scaleScaleNumber = buffer[index++] << 8;
        instrumentState_[t].scaleScaleNumber += buffer[index++];
        for (int s = 0; s < 12; s++) {
            instrumentState_[t].scalaScaleFileName[s] = buffer[index++];
        }
        uint8_t* volumeUint8 = (uint8_t*)&instrumentState_[t].volume;
        volumeUint8[0] = buffer[index++];
        volumeUint8[1] = buffer[index++];
        volumeUint8[2] = buffer[index++];
        volumeUint8[3] = buffer[index++];
        instrumentState_[t].pan = buffer[index++];
        instrumentState_[t].compressorType = buffer[index++];
    }

    levelMeterWhere_ = buffer[index++];
}

/*
 * Version 4 has userCC
 */
void MixerState::restoreFullStateVersion4(char* buffer) {
    int index = 0;
    index++; // version

    for (int i = 0; i < 12; i++) {
        mixName_[i] = buffer[index++];
    }
    currentChannel_ = buffer[index++];
    globalChannel_ = buffer[index++];
    midiThru_ = buffer[index++];

    uint8_t* tuningUint8 = (uint8_t*)&tuning_;
    tuningUint8[0] = buffer[index++];
    tuningUint8[1] = buffer[index++];
    tuningUint8[2] = buffer[index++];
    tuningUint8[3] = buffer[index++];

    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        instrumentState_[t].out = buffer[index++];
        instrumentState_[t].midiChannel = buffer[index++];
        instrumentState_[t].firstNote = buffer[index++];
        instrumentState_[t].lastNote = buffer[index++];
        instrumentState_[t].shiftNote = buffer[index++];
        instrumentState_[t].numberOfVoices = buffer[index++];
        instrumentState_[t].scalaEnable = buffer[index++];
        instrumentState_[t].scalaMapping = buffer[index++];
        instrumentState_[t].scaleScaleNumber = buffer[index++] << 8;
        instrumentState_[t].scaleScaleNumber += buffer[index++];
        for (int s = 0; s < 12; s++) {
            instrumentState_[t].scalaScaleFileName[s] = buffer[index++];
        }
        uint8_t* volumeUint8 = (uint8_t*)&instrumentState_[t].volume;
        volumeUint8[0] = buffer[index++];
        volumeUint8[1] = buffer[index++];
        volumeUint8[2] = buffer[index++];
        volumeUint8[3] = buffer[index++];
        instrumentState_[t].pan = buffer[index++];
        instrumentState_[t].compressorType = buffer[index++];
    }

    levelMeterWhere_ = buffer[index++];

    // User CC
    for (int u = 0; u < 4; u++) {
        userCC_[u] = buffer[index++];
    }
}

/*
 * Version 4 has MPE
 */
void MixerState::restoreFullStateVersion5(char* buffer) {
    int index = 0;
    index++; // version

    for (int i = 0; i < 12; i++) {
        mixName_[i] = buffer[index++];
    }
    MPE_inst1_ = buffer[index++];
    currentChannel_ = buffer[index++];
    globalChannel_ = buffer[index++];
    midiThru_ = buffer[index++];

    uint8_t* tuningUint8 = (uint8_t*)&tuning_;
    tuningUint8[0] = buffer[index++];
    tuningUint8[1] = buffer[index++];
    tuningUint8[2] = buffer[index++];
    tuningUint8[3] = buffer[index++];

    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        instrumentState_[t].out = buffer[index++];
        instrumentState_[t].midiChannel = buffer[index++];
        instrumentState_[t].firstNote = buffer[index++];
        instrumentState_[t].lastNote = buffer[index++];
        instrumentState_[t].shiftNote = buffer[index++];
        instrumentState_[t].numberOfVoices = buffer[index++];
        instrumentState_[t].scalaEnable = buffer[index++];
        instrumentState_[t].scalaMapping = buffer[index++];
        instrumentState_[t].scaleScaleNumber = buffer[index++] << 8;
        instrumentState_[t].scaleScaleNumber += buffer[index++];
        for (int s = 0; s < 12; s++) {
            instrumentState_[t].scalaScaleFileName[s] = buffer[index++];
        }
        uint8_t* volumeUint8 = (uint8_t*)&instrumentState_[t].volume;
        volumeUint8[0] = buffer[index++];
        volumeUint8[1] = buffer[index++];
        volumeUint8[2] = buffer[index++];
        volumeUint8[3] = buffer[index++];
        instrumentState_[t].pan = buffer[index++];
        instrumentState_[t].compressorType = buffer[index++];
    }

    levelMeterWhere_ = buffer[index++];

    // User CC
    for (int u = 0; u < 4; u++) {
        userCC_[u] = buffer[index++];
    }
}

/*
 * With FX send + reverb global params
 */
void MixerState::restoreFullStateVersion6(char* buffer) {
    int index = 0;
    index++; // version

    for (int i = 0; i < 12; i++) {
        mixName_[i] = buffer[index++];
    }
    MPE_inst1_ = buffer[index++];
    currentChannel_ = buffer[index++];
    globalChannel_ = buffer[index++];
    midiThru_ = buffer[index++];

    uint8_t* tuningUint8 = (uint8_t*)&tuning_;
    tuningUint8[0] = buffer[index++];
    tuningUint8[1] = buffer[index++];
    tuningUint8[2] = buffer[index++];
    tuningUint8[3] = buffer[index++];

    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        instrumentState_[t].out = buffer[index++];
        instrumentState_[t].midiChannel = buffer[index++];
        instrumentState_[t].firstNote = buffer[index++];
        instrumentState_[t].lastNote = buffer[index++];
        instrumentState_[t].shiftNote = buffer[index++];
        instrumentState_[t].numberOfVoices = buffer[index++];
        instrumentState_[t].scalaEnable = buffer[index++];
        instrumentState_[t].scalaMapping = buffer[index++];
        instrumentState_[t].scaleScaleNumber = buffer[index++] << 8;
        instrumentState_[t].scaleScaleNumber += buffer[index++];
        for (int s = 0; s < 12; s++) {
            instrumentState_[t].scalaScaleFileName[s] = buffer[index++];
        }
        uint8_t* volumeUint8 = (uint8_t*)&instrumentState_[t].volume;
        volumeUint8[0] = buffer[index++];
        volumeUint8[1] = buffer[index++];
        volumeUint8[2] = buffer[index++];
        volumeUint8[3] = buffer[index++];
        instrumentState_[t].pan = buffer[index++];
        instrumentState_[t].compressorType = buffer[index++];
        instrumentState_[t].send = 0.01f * buffer[index++];
    }

    levelMeterWhere_ = buffer[index++];

    // User CC
    for (int u = 0; u < 4; u++) {
        userCC_[u] = buffer[index++];
    }

    reverbPreset_ = buffer[index++];
    reverbOutput_ = buffer[index++];
    reverbLevel_ = .01f * buffer[index++];

    // No loop in case we add/remove params later
    fxBus_.masterfxConfig_[GLOBALFX_PREDELAYTIME] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_DECAY] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_PREDELAYMIX] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_SIZE] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_DIFFUSION] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_DAMPING] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_LFODEPTH] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_LFOSPEED] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_INPUTBASE] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_INPUTWIDTH] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_LOOPHP] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_NOTCHBASE] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_NOTCHSPREAD] = .01f * buffer[index++];

    fxBus_.paramChanged();
}

/*
 * With per timbre synth engine
 */
void MixerState::restoreFullStateVersion7(char* buffer) {
    int index = 0;
    index++; // version

    for (int i = 0; i < 12; i++) {
        mixName_[i] = buffer[index++];
    }
    MPE_inst1_ = buffer[index++];
    currentChannel_ = buffer[index++];
    globalChannel_ = buffer[index++];
    midiThru_ = buffer[index++];

    uint8_t* tuningUint8 = (uint8_t*)&tuning_;
    tuningUint8[0] = buffer[index++];
    tuningUint8[1] = buffer[index++];
    tuningUint8[2] = buffer[index++];
    tuningUint8[3] = buffer[index++];

    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        instrumentState_[t].out = buffer[index++];
        instrumentState_[t].midiChannel = buffer[index++];
        instrumentState_[t].firstNote = buffer[index++];
        instrumentState_[t].lastNote = buffer[index++];
        instrumentState_[t].shiftNote = buffer[index++];
        instrumentState_[t].numberOfVoices = buffer[index++];
        instrumentState_[t].scalaEnable = buffer[index++];
        instrumentState_[t].scalaMapping = buffer[index++];
        instrumentState_[t].scaleScaleNumber = buffer[index++] << 8;
        instrumentState_[t].scaleScaleNumber += buffer[index++];
        for (int s = 0; s < 12; s++) {
            instrumentState_[t].scalaScaleFileName[s] = buffer[index++];
        }
        uint8_t* volumeUint8 = (uint8_t*)&instrumentState_[t].volume;
        volumeUint8[0] = buffer[index++];
        volumeUint8[1] = buffer[index++];
        volumeUint8[2] = buffer[index++];
        volumeUint8[3] = buffer[index++];
        instrumentState_[t].pan = buffer[index++];
        instrumentState_[t].compressorType = buffer[index++];
        instrumentState_[t].send = 0.01f * buffer[index++];
        uint8_t engine = buffer[index++];
        instrumentState_[t].engine = SynthEngineFactory::isEnabled((SynthEngineType)engine) ? engine : SynthEngineFactory::defaultType();
        instrumentState_[t].thresholdDb = DEFAULT_COMPRESSOR_THRESHOLD;
    }

    levelMeterWhere_ = buffer[index++];

    // User CC
    for (int u = 0; u < 4; u++) {
        userCC_[u] = buffer[index++];
    }

    reverbPreset_ = buffer[index++];
    reverbOutput_ = buffer[index++];
    reverbLevel_ = .01f * buffer[index++];

    // No loop in case we add/remove params later
    fxBus_.masterfxConfig_[GLOBALFX_PREDELAYTIME] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_DECAY] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_PREDELAYMIX] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_SIZE] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_DIFFUSION] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_DAMPING] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_LFODEPTH] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_LFOSPEED] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_INPUTBASE] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_INPUTWIDTH] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_LOOPHP] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_NOTCHBASE] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_NOTCHSPREAD] = .01f * buffer[index++];

    fxBus_.paramChanged();
}

/*
 * Volume used to be a linear 0..4 multiplier. Convert it to dB so an old mix
 * keeps the same loudness.
 */
void MixerState::migrateVolumeToDb() {
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        float linear = instrumentState_[t].volume;
        if (linear < 0.001f) {
            instrumentState_[t].volume = MIXER_VOLUME_MIN_DB;
            continue;
        }
        float db = 20.0f * log10f(linear);
        if (db < MIXER_VOLUME_MIN_DB) {
            db = MIXER_VOLUME_MIN_DB;
        } else if (db > MIXER_VOLUME_MAX_DB) {
            db = MIXER_VOLUME_MAX_DB;
        }
        // Half dB steps, like the knob.
        instrumentState_[t].volume = floorf(db * 2.0f + 0.5f) * 0.5f;
    }
}

/*
 * Per timbre compressor threshold.
 */
void MixerState::restoreFullStateVersion8(char* buffer) {
    int index = 0;
    index++; // version

    for (int i = 0; i < 12; i++) {
        mixName_[i] = buffer[index++];
    }
    MPE_inst1_ = buffer[index++];
    currentChannel_ = buffer[index++];
    globalChannel_ = buffer[index++];
    midiThru_ = buffer[index++];

    uint8_t* tuningUint8 = (uint8_t*)&tuning_;
    tuningUint8[0] = buffer[index++];
    tuningUint8[1] = buffer[index++];
    tuningUint8[2] = buffer[index++];
    tuningUint8[3] = buffer[index++];

    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        instrumentState_[t].out = buffer[index++];
        instrumentState_[t].midiChannel = buffer[index++];
        instrumentState_[t].firstNote = buffer[index++];
        instrumentState_[t].lastNote = buffer[index++];
        instrumentState_[t].shiftNote = buffer[index++];
        instrumentState_[t].numberOfVoices = buffer[index++];
        instrumentState_[t].scalaEnable = buffer[index++];
        instrumentState_[t].scalaMapping = buffer[index++];
        instrumentState_[t].scaleScaleNumber = buffer[index++] << 8;
        instrumentState_[t].scaleScaleNumber += buffer[index++];
        for (int s = 0; s < 12; s++) {
            instrumentState_[t].scalaScaleFileName[s] = buffer[index++];
        }
        uint8_t* volumeUint8 = (uint8_t*)&instrumentState_[t].volume;
        volumeUint8[0] = buffer[index++];
        volumeUint8[1] = buffer[index++];
        volumeUint8[2] = buffer[index++];
        volumeUint8[3] = buffer[index++];
        instrumentState_[t].pan = buffer[index++];
        instrumentState_[t].compressorType = buffer[index++];
        instrumentState_[t].send = 0.01f * buffer[index++];
        uint8_t engine = buffer[index++];
        instrumentState_[t].engine = SynthEngineFactory::isEnabled((SynthEngineType)engine) ? engine : SynthEngineFactory::defaultType();
        instrumentState_[t].thresholdDb = buffer[index++];
    }

    levelMeterWhere_ = buffer[index++];

    // User CC
    for (int u = 0; u < 4; u++) {
        userCC_[u] = buffer[index++];
    }

    reverbPreset_ = buffer[index++];
    reverbOutput_ = buffer[index++];
    reverbLevel_ = .01f * buffer[index++];

    // No loop in case we add/remove params later
    fxBus_.masterfxConfig_[GLOBALFX_PREDELAYTIME] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_DECAY] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_PREDELAYMIX] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_SIZE] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_DIFFUSION] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_DAMPING] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_LFODEPTH] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_LFOSPEED] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_INPUTBASE] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_INPUTWIDTH] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_LOOPHP] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_NOTCHBASE] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_NOTCHSPREAD] = .01f * buffer[index++];

    fxBus_.paramChanged();
}

/*
 * Per timbre volume in dB.
 */
void MixerState::restoreFullStateVersion9(char* buffer) {
    int index = 0;
    index++; // version

    for (int i = 0; i < 12; i++) {
        mixName_[i] = buffer[index++];
    }
    MPE_inst1_ = buffer[index++];
    currentChannel_ = buffer[index++];
    globalChannel_ = buffer[index++];
    midiThru_ = buffer[index++];

    uint8_t* tuningUint8 = (uint8_t*)&tuning_;
    tuningUint8[0] = buffer[index++];
    tuningUint8[1] = buffer[index++];
    tuningUint8[2] = buffer[index++];
    tuningUint8[3] = buffer[index++];

    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        instrumentState_[t].out = buffer[index++];
        instrumentState_[t].midiChannel = buffer[index++];
        instrumentState_[t].firstNote = buffer[index++];
        instrumentState_[t].lastNote = buffer[index++];
        instrumentState_[t].shiftNote = buffer[index++];
        instrumentState_[t].numberOfVoices = buffer[index++];
        instrumentState_[t].scalaEnable = buffer[index++];
        instrumentState_[t].scalaMapping = buffer[index++];
        instrumentState_[t].scaleScaleNumber = buffer[index++] << 8;
        instrumentState_[t].scaleScaleNumber += buffer[index++];
        for (int s = 0; s < 12; s++) {
            instrumentState_[t].scalaScaleFileName[s] = buffer[index++];
        }
        uint8_t* volumeUint8 = (uint8_t*)&instrumentState_[t].volume;
        volumeUint8[0] = buffer[index++];
        volumeUint8[1] = buffer[index++];
        volumeUint8[2] = buffer[index++];
        volumeUint8[3] = buffer[index++];
        instrumentState_[t].pan = buffer[index++];
        instrumentState_[t].compressorType = buffer[index++];
        instrumentState_[t].send = 0.01f * buffer[index++];
        uint8_t engine = buffer[index++];
        instrumentState_[t].engine = SynthEngineFactory::isEnabled((SynthEngineType)engine) ? engine : SynthEngineFactory::defaultType();
        instrumentState_[t].thresholdDb = buffer[index++];
    }

    levelMeterWhere_ = buffer[index++];

    // User CC
    for (int u = 0; u < 4; u++) {
        userCC_[u] = buffer[index++];
    }

    reverbPreset_ = buffer[index++];
    reverbOutput_ = buffer[index++];
    reverbLevel_ = .01f * buffer[index++];

    // No loop in case we add/remove params later
    fxBus_.masterfxConfig_[GLOBALFX_PREDELAYTIME] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_DECAY] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_PREDELAYMIX] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_SIZE] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_DIFFUSION] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_DAMPING] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_LFODEPTH] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_LFOSPEED] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_INPUTBASE] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_INPUTWIDTH] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_LOOPHP] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_NOTCHBASE] = .01f * buffer[index++];
    fxBus_.masterfxConfig_[GLOBALFX_NOTCHSPREAD] = .01f * buffer[index++];

    if ((uint8_t)buffer[0] >= MIXER_BANK_VERSION10) {
        for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
            const uint8_t color = buffer[index++];
            if (color < NUMBER_OF_INSTRUMENT_COLORS) {
                instrumentState_[t].color = color;
            }
        }
    }

    fxBus_.paramChanged();
}

char* MixerState::getMixNameFromFile(char* buffer) {
    uint8_t version = buffer[0];
    switch (version) {
    // All version have the name at the same place
    default:
        return buffer + 1;
    }
}
