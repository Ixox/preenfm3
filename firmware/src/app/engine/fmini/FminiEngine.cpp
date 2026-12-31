/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "FminiEngine.h"

#include "FminiStorage.h"

#include <string.h>

#include "PersistenceMagic.h"
#include "SynthState.h"
#include "Timbre.h"
#include "Voice.h"

// One int32 voice sample -> float. The Felucca engine sums Q15-ish int32 and
// peaks near 30000 for a loud patch; halving here keeps a single voice near a
// PFM3 voice and leaves headroom for chords.
static constexpr float FMINI_OUTPUT_SCALE = 1.0f / 65536.0f;

enum FminiControlChange {
    FMINI_CC_CUTOFF = 74,
    FMINI_CC_RESONANCE = 71,
    FMINI_CC_ATTACK = 73,
    FMINI_CC_RELEASE = 72,
};

FminiEngine::FminiEngine() : timbre_(nullptr), synthState_(nullptr), timbreNumber_(0), track_(nullptr) {
    memset(&params_, 0, sizeof(params_));
}

void FminiEngine::init(Timbre* timbre, SynthState* synthState) {
    timbre_ = timbre;
    synthState_ = synthState;
    timbreNumber_ = timbre->getTimbreNumber();
    track_ = fminiTrack(timbreNumber_);

    initNewPreset();
}

void FminiEngine::initNewPreset() {
    fminiDefaultParams(params_);
    afterNewParamsLoad();
}

void FminiEngine::applyParams() {
    if (track_ != nullptr) {
        fminiSetParams(track_, (const int16_t*)&params_);
    }
}

void FminiEngine::afterNewParamsLoad() {
    applyParams();
}

void FminiEngine::patchMemoryChanged() {
    applyParams();
}

uint8_t* FminiEngine::getPatchMemory() {
    return (uint8_t*)&params_;
}

void FminiEngine::bindVoice(Voice* voice) {
    voice->bindTimbre(timbre_);
    if (track_ != nullptr) {
        fminiKillVoice(track_, voice->slot());
    }
}

void FminiEngine::noteOn(char note, char velocity) {
    if (timbre_->maxVoices_ == 0 || track_ == nullptr) {
        return;
    }

    note &= 0x7f;

    int voiceToUse = timbre_->allocateVoice(note);
    if (voiceToUse == -1) {
        return;
    }
    timbre_->clearMpeMapping(voiceToUse);

    Voice* voice = timbre_->voices_[voiceToUse];
    voice->resetVoiceState();
    voice->note_ = (char)note;
    voice->startFxGain();
    voice->playing_ = true;
    voice->released_ = false;

    fminiNoteOn(track_, voice->slot(), (int)note, (int)(velocity & 0x7f));

    timbre_->lastPlayedNote_ = voiceToUse;
    if (note <= timbre_->lowerNote_ || timbre_->lowerNoteReleased_) {
        timbre_->lowerNote_ = note;
        timbre_->lowerNoteReleased_ = false;
        timbre_->lowerNoteFrequency_ = diatonicScaleFrequency[(int)note];
    }
}

void FminiEngine::releaseVoice(Voice* voice) {
    voice->released_ = true;
    if (track_ != nullptr) {
        fminiNoteOff(track_, voice->slot());
    }
}

void FminiEngine::noteOff(char note) {
    if (note == timbre_->lowerNote_) {
        timbre_->lowerNoteReleased_ = true;
    }

    for (int k = 0; k < (int)timbre_->numberOfVoices_; k++) {
        Voice* voice = timbre_->voices_[timbre_->voiceNumber_[k]];
        if (!voice->isPlaying() || voice->getNote() != note) {
            continue;
        }
        if (timbre_->holdPedal_) {
            voice->setHoldedByPedal(true);
        } else {
            releaseVoice(voice);
        }
    }
}

void FminiEngine::killVoice(Voice* voice) {
    voice->resetVoiceState();
    voice->playing_ = false;
    voice->released_ = false;
    if (track_ != nullptr) {
        fminiKillVoice(track_, voice->slot());
    }
}

void FminiEngine::noteOffVoice(Voice* voice) {
    releaseVoice(voice);
}

void FminiEngine::noteOffVoiceQuick(Voice* voice) {
    killVoice(voice);
}

