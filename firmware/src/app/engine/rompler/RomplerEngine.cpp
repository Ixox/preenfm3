/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "RomplerEngine.h"

#include <math.h>
#include <string.h>

#include "RomplerSample.h"
#include "SynthEngineFactory.h"
#include "Timbre.h"
#include "Voice.h"

// Single-timbre ownership: the last timbre to play a note owns the engine.
static int romplerOwnerTimbre = -1;

RomplerEngine::RomplerEngine()
    : timbre_(nullptr), synthState_(nullptr), timbreNumber_(0), carrier_(nullptr), phase_(0.0f), envStage_(ENV_IDLE), envLevel_(0.0f),
      attackInc_(1.0f), releaseInc_(1.0f) {
    memset(&params_, 0, sizeof(params_));
    params_.rootNote = 69; // A4: note A4 plays 440 Hz
    params_.level = 100;
    params_.attack = 0;   // instant
    params_.release = 20; // short fade so note-off is click-free
    params_.loopMode = ROMPLER_LOOP_FORWARD;
    params_.start = 0;
    params_.end = 127;
}

void RomplerEngine::init(Timbre* timbre, SynthState* synthState) {
    timbre_ = timbre;
    synthState_ = synthState;
    timbreNumber_ = timbre->getTimbreNumber();
    carrier_ = nullptr;
    phase_ = 0.0f;
    envStage_ = ENV_IDLE;
    envLevel_ = 0.0f;

    memset(&params_, 0, sizeof(params_));
    params_.rootNote = 69;
    params_.level = 100;
    params_.attack = 0;
    params_.release = 20;
    params_.loopMode = ROMPLER_LOOP_FORWARD;
    params_.start = 0;
    params_.end = 127;

    // Force the shared sample state to initialise before the audio ISR uses it.
    romplerSample();
}

void RomplerEngine::applyParams() {
    // Phase 1: nothing to push into a DSP; params are read at render time.
}

void RomplerEngine::afterNewParamsLoad() {
    applyParams();
}

void RomplerEngine::stopCarrier() {
    if (carrier_ != nullptr) {
        carrier_->playing_ = false;
        carrier_->released_ = false;
        carrier_->emptyBuffer();
    }
    carrier_ = nullptr;
    envStage_ = ENV_IDLE;
    envLevel_ = 0.0f;
}

void RomplerEngine::startEnvelope() {
    envLevel_ = 0.0f;
    // Attack 0..127 -> 0..~2 s. Square the value for a nicer feel.
    const float attackSec = ((float)params_.attack / 127.0f) * ((float)params_.attack / 127.0f) * 2.0f;
    const float attackSamples = attackSec * PREENFM_FREQUENCY;
    attackInc_ = attackSamples >= 1.0f ? (1.0f / attackSamples) : 1.0f;
    envStage_ = ENV_ATTACK;
}

void RomplerEngine::releaseEnvelope() {
    if (envStage_ == ENV_IDLE || envStage_ == ENV_RELEASE) {
        return;
    }
    const float releaseSec = ((float)params_.release / 127.0f) * ((float)params_.release / 127.0f) * 2.0f;
    const float releaseSamples = releaseSec * PREENFM_FREQUENCY;
    releaseInc_ = releaseSamples >= 1.0f ? (envLevel_ / releaseSamples) : envLevel_;
    if (releaseInc_ <= 0.0f) {
        releaseInc_ = envLevel_ > 0.0f ? envLevel_ : 1.0f;
    }
    envStage_ = ENV_RELEASE;
}

void RomplerEngine::bindVoice(Voice* voice) {
    carrier_ = voice;
    voice->bindTimbre(timbre_);
    voice->playing_ = true;
    voice->released_ = false;
    phase_ = 0.0f;
    startEnvelope();
}

void RomplerEngine::noteOn(char note, char velocity) {
    if (timbre_->maxVoices_ == 0) {
        return;
    }

    // Last-played timbre takes ownership; silence the previous owner.
    if (romplerOwnerTimbre != timbreNumber_) {
        if (romplerOwnerTimbre >= 0) {
            SynthEngine* prev = SynthEngineFactory::get(SYNTH_ENGINE_ROM, romplerOwnerTimbre);
            if (prev != nullptr && prev != this) {
                static_cast<RomplerEngine*>(prev)->stopCarrier();
            }
        }
        romplerOwnerTimbre = timbreNumber_;
    }

    const int voiceIndex = timbre_->allocateVoice(note & 0x7f);
    if (voiceIndex == -1) {
        return;
    }

    carrier_ = timbre_->voices_[voiceIndex];
    carrier_->note_ = (char)(note & 0x7f);
    carrier_->midiVelocity_ = (char)(velocity & 0x7f);
    carrier_->playing_ = true;
    carrier_->released_ = false;
    phase_ = 0.0f;
    startEnvelope();
}

