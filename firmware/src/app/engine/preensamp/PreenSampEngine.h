/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef PREENSAMP_ENGINE_H_
#define PREENSAMP_ENGINE_H_

#include "PreenSampParams.h"
#include "PreenSampSample.h"
#include "SynthEngine.h"

constexpr uint32_t PREENSAMP_PRESET_MAGIC = 0x50534D50; // "PSMP"

// Bytes reserved for the sample base name in a preset ("KICK.WAV" + NUL).
constexpr uint32_t kSampleNameSize = 13;

/*
 * PreenSamp sample-playback engine.
 *
 * Up to PREENSAMP_MAX_VOICES (4) simultaneous voices per timbre. Each voice has
 * its own phase and stream window; the sample data (preload cache and shared
 * file handle) is global. The engine is silent until a WAV is loaded.
 *
 * Only one timbre may own the engine at a time: the last timbre to play a note
 * becomes the owner and previous owners go silent (a single shared stream is
 * the design, so the ownership rule is enforced from the start).
 */
class PreenSampEngine : public SynthEngine {
public:
    PreenSampEngine();

    void init(Timbre* timbre, SynthState* synthState) override;
    void afterNewParamsLoad() override;
    void initNewPreset() override;
    void bindVoice(Voice* voice) override;
    void noteOn(char note, char velocity) override;
    void noteOff(char note) override;
    void killVoice(Voice* voice) override;
    void noteOffVoice(Voice* voice) override;
    void noteOffVoiceQuick(Voice* voice) override;
    uint8_t voicesNextBlock() override;
    void prepareBlock() override {
    }
    void glide() override {
    }
    void gateFx() override {
    }
    void setMatrixSource(SourceEnum source, float value) override {
    }
    void setMatrixSourceMPE(uint8_t channel, SourceEnum source, float value) override {
    }
    void resetMatrixDestination(float oldValue) override {
    }
    void setMatrixPolyAfterTouch(uint8_t note, float value) override {
    }
    void noteOnMpe(uint8_t channel, uint8_t note, uint8_t velocity) override;
    void noteOffMpe(uint8_t channel, uint8_t note, uint8_t velocity) override;
    void mainLoopTask() override;
    void notifyFileChanged(FileChangeType type, const char* path) override;

    void engineParamChanged(int paramId, int context, float oldValue, float newValue) override;
    uint8_t* getPatchMemory() override;
    void patchMemoryChanged() override;

    // The four stream voices are a pool shared by every PreenSamp timbre, so a
    // timbre's maximum is whatever the others left. Derived on the fly, never
    // stored: lowering another timbre frees voices here immediately.
    uint8_t getMaxVoices() const override;

    // A newly selected timbre takes one voice, or none when the pool is taken.
    uint8_t initialVoiceCount() const override {
        return getMaxVoices() > 0 ? 1 : 0;
    }
    // A sample is already a finished sound at its own level: no polyphony
    // headroom is applied, so `level` 100 plays a full-scale sample at full
    // scale. Four simultaneous voices can therefore reach 4x; the Mix volume
    // is the control for that, as on any sampler.
    float voiceSumGain() const override {
        return 0.35f;
    }
    bool supportsStepSequencer() const override {
        return false;
    }
    bool reusesSameNoteVoice() const override {
        return false;
    }
    bool supportsDeferredSteal() const override {
        return false;
    }

    uint32_t getStorageMagic() const override;
    int getStorageNameOffset(uint32_t magic) const override;
    const char* getStorageDefaultName() const override;
    uint32_t getStorageBlob(uint8_t* out, uint32_t maxSize, const TimbreSharedParams& shared) override;
    bool loadStorageBlob(const uint8_t* in, uint32_t size, uint32_t magic) override;

private:
    void applyParams();
    void startEnvelope(int i);
    void releaseEnvelope(int i);
    void releaseEntry(int i);
    int entryForVoice(Voice* voice) const;
    int freeEntry() const;

    Timbre* timbre_;
    SynthState* synthState_;
    int timbreNumber_;
    PreenSampParams params_;

    // The start actually used for playback. Latched (Option A): while a start
    // edit is debounced/pending, notes keep using this value (which matches the
    // still-valid preload window); it switches when the preload reloads.
    uint16_t activeStart_;

    // Per-voice state. One entry per simultaneously playing voice; the audio
    // ISR writes the shared sample stream state through streamIndex_.
    enum EnvStage : uint8_t { ENV_IDLE, ENV_ATTACK, ENV_SUSTAIN, ENV_RELEASE };
    struct PreenSampVoice {
        Voice* voice = nullptr; // nullptr = entry free
        int stream = -1;        // sampVoiceAcquire() index, -1 = none
        float phase = 0.0f;     // fractional read position in source frames
        uint8_t envStage = ENV_IDLE;
        float envLevel = 0.0f;
        float attackInc = 1.0f;
        float releaseInc = 1.0f;
    };
    PreenSampVoice voices_[PREENSAMP_MAX_VOICES];
};

#endif