void FminiEngine::renderVoice(Voice* voice) {
    if (!voice->isPlaying() || track_ == nullptr) {
        voice->emptyBuffer();
        return;
    }

    int32_t scratch[BLOCK_SIZE];
    int alive = fminiRenderVoice(track_, voice->slot(), scratch, BLOCK_SIZE);

    float* out = voice->getSampleBlock();
    voice->isFullOfZero_ = false;
    for (int k = 0; k < BLOCK_SIZE; k++) {
        float s = (float)scratch[k] * FMINI_OUTPUT_SCALE;
        *out++ = s;
        *out++ = s;
    }

    if (!alive) {
        voice->playing_ = false;
        voice->released_ = false;
    }
}

uint8_t FminiEngine::voicesNextBlock() {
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

void FminiEngine::noteOnMpe(uint8_t channel, uint8_t note, uint8_t velocity) {
    (void)channel;
    noteOn((char)note, (char)velocity);
}

void FminiEngine::noteOffMpe(uint8_t channel, uint8_t note, uint8_t velocity) {
    (void)channel;
    (void)velocity;
    noteOff((char)note);
}

void FminiEngine::engineParamChanged(int paramId, int context, float oldValue, float newValue) {
    (void)oldValue;
    (void)context;
    if (paramId < 0 || paramId >= FMINI_P_COUNT) {
        return;
    }
    ((int16_t*)&params_)[paramId] = (int16_t)(newValue + (newValue < 0 ? -0.5f : 0.5f));
    applyParams();
}

bool FminiEngine::midiData(int timbre, const MidiData& data) {
    (void)timbre;
    if (data.type != MIDI_DATA_CC) {
        return false;
    }

    int paramId;
    switch (data.cc) {
    case FMINI_CC_CUTOFF:
        paramId = FMINI_P_CUT;
        break;
    case FMINI_CC_RESONANCE:
        paramId = FMINI_P_RES;
        break;
    case FMINI_CC_ATTACK:
        paramId = FMINI_P_ATK;
        break;
    case FMINI_CC_RELEASE:
        paramId = FMINI_P_REL;
        break;
    default:
        return false;
    }

    const float newValue = (float)((data.ccValue * 127 + 63) / 127);
    const float oldValue = (float)((const int16_t*)&params_)[paramId];
    if (oldValue != newValue) {
        synthState_->propagateNewEngineParamValueFromExternal(timbreNumber_, paramId, 0, oldValue, newValue);
    }
    return true;
}

bool FminiEngine::midiParamFeedback(int paramId, int context, float newValue, struct MidiParamMessage& out) const {
    (void)context;
    int cc;
    switch (paramId) {
    case FMINI_P_CUT:
        cc = FMINI_CC_CUTOFF;
        break;
    case FMINI_P_RES:
        cc = FMINI_CC_RESONANCE;
        break;
    case FMINI_P_ATK:
        cc = FMINI_CC_ATTACK;
        break;
    case FMINI_P_REL:
        cc = FMINI_CC_RELEASE;
        break;
    default:
        return false;
    }

    int ccValue = (int)(newValue * 127.0f / 127.0f + 0.5f);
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

uint32_t FminiEngine::getStorageMagic() const {
    return FMINI_PRESET_MAGIC;
}

int FminiEngine::getStorageNameOffset(uint32_t magic) const {
    return magic == FMINI_PRESET_MAGIC ? (int)sizeof(FminiParams) : -1;
}

const char* FminiEngine::getStorageDefaultName() const {
    return "FMini";
}

uint32_t FminiEngine::getStorageBlob(uint8_t* out, uint32_t maxSize, const TimbreSharedParams& shared) {
    return fminiBuildStorageBlob(out, maxSize, params_, shared);
}

bool FminiEngine::loadStorageBlob(const uint8_t* in, uint32_t size, uint32_t magic) {
    if (magic != FMINI_PRESET_MAGIC) {
        return false;
    }

    const uint32_t nameOffset = sizeof(FminiParams);
    const uint32_t sharedOffset = nameOffset + 16;
    if (size < sharedOffset + sizeof(TimbreSharedParams)) {
        return false;
    }

    memcpy(&params_, in, sizeof(FminiParams));
    TimbreSharedParams shared;
    memcpy(&shared, in + sharedOffset, sizeof(shared));
    timbre_->setSharedParams(shared);
    applyParams();
    return true;
}
