/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "ByosEngine.h"

#include <math.h>
#include <string.h>

#include "PersistenceMagic.h"
#include "SynthState.h"
#include "Timbre.h"
#include "Voice.h"

ByosVoiceState ByosEngine::voiceStates_[MAX_NUMBER_OF_VOICES] __attribute__((section(".ram_d1")));

// Pitch-wheel range in semitones, both directions.
static constexpr float kPitchBendRange = 2.0f;

static float clampf(float value, float minValue, float maxValue) {
    if (value < minValue) {
        return minValue;
    }
    if (value > maxValue) {
        return maxValue;
    }
    return value;
}

ByosEngine::ByosEngine() : timbre_(nullptr), synthState_(nullptr), timbreNumber_(0) {
}

void ByosEngine::init(Timbre* timbre, SynthState* synthState) {
    timbre_ = timbre;
    synthState_ = synthState;
    timbreNumber_ = timbre->getTimbreNumber();

    initNewPreset();
    pitchBend_ = 0.0f;
    bendFactor_ = 1.0f;

    memset(voiceStates_, 0, sizeof(voiceStates_));
    for (int slot = 0; slot < MAX_NUMBER_OF_VOICES; slot++) {
        voiceStates_[slot].envStage = BYOS_ENV_IDLE;
    }
}

void ByosEngine::initNewPreset() {
    params_.pwm = 0.5f;
    params_.attack = 0.01f;
    params_.release = 0.3f;
    afterNewParamsLoad();
}

void ByosEngine::afterNewParamsLoad() {
}

void ByosEngine::patchMemoryChanged() {
}

uint8_t* ByosEngine::getPatchMemory() {
    return (uint8_t*)&params_;
}

void ByosEngine::bindVoice(Voice* voice) {
    voice->bindTimbre(timbre_);
    resetVoiceState(voice);
}

void ByosEngine::resetVoiceState(Voice* voice) {
    ByosVoiceState& state = voiceStates_[voice->slot()];
    state.phase = 0.0f;
    state.basePhaseInc = 0.0f;
    state.envLevel = 0.0f;
    state.envInc = 0.0f;
    state.velocityGain = 0.0f;
    state.envStage = BYOS_ENV_IDLE;
}

void ByosEngine::startVoice(Voice* voice, int note, int velocity, uint32_t index, float noteFrequency) {
    voice->resetVoiceState();

    ByosVoiceState& state = voiceStates_[voice->slot()];
    state.envLevel = 0.0f;
    state.envStage = BYOS_ENV_ATTACK;
    state.velocityGain = (float)velocity * (1.0f / 127.0f);
    if (params_.attack <= 0.0f) {
        state.envLevel = 1.0f;
        state.envStage = BYOS_ENV_SUSTAIN;
        state.envInc = 0.0f;
    } else {
        state.envInc = 1.0f / (params_.attack * PREENFM_FREQUENCY);
    }

    state.phase = 0.0f;
    state.basePhaseInc = noteFrequency * PREENFM_FREQUENCY_INVERSED;

    voice->note_ = (char)note;
    voice->midiVelocity_ = (char)velocity;
    voice->fxNoteTrigger_ = 1;
    voice->noteFrequency_ = noteFrequency;
    voice->velocity_ = state.velocityGain;
    voice->index_ = index;
    voice->startFxGain();
    voice->playing_ = true;
    voice->released_ = false;
    voice->isFullOfZero_ = false;
    voice->holdedByPedal_ = false;
}

void ByosEngine::releaseVoice(Voice* voice) {
    ByosVoiceState& state = voiceStates_[voice->slot()];
    if (params_.release <= 0.0f || state.envLevel <= 0.0f) {
        state.envLevel = 0.0f;
        state.envStage = BYOS_ENV_IDLE;
        state.envInc = 0.0f;
        voice->playing_ = false;
        voice->released_ = false;
        return;
    }
    state.envStage = BYOS_ENV_RELEASE;
    state.envInc = -state.envLevel / (params_.release * PREENFM_FREQUENCY);
    voice->released_ = true;
}

