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

#include "stm32h7xx_hal.h"

#include "RomplerSample.h"
#include "SynthEngineFactory.h"
#include "Timbre.h"
#include "Voice.h"

// Single-timbre ownership: the last timbre to play a note owns the engine.
static int romplerOwnerTimbre = -1;

RomplerEngine::RomplerEngine() : timbre_(nullptr), synthState_(nullptr), timbreNumber_(0), activeStart_(0) {
    memset(&params_, 0, sizeof(params_));
    params_.rootNote = 69; // A4: note A4 plays 440 Hz
    params_.level = 100;
    params_.attack = 0;   // instant
    params_.release = 20; // short fade so note-off is click-free
    params_.loopMode = ROMPLER_LOOP_FORWARD;
    params_.start = 0;
    params_.end = 127;
    for (int i = 0; i < ROMPLER_MAX_VOICES; i++) {
        voices_[i] = RomplerVoice();
    }
}

void RomplerEngine::init(Timbre* timbre, SynthState* synthState) {
    timbre_ = timbre;
    synthState_ = synthState;
    timbreNumber_ = timbre->getTimbreNumber();
    for (int i = 0; i < ROMPLER_MAX_VOICES; i++) {
        voices_[i] = RomplerVoice();
    }

    memset(&params_, 0, sizeof(params_));
    params_.rootNote = 69;
    params_.level = 100;
    params_.attack = 0;
    params_.release = 20;
    params_.loopMode = ROMPLER_LOOP_FORWARD;
    params_.start = 0;
    params_.end = 127;
    activeStart_ = 0;

    // Force the shared sample state to initialise before the audio ISR uses it.
    romplerSample();
}

void RomplerEngine::applyParams() {
    // Phase 1: nothing to push into a DSP; params are read at render time.
}

void RomplerEngine::afterNewParamsLoad() {
    applyParams();
    // A preset load replaces params_ (including start). Adopt it immediately:
    // latch the active start and refresh the preload window to match.
    activeStart_ = params_.start;
    RomplerSample& sample = romplerSample();
    if (sample.loaded && sample.frames > 0) {
        uint32_t startFrame = (uint32_t)params_.start * sample.frames / 127u;
        romplerMarkPreloadDirty(startFrame, HAL_GetTick());
    }
}

int RomplerEngine::entryForVoice(Voice* voice) const {
    for (int i = 0; i < ROMPLER_MAX_VOICES; i++) {
        if (voices_[i].voice == voice) {
            return i;
        }
    }
    return -1;
}

int RomplerEngine::freeEntry() const {
    for (int i = 0; i < ROMPLER_MAX_VOICES; i++) {
        if (voices_[i].voice == nullptr) {
            return i;
        }
    }
    return -1;
}

void RomplerEngine::releaseEntry(int i) {
    RomplerVoice& rv = voices_[i];
    if (rv.voice != nullptr) {
        rv.voice->playing_ = false;
        rv.voice->released_ = false;
        rv.voice->emptyBuffer();
    }
    if (rv.stream >= 0) {
        romplerVoiceRelease(rv.stream);
    }
    rv = RomplerVoice();
}

void RomplerEngine::startEnvelope(int i) {
    RomplerVoice& rv = voices_[i];
    rv.envLevel = 0.0f;
    // Attack 0..127 -> 0..~2 s. Square the value for a nicer feel.
    const float attackSec = ((float)params_.attack / 127.0f) * ((float)params_.attack / 127.0f) * 2.0f;
    const float attackSamples = attackSec * PREENFM_FREQUENCY;
    rv.attackInc = attackSamples >= 1.0f ? (1.0f / attackSamples) : 1.0f;
    rv.envStage = ENV_ATTACK;
}