void RomplerEngine::noteOff(char note) {
    (void)note;
    if (carrier_ != nullptr) {
        carrier_->released_ = true;
        releaseEnvelope();
    }
}

void RomplerEngine::killVoice(Voice* voice) {
    if (voice == carrier_) {
        carrier_ = nullptr;
    }
    voice->playing_ = false;
    voice->released_ = false;
    voice->emptyBuffer();
}

void RomplerEngine::noteOffVoice(Voice* voice) {
    voice->released_ = true;
    if (voice == carrier_) {
        releaseEnvelope();
    }
}

void RomplerEngine::noteOffVoiceQuick(Voice* voice) {
    voice->released_ = true;
    if (voice == carrier_) {
        releaseEnvelope();
    }
}

uint8_t RomplerEngine::voicesNextBlock() {
    if (carrier_ == nullptr) {
        return 0;
    }

    RomplerSample& sample = romplerSample();
    if (!sample.loaded || sample.frames == 0) {
        // No sample loaded: the ROM engine is silent (that is expected).
        carrier_->playing_ = false;
        carrier_->released_ = false;
        carrier_->emptyBuffer();
        carrier_ = nullptr;
        envStage_ = ENV_IDLE;
        envLevel_ = 0.0f;
        return 0;
    }

    const int note = carrier_->note_;
    const float semitones = (float)(note - (int)params_.rootNote);
    const float pitch = powf(2.0f, semitones / 12.0f);

    // Read increment in source frames per output frame.
    float increment = ((float)sample.sampleRate / PREENFM_FREQUENCY) * pitch;
    float playStart = (float)((uint32_t)params_.start * sample.frames / 127u);
    float playEnd = (float)((uint32_t)params_.end * sample.frames / 127u);
    if (playEnd <= playStart) {
        playEnd = playStart + 1.0f;
    }
    if (playEnd > (float)sample.frames) {
        playEnd = (float)sample.frames;
    }
    // Clamp immediately when start/end move under the play head.
    if (phase_ < playStart || phase_ >= playEnd) {
        phase_ = playStart;
    }
    const float loopLen = playEnd - playStart;

    const bool loop = (params_.loopMode == ROMPLER_LOOP_FORWARD);
    const float amp = (float)params_.level / 127.0f;

    float* out = carrier_->getSampleBlock();
    // We are about to write real samples: clear the "all zeros" flag so a later
    // emptyBuffer() actually zeroes the block (it is a no-op otherwise).
    carrier_->isFullOfZero_ = false;
    bool finished = false;
    for (int o = 0; o < BLOCK_SIZE; o++) {
        if (finished) {
            // One-shot ended earlier in this block: output silence.
            *out++ = 0.0f;
            *out++ = 0.0f;
            continue;
        }
        // Advance the attack / release envelope.
        if (envStage_ == ENV_ATTACK) {
            envLevel_ += attackInc_;
            if (envLevel_ >= 1.0f) {
                envLevel_ = 1.0f;
                envStage_ = ENV_SUSTAIN;
            }
        } else if (envStage_ == ENV_RELEASE) {
            envLevel_ -= releaseInc_;
            if (envLevel_ <= 0.0f) {
                envLevel_ = 0.0f;
                envStage_ = ENV_IDLE;
            }
        }

        const uint32_t i = (uint32_t)phase_;
        const float f = phase_ - (float)i;

        float s0;
        float s1;
        uint32_t i0 = i;
        uint32_t i1 = i + 1;
        const uint32_t endFrame = (uint32_t)playEnd;
        const uint32_t startFrame = (uint32_t)playStart;
        if (i0 >= endFrame) {
            i0 = endFrame - 1;
        }
        if (i1 >= endFrame) {
            i1 = loop ? startFrame : (endFrame - 1);
        }
        int16_t v0 = 0;
        int16_t v1 = 0;
        // Underrun: if a frame is not buffered yet, output silence for it.
        if (!romplerReadFrame(i0, v0)) {
            v0 = 0;
        }
        if (!romplerReadFrame(i1, v1)) {
            v1 = 0;
        }
        s0 = (float)v0 * (1.0f / 32768.0f);
        s1 = (float)v1 * (1.0f / 32768.0f);
        const float s = (s0 + (s1 - s0) * f) * amp * envLevel_;
        *out++ = s; // left
        *out++ = s; // right

        phase_ += increment;
        if (phase_ >= playEnd) {
            if (loop) {
                phase_ -= loopLen;
            } else {
                phase_ = playEnd;
                finished = true;
            }
        }
    }

    // Let the main loop know where the audio head is so it can refill.
    sample.playFrame = (uint32_t)phase_;

    if (finished) {
        envStage_ = ENV_IDLE;
    }

    if (envStage_ == ENV_IDLE) {
        carrier_->playing_ = false;
        carrier_->released_ = false;
        carrier_->emptyBuffer();
        carrier_ = nullptr;
        return 0;
    }

    carrier_->fxAfterBlock(0.0f, 0.0f, 0.0f);
    return 1;
}