void ByosEngine::noteOn(char note, char velocity) {
    if (timbre_->maxVoices_ == 0) {
        return;
    }

    note &= 0x7f;

    int voiceToUse = timbre_->allocateVoice(note);
    if (voiceToUse == -1) {
        return;
    }
    timbre_->clearMpeMapping(voiceToUse);

    float noteFrequency = timbre_->mixerState_->instrumentState_[timbreNumber_].scaleFrequencies[(int)note];
    Voice* voice = timbre_->voices_[voiceToUse];
    startVoice(voice, note, velocity, timbre_->voiceIndex_++, noteFrequency);

    timbre_->lastPlayedNote_ = voiceToUse;
    if (note <= timbre_->lowerNote_ || timbre_->lowerNoteReleased_) {
        timbre_->lowerNote_ = note;
        timbre_->lowerNoteReleased_ = false;
        timbre_->lowerNoteFrequency_ = noteFrequency;
    }
}

void ByosEngine::noteOff(char note) {
    if (note == timbre_->lowerNote_) {
        timbre_->lowerNoteReleased_ = true;
    }

    for (int k = 0; k < (int)timbre_->numberOfVoices_; k++) {
        Voice* voice = timbre_->voices_[timbre_->voiceNumber_[k]];
        if (!voice->isPlaying()) {
            continue;
        }
        if (voice->getNote() == note) {
            if (timbre_->holdPedal_) {
                voice->setHoldedByPedal(true);
            } else {
                releaseVoice(voice);
            }
        }
    }
}

void ByosEngine::killVoice(Voice* voice) {
    voice->resetVoiceState();
    resetVoiceState(voice);
    voice->playing_ = false;
    voice->released_ = false;
}

void ByosEngine::noteOffVoice(Voice* voice) {
    releaseVoice(voice);
}

void ByosEngine::noteOffVoiceQuick(Voice* voice) {
    killVoice(voice);
}

void ByosEngine::noteOnMpe(uint8_t channel, uint8_t note, uint8_t velocity) {
    (void)channel;
    noteOn(note, velocity);
}

void ByosEngine::noteOffMpe(uint8_t channel, uint8_t note, uint8_t velocity) {
    (void)channel;
    (void)velocity;
    noteOff(note);
}

void ByosEngine::renderVoice(Voice* voice) {
    if (!voice->isPlaying()) {
        voice->emptyBuffer();
        return;
    }

    ByosVoiceState& state = voiceStates_[voice->slot()];
    float* out = voice->getSampleBlock();
    const float width = clampf(params_.pwm, 0.01f, 0.99f);
    // An asymmetric pulse has a DC offset; remove it so the note does not
    // shift the mix bus.
    const float dc = 2.0f * width - 1.0f;

    for (int k = 0; k < BLOCK_SIZE; k++) {
        if (state.envStage == BYOS_ENV_ATTACK) {
            state.envLevel += state.envInc;
            if (state.envLevel >= 1.0f) {
                state.envLevel = 1.0f;
                state.envStage = BYOS_ENV_SUSTAIN;
            }
        } else if (state.envStage == BYOS_ENV_RELEASE) {
            state.envLevel += state.envInc;
            if (state.envLevel <= 0.0f) {
                state.envLevel = 0.0f;
                state.envStage = BYOS_ENV_IDLE;
                voice->playing_ = false;
                voice->released_ = false;
            }
        }

        float sample = 0.0f;
        if (voice->playing_) {
            state.phase += state.basePhaseInc * bendFactor_;
            if (state.phase >= 1.0f) {
                state.phase -= 1.0f;
            }
            const float pulse = (state.phase < width) ? 1.0f : -1.0f;
            sample = (pulse - dc) * state.envLevel * state.velocityGain;
        }
        *out++ = sample;
        *out++ = sample;
    }
}