void RomplerEngine::releaseEnvelope(int i) {
    RomplerVoice& rv = voices_[i];
    if (rv.envStage == ENV_IDLE || rv.envStage == ENV_RELEASE) {
        return;
    }
    const float releaseSec = ((float)params_.release / 127.0f) * ((float)params_.release / 127.0f) * 2.0f;
    const float releaseSamples = releaseSec * PREENFM_FREQUENCY;
    rv.releaseInc = releaseSamples >= 1.0f ? (rv.envLevel / releaseSamples) : rv.envLevel;
    if (rv.releaseInc <= 0.0f) {
        rv.releaseInc = rv.envLevel > 0.0f ? rv.envLevel : 1.0f;
    }
    rv.envStage = ENV_RELEASE;
}

void RomplerEngine::bindVoice(Voice* voice) {
    voice->bindTimbre(timbre_);
    voice->playing_ = true;
    voice->released_ = false;
    // Reserve an entry so noteOn() has somewhere to put this voice.
    int i = entryForVoice(voice);
    if (i < 0) {
        i = freeEntry();
    }
    if (i >= 0) {
        voices_[i].voice = voice;
    }
}

void RomplerEngine::noteOn(char note, char velocity) {
    if (timbre_->maxVoices_ == 0) {
        return;
    }

    // Only play within one octave of the root note; beyond that the linear
    // interpolator would alias badly, so stay silent.
    const int semitonesFromRoot = (int)(note & 0x7f) - (int)params_.rootNote;
    if (semitonesFromRoot < -12 || semitonesFromRoot > 12) {
        return;
    }

    // Last-played timbre takes ownership; silence the previous owner.
    if (romplerOwnerTimbre != timbreNumber_) {
        if (romplerOwnerTimbre >= 0) {
            SynthEngine* prev = SynthEngineFactory::get(SYNTH_ENGINE_ROMP, romplerOwnerTimbre);
            if (prev != nullptr && prev != this) {
                RomplerEngine* prevRom = static_cast<RomplerEngine*>(prev);
                for (int i = 0; i < ROMPLER_MAX_VOICES; i++) {
                    if (prevRom->voices_[i].voice != nullptr) {
                        prevRom->releaseEntry(i);
                    }
                }
            }
        }
        romplerOwnerTimbre = timbreNumber_;
    }

    const int voiceIndex = timbre_->allocateVoice(note & 0x7f);
    if (voiceIndex == -1) {
        return;
    }
    Voice* carrier = timbre_->voices_[voiceIndex];

    int i = entryForVoice(carrier);
    if (i < 0) {
        i = freeEntry();
        if (i < 0) {
            return;
        }
        voices_[i].voice = carrier;
    }
    RomplerVoice& rv = voices_[i];

    carrier->note_ = (char)(note & 0x7f);
    carrier->midiVelocity_ = (char)(velocity & 0x7f);
    carrier->playing_ = true;
    carrier->released_ = false;

    // (Re)acquire a stream slot and start from the sample's start frame.
    if (rv.stream >= 0) {
        romplerVoiceRelease(rv.stream);
        rv.stream = -1;
    }
    rv.stream = romplerVoiceAcquire();
    rv.phase = 0.0f;

    RomplerSample& sample = romplerSample();
    if (sample.loaded && sample.frames > 0) {
        uint32_t startFrame = (uint32_t)activeStart_ * sample.frames / 127u;
        rv.phase = (float)startFrame;
        romplerVoiceReset(rv.stream, startFrame);
    }

    startEnvelope(i);
}

void RomplerEngine::noteOff(char note) {
    for (int i = 0; i < ROMPLER_MAX_VOICES; i++) {
        RomplerVoice& rv = voices_[i];
        if (rv.voice != nullptr && rv.voice->playing_ && rv.voice->note_ == note) {
            rv.voice->released_ = true;
            releaseEnvelope(i);
        }
    }
}

void RomplerEngine::killVoice(Voice* voice) {
    int i = entryForVoice(voice);
    if (i >= 0) {
        releaseEntry(i);
    } else {
        voice->playing_ = false;
        voice->released_ = false;
        voice->emptyBuffer();
    }
}

void RomplerEngine::noteOffVoice(Voice* voice) {
    voice->released_ = true;
    int i = entryForVoice(voice);
    if (i >= 0) {
        releaseEnvelope(i);
    }
}

