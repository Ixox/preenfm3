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

#include "MidiData.h"
#include "DspTables.h"
#include "PreenSampAnalysis.h"
#include "PreenSampRecorder.h"
#include "PreenSampSample.h"
#include "SynthEngineFactory.h"
#include "SynthState.h"
#include "Timbre.h"
#include "Voice.h"

static constexpr float kPitchBendRange = 2.0f; // semitones
static constexpr float kBlocksPerSecond = PREENFM_FREQUENCY / BLOCK_SIZE;
static constexpr float kEnv2MaxSeconds = 10.0f;
static constexpr float kClockCycle = 64.0f; // sixteenth notes: 4 bars

// Sixteenth notes at 120 BPM, until a clock is received.
static constexpr float kDefaultClockRate = 8.0f / kBlocksPerSecond;

// Length of a synced LFO cycle in sixteenth notes. All divide kClockCycle.
static const float kLfoDivision[PREENSAMP_LFO_DIV_COUNT] = {
    64.0f, 32.0f, 16.0f, 8.0f, 4.0f, 8.0f / 3.0f, 2.0f, 4.0f / 3.0f, 1.0f, 2.0f / 3.0f, 0.5f,
};

// Fade of a note whose voice is stolen: 2 ms.
static constexpr int kStealFadeFrames = 96;

// Per-block step of an envelope stage: 0..127 -> instant..10 s, squared.
static float env2Step(uint8_t value) {
    const float v = (float)value / 127.0f;
    const float blocks = v * v * kEnv2MaxSeconds * kBlocksPerSecond;
    return blocks > 1.0f ? 1.0f / blocks : 1.0f;
}

PreenSampEngine::PreenSampEngine() : timbre_(nullptr), synthState_(nullptr), timbreNumber_(0), activeStart_(0) {
    setDefaultParams();
    clockRate_ = kDefaultClockRate;
    for (int i = 0; i < PREENSAMP_MAX_VOICES; i++) {
        voices_[i] = PreenSampVoice();
    }
}

static SynthState* sharedSynthState = nullptr;

bool sampTimbreUsesEngine(int timbre) {
    return sharedSynthState != nullptr &&
           sharedSynthState->mixerState_.instrumentState_[timbre].engine == SYNTH_ENGINE_PREENSAMP;
}

void PreenSampEngine::init(Timbre* timbre, SynthState* synthState) {
    sharedSynthState = synthState;
    timbre_ = timbre;
    synthState_ = synthState;
    timbreNumber_ = timbre->getTimbreNumber();
    for (int i = 0; i < PREENSAMP_MAX_VOICES; i++) {
        voices_[i] = PreenSampVoice();
    }

    initNewPreset();
}

void PreenSampEngine::applyParams() {
    // Nothing to push into a DSP: params are read at render time.
}

// When the preload window reaches the end of the file, nothing else is read.
static inline uint32_t firstReadable(const PreenSampSample& sample) {
    return sample.streaming ? 0 : sample.preloadStart;
}

static void setDefaultModParams(PreenSampModParams& mod) {
    memset(&mod, 0, sizeof(mod));
    mod.tag = PREENSAMP_MOD_TAG;
    mod.env2Decay = 64;
    mod.env2Release = 40;
    mod.lfoSpeed = 64;
}

void PreenSampEngine::setDefaultParams() {
    memset((void*)&params_, 0, sizeof(params_));
    params_.rootNote = 69; // A4: note A4 plays 440 Hz
    params_.attack = 0;   // instant
    params_.release = 20; // short fade so note-off is click-free
    params_.loopMode = PREENSAMP_LOOP_FORWARD;
    params_.xfade = PREENSAMP_XFADE_256;
    params_.tuning.tag = PREENSAMP_TUNING_TAG;
    params_.pos.tag = PREENSAMP_POSITIONS_TAG; // the whole sample, once its length is known
    setDefaultModParams(params_.mod);
}

void PreenSampEngine::initNewPreset() {
    setDefaultParams();
    activeStart_ = 0;

    // Force the shared sample state to initialise before the audio ISR uses it,
    // then give the timbre something to play: without a sample it is silent.
    sampData(timbreNumber_);
    sampLoadDefault(timbreNumber_);
    afterNewParamsLoad();
}

