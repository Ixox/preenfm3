/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include <string.h>

#include "Dx7ControlChange.h"
#include "Dx7Engine.h"
#include "Dx7Params.h"
#include "Dx7SynthEngine.h"
#include "MidiControlChange.h"
#include "RandomTools.h"
#include "SynthState.h"
#include "Timbre.h"
#include "Voice.h"
#include "engine/common/AudioLock.h"
#include "msfa_init.h"

uint8_t Dx7SynthEngine::packedPatch_[NUMBER_OF_TIMBRES][DX7_PACKED_PATCH_SIZE] __attribute__((section(".ram_d1")));
uint8_t Dx7SynthEngine::program_[NUMBER_OF_TIMBRES][DX7_PROGRAM_SIZE] __attribute__((section(".ram_d1")));

// Default DX7 voice: "ELEC2GRAND", taken from PIANODX7.SYX voice 5. Used when a
// timbre switches to the DX7 engine without a loaded patch. 156-byte unpacked
// layout (block 0 = OP6 ... block 5 = OP1).
// clang-format off
static const uint8_t dx7InitVoice[DX7_PROGRAM_SIZE] = {
    // OP6..OP2: R1..R4 | L1..L4 | break | Ldep | Rdep | Lcur | Rcur | RtSc | AMod | KVelo | OutLvl | Mode | Coarse | Fine | Detune
    75, 20, 10, 48,  99, 88, 0, 0,  15, 0, 10, 3,  0, 7, 0, 3,  52, 0, 21, 0, 15,
    75, 21, 23, 43,  99, 88, 0, 0,  44, 0, 31, 3,  0, 5, 0, 3,  71, 0,  5, 0, 14,
    75, 23,  6, 45,  99, 88, 0, 0,  17, 0,  8, 3,  0, 3, 0, 3,  91, 0,  1, 0, 12,
    75, 22,  8, 38,  99, 91, 0, 0,  50, 0,  0, 3,  0, 7, 0, 1,  99, 0,  1, 0,  6,
    99, 85, 35, 46,  99, 75, 30, 0,  32, 8, 10, 3,  0, 0, 0, 5,  96, 0, 12, 20, 11,
    // OP1
    73, 33, 15, 48,  99, 0, 0, 0,  39, 99, 0, 3,  0, 7, 0, 0,  99, 0,  1, 0,  1,
    // 126..129 pitch EG rates
    94, 67, 95, 60,
    // 130..133 pitch EG levels
    50, 50, 50, 50,
    12,   // 134 algorithm
    6,    // 135 feedback
    1,    // 136 oscillator key sync
    35,   // 137 LFO speed
    0,    // 138 LFO delay
    0,    // 139 LFO pitch mod depth
    0,    // 140 LFO amp mod depth
    0,    // 141 LFO key sync
    0,    // 142 LFO waveform
    0,    // 143 LFO pitch mod sensitivity
    12,   // 144 transpose (12 = one octave down, as in the original patch)
    'E', 'L', 'E', 'C', '2', 'G', 'R', 'A', 'N', 'D', // 145..154 name
    0x3F  // 155 operator on/off bitmask
};
// clang-format on

void Dx7SynthEngine::initGlobal() {
    msfaInit(PREENFM_FREQUENCY);
    dx7EngineInit();
}

void Dx7SynthEngine::init(Timbre* timbre, SynthState* synthState) {
    timbre_ = timbre;
    synthState_ = synthState;
    timbreNumber_ = timbre->getTimbreNumber();
    dx7State_ = getDx7TimbreState(timbreNumber_);

    uint8_t* program = program_[timbreNumber_];
    uint8_t* packed = packedPatch_[timbreNumber_];

    for (int i = 0; i < DX7_PACKED_PATCH_SIZE; i++) {
        packed[i] = 0;
    }
    // Start from the audible INIT VOICE so a fresh timbre is not silent.
    memcpy(program, dx7InitVoice, DX7_PROGRAM_SIZE);

    dx7TimbreInit(dx7State_);
    dx7TimbreLoadProgram(dx7State_, program);
}