void RomplerEngine::noteOffVoiceQuick(Voice* voice) {
    voice->released_ = true;
    int i = entryForVoice(voice);
    if (i >= 0) {
        releaseEnvelope(i);
    }
}

uint8_t RomplerEngine::voicesNextBlock() {
    RomplerSample& sample = romplerSample();
    const bool sampleReady = sample.loaded && sample.frames > 0;
    const bool loop = (params_.loopMode == ROMPLER_LOOP_FORWARD);
    const float amp = (float)params_.level / 127.0f;

    uint8_t playing = 0;
    for (int vi = 0; vi < ROMPLER_MAX_VOICES; vi++) {
        RomplerVoice& rv = voices_[vi];
        Voice* voice = rv.voice;
        if (voice == nullptr) {
            continue;
        }
        if (!voice->playing_) {
            releaseEntry(vi);
            continue;
        }
        if (!sampleReady) {
            // No sample loaded: the ROM engine is silent (that is expected).
            releaseEntry(vi);
            continue;
        }

        const int note = voice->note_;
        const float semitones = (float)(note - (int)params_.rootNote);
        const float pitch = powf(2.0f, semitones / 12.0f);

        // Read increment in source frames per output frame.
        float increment = ((float)sample.sampleRate / PREENFM_FREQUENCY) * pitch;
        float playStart = (float)((uint32_t)activeStart_ * sample.frames / 127u);
        float playEnd = (float)((uint32_t)params_.end * sample.frames / 127u);
        if (playEnd <= playStart) {
            playEnd = playStart + 1.0f;
        }
        if (playEnd > (float)sample.frames) {
            playEnd = (float)sample.frames;
        }
        // One-shot: keep reading past the end marker into the real tail of the
        // sample, so the release envelope has data to fade. A loop never leaves
        // its region, so it keeps using the marker.
        const uint32_t dataEnd = loop ? (uint32_t)playEnd : sample.frames;

        // Clamp immediately when start/end move under the play head.
        if (rv.phase < playStart || rv.phase >= (float)dataEnd) {
            rv.phase = playStart;
            // Start/end edit moved the head: the stream window must re-anchor.
            // Mark a seek so the refill (and the pressure gauge) treat this as
            // intentional rather than a dropout.
            if (rv.stream >= 0) {
                sample.voice[rv.stream].seekPending = true;
            }
        }
        const float loopLen = playEnd - playStart;

        float* out = voice->getSampleBlock();
        // We are about to write real samples: clear the "all zeros" flag so a
        // later emptyBuffer() actually zeroes the block (no-op otherwise).
        voice->isFullOfZero_ = false;
        bool finished = false;
        for (int o = 0; o < BLOCK_SIZE; o++) {
            if (finished) {
                // One-shot ended earlier in this block: output silence.
                *out++ = 0.0f;
                *out++ = 0.0f;
                continue;
            }
            // Advance the attack / release envelope.
            if (rv.envStage == ENV_ATTACK) {
                rv.envLevel += rv.attackInc;
                if (rv.envLevel >= 1.0f) {
                    rv.envLevel = 1.0f;
                    rv.envStage = ENV_SUSTAIN;
                }
            } else if (rv.envStage == ENV_RELEASE) {
                rv.envLevel -= rv.releaseInc;
                if (rv.envLevel <= 0.0f) {
                    rv.envLevel = 0.0f;
                    rv.envStage = ENV_IDLE;
                }
            }

            const uint32_t i = (uint32_t)rv.phase;
            const float f = rv.phase - (float)i;

            uint32_t i0 = i;
            uint32_t i1 = i + 1;
            const uint32_t endFrame = dataEnd;
            const uint32_t startFrame = (uint32_t)playStart;
            if (i0 >= endFrame) {
                i0 = endFrame - 1;
            }
            // Interpolation reconstructs the value at a position, so it always
            // reads the frame pair [i0, i0 + 1].
            if (i1 >= endFrame) {
                i1 = loop ? startFrame : (endFrame - 1);
            }
            int16_t v0 = 0;
            int16_t v1 = 0;
            // Underrun: if a frame is not buffered yet, output silence for it.
            if (!romplerReadFrame(rv.stream, i0, v0)) {
                v0 = 0;
            }
            if (!romplerReadFrame(rv.stream, i1, v1)) {
                v1 = 0;
            }
            const float s0 = (float)v0 * (1.0f / 32768.0f);
            const float s1 = (float)v1 * (1.0f / 32768.0f);
            const float s = (s0 + (s1 - s0) * f) * amp * rv.envLevel;
            *out++ = s; // left
            *out++ = s; // right

            rv.phase += increment;
            if (rv.phase >= playEnd) {
                if (loop) {
                    rv.phase -= loopLen;
                } else if (rv.phase < (float)dataEnd) {
                    // In the tail: fade with the release envelope. It is a no-op
                    // once the voice is already releasing.
                    if (rv.envStage != ENV_RELEASE) {
                        releaseEnvelope(vi);
                    }
                } else {
                    // The tail ran out before the release finished: stop here,
                    // the note is over.
                    rv.phase = (float)dataEnd;
                    finished = true;
                }
            }
        }

        // Let the main loop know where the audio head is so it can refill.
        if (rv.stream >= 0) {
            sample.voice[rv.stream].playFrame = (uint32_t)rv.phase;
            // Loop region: the refill buffers the next 2*H frames, cyclically
            // across the loop end, so the wrap reuses what is resident.
            sample.voice[rv.stream].loopStart = (uint32_t)playStart;
            sample.voice[rv.stream].loopEnd = (uint32_t)playEnd;
            sample.voice[rv.stream].loopActive = loop;
        }

        if (finished) {
            rv.envStage = ENV_IDLE;
        }

        if (rv.envStage == ENV_IDLE) {
            releaseEntry(vi);
            continue;
        }

        voice->fxAfterBlock(0.0f, 0.0f, 0.0f);
        playing++;
    }
    return playing;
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
    if (timbreNumber_ == romplerOwnerTimbre) {
        // Debounced preload-window reload; latch the new start once applied.
        // `pendingStart` always reflects the latest params_.start, so the
        // latched value is simply the current start param.
        uint32_t appliedStart = 0;
        if (romplerMaintenanceTask(HAL_GetTick(), appliedStart)) {
            activeStart_ = params_.start;
        }
        romplerStreamTask();
    }
}