void PreenSampEngine::afterNewParamsLoad() {
    applyParams();
    stereo_ = false; // until updateStereo()
    // A preset load replaces params_ (including start). Adopt it immediately:
    // latch the active start and refresh the preload window to match.
    PreenSampSample& sample = sampData(timbreNumber_);
    if (sample.loaded && sample.frames > 0) {
        sampSetLength(params_.pos, sample.frames);
        sampMarkPreloadDirty(timbreNumber_, params_.pos.start, HAL_GetTick());
    }
    activeStart_ = params_.pos.start;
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

bool PreenSampEngine::ownsStream(const PreenSampVoice& rv) {
    return rv.stream >= 0 && sampVoice(rv.stream).owner == rv.owner;
}

// Loading a sample may have freed the slot, and another note may have it now.
void PreenSampEngine::releaseStream(PreenSampVoice& rv) {
    if (ownsStream(rv)) {
        sampVoiceRelease(rv.stream);
    }
    rv.stream = -1;
}

void PreenSampEngine::releaseEntry(int i) {
    PreenSampVoice& rv = voices_[i];
    if (rv.voice != nullptr) {
        rv.voice->playing_ = false;
        rv.voice->released_ = false;
        rv.voice->emptyBuffer();
    }
    releaseStream(rv);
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
    startEnv2(rv);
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
    rv.env2Stage = ENV_RELEASE;
    rv.env2ReleaseInc = rv.env2Level * env2Step(params_.mod.env2Release);
}

void PreenSampEngine::startEnv2(PreenSampVoice& rv) {
    rv.env2Stage = ENV_ATTACK;
    rv.env2Level = 0.0f;
    if (params_.mod.lfoRestart) {
        rv.lfo.phase = 0.0f;
        rv.lfo.random = noise[0];
    }
}

float PreenSampEngine::nextEnv2(PreenSampVoice& rv) {
    const float sustain = (float)params_.mod.env2Sustain * (1.0f / 127.0f);
    switch (rv.env2Stage) {
    case ENV_ATTACK:
        rv.env2Level += env2Step(params_.mod.env2Attack);
        if (rv.env2Level >= 1.0f) {
            rv.env2Level = 1.0f;
            rv.env2Stage = ENV_DECAY;
        }
        break;
    case ENV_DECAY:
        rv.env2Level -= (1.0f - sustain) * env2Step(params_.mod.env2Decay);
        if (rv.env2Level <= sustain) {
            rv.env2Level = sustain;
            rv.env2Stage = ENV_SUSTAIN;
        }
        break;
    case ENV_SUSTAIN:
        rv.env2Level = sustain;
        break;
    case ENV_RELEASE:
        rv.env2Level -= rv.env2ReleaseInc;
        if (rv.env2Level < 0.0f) {
            rv.env2Level = 0.0f;
        }
        break;
    default:
        break;
    }
    return rv.env2Level;
}

// Cycles per block.
float PreenSampEngine::lfoIncrement() const {
    const int speed = params_.mod.lfoSpeed;
    if (params_.mod.lfoSync) {
        return clockRate_ / kLfoDivision[sampLfoDivision(speed)];
    }
    return sampLfoHz(speed) / kBlocksPerSecond;
}

void PreenSampEngine::moveLfo(LfoState& lfo, float newPhase) {
    newPhase -= (float)(int)newPhase;
    if (newPhase < lfo.phase) {
        lfo.random = noise[0]; // a new cycle starts
    }
    lfo.phase = newPhase;
}

float PreenSampEngine::lfoValue(const LfoState& lfo) const {
    const float p = lfo.phase;
    switch (params_.mod.lfoShape) {
    case PREENSAMP_LFO_TRIANGLE:
        return p < 0.25f ? 4.0f * p : (p < 0.75f ? 2.0f - 4.0f * p : 4.0f * p - 4.0f);
    case PREENSAMP_LFO_SAW:
        return 2.0f * p - 1.0f;
    case PREENSAMP_LFO_SQUARE:
        return p < 0.5f ? 1.0f : -1.0f;
    case PREENSAMP_LFO_RANDOM:
        return lfo.random;
    default:
        return sinf(2.0f * 3.14159265f * p);
    }
}

// Once per block and per timbre, before the voices.
void PreenSampEngine::prepareBlock() {
    float position = clockPosition_ + clockRate_;
    if (position >= kClockCycle) {
        position -= kClockCycle;
    }
    clockPosition_ = position;
    blocksSinceStep_ = blocksSinceStep_ + 1;

    if (params_.mod.lfoAmount == 0) {
        return;
    }
    lfoInc_ = lfoIncrement();
    if (params_.mod.lfoSync) {
        moveLfo(sharedLfo_, position / kLfoDivision[sampLfoDivision(params_.mod.lfoSpeed)]);
    } else {
        moveLfo(sharedLfo_, sharedLfo_.phase + lfoInc_);
    }
}

// The filters square their cutoff: below 0 they would open again.
static float fx1Offset(float base, float offset) {
    return (base >= 0.0f && base + offset < 0.0f) ? -base : offset;
}

void PreenSampEngine::applyFx1(PreenSampVoice& rv) {
    const PreenSampModParams& mod = params_.mod;
    float offset[PREENSAMP_DEST_COUNT] = {0.0f, 0.0f, 0.0f};

    const float env2 = nextEnv2(rv);
    offset[mod.env2Dest] += env2 * (float)mod.env2Amount * 0.01f;
    if (mod.lfoAmount != 0) {
        if (mod.lfoRestart) {
            offset[mod.lfoDest] += lfoValue(rv.lfo) * (float)mod.lfoAmount * 0.01f;
            moveLfo(rv.lfo, rv.lfo.phase + lfoInc_);
        } else {
            offset[mod.lfoDest] += lfoValue(sharedLfo_) * (float)mod.lfoAmount * 0.01f;
        }
    }

    const EffectRowParams& fx1 = timbre_->sharedParams().effect1;
    rv.voice->fxAfterBlock(fx1Offset(fx1.param1, offset[PREENSAMP_DEST_FX1_PARAM1]),
                           fx1Offset(fx1.param2, offset[PREENSAMP_DEST_FX1_PARAM2]),
                           fx1Offset(fx1.param3, offset[PREENSAMP_DEST_FX1_MIX]));
}

void PreenSampEngine::midiClockStart() {
    clockPosition_ = 0.0f;
    blocksSinceStep_ = 0;
}

void PreenSampEngine::midiClockContinue(int songPosition) {
    clockPosition_ = (float)(songPosition & 63);
    blocksSinceStep_ = 0;
}

// Called on every sixteenth note.
void PreenSampEngine::midiClockSongPositionStep(int songPosition) {
    const uint32_t blocks = blocksSinceStep_;
    // 20 to 400 BPM. Anything else is the first step after a stop.
    if (blocks > 55 && blocks < 1125) {
        clockRate_ = 1.0f / (float)blocks;
    }
    clockPosition_ = (float)(songPosition & 63);
    blocksSinceStep_ = 0;
}

bool PreenSampEngine::midiData(int timbre, const MidiData& data) {
    (void)timbre;
    if (data.type != MIDI_DATA_PITCHBEND) {
        return false;
    }
    const float bend = ((int)data.nrpnValue - 8192) * (1.0f / 8192.0f);
    bendFactor_ = powf(2.0f, bend * kPitchBendRange / 12.0f);
    return true;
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
    carrier->index_ = timbre_->voiceIndex_++;
    carrier->playing_ = true;
    carrier->released_ = false;
    carrier->holdedByPedal_ = false;
    rv.velocityGain =
        1.0f - ((float)params_.mod.velo / 127.0f) * (1.0f - (float)(velocity & 0x7f) / 127.0f);

    // (Re)acquire a stream slot and start from the sample's start frame.
    if (rv.stream >= 0) {
        releaseStream(rv);
        // The new note cuts the sound of the old one: let its last value go to 0.
        for (int c = 0; c < 2; c++) {
            rv.fade[c] = rv.lastOut[c];
            rv.fadeStep[c] = rv.lastOut[c] * (1.0f / (float)kStealFadeFrames);
        }
        rv.fadeFrames = kStealFadeFrames;
    } else {
        // Silent voice: start at the full FX1 gain. fxAfterBlock() smooths it, which
        // would fade in the attack.
        const float gain = timbre_->sharedParams().effect1.param3;
        carrier->mixerGain_ = gain < 0.0f ? 0.0f : (gain > 16.0f ? 16.0f : gain);
    }
    rv.stream = sampVoiceAcquire(timbreNumber_, stereo_ && sampData(timbreNumber_).channels == 2);
    if (rv.stream >= 0) {
        rv.owner = sampVoice(rv.stream).owner;
    }
    rv.frame = 0;
    rv.frac = 0.0f;

    PreenSampSample& sample = sampData(timbreNumber_);
    if (sample.loaded && sample.frames > 0) {
        uint32_t startFrame = activeStart_ < sample.frames ? activeStart_ : sample.frames - 1;
        rv.frame = startFrame;
        sampVoiceReset(rv.stream, startFrame);
    }

    startEnvelope(i);
}

void PreenSampEngine::noteOff(char note) {
    for (int i = 0; i < PREENSAMP_MAX_VOICES; i++) {
        PreenSampVoice& rv = voices_[i];
        if (rv.voice != nullptr && rv.voice->playing_ && !rv.voice->released_ && rv.voice->note_ == note) {
            if (timbre_->holdPedal_) {
                rv.voice->setHoldedByPedal(true);
                continue;
            }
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

static inline float interpolate(int16_t v0, int16_t v1, float f) {
    const float s0 = (float)v0 * (1.0f / 32768.0f);
    const float s1 = (float)v1 * (1.0f / 32768.0f);
    return s0 + (s1 - s0) * f;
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
    const float amp = sampGainFactor(params_.tuning.gain);
    const bool stereo = stereo_ && sample.channels == 2;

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
        if (!sampleReady || (rv.stream >= 0 && !ownsStream(rv))) {
            // No sample, or another one was loaded under the note.
            releaseEntry(vi);
            continue;
        }

        sampVoiceSetStereo(rv.stream, stereo); // if it was changed
        const bool voiceStereo = rv.stream >= 0 && sampVoice(rv.stream).rightSlot >= 0;

        const float voiceAmp = amp * rv.velocityGain;
        const int note = voice->note_;
        const float semitones = (float)(note - (int)params_.rootNote) + (float)params_.tuning.fine * 0.01f;
        const float pitch = powf(2.0f, semitones / 12.0f) * bendFactor_;

        // Read increment in source frames per output frame.
        float increment = ((float)sample.sampleRate / PREENFM_FREQUENCY) * pitch;
        const uint32_t playStart = activeStart_ < sample.frames ? activeStart_ : sample.frames - 1;
        uint32_t playEnd = params_.pos.end;
        if (playEnd <= playStart) {
            playEnd = playStart + 1;
        }
        if (playEnd > sample.frames) {
            playEnd = sample.frames;
        }
        // The note plays from playStart to playEnd, then repeats from loopStart.
        uint32_t loopStart = params_.pos.loopStart;
        if (loopStart >= playEnd) {
            loopStart = playEnd - 1;
        }
        if (loopStart < playStart) {
            loopStart = playStart;
        }

        // With a loop, playEnd is the end of the crossfade.
        const PreenSampLoop played = sampPlayedLoop(loopStart, playEnd, firstReadable(sample), sample.frames, params_.xfade,
                                                    PREENSAMP_STREAM_HALF);
        const uint32_t xfadeLen = loop ? played.fade : 0;
        if (loop) {
            playEnd = played.end;
        }

        // One-shot: keep reading past the end marker into the real tail of the
        // sample, so the release envelope has data to fade. A loop never leaves
        // its region.
        const uint32_t dataEnd = loop ? playEnd : sample.frames;

        // Clamp immediately when start/end move under the play head.
        if (rv.frame < playStart || rv.frame >= dataEnd) {
            rv.frame = (loop && rv.frame >= dataEnd) ? loopStart : playStart;
            rv.frac = 0.0f;
            // Start/end edit moved the head: the stream window must re-anchor.
            // Mark a seek so the refill (and the pressure gauge) treat this as
            // intentional rather than a dropout.
            if (rv.stream >= 0) {
                sampVoice(rv.stream).seekPending = true;
            }
        }
        const uint32_t fadeStart = playEnd - xfadeLen;
        const float fadeStep = (xfadeLen != 0) ? (1.0f / (float)xfadeLen) : 0.0f;
        const float correlation = fadeCorrelation_;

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

            const uint32_t i = rv.frame;
            const float f = rv.frac;

            uint32_t i0 = i;
            uint32_t i1 = i + 1;
            const uint32_t endFrame = dataEnd;
            if (i0 >= endFrame) {
                i0 = endFrame - 1;
            }
            // Interpolation reconstructs the value at a position, so it always
            // reads the frame pair [i0, i0 + 1].
            if (i1 >= endFrame) {
                // Inside the crossfade window the continuity comes from the mix
                // below, so the end side must clamp instead of wrapping to the
                // loop start (that wrap is the click we are removing).
                i1 = (xfadeLen != 0) ? (endFrame - 1) : (loop ? loopStart : (endFrame - 1));
            }
            int16_t v0 = 0;
            int16_t v1 = 0;
            int16_t r0 = 0; // right channel
            int16_t r1 = 0;
            // Underrun: if a frame is not buffered yet, output silence for it.
            if (!sampReadFrame(rv.stream, i0, v0, r0)) {
                v0 = 0;
                r0 = 0;
            }
            if (!sampReadFrame(rv.stream, i1, v1, r1)) {
                v1 = 0;
                r1 = 0;
            }
            float s = interpolate(v0, v1, f);
            float right = voiceStereo ? interpolate(r0, r1, f) : s;
            if (xfadeLen != 0 && i >= fadeStart) {
                // Equal power for two sides that are not alike. The more they are,
                // the more they add up: `level` compensates for it.
                float w = ((float)(i - fadeStart) + f) * fadeStep; // 0..1
                if (w > 1.0f) {
                    w = 1.0f;
                }
                const uint32_t pi = played.start + (i - fadeStart);
                int16_t p0 = 0;
                int16_t p1 = 0;
                int16_t q0 = 0; // right channel
                int16_t q1 = 0;
                if (sampReadFrame(rv.stream, pi, p0, q0)) {
                    if (!sampReadFrame(rv.stream, pi + 1, p1, q1)) {
                        p1 = p0;
                        q1 = q0;
                    }
                    const float sp = ((float)p0 + ((float)p1 - (float)p0) * f) * (1.0f / 32768.0f);
                    const float gainEnd = sqrtf(1.0f - w);
                    const float gainStart = sqrtf(w);
                    const float level = 1.0f / sqrtf(1.0f + 2.0f * correlation * gainEnd * gainStart);
                    s = (s * gainEnd + sp * gainStart) * level;
                    right = voiceStereo ? (right * gainEnd + interpolate(q0, q1, f) * gainStart) * level : s;
                }
                // Partner not resident: keep the plain sample rather than drop
                // the frame, so an underrun never adds a hole.
            }
            const float gain = voiceAmp * rv.envLevel;
            s *= gain;
            right *= gain;
            if (rv.fadeFrames > 0) {
                s += rv.fade[0];
                right += rv.fade[1];
                rv.fade[0] -= rv.fadeStep[0];
                rv.fade[1] -= rv.fadeStep[1];
                rv.fadeFrames--;
            }
            rv.lastOut[0] = s;
            rv.lastOut[1] = right;
            *out++ = s;
            *out++ = right;

            rv.frac += increment;
            const uint32_t step = (uint32_t)rv.frac;
            rv.frame += step;
            rv.frac -= (float)step;
            if (rv.frame >= playEnd) {
                if (loop) {
                    // The start of the loop was already played by the fade.
                    rv.frame -= played.end - played.start - xfadeLen;
                } else if (rv.frame < dataEnd) {
                    // In the tail: fade with the release envelope. It is a no-op
                    // once the voice is already releasing.
                    if (rv.envStage != ENV_RELEASE) {
                        releaseEnvelope(vi);
                    }
                } else {
                    // The tail ran out before the release finished: stop here,
                    // the note is over.
                    rv.frame = dataEnd;
                    finished = true;
                }
            }
        }

        // Let the main loop know where the audio head is so it can refill.
        if (rv.stream >= 0) {
            sampVoice(rv.stream).playFrame = rv.frame;
            // Loop region: the refill buffers the next 2*H frames, cyclically
            // across the loop end, so the wrap reuses what is resident.
            sampVoice(rv.stream).loopStart = played.start;
            sampVoice(rv.stream).loopEnd = playEnd;
            sampVoice(rv.stream).loopActive = loop;
            // One-shot plays `end` then fades through the release tail: that is
            // the last frame the streamer has to provide.
            uint32_t tail = playEnd;
            if (!loop) {
                const float rel = (float)params_.release / 127.0f;
                const float tailFrames = rel * rel * 2.0f * (float)sample.sampleRate * pitch + 64.0f;
                tail = playEnd + (uint32_t)tailFrames;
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

        applyFx1(rv);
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

// Four places are shared by every PreenSamp timbre: what this one may use is what the
// others have not taken. Also called from the audio ISR.
int PreenSampEngine::placesLeft() const {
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
            taken += inst[t].numberOfVoices * SynthEngineFactory::get(SYNTH_ENGINE_PREENSAMP, t)->placesPerVoice();
        }
    }
    const int left = PREENSAMP_MAX_VOICES - taken;
    return left > 0 ? left : 0;
}

bool PreenSampEngine::wantsStereo() const {
    return params_.tuning.stereo != 0 && sampData(timbreNumber_).channels == 2;
}

// With one place left, a stereo sample is played in mono.
uint8_t PreenSampEngine::getMaxVoices() const {
    const int left = placesLeft();
    return (uint8_t)(left >= 2 && wantsStereo() ? left / 2 : left);
}

// The sample, the setting or the voices of the other timbres may have changed.
void PreenSampEngine::updateStereo() {
    if (!sampTimbreUsesEngine(timbreNumber_)) {
        loweredTo_ = 0;
        return;
    }
    stereo_ = wantsStereo() && placesLeft() >= 2;
    const int voices = synthState_->mixerState_.instrumentState_[timbreNumber_].numberOfVoices;
    const int maxVoices = getMaxVoices();
    if (voices != loweredTo_) {
        loweredTo_ = 0; // changed by the user
    }
    int newVoices = voices;
    if (voices > maxVoices) {
        newVoices = maxVoices;
        if (stereo_) {
            voicesBefore_ = loweredTo_ != 0 ? voicesBefore_ : (uint8_t)voices;
            loweredTo_ = (uint8_t)maxVoices;
        }
    } else if (loweredTo_ != 0 && !wantsStereo()) {
        // Back to mono: as many as before, if the other timbres left them.
        newVoices = voicesBefore_ < maxVoices ? voicesBefore_ : maxVoices;
        loweredTo_ = 0;
    }
    if (newVoices != voices) {
        synthState_->propagateNewMixerValueFromExternal(timbreNumber_, MIXER_VALUE_NUMBER_OF_VOICES, (float)voices,
                                                        (float)newVoices);
    }
    const bool canPlay = synthState_->mixerState_.instrumentState_[timbreNumber_].numberOfVoices > 0;
    sampSetPreloads(timbreNumber_, canPlay ? placesPerVoice() : 0);
}

// Compares the two sides of the crossfade when the loop did not move for a while.
void PreenSampEngine::measureFade() {
    static const uint32_t kDelayMs = 300;
    const PreenSampSample& sample = sampData(timbreNumber_);
    if (!sample.loaded || sample.frames == 0 || params_.loopMode != PREENSAMP_LOOP_FORWARD) {
        return;
    }
    const uint32_t start = sampLoopStart(params_);
    const uint32_t end = params_.pos.end < sample.frames ? params_.pos.end : sample.frames;
    if (end <= start) {
        return;
    }
    const PreenSampLoop loop = sampPlayedLoop(start, end, firstReadable(sample), sample.frames, params_.xfade, PREENSAMP_STREAM_HALF);
    const uint16_t generation = sampLoadGeneration(timbreNumber_);
    if (loop.start != fadeLoop_.start || loop.end != fadeLoop_.end || loop.fade != fadeLoop_.fade ||
        generation != fadeGeneration_) {
        fadeLoop_ = loop;
        fadeGeneration_ = generation;
        fadeCorrelation_ = 0.0f;
        fadeChangeMs_ = HAL_GetTick();
        fadePending_ = true;
    } else if (fadePending_ && HAL_GetTick() - fadeChangeMs_ >= kDelayMs) {
        fadePending_ = false;
        fadeCorrelation_ = sampFadeCorrelation(timbreNumber_, loop.end - loop.fade, loop.start, loop.fade);
    }
}

void PreenSampEngine::mainLoopTask() {
    // Sampler mode: no maintenance, no SD reads; the staging is borrowed.
    if (sampInSamplerMode()) {
        return;
    }
    // The place of this timbre was taken while it had another engine: load its sample
    // again.
    if (sampEnsureLoaded(timbreNumber_)) {
        afterNewParamsLoad();
    }
    // A new recording plays from its beginning to its end, whatever the markers of
    // the previous sample were. It was loaded with its preload at frame 0.
    if (sampConsumeNewTake(timbreNumber_)) {
        params_.pos.frames = 0;
        params_.pos.start = 0;
        params_.tuning.fine = 0;
        params_.tuning.gain = 0;
        params_.tuning.stereo = sampData(timbreNumber_).channels == 2 && placesLeft() >= 2 ? 1 : 0;
        activeStart_ = 0;
        if (sampRecorderIsLoop(timbreNumber_)) {
            params_.loopMode = PREENSAMP_LOOP_FORWARD;
            params_.xfade = PREENSAMP_XFADE_OFF;
        }
    }
    sampSetLength(params_.pos, sampData(timbreNumber_).frames);
    updateStereo();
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
    // The preload window belongs to the sample of this timbre. It is reloaded even
    // when no note plays, so that an edit made before the first note is applied.
    // The call is idempotent and does nothing unless a reload is pending and its
    // delay is over.
    uint32_t appliedStart = 0;
    sampMaintenanceTask(timbreNumber_, HAL_GetTick(), appliedStart);

    // activeStart_ means "the start whose frames are actually loaded": latch it
    // only when the preload window begins where this timbre wants it, so a voice
    // never plays ahead of the buffer. Until then, the notes keep the previous
    // start.
    PreenSampSample& sample = sampData(timbreNumber_);
    if (sample.loaded && sample.frames > 0) {
        uint32_t want = params_.pos.start;
        if (want >= sample.frames) {
            want = sample.frames - 1;
        }
        if (sample.preloadStart == want) {
            activeStart_ = params_.pos.start;
        }
    }
    measureFade();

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
                    sampSetLength(params_.pos, sample.frames);
                    activeStart_ = params_.pos.start;
                    sampMarkPreloadDirty(timbreNumber_, activeStart_, HAL_GetTick());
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
    if (sampIsModParam(paramId)) {
        sampModSet(params_.mod, paramId, (int)(newValue + (newValue < 0.0f ? -0.5f : 0.5f)));
        return;
    }
    if (paramId == 5 || paramId == 6 || paramId == PREENSAMP_PARAM_LOOP_START) {
        // Frame numbers. No +0.5: a float this big has no room for it.
        setPosition(paramId, newValue > 0.0f ? (uint32_t)newValue : 0);
        return;
    }
    if (paramId == PREENSAMP_PARAM_FINE) {
        const float limit = (float)PREENSAMP_FINE_MAX;
        const float fine = newValue < -limit ? -limit : (newValue > limit ? limit : newValue);
        params_.tuning.fine = (int8_t)lroundf(fine);
        return;
    }
    if (paramId == PREENSAMP_PARAM_GAIN) {
        const float low = (float)PREENSAMP_GAIN_OFF;
        const float high = (float)PREENSAMP_GAIN_MAX;
        params_.tuning.gain = (int16_t)lroundf(newValue < low ? low : (newValue > high ? high : newValue));
        return;
    }
    if (paramId == PREENSAMP_PARAM_STEREO) {
        // Stays off when there is not enough place.
        params_.tuning.stereo =
            newValue > 0.5f && sampData(timbreNumber_).channels == 2 && placesLeft() >= 2 ? 1 : 0;
        return;
    }
    int v = (int)(newValue + 0.5f);
    const int maxValue = 127;
    if (v < 0) {
        v = 0;
    } else if (v > maxValue) {
        v = maxValue;
    }
    switch (paramId) {
    case 0:
        params_.rootNote = (uint8_t)v;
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
        params_.xfade = (uint8_t)(v < PREENSAMP_XFADE_COUNT ? v : PREENSAMP_XFADE_COUNT - 1);
        break;
    default:
        break;
    }
}

void PreenSampEngine::setPosition(int paramId, uint32_t frame) {
    PreenSampSample& sample = sampData(timbreNumber_);
    if (!sample.loaded || sample.frames == 0) {
        return;
    }
    PreenSampPositions& pos = params_.pos;
    sampSetLength(pos, sample.frames);
    const uint32_t oldStart = pos.start;

    if (paramId == 5) {
        pos.start = frame < sample.frames ? frame : sample.frames - 1;
        if (pos.start >= pos.end) {
            pos.end = pos.start + 1;
        }
    } else if (paramId == 6) {
        pos.end = frame < 1 ? 1 : (frame < sample.frames ? frame : sample.frames);
        if (pos.start >= pos.end) {
            pos.start = pos.end - 1;
        }
        if (pos.loopStart >= pos.end) {
            pos.loopStart = pos.end - 1;
        }
    } else {
        if (frame >= pos.end) {
            frame = pos.end - 1;
        }
        // 0 = the loop begins at start, wherever start goes.
        pos.loopStart = frame > pos.start ? frame : 0;
    }

    if (pos.start != oldStart) {
        // If the new start is already inside the resident preload window, adopt it
        // immediately (no audible gap). Otherwise activeStart_ latches after the
        // reload. Always ask for the reload: it replaces a pending one for a start
        // that is not wanted any more.
        const uint32_t preloadEnd = sample.preloadStart + sample.preloadFrames;
        if (pos.start >= sample.preloadStart && pos.start < preloadEnd) {
            activeStart_ = pos.start;
        }
        sampMarkPreloadDirty(timbreNumber_, pos.start, HAL_GetTick());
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
    const uint32_t modOffset = sampleOffset + kSampleNameSize;
    const uint32_t posOffset = modOffset + sizeof(PreenSampModParams);
    const uint32_t tuningOffset = posOffset + sizeof(PreenSampPositions);
    const uint32_t total = tuningOffset + sizeof(PreenSampTuning);
    if (maxSize < total) {
        return 0;
    }
    // For the older firmwares.
    const PreenSampPositions& pos = params_.pos;
    params_.oldStart = sampOldPosition(pos.start, pos.frames);
    params_.oldEnd = pos.frames == 0 ? PREENSAMP_POS_MAX : sampOldPosition(pos.end, pos.frames);
    params_.mod.oldLoopStart = sampOldPosition(pos.loopStart, pos.frames);
    params_.mod.hasTuning = 1;
    params_.oldLevel = sampOldLevel(params_.tuning.gain);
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
    memcpy(out + modOffset, &params_.mod, sizeof(PreenSampModParams));
    memcpy(out + posOffset, &pos, sizeof(PreenSampPositions));
    memcpy(out + tuningOffset, &params_.tuning, sizeof(PreenSampTuning));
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

    memcpy((void*)&params_, in, sizeof(PreenSampParams));
    // Presets saved before ping-pong was removed may carry loopMode 2: treat any
    // non-zero value as a plain forward loop rather than a dangling enum.
    if (params_.loopMode > PREENSAMP_LOOP_FORWARD) {
        params_.loopMode = PREENSAMP_LOOP_FORWARD;
    }
    // Crossfade is the default. The older presets, without the tag below, have an
    // unknown byte here.
    const uint8_t xfade = params_.xfade < PREENSAMP_XFADE_COUNT ? params_.xfade : (uint8_t)PREENSAMP_XFADE_256;
    params_.xfade = PREENSAMP_XFADE_256;

    // Presets saved before these settings existed have no tag.
    const uint32_t modOffset = sampleOffset + kSampleNameSize;
    PreenSampModParams mod;
    setDefaultModParams(mod);
    if (size >= modOffset + sizeof(mod)) {
        PreenSampModParams stored;
        memcpy(&stored, in + modOffset, sizeof(stored));
        if (stored.tag == PREENSAMP_MOD_TAG) {
            params_.xfade = xfade;
            for (int id = PREENSAMP_PARAM_VELO; id < PREENSAMP_PARAM_LAST; id++) {
                sampModSet(mod, id, sampModGet(stored, id)); // clamps
            }
            mod.oldLoopStart = stored.oldLoopStart;
            mod.hasTuning = stored.hasTuning;
        }
    }
    params_.mod = mod;

    // The markers of the older presets: fractions of the file, scaled to the length
    // of the sample once it is loaded. MAX was meant to be the end.
    const uint32_t oldMax = PREENSAMP_POS_MAX + 1;
    PreenSampPositions pos;
    pos.tag = PREENSAMP_POSITIONS_TAG;
    pos.frames = oldMax;
    pos.end = params_.oldEnd >= PREENSAMP_POS_MAX ? oldMax : (params_.oldEnd > 0 ? params_.oldEnd : 1);
    pos.start = params_.oldStart < pos.end ? params_.oldStart : pos.end - 1;
    pos.loopStart = mod.oldLoopStart < pos.end ? mod.oldLoopStart : 0;

    // Exact markers. If an older firmware saved the preset again, they may be what
    // was left in its buffer: they must agree with the fractions.
    const uint32_t posOffset = modOffset + sizeof(mod);
    if (size >= posOffset + sizeof(pos)) {
        PreenSampPositions stored;
        memcpy(&stored, in + posOffset, sizeof(stored));
        if (stored.tag == PREENSAMP_POSITIONS_TAG && stored.start < stored.end && stored.loopStart < stored.end &&
            stored.end <= stored.frames && sampOldPosition(stored.start, stored.frames) == params_.oldStart &&
            sampOldPosition(stored.end, stored.frames) == params_.oldEnd &&
            sampOldPosition(stored.loopStart, stored.frames) == mod.oldLoopStart) {
            pos = stored;
        }
    }
    params_.pos = pos;

    PreenSampTuning tuning;
    memset(&tuning, 0, sizeof(tuning));
    tuning.tag = PREENSAMP_TUNING_TAG;
    tuning.gain = sampGainFromOldLevel(params_.oldLevel <= 200 ? params_.oldLevel : 200);
    const uint32_t tuningOffset = posOffset + sizeof(pos);
    if (mod.hasTuning == 1 && size >= tuningOffset + sizeof(tuning)) {
        PreenSampTuning stored;
        memcpy(&stored, in + tuningOffset, sizeof(stored));
        if (stored.tag == PREENSAMP_TUNING_TAG && stored.fine >= -PREENSAMP_FINE_MAX && stored.fine <= PREENSAMP_FINE_MAX) {
            tuning.fine = stored.fine;
            tuning.stereo = stored.stereo == 1 ? 1 : 0;
            if (stored.gain >= PREENSAMP_GAIN_OFF && stored.gain <= PREENSAMP_GAIN_MAX &&
                sampOldLevel(stored.gain) == params_.oldLevel) {
                tuning.gain = stored.gain;
            }
        }
    }
    params_.tuning = tuning;

    TimbreSharedParams shared;
    memcpy(&shared, in + sharedOffset, sizeof(shared));
    timbre_->setSharedParams(shared);

    // Resolve the sample this preset was saved with. Main loop only: this may
    // scan the card. A preset from the older magic carries no name, and a name
    // that no longer exists loads the built-in sample instead.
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