void Dx7SynthEngine::engineParamChanged(int paramId, int context, float oldValue, float newValue) {
    uint8_t* program = program_[timbreNumber_];
    setDx7ParamValue(program, paramId, context, (uint8_t)newValue);

    if (paramId == DX7_LFO_SPEED || paramId == DX7_LFO_DELAY || paramId == DX7_LFO_KEY_SYNC || paramId == DX7_LFO_WAVEFORM) {
        dx7TimbreLoadProgram(dx7State_, program);
        return;
    }

    for (int k = 0; k < MAX_NUMBER_OF_VOICES; k++) {
        AudioLock lock;
        if (k >= (int)timbre_->numberOfVoices_) {
            break;
        }
        Voice* voice = timbre_->voices_[timbre_->voiceNumber_[k]];
        dx7VoiceUpdateParam(getDx7VoiceState(voice->slot()), paramId, context);
    }
}

bool Dx7SynthEngine::midiData(int timbre, const MidiData& data) {
    (void)timbre;
    switch (data.type) {
    case MIDI_DATA_CC:
        switch (data.cc) {
        case CC_MODWHEEL:
            dx7TimbreSetController(dx7State_, MATRIX_SOURCE_MODWHEEL, data.ccValue * (1.0f / 127.0f));
            return true;
        case CC_BREATH:
            dx7TimbreSetController(dx7State_, MATRIX_SOURCE_BREATH, data.ccValue * (1.0f / 127.0f));
            return true;
        case CC_FOOT:
            dx7TimbreSetFootController(dx7State_, data.ccValue * (1.0f / 127.0f));
            return true;
        case CC_GLIDE:
            // CC5 is the DX7 portamento time.
            dx7TimbreSetFunctionParam(dx7State_, DX7_FUNC_PORTAMENTO_TIME, (uint8_t)(((int)data.ccValue * 99 + 63) / 127));
            return true;
        case CC_PORTAMENTO_SWITCH:
            dx7TimbreSetPortamentoEnable(dx7State_, data.ccValue >= 64);
            return true;
        case CC_MONO_ON:
            dx7TimbreSetFunctionParam(dx7State_, DX7_FUNC_MONO_POLY, 1);
            return true;
        case CC_POLY_ON:
            dx7TimbreSetFunctionParam(dx7State_, DX7_FUNC_MONO_POLY, 0);
            return true;
        default:
            return midiCcData(data.cc, data.ccValue);
        }
    case MIDI_DATA_AFTERTOUCH:
        dx7TimbreSetController(dx7State_, MATRIX_SOURCE_AFTERTOUCH, data.nrpnValue * (1.0f / 127.0f));
        return true;
    case MIDI_DATA_PITCHBEND:
        dx7TimbreSetController(dx7State_, MATRIX_SOURCE_PITCHBEND, ((int)data.nrpnValue - 8192) * (1.0f / 8192.0f));
        return true;
    default:
        return false;
    }
}

void Dx7SynthEngine::handleSysex(const uint8_t* data, uint16_t size) {
    Dx7SysexMessage message;
    if (!dx7ParseSysex(data, size, &message)) {
        return;
    }

    uint8_t* program = program_[timbreNumber_];

    switch (message.type) {
    case DX7_SYSEX_VOICE_PARAM:
        if (message.param >= DX7_PROGRAM_SIZE) {
            return;
        }
        program[message.param] = message.value;
        for (int k = 0; k < (int)timbre_->numberOfVoices_; k++) {
            Voice* voice = timbre_->voices_[timbre_->voiceNumber_[k]];
            dx7VoiceUpdateProgramByte(getDx7VoiceState(voice->slot()), message.param);
        }
        if (message.param >= 137 && message.param <= 143) {
            // LFO globals are cached per timbre.
            dx7TimbreLoadProgram(dx7State_, program);
        }
        break;
    case DX7_SYSEX_FUNCTION_PARAM:
        dx7TimbreSetFunctionParam(dx7State_, message.param, message.value);
        break;
    case DX7_SYSEX_VOICE_DUMP:
        memcpy(program, message.voiceData, 155);
        // Dexed expects a 156th byte holding the operator on/off bitmask.
        program[155] = 0x3F;
        afterNewParamsLoad();
        break;
    default:
        break;
    }
}