uint8_t ByosEngine::voicesNextBlock() {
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

void ByosEngine::engineParamChanged(int paramId, int context, float oldValue, float newValue) {
    (void)oldValue;
    (void)context;

    switch (paramId) {
    case BYOS_PARAM_PWM:
        params_.pwm = clampf(newValue, 0.0f, 1.0f);
        break;
    case BYOS_PARAM_ATTACK:
        params_.attack = clampf(newValue, 0.0f, 5.0f);
        break;
    case BYOS_PARAM_RELEASE:
        params_.release = clampf(newValue, 0.0f, 5.0f);
        break;
    default:
        break;
    }
}

float ByosEngine::getParamValue(int paramId, int context) const {
    (void)context;
    switch (paramId) {
    case BYOS_PARAM_PWM:
        return params_.pwm;
    case BYOS_PARAM_ATTACK:
        return params_.attack;
    case BYOS_PARAM_RELEASE:
        return params_.release;
    default:
        return 0.0f;
    }
}

bool ByosEngine::midiData(int timbre, const MidiData& data) {
    (void)timbre;
    if (data.type == MIDI_DATA_PITCHBEND) {
        pitchBend_ = ((int)data.nrpnValue - 8192) * (1.0f / 8192.0f);
        bendFactor_ = powf(2.0f, pitchBend_ * kPitchBendRange / 12.0f);
        return true;
    }
    if (data.type != MIDI_DATA_CC) {
        return false;
    }

    uint8_t cc = data.cc;
    uint8_t value = data.ccValue;
    int paramId;
    float newValue;

    switch (cc) {
    case BYOS_CC_PWM:
        paramId = BYOS_PARAM_PWM;
        newValue = (float)value * (1.0f / 127.0f);
        break;
    case BYOS_CC_ATTACK:
        paramId = BYOS_PARAM_ATTACK;
        newValue = (float)value * (5.0f / 127.0f);
        break;
    case BYOS_CC_RELEASE:
        paramId = BYOS_PARAM_RELEASE;
        newValue = (float)value * (5.0f / 127.0f);
        break;
    default:
        return false;
    }

    float oldValue = getParamValue(paramId, 0);
    if (oldValue != newValue) {
        synthState_->propagateNewEngineParamValueFromExternal(timbreNumber_, paramId, 0, oldValue, newValue);
    }
    return true;
}

bool ByosEngine::midiParamFeedback(int paramId, int context, float newValue, struct MidiParamMessage& out) const {
    (void)context;
    int cc;
    int ccValue;

    switch (paramId) {
    case BYOS_PARAM_PWM:
        cc = BYOS_CC_PWM;
        ccValue = (int)(newValue * 127.0f + 0.5f);
        break;
    case BYOS_PARAM_ATTACK:
        cc = BYOS_CC_ATTACK;
        ccValue = (int)(newValue * 127.0f / 5.0f + 0.5f);
        break;
    case BYOS_PARAM_RELEASE:
        cc = BYOS_CC_RELEASE;
        ccValue = (int)(newValue * 127.0f / 5.0f + 0.5f);
        break;
    default:
        return false;
    }

    if (ccValue < 0) {
        ccValue = 0;
    } else if (ccValue > 127) {
        ccValue = 127;
    }

    out.isNrpn = false;
    out.cc = (uint8_t)cc;
    out.ccValue = (uint8_t)ccValue;
    return true;
}

uint32_t ByosEngine::getStorageMagic() const {
    return BYOS_PRESET_MAGIC;
}

int ByosEngine::getStorageNameOffset(uint32_t magic) const {
    return magic == BYOS_PRESET_MAGIC ? (int)sizeof(ByosParams) : -1;
}

const char* ByosEngine::getStorageDefaultName() const {
    return "BYOS";
}

uint32_t ByosEngine::getStorageBlob(uint8_t* out, uint32_t maxSize, const TimbreSharedParams& shared) {
    const uint32_t nameOffset = sizeof(ByosParams);
    const uint32_t sharedOffset = nameOffset + 16;
    if (maxSize < sharedOffset + sizeof(TimbreSharedParams)) {
        return 0;
    }
    memcpy(out, &params_, sizeof(ByosParams));
    memcpy(out + nameOffset, shared.presetName, 13);
    memcpy(out + sharedOffset, &shared, sizeof(TimbreSharedParams));
    return sharedOffset + sizeof(TimbreSharedParams);
}

bool ByosEngine::loadStorageBlob(const uint8_t* in, uint32_t size, uint32_t magic) {
    (void)magic;

    const uint32_t nameOffset = sizeof(ByosParams);
    const uint32_t sharedOffset = nameOffset + 16;
    if (size < sharedOffset + sizeof(TimbreSharedParams)) {
        return false;
    }

    memcpy(&params_, in, sizeof(ByosParams));
    TimbreSharedParams shared;
    memcpy(&shared, in + sharedOffset, sizeof(shared));
    timbre_->setSharedParams(shared);
    return true;
}