void RomplerEngine::notifyFileChanged(FileChangeType type, const char* path) {
    if (path == nullptr) {
        return;
    }
    // Only files under "samples" matter. Compare the first path component.
    const char* slash = strchr(path, '/');
    size_t len = slash != nullptr ? (size_t)(slash - path) : strlen(path);
    const char* folder = ROMPLER_SAMPLE_FOLDER;
    if (len != strlen(folder) || strncmp(path, folder, len) != 0) {
        return;
    }
    romplerInvalidateSamples();
    if (romplerLoadedPathIs(path)) {
        if (type == FileChangeType::Updated) {
            if (romplerReloadCurrent()) {
                // Reloaded from disk: re-prime the preload window at the active
                // start (debounced) so notes still begin from RAM.
                RomplerSample& sample = romplerSample();
                if (sample.loaded && sample.frames > 0) {
                    uint32_t startFrame = (uint32_t)activeStart_ * sample.frames / 127u;
                    romplerMarkPreloadDirty(startFrame, HAL_GetTick());
                }
            }
        } else if (type == FileChangeType::Deleted) {
            romplerClearCurrent();
        }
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
    case 5: {
        params_.start = (uint8_t)v;
        if (params_.start >= params_.end) {
            params_.end = (uint8_t)(params_.start < 127 ? params_.start + 1 : 127);
        }
        RomplerSample& sample = romplerSample();
        if (sample.loaded && sample.frames > 0) {
            uint32_t startFrame = (uint32_t)params_.start * sample.frames / 127u;
            // If the new start is already inside the resident preload window,
            // adopt it immediately (no SD access, no audible gap). Otherwise the
            // window is reloaded after the debounce and activeStart_ latches then.
            uint32_t preloadEnd = sample.preloadStart + sample.preloadFrames;
            if (startFrame >= sample.preloadStart && startFrame < preloadEnd) {
                activeStart_ = params_.start;
            } else {
                romplerMarkPreloadDirty(startFrame, HAL_GetTick());
            }
        }
        break;
    }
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
    return ROMPLER_PRESET_MAGIC_V2;
}

int RomplerEngine::getStorageNameOffset(uint32_t magic) const {
    return (magic == ROMPLER_PRESET_MAGIC || magic == ROMPLER_PRESET_MAGIC_V2) ? (int)sizeof(RomplerParams) : -1;
}

const char* RomplerEngine::getStorageDefaultName() const {
    return "ROMP";
}

uint32_t RomplerEngine::getStorageBlob(uint8_t* out, uint32_t maxSize, const TimbreSharedParams& shared) {
    const uint32_t nameOffset = sizeof(RomplerParams);
    const uint32_t sharedOffset = nameOffset + 16;
    const uint32_t sampleOffset = sharedOffset + sizeof(TimbreSharedParams);
    const uint32_t total = sampleOffset + kSampleNameSize;
    if (maxSize < total) {
        return 0;
    }
    memcpy(out, &params_, sizeof(RomplerParams));
    memcpy(out + nameOffset, shared.presetName, 13);
    memcpy(out + sharedOffset, &shared, sizeof(TimbreSharedParams));

    // Reference the sample by base name, so a preset finds it again on reload
    // even though the browser list is rebuilt from the card each boot.
    const char* loaded = romplerLoadedSampleName();
    char* dst = (char*)(out + sampleOffset);
    uint32_t k = 0;
    while (k + 1 < kSampleNameSize && loaded[k] != 0) {
        dst[k] = loaded[k];
        k++;
    }
    while (k < kSampleNameSize) {
        dst[k++] = 0;
    }
    return total;
}

bool RomplerEngine::loadStorageBlob(const uint8_t* in, uint32_t size, uint32_t magic) {
    if (magic != ROMPLER_PRESET_MAGIC && magic != ROMPLER_PRESET_MAGIC_V2) {
        return false;
    }

    const uint32_t nameOffset = sizeof(RomplerParams);
    const uint32_t sharedOffset = nameOffset + 16;
    const uint32_t sampleOffset = sharedOffset + sizeof(TimbreSharedParams);
    if (size < sampleOffset) {
        return false;
    }

    memcpy(&params_, in, sizeof(RomplerParams));
    // Presets saved before ping-pong was removed may carry loopMode 2: treat any
    // non-zero value as a plain forward loop rather than a dangling enum.
    if (params_.loopMode > ROMPLER_LOOP_FORWARD) {
        params_.loopMode = ROMPLER_LOOP_FORWARD;
    }
    TimbreSharedParams shared;
    memcpy(&shared, in + sharedOffset, sizeof(shared));
    timbre_->setSharedParams(shared);

    // Resolve the sample this preset was saved with. Main loop only: this may
    // scan the card. A preset from the older magic carries no name, and a name
    // that no longer exists clears the sample, so the engine stays silent and
    // the browser shows "-----".
    bool wantSample = (magic == ROMPLER_PRESET_MAGIC_V2) && size >= sampleOffset + kSampleNameSize;
    int index = -1;
    if (wantSample) {
        char wanted[kSampleNameSize];
        memcpy(wanted, in + sampleOffset, kSampleNameSize);
        wanted[kSampleNameSize - 1] = 0;
        if (wanted[0] != 0) {
            index = romplerFindSampleByName(wanted);
        }
    }
    if (index < 0 || !romplerLoadSample(index)) {
        romplerClearCurrent();
    }

    afterNewParamsLoad();
    return true;
}