bool Dx7SynthEngine::midiCcData(uint8_t cc, uint8_t value) {
    int paramId;
    switch (cc) {
    case CC_DX7_ALGORITHM:
        paramId = DX7_ALGORITHM;
        break;
    case CC_DX7_FEEDBACK:
        paramId = DX7_FEEDBACK;
        break;
    case CC_DX7_LFO_SPEED:
        paramId = DX7_LFO_SPEED;
        break;
    case CC_DX7_LFO_DELAY:
        paramId = DX7_LFO_DELAY;
        break;
    case CC_DX7_LFO_PITCH_MOD_DEPTH:
        paramId = DX7_LFO_PITCH_MOD_DEPTH;
        break;
    case CC_DX7_LFO_AMP_MOD_DEPTH:
        paramId = DX7_LFO_AMP_MOD_DEPTH;
        break;
    case CC_DX7_LFO_KEY_SYNC:
        paramId = DX7_LFO_KEY_SYNC;
        break;
    case CC_DX7_LFO_WAVEFORM:
        paramId = DX7_LFO_WAVEFORM;
        break;
    case CC_DX7_LFO_PITCH_MOD_SENSITIVITY:
        paramId = DX7_LFO_PITCH_MOD_SENSITIVITY;
        break;
    default:
        return false;
    }

    const struct Dx7ParamDesc* desc = &dx7Params[paramId];
    int newValue = desc->minValue + (((int)value * (desc->maxValue - desc->minValue)) + 63) / 127;
    int oldValue = getDx7ParamValue(program_[timbreNumber_], paramId, 0);

    if (newValue != oldValue) {
        synthState_->propagateNewEngineParamValueFromExternal(timbreNumber_, paramId, 0, oldValue, newValue);
    }
    return true;
}

bool Dx7SynthEngine::midiParamFeedback(int paramId, int context, float newValue, struct MidiParamMessage& out) const {
    (void)context;

    uint8_t cc;
    switch (paramId) {
    case DX7_ALGORITHM:
        cc = CC_DX7_ALGORITHM;
        break;
    case DX7_FEEDBACK:
        cc = CC_DX7_FEEDBACK;
        break;
    case DX7_LFO_SPEED:
        cc = CC_DX7_LFO_SPEED;
        break;
    case DX7_LFO_DELAY:
        cc = CC_DX7_LFO_DELAY;
        break;
    case DX7_LFO_PITCH_MOD_DEPTH:
        cc = CC_DX7_LFO_PITCH_MOD_DEPTH;
        break;
    case DX7_LFO_AMP_MOD_DEPTH:
        cc = CC_DX7_LFO_AMP_MOD_DEPTH;
        break;
    case DX7_LFO_KEY_SYNC:
        cc = CC_DX7_LFO_KEY_SYNC;
        break;
    case DX7_LFO_WAVEFORM:
        cc = CC_DX7_LFO_WAVEFORM;
        break;
    case DX7_LFO_PITCH_MOD_SENSITIVITY:
        cc = CC_DX7_LFO_PITCH_MOD_SENSITIVITY;
        break;
    default:
        return false;
    }

    const struct Dx7ParamDesc* desc = &dx7Params[paramId];
    int range = desc->maxValue - desc->minValue;
    int value = (int)(newValue + .5f);
    if (value < desc->minValue) {
        value = desc->minValue;
    } else if (value > desc->maxValue) {
        value = desc->maxValue;
    }
    int ccValue = range == 0 ? 0 : ((value - desc->minValue) * 127 + range / 2) / range;

    out.isNrpn = false;
    out.cc = cc;
    out.ccValue = (uint8_t)ccValue;
    return true;
}

void Dx7SynthEngine::afterNewParamsLoad() {
    uint8_t* program = program_[timbreNumber_];

    for (int k = 0; k < MAX_NUMBER_OF_VOICES; k++) {
        AudioLock lock;
        if (k >= (int)timbre_->numberOfVoices_) {
            break;
        }
        Voice* voice = timbre_->voices_[timbre_->voiceNumber_[k]];
        updateVoiceProgram(voice, program);
    }
    dx7TimbreLoadProgram(dx7State_, program);
}

void Dx7SynthEngine::killVoice(Voice* voice) {
    voice->resetVoiceState();
    dx7VoiceReset(getDx7VoiceState(voice->slot()));
}

void Dx7SynthEngine::noteOffVoice(Voice* voice) {
    keyUp(voice);
}

void Dx7SynthEngine::noteOffVoiceQuick(Voice* voice) {
    killVoice(voice);
}

