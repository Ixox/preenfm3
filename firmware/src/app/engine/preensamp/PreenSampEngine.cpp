/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "PreenSampEngine.h"

#include <math.h>
#include <string.h>

#include "stm32h7xx_hal.h"

#include "PreenSampSample.h"
#include "SynthEngineFactory.h"
#include "SynthState.h"
#include "Timbre.h"
#include "Voice.h"

// Single-timbre ownership: the last timbre to play a note owns the engine.

PreenSampEngine::PreenSampEngine() : timbre_(nullptr), synthState_(nullptr), timbreNumber_(0), activeStart_(0) {
    memset(&params_, 0, sizeof(params_));
    params_.rootNote = 69; // A4: note A4 plays 440 Hz
    params_.level = 100;
    params_.attack = 0;   // instant
    params_.release = 20; // short fade so note-off is click-free
    params_.loopMode = PREENSAMP_LOOP_FORWARD;
    params_.xfade = 1; // crossfade the loop point: Yes by default
    params_.start = 0;
    params_.end = PREENSAMP_POS_MAX;
    for (int i = 0; i < PREENSAMP_MAX_VOICES; i++) {
        voices_[i] = PreenSampVoice();
    }
}

void PreenSampEngine::init(Timbre* timbre, SynthState* synthState) {
    timbre_ = timbre;
    synthState_ = synthState;
    timbreNumber_ = timbre->getTimbreNumber();
    for (int i = 0; i < PREENSAMP_MAX_VOICES; i++) {
        voices_[i] = PreenSampVoice();
    }

    initNewPreset();
}

void PreenSampEngine::applyParams() {
    // Phase 1: nothing to push into a DSP; params are read at render time.
}

void PreenSampEngine::initNewPreset() {
    memset(&params_, 0, sizeof(params_));
    params_.rootNote = 69;
    params_.level = 100;
    params_.attack = 0;
    params_.release = 20;
    params_.loopMode = PREENSAMP_LOOP_FORWARD;
    params_.xfade = 1; // crossfade the loop point: Yes by default
    params_.start = 0;
    params_.end = PREENSAMP_POS_MAX;
    activeStart_ = 0;

    // Force the shared sample state to initialise before the audio ISR uses it,
    // then give the timbre something to play: without a sample it is silent.
    sampData(timbreNumber_);
    sampLoadDefault(timbreNumber_);
    afterNewParamsLoad();
}

void PreenSampEngine::afterNewParamsLoad() {
    applyParams();
    // A preset load replaces params_ (including start). Adopt it immediately:
    // latch the active start and refresh the preload window to match.
    activeStart_ = params_.start;
    PreenSampSample& sample = sampData(timbreNumber_);
    if (sample.loaded && sample.frames > 0) {
        uint32_t startFrame = sampFrameFromParam(params_.start, sample.frames);
        sampMarkPreloadDirty(timbreNumber_, startFrame, HAL_GetTick());
    }
}

int PreenSampEngine::entryForVoice(Voice* voice) const {
    for (int i = 0; i < PREENSAMP_MAX_VOICES; i++) {
        if (voices_[i].voice == voice) {
            return i;
        }
    }
    return -1;
}

int PreenSampEngine::freeEntry() const {
    for (int i = 0; i < PREENSAMP_MAX_VOICES; i++) {
        if (voices_[i].voice == nullptr) {
            return i;
        }
    }
    return -1;
}

void PreenSampEngine::releaseEntry(int i) {
    PreenSampVoice& rv = voices_[i];
    if (rv.voice != nullptr) {
        rv.voice->playing_ = false;
        rv.voice->released_ = false;
        rv.voice->emptyBuffer();
    }
    if (rv.stream >= 0) {
        sampVoiceRelease(rv.stream);
    }
    rv = PreenSampVoice();
}

void PreenSampEngine::startEnvelope(int i) {
    PreenSampVoice& rv = voices_[i];
    rv.envLevel = 0.0f;
    // Attack 0..127 -> 0..~2 s. Square the value for a nicer feel.
    const float attackSec = ((float)params_.attack / 127.0f) * ((float)params_.attack / 127.0f) * 2.0f;
    const float attackSamples = attackSec * PREENFM_FREQUENCY;
    rv.attackInc = attackSamples >= 1.0f ? (1.0f / attackSamples) : 1.0f;
    rv.envStage = ENV_ATTACK;
}