void RomplerEngine::noteOnMpe(uint8_t channel, uint8_t note, uint8_t velocity) {
    (void)channel;
    (void)note;
    (void)velocity;
}

void RomplerEngine::noteOffMpe(uint8_t channel, uint8_t note, uint8_t velocity) {
    (void)channel;
    (void)note;
    (void)velocity;
}

void RomplerEngine::mainLoopTask() {
    // Only the owning (currently playing) timbre drives the shared stream.
    if (timbreNumber_ == romplerOwnerTimbre && carrier_ != nullptr) {
        romplerStreamTask();
    }
}

void RomplerEngine::engineParamChanged(int paramId, int context, float oldValue, float newValue) {
    (void)oldValue;
    (void)context;
    int v = (int)(newValue + 0.5f);
    if (v < 0) {
        v = 0;
    } else if (v > 127) {
        v = 127;
    }
    switch (paramId) {
    case 0:
        params_.rootNote = (uint8_t)v;
        break;
    case 1:
        params_.level = (uint8_t)v;
        break;
    case 2:
        params_.attack = (uint8_t)v;
        break;
    case 3:
        params_.release = (uint8_t)v;
        break;
    case 4:
        params_.loopMode = (uint8_t)(v != 0 ? ROMPLER_LOOP_FORWARD : ROMPLER_LOOP_ONESHOT);
        break;
    case 5:
        params_.start = (uint8_t)v;
        if (params_.start >= params_.end) {
            params_.end = (uint8_t)(params_.start < 127 ? params_.start + 1 : 127);
        }
        break;
    case 6:
        params_.end = (uint8_t)v;
        if (params_.end <= params_.start) {
            params_.start = (uint8_t)(params_.end > 0 ? params_.end - 1 : 0);
        }
        break;
    default:
        break;
    }
}

uint8_t* RomplerEngine::getPatchMemory() {
    return (uint8_t*)&params_;
}

void RomplerEngine::patchMemoryChanged() {
}

uint32_t RomplerEngine::getStorageMagic() const {
    return ROMPLER_PRESET_MAGIC;
}

int RomplerEngine::getStorageNameOffset(uint32_t magic) const {
    return magic == ROMPLER_PRESET_MAGIC ? (int)sizeof(RomplerParams) : -1;
}

const char* RomplerEngine::getStorageDefaultName() const {
    return "ROM";
}

uint32_t RomplerEngine::getStorageBlob(uint8_t* out, uint32_t maxSize, const TimbreSharedParams& shared) {
    const uint32_t nameOffset = sizeof(RomplerParams);
    const uint32_t sharedOffset = nameOffset + 16;
    if (maxSize < sharedOffset + sizeof(TimbreSharedParams)) {
        return 0;
    }
    memcpy(out, &params_, sizeof(RomplerParams));
    memcpy(out + nameOffset, shared.presetName, 13);
    memcpy(out + sharedOffset, &shared, sizeof(TimbreSharedParams));
    return sharedOffset + sizeof(TimbreSharedParams);
}

bool RomplerEngine::loadStorageBlob(const uint8_t* in, uint32_t size, uint32_t magic) {
    if (magic != ROMPLER_PRESET_MAGIC) {
        return false;
    }

    const uint32_t nameOffset = sizeof(RomplerParams);
    const uint32_t sharedOffset = nameOffset + 16;
    if (size < sharedOffset + sizeof(TimbreSharedParams)) {
        return false;
    }

    memcpy(&params_, in, sizeof(RomplerParams));
    TimbreSharedParams shared;
    memcpy(&shared, in + sharedOffset, sizeof(shared));
    timbre_->setSharedParams(shared);
    afterNewParamsLoad();
    return true;
}