void Dx7SynthEngine::startVoice(Voice* voice, const uint8_t* program, uint8_t note, uint8_t velocity, uint32_t index, bool mono) {
    Dx7VoiceState* state = getDx7VoiceState(voice->slot());
    bool voiceStolen = isDx7VoiceActive(state);

    voice->resetVoiceState();
    dx7VoiceReset(state);

    voice->note_ = note;
    voice->midiVelocity_ = velocity;
    voice->fxNoteTrigger_ = 1;
    voice->index_ = index;
    voice->startFxGain();
    voice->playing_ = true;
    voice->released_ = false;
    voice->isFullOfZero_ = false;
    voice->holdedByPedal_ = false;

    // The DX7 program carries a voice transpose (24 = no transposition).
    // Keep voice->note raw for note-off matching; the DX7 voice uses the
    // transposed note.
    int transposedNote = (int)note + (int)program[144] - 24;
    if (transposedNote < 0) {
        transposedNote = 0;
    } else if (transposedNote > 127) {
        transposedNote = 127;
    }

    if (mono) {
        dx7VoiceStartMono(state, program, (uint8_t)transposedNote, velocity, 1, dx7State_);
    } else {
        dx7VoiceStart(state, program, (uint8_t)transposedNote, velocity, 1, dx7State_, voiceStolen);
    }
}

void Dx7SynthEngine::updateVoiceProgram(Voice* voice, const uint8_t* program) {
    dx7VoiceUpdateProgram(getDx7VoiceState(voice->slot()), program);
}

void Dx7SynthEngine::keyUp(Voice* voice) {
    Dx7VoiceState* state = getDx7VoiceState(voice->slot());
    if (!isDx7VoiceActive(state)) {
        return;
    }
    dx7VoiceKeyUp(state);
    voice->released_ = true;
    voice->holdedByPedal_ = false;
}

void Dx7SynthEngine::bindVoice(Voice* voice) {
    dx7VoiceBind(voice->slot());
    voice->bindTimbre(timbre_);
}

void Dx7SynthEngine::noteOn(char note, char velocity) {
    if (unlikely(timbre_->maxVoices_ == 0)) {
        return;
    }

    note &= 0x7f;

    dx7TimbreKeyDown(dx7State_);

    bool mono = dx7TimbreIsMono(dx7State_);
    int voiceToUse;
    if (mono && timbre_->numberOfVoices_ > 0) {
        // Monophonic mode reuses a single voice.
        voiceToUse = timbre_->voiceNumber_[0];
    } else {
        voiceToUse = timbre_->allocateVoice(note);
    }
    if (voiceToUse == -1) {
        return;
    }
    timbre_->clearMpeMapping(voiceToUse);

    startVoice(timbre_->voices_[voiceToUse], program_[timbreNumber_], note, velocity, timbre_->voiceIndex_++, mono);

    timbre_->lastPlayedNote_ = voiceToUse;
    if (note <= timbre_->lowerNote_ || timbre_->lowerNoteReleased_ || mono) {
        timbre_->lowerNote_ = note;
        timbre_->lowerNoteReleased_ = false;
        timbre_->lowerNoteFrequency_ = diatonicScaleFrequency[(int)note];
    }
}

void Dx7SynthEngine::noteOff(char note) {
    if (note == timbre_->lowerNote_) {
        timbre_->lowerNoteReleased_ = true;
    }

    int voiceCount = dx7TimbreIsMono(dx7State_) ? 1 : (int)timbre_->numberOfVoices_;
    for (int k = 0; k < voiceCount; k++) {
        int n = timbre_->voiceNumber_[k];

        if (!timbre_->voices_[n]->isPlaying()) {
            continue;
        }

        if (timbre_->voices_[n]->getNote() == note) {
            if (unlikely(timbre_->holdPedal_)) {
                timbre_->voices_[n]->setHoldedByPedal(true);
            } else {
                keyUp(timbre_->voices_[n]);
            }
        }
    }
}

uint8_t Dx7SynthEngine::voicesNextBlock() {
    dx7TimbreNextBlock(dx7State_);

    uint8_t playing = 0;
    for (int k = 0; k < (int)timbre_->numberOfVoices_; k++) {
        Voice* voice = timbre_->voices_[timbre_->voiceNumber_[k]];
        bool wasPlaying = voice->isPlaying();
        renderVoice(voice);
        if (wasPlaying) {
            voice->fxAfterBlock(0.0f, 0.0f, 0.0f);
        }
        if (voice->isPlaying()) {
            playing++;
        }
    }
    return playing;
}