void PreenSampEngine::releaseEnvelope(int i) {
    PreenSampVoice& rv = voices_[i];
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

void PreenSampEngine::bindVoice(Voice* voice) {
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

void PreenSampEngine::noteOn(char note, char velocity) {
    if (timbre_->maxVoices_ == 0) {
        return;
    }
    // Sampler mode: the engine is silent and its stream area is lent to the
    // recorder. Notes are dropped (no queue): play again after leaving the page.
    if (sampInSamplerMode()) {
        return;
    }

    // Only play within one octave of the root note; beyond that the linear
    // interpolator would alias badly, so stay silent.
    const int semitonesFromRoot = (int)(note & 0x7f) - (int)params_.rootNote;
    if (semitonesFromRoot < -12 || semitonesFromRoot > 12) {
        return;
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
    PreenSampVoice& rv = voices_[i];

    carrier->note_ = (char)(note & 0x7f);
    carrier->midiVelocity_ = (char)(velocity & 0x7f);
    carrier->playing_ = true;
    carrier->released_ = false;

    // (Re)acquire a stream slot and start from the sample's start frame.
    if (rv.stream >= 0) {
        sampVoiceRelease(rv.stream);
        rv.stream = -1;
    }
    rv.stream = sampVoiceAcquire(timbreNumber_);
    rv.phase = 0.0f;

    PreenSampSample& sample = sampData(timbreNumber_);
    if (sample.loaded && sample.frames > 0) {
        uint32_t startFrame = sampFrameFromParam(activeStart_, sample.frames);
        rv.phase = (float)startFrame;
        sampVoiceReset(rv.stream, startFrame);
    }

    startEnvelope(i);
}

void PreenSampEngine::noteOff(char note) {
    for (int i = 0; i < PREENSAMP_MAX_VOICES; i++) {
        PreenSampVoice& rv = voices_[i];
        if (rv.voice != nullptr && rv.voice->playing_ && rv.voice->note_ == note) {
            rv.voice->released_ = true;
            releaseEnvelope(i);
        }
    }
}

void PreenSampEngine::killVoice(Voice* voice) {
    int i = entryForVoice(voice);
    if (i >= 0) {
        releaseEntry(i);
    } else {
        voice->playing_ = false;
        voice->released_ = false;
        voice->emptyBuffer();
    }
}

void PreenSampEngine::noteOffVoice(Voice* voice) {
    voice->released_ = true;
    int i = entryForVoice(voice);
    if (i >= 0) {
        releaseEnvelope(i);
    }
}

void PreenSampEngine::noteOffVoiceQuick(Voice* voice) {
    voice->released_ = true;
    int i = entryForVoice(voice);
    if (i >= 0) {
        releaseEnvelope(i);
    }
}

uint8_t PreenSampEngine::voicesNextBlock() {
    if (sampInSamplerMode()) {
        // Never read the stream area while the recorder borrows it.
        for (int i = 0; i < PREENSAMP_MAX_VOICES; i++) {
            if (voices_[i].voice != nullptr) {
                releaseEntry(i);
            }
        }
        return 0;
    }
    PreenSampSample& sample = sampData(timbreNumber_);
    const bool sampleReady = sample.loaded && sample.frames > 0;
    const bool loop = (params_.loopMode == PREENSAMP_LOOP_FORWARD);
    // 100 = unity: a full-scale sample plays at full scale. 200 gives +6 dB.
    const float amp = (float)params_.level * (1.0f / 100.0f);

    uint8_t playing = 0;
    for (int vi = 0; vi < PREENSAMP_MAX_VOICES; vi++) {
        PreenSampVoice& rv = voices_[vi];
        Voice* voice = rv.voice;
        if (voice == nullptr) {
            continue;
        }
        if (!voice->playing_) {
            releaseEntry(vi);
            continue;
        }
        if (!sampleReady) {
            // No sample loaded: the engine is silent (that is expected).
            releaseEntry(vi);
            continue;
        }

        const int note = voice->note_;
        const float semitones = (float)(note - (int)params_.rootNote);
        const float pitch = powf(2.0f, semitones / 12.0f);

        // Read increment in source frames per output frame.
        float increment = ((float)sample.sampleRate / PREENFM_FREQUENCY) * pitch;
        float playStart = (float)(sampFrameFromParam(activeStart_, sample.frames));
        float playEnd = (float)(sampFrameFromParam(params_.end, sample.frames));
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
                sampVoice(rv.stream).seekPending = true;
            }
        }
        const float loopLen = playEnd - playStart;

        // Loop crossfade: the last xfadeLen source frames before `end` are mixed
        // with the xfadeLen frames that follow `start`, and the wrap lands on
        // start + xfadeLen. Capped at half the loop so the fade window can never
        // overlap the body it wraps into. Both partners are already resident: the
        // streamer buffers the frames after loopStart while the head is close to
        // loopEnd (buildNeededRanges() in PreenSampSample.cpp).
        uint32_t xfadeLen = 0;
        if (loop && params_.xfade) {
            xfadeLen = PREENSAMP_XFADE_FRAMES;
            if (loopLen <= 2.0f * (float)xfadeLen) {
                xfadeLen = (uint32_t)loopLen / 2;
            }
        }
        const float fadeStart = playEnd - (float)xfadeLen;
        const float fadeStep = (xfadeLen != 0) ? (1.0f / (float)xfadeLen) : 0.0f;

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
                // Inside the crossfade window the continuity comes from the mix
                // below, so the end side must clamp instead of wrapping to the
                // loop start (that wrap is the click we are removing).
                i1 = (xfadeLen != 0) ? (endFrame - 1) : (loop ? startFrame : (endFrame - 1));
            }
            int16_t v0 = 0;
            int16_t v1 = 0;
            // Underrun: if a frame is not buffered yet, output silence for it.
            if (!sampReadFrame(rv.stream, i0, v0)) {
                v0 = 0;
            }
            if (!sampReadFrame(rv.stream, i1, v1)) {
                v1 = 0;
            }
            const float s0 = (float)v0 * (1.0f / 32768.0f);
            const float s1 = (float)v1 * (1.0f / 32768.0f);
            float s = s0 + (s1 - s0) * f;
            if (xfadeLen != 0 && rv.phase >= fadeStart) {
                // Equal power: the two sides are usually uncorrelated, so the
                // sqrt law keeps the perceived level constant across the fade.
                const float w = (rv.phase - fadeStart) * fadeStep; // 0..1
                const float pp = playStart + (rv.phase - fadeStart);
                const uint32_t pi = (uint32_t)pp;
                const float pf = pp - (float)pi;
                int16_t p0 = 0;
                int16_t p1 = 0;
                if (sampReadFrame(rv.stream, pi, p0)) {
                    if (!sampReadFrame(rv.stream, pi + 1, p1)) {
                        p1 = p0;
                    }
                    const float sp = ((float)p0 + ((float)p1 - (float)p0) * pf) * (1.0f / 32768.0f);
                    s = s * sqrtf(1.0f - w) + sp * sqrtf(w);
                }
                // Partner not resident: keep the plain sample rather than drop
                // the frame, so an underrun never adds a hole.
            }
            s *= amp * rv.envLevel;
            *out++ = s; // left
            *out++ = s; // right

            rv.phase += increment;
            if (rv.phase >= playEnd) {
                if (loop) {
                    // Wrap to start + xfadeLen: the faded part is behind us.
                    rv.phase -= (loopLen - (float)xfadeLen);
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
            sampVoice(rv.stream).playFrame = (uint32_t)rv.phase;
            // Loop region: the refill buffers the next 2*H frames, cyclically
            // across the loop end, so the wrap reuses what is resident.
            sampVoice(rv.stream).loopStart = (uint32_t)playStart;
            sampVoice(rv.stream).loopEnd = (uint32_t)playEnd;
            sampVoice(rv.stream).loopActive = loop;
            // One-shot plays `end` then fades through the release tail: that is
            // the last frame the streamer has to provide.
            uint32_t tail = (uint32_t)playEnd;
            if (!loop) {
                const float rel = (float)params_.release / 127.0f;
                const float tailFrames = rel * rel * 2.0f * (float)sample.sampleRate * pitch + 64.0f;
                tail = (uint32_t)(playEnd + tailFrames);
                if (tail > sample.frames) {
                    tail = sample.frames;
                }
            }
            sampVoice(rv.stream).tailEnd = tail;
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

void PreenSampEngine::noteOnMpe(uint8_t channel, uint8_t note, uint8_t velocity) {
    (void)channel;
    (void)note;
    (void)velocity;
}

void PreenSampEngine::noteOffMpe(uint8_t channel, uint8_t note, uint8_t velocity) {
    (void)channel;
    (void)note;
    (void)velocity;
}

// Four voices are shared by every PreenSamp timbre: what this one may use is
// what the others have not taken. Evaluated in the audio ISR (Synth asks once
// per block), so it stays a short loop over a fixed array.
uint8_t PreenSampEngine::getMaxVoices() const {
    if (synthState_ == nullptr) {
        return PREENSAMP_MAX_VOICES;
    }
    const MixerInstrumentState* inst = synthState_->mixerState_.instrumentState_;
    int taken = 0;
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        if (t == timbreNumber_) {
            continue;
        }
        if (inst[t].engine == SYNTH_ENGINE_PREENSAMP) {
            taken += inst[t].numberOfVoices;
        }
    }
    const int left = PREENSAMP_MAX_VOICES - taken;
    return (uint8_t)(left > 0 ? left : 0);
}

void PreenSampEngine::mainLoopTask() {
    // Sampler mode: no maintenance, no SD reads; the staging is borrowed.
    if (sampInSamplerMode()) {
        return;
    }
    // No voice left in the shared pool: the timbre is inactive. Release whatever
    // it still holds so the sample stops and frees its slots for the others, and
    // do not maintain a sample that cannot be played.
    if (getMaxVoices() == 0) {
        for (int i = 0; i < PREENSAMP_MAX_VOICES; i++) {
            if (voices_[i].voice != nullptr) {
                releaseEntry(i);
            }
        }
        return;
    }
    // The preload window is shared by every PreenSamp timbre, so its reload must
    // not be gated on the owner: before the first note there is no owner at all,
    // and an edit made then would never be applied. The call is idempotent and
    // does nothing unless a reload is pending.
    uint32_t appliedStart = 0;
    sampMaintenanceTask(timbreNumber_, HAL_GetTick(), appliedStart);

    // activeStart_ means "the start whose frames are actually loaded": latch it
    // only when the shared window begins where this timbre wants it, so a voice
    // never plays ahead of the buffer (and a reload requested by another timbre
    // cannot latch the wrong value here).
    PreenSampSample& sample = sampData(timbreNumber_);
    if (sample.loaded && sample.frames > 0) {
        uint32_t want = sampFrameFromParam(params_.start, sample.frames);
        if (want >= sample.frames) {
            want = sample.frames - 1;
        }
        if (sample.preloadStart == want) {
            activeStart_ = params_.start;
        }
    }

    // Streaming is driven once per main loop for the whole shared voice pool by
    // sampStreamTask(), called from preenfm3Loop().
}

void PreenSampEngine::notifyFileChanged(FileChangeType type, const char* path) {
    if (path == nullptr) {
        return;
    }
    // Only files under "samples" matter. Compare the first path component.
    const char* slash = strchr(path, '/');
    size_t len = slash != nullptr ? (size_t)(slash - path) : strlen(path);
    const char* folder = PREENSAMP_SAMPLE_FOLDER;
    if (len != strlen(folder) || strncmp(path, folder, len) != 0) {
        return;
    }
    sampInvalidateSamples();
    if (sampLoadedPathIs(timbreNumber_, path)) {
        if (type == FileChangeType::Updated) {
            if (sampReloadCurrent(timbreNumber_)) {
                // Reloaded from disk: re-prime the preload window at the active
                // start (debounced) so notes still begin from RAM.
                PreenSampSample& sample = sampData(timbreNumber_);
                if (sample.loaded && sample.frames > 0) {
                    uint32_t startFrame = sampFrameFromParam(activeStart_, sample.frames);
                    sampMarkPreloadDirty(timbreNumber_, startFrame, HAL_GetTick());
                }
            }
        } else if (type == FileChangeType::Deleted) {
            sampClearCurrent(timbreNumber_);
        }
    }
}

void PreenSampEngine::engineParamChanged(int paramId, int context, float oldValue, float newValue) {
    (void)oldValue;
    (void)context;
    int v = (int)(newValue + 0.5f);
    // level reaches 200 (100 = unity, 200 = +6 dB), start/end are 12-bit
    // fractions of the file; the other parameters are still 0..127.
    int maxValue = 127;
    if (paramId == 1) {
        maxValue = 200;
    } else if (paramId == 5 || paramId == 6) {
        maxValue = PREENSAMP_POS_MAX;
    }
    if (v < 0) {
        v = 0;
    } else if (v > maxValue) {
        v = maxValue;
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
        params_.loopMode = (uint8_t)(v != 0 ? PREENSAMP_LOOP_FORWARD : PREENSAMP_LOOP_ONESHOT);
        break;
    case 7:
        params_.xfade = (uint8_t)(v != 0);
        break;
    case 5: {
        params_.start = (uint16_t)v;
        if (params_.start >= params_.end) {
            params_.end = (uint16_t)(params_.start < PREENSAMP_POS_MAX ? params_.start + 1 : PREENSAMP_POS_MAX);
        }
        PreenSampSample& sample = sampData(timbreNumber_);
        if (sample.loaded && sample.frames > 0) {
            uint32_t startFrame = sampFrameFromParam(params_.start, sample.frames);
            // If the new start is already inside the resident preload window,
            // adopt it immediately (no SD access, no audible gap). Otherwise the
            // window is reloaded after the debounce and activeStart_ latches then.
            uint32_t preloadEnd = sample.preloadStart + sample.preloadFrames;
            if (startFrame >= sample.preloadStart && startFrame < preloadEnd) {
                activeStart_ = params_.start;
            } else {
                sampMarkPreloadDirty(timbreNumber_, startFrame, HAL_GetTick());
            }
        }
        break;
    }
    case 6:
        params_.end = (uint16_t)v;
        if (params_.end <= params_.start) {
            params_.start = (uint16_t)(params_.end > 0 ? params_.end - 1 : 0);
        }
        break;
    default:
        break;
    }
}

uint8_t* PreenSampEngine::getPatchMemory() {
    return (uint8_t*)&params_;
}

void PreenSampEngine::patchMemoryChanged() {
}

uint32_t PreenSampEngine::getStorageMagic() const {
    return PREENSAMP_PRESET_MAGIC;
}

int PreenSampEngine::getStorageNameOffset(uint32_t magic) const {
    return (magic == PREENSAMP_PRESET_MAGIC) ? (int)sizeof(PreenSampParams) : -1;
}

const char* PreenSampEngine::getStorageDefaultName() const {
    return "OoWaHaHa";
}

uint32_t PreenSampEngine::getStorageBlob(uint8_t* out, uint32_t maxSize, const TimbreSharedParams& shared) {
    const uint32_t nameOffset = sizeof(PreenSampParams);
    const uint32_t sharedOffset = nameOffset + 16;
    const uint32_t sampleOffset = sharedOffset + sizeof(TimbreSharedParams);
    const uint32_t total = sampleOffset + kSampleNameSize;
    if (maxSize < total) {
        return 0;
    }
    memcpy(out, &params_, sizeof(PreenSampParams));
    memcpy(out + nameOffset, shared.presetName, 13);
    memcpy(out + sharedOffset, &shared, sizeof(TimbreSharedParams));

    // Reference the sample by base name, so a preset finds it again on reload
    // even though the browser list is rebuilt from the card each boot.
    const char* loaded = sampLoadedSampleName(timbreNumber_);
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

bool PreenSampEngine::loadStorageBlob(const uint8_t* in, uint32_t size, uint32_t magic) {
    if (magic != PREENSAMP_PRESET_MAGIC) {
        return false;
    }

    const uint32_t nameOffset = sizeof(PreenSampParams);
    const uint32_t sharedOffset = nameOffset + 16;
    const uint32_t sampleOffset = sharedOffset + sizeof(TimbreSharedParams);
    if (size < sampleOffset) {
        return false;
    }

    memcpy(&params_, in, sizeof(PreenSampParams));
    // Presets saved before ping-pong was removed may carry loopMode 2: treat any
    // non-zero value as a plain forward loop rather than a dangling enum.
    if (params_.loopMode > PREENSAMP_LOOP_FORWARD) {
        params_.loopMode = PREENSAMP_LOOP_FORWARD;
    }
    // Crossfade is the default: force it on every load, so a preset always comes
    // up click-free whatever byte the old layout had there.
    params_.xfade = 1;
    TimbreSharedParams shared;
    memcpy(&shared, in + sharedOffset, sizeof(shared));
    timbre_->setSharedParams(shared);

    // Resolve the sample this preset was saved with. Main loop only: this may
    // scan the card. A preset from the older magic carries no name, and a name
    // that no longer exists clears the sample, so the engine stays silent and
    // the browser shows "-----".
    bool wantSample = size >= sampleOffset + kSampleNameSize;
    int index = -1;
    if (wantSample) {
        char wanted[kSampleNameSize];
        memcpy(wanted, in + sampleOffset, kSampleNameSize);
        wanted[kSampleNameSize - 1] = 0;
        if (wanted[0] != 0) {
            index = sampFindSampleByName(wanted);
        }
    }
    if (index < 0 || !sampLoadSample(timbreNumber_, index)) {
        sampClearCurrent(timbreNumber_);
    }

    afterNewParamsLoad();
    return true;
}