void Dx7SynthEngine::renderVoice(Voice* voice) {
    if (!isDx7VoiceActive(getDx7VoiceState(voice->slot()))) {
        if (voice->playing_) {
        }
        voice->emptyBuffer();
        return;
    }

    bool stillPlaying = dx7VoiceRender(getDx7VoiceState(voice->slot()), dx7State_, voice->sampleBlock_);
    voice->isFullOfZero_ = false;

    if (!stillPlaying) {
        voice->playing_ = false;
        voice->released_ = false;
    }
}

void Dx7SynthEngine::initNewPreset() {
    memcpy(program_[timbreNumber_], dx7InitVoice, DX7_PROGRAM_SIZE);
    afterNewParamsLoad();
}

const char* const* Dx7SynthEngine::getRandomizerNames() const {
    static const char* const names[] = {"Operator", "Envelope", "Indices", "Modul"};
    return names;
}

// The operators heard directly, for each algorithm. Bit 0 is the operator 6.
static const uint8_t dx7Carriers[32] = {
    0x28, 0x28, 0x24, 0x24, 0x2a, 0x2a, 0x28, 0x28, 0x28, 0x24, 0x24, 0x28, 0x28, 0x28, 0x28, 0x20,
    0x20, 0x20, 0x26, 0x34, 0x36, 0x2e, 0x36, 0x3e, 0x3e, 0x34, 0x34, 0x29, 0x3a, 0x39, 0x3e, 0x3f,
};

void Dx7SynthEngine::randomizePreset(int operatorRandom, int envelopeTypeRandom, int imRandom, int modulationRandom) {
    // Low and high value of R1 to R4 and L1 to L3. L4 is 0: the notes end.
    static const uint8_t envelopes[3][7][2] = {
        {{80, 99}, {35, 70}, {25, 50}, {40, 70}, {99, 99}, {60, 95}, {0, 30}},
        {{38, 60}, {20, 50}, {15, 40}, {25, 45}, {92, 99}, {80, 99}, {65, 95}},
        {{52, 99}, {20, 90}, {15, 80}, {30, 80}, {90, 99}, {40, 99}, {0, 99}},
    };
    uint8_t* program = program_[timbreNumber_];

    if (operatorRandom > 0) {
        program[134] = getRandomInt(32);
        program[155] = 0x3F;
    }
    const uint8_t carriers = dx7Carriers[program[134] & 0x1F];

    // op 0 is the operator 6.
    for (int op = 0; op < 6; op++) {
        uint8_t* params = program + op * 21;
        const bool carrier = (carriers & (1 << op)) != 0;

        if (operatorRandom > 0) {
            static const uint8_t lastRatio[2][3] = {{4, 7, 15}, {2, 2, 4}};
            static const uint8_t detunes[] = {1, 3, 7};
            params[17] = 0; // ratio, not fixed
            params[18] = getRandomInt(lastRatio[carrier ? 1 : 0][operatorRandom - 1] + 1);
            params[19] = operatorRandom == 3 && !carrier && getRandomInt(3) == 0 ? getRandomInt(100) : 0;
            const int detune = detunes[operatorRandom - 1];
            params[20] = 7 + getRandomBetween(-detune, detune);
        }

        if (envelopeTypeRandom > 0) {
            for (int i = 0; i < 7; i++) {
                const uint8_t* range = envelopes[envelopeTypeRandom - 1][i];
                params[i] = getRandomBetween(range[0], range[1]);
            }
            params[7] = 0;
        }

        // Another algorithm can make a carrier of a soft modulator.
        if (carrier && (operatorRandom > 0 || imRandom > 0)) {
            params[16] = 99 - 2 * (__builtin_popcount(carriers) - 1);
            params[9] = 0;
            params[10] = 0;
        } else if (imRandom > 0) {
            static const uint8_t levels[3][2] = {{40, 68}, {55, 80}, {68, 94}};
            params[16] = getRandomBetween(levels[imRandom - 1][0], levels[imRandom - 1][1]);
            params[15] = getRandomBetween(1, 1 + 2 * imRandom);
            // Less modulation on the high notes, against aliasing.
            params[8] = 39;
            params[9] = 0;
            params[10] = getRandomInt(30);
            params[12] = 0;
        }

        if (modulationRandom > 0) {
            params[14] = getRandomInt(4) < modulationRandom ? getRandomBetween(1, modulationRandom) : 0;
        }
    }

    if (imRandom > 0) {
        program[135] = getRandomBetween(imRandom - 1, 1 + 2 * imRandom);
    }

    if (modulationRandom > 0) {
        static const uint8_t pitchDepths[] = {10, 20, 50};
        static const uint8_t ampDepths[] = {20, 45, 80};
        program[137] = getRandomBetween(10, 35 + 10 * modulationRandom);
        program[138] = getRandomInt(60);
        program[139] = getRandomInt(pitchDepths[modulationRandom - 1] + 1);
        program[140] = getRandomInt(ampDepths[modulationRandom - 1] + 1);
        program[141] = getRandomInt(2);
        // Sample and hold is the last waveform, only at the highest value.
        program[142] = getRandomInt(modulationRandom == 1 ? 1 : (modulationRandom == 2 ? 5 : 6));
        program[143] = getRandomBetween(1, 1 + modulationRandom);
    }

    afterNewParamsLoad();
}

// 128-byte packed DX7 voice -> 155-byte program layout. The same unpacking the
// PFM3 patch importer uses; kept here so the DX7 engine does not depend on the
// PFM3 engine folder.
static void dx7PatchUnpack(const uint8_t* packed_patch, uint8_t* unpacked_patch) {
    const uint8_t* pp = packed_patch;
    uint8_t* up = unpacked_patch;
    int i, j;

    /* ugly because it used to be 68000 assembly... */
    for (i = 6; i > 0; i--) {
        for (j = 11; j > 0; j--) {
            *up++ = *pp++;
        } /* through rd */
        *up++ = (*pp) & 0x03;     /* lc */
        *up++ = (*pp++) >> 2;     /* rc */
        *up++ = (*pp) & 0x07;     /* rs */
        *(up + 6) = (*pp++) >> 3; /* pd */
        *up++ = (*pp) & 0x03;     /* ams */
        *up++ = (*pp++) >> 2;     /* kvs */
        *up++ = *pp++;            /* ol */
        *up++ = (*pp) & 0x01;     /* m */
        *up++ = (*pp++) >> 1;     /* fc */
        *up = *pp++;              /* ff */
        up += 2;
    } /* operator done */
    for (i = 9; i > 0; i--) {
        *up++ = *pp++;
    } /* through algorithm */
    *up++ = (*pp) & 0x07; /* feedback */
    *up++ = (*pp++) >> 3; /* oks */
    for (i = 4; i > 0; i--) {
        *up++ = *pp++;
    } /* through lamd */
    *up++ = (*pp) & 0x01;        /* lfo ks */
    *up++ = ((*pp) >> 1) & 0x07; /* lfo wave */
    *up++ = (*pp++) >> 4;        /* lfo pms */
    for (i = 11; i > 0; i--) {
        *up++ = *pp++;
    }
}

void Dx7SynthEngine::loadDx7Patch(const uint8_t* packedPatch) {
    uint8_t* packed = packedPatch_[timbreNumber_];
    uint8_t* program = program_[timbreNumber_];
    memcpy(packed, packedPatch, DX7_PACKED_PATCH_SIZE);
    dx7PatchUnpack(packed, program);
    // Dexed expects a 156th byte holding the operator on/off bitmask.
    program[155] = 0x3F;
    afterNewParamsLoad();
}

void Dx7SynthEngine::setController(SourceEnum source, float value) {
    dx7TimbreSetController(dx7State_, source, value);
}

void Dx7SynthEngine::setMatrixSource(SourceEnum source, float value) {
    dx7TimbreSetController(dx7State_, source, value);
}

uint32_t Dx7SynthEngine::getStorageMagic() const {
    return PRESET_DX7;
}

int Dx7SynthEngine::getStorageNameOffset(uint32_t magic) const {
    return 160;
}

const char* Dx7SynthEngine::getStorageDefaultName() const {
    return "DX7";
}

uint32_t Dx7SynthEngine::getStorageBlob(uint8_t* out, uint32_t maxSize, const TimbreSharedParams& shared) {
    memcpy(out, program_[timbreNumber_], DX7_PROGRAM_SIZE);
    memcpy(out + 160, shared.presetName, 13);
    memcpy(out + 176, &shared, sizeof(TimbreSharedParams));
    return 176 + sizeof(TimbreSharedParams);
}

bool Dx7SynthEngine::loadStorageBlob(const uint8_t* in, uint32_t size, uint32_t magic) {
    memcpy(program_[timbreNumber_], in, DX7_PROGRAM_SIZE);

    TimbreSharedParams shared;
    memcpy(&shared, in + 176, sizeof(TimbreSharedParams));
    timbre_->setSharedParams(shared);
    return true;
}
