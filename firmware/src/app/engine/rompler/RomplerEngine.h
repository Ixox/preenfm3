/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef ROMPLER_ENGINE_H_
#define ROMPLER_ENGINE_H_

#include "RomplerParams.h"
#include "SynthEngine.h"

constexpr uint32_t ROMPLER_PRESET_MAGIC = 0x524F4D31; // "ROM1"

/*
 * ROM sample-playback engine (Phase 1 skeleton).
 *
 * One voice per timbre (getMaxVoices() == 1). Phase 1 plays a small built-in
 * sine table so the engine makes sound before any WAV/SD work; it is pitched
 * by the note relative to the sample's root note and looped.
 *
 * Only one timbre may own the engine at a time: the last timbre to play a note
 * becomes the owner and previous owners go silent (a single shared stream is
 * the long-term design, so the ownership rule is enforced from the start).
 */
class RomplerEngine : public SynthEngine {
public:
    RomplerEngine();

    void init(Timbre* timbre, SynthState* synthState) override;
    void afterNewParamsLoad() override;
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

    void engineParamChanged(int paramId, int context, float oldValue, float newValue) override;
    uint8_t* getPatchMemory() override;
    void patchMemoryChanged() override;

    uint8_t getMaxVoices() const override {
        return 1;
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
    void stopCarrier();
    void startEnvelope();
    void releaseEnvelope();

    Timbre* timbre_;
    SynthState* synthState_;
    int timbreNumber_;
    RomplerParams params_;
    Voice* carrier_;

    // Fractional read position into the built-in table (in table samples).
    float phase_;

    // Simple attack / release envelope.
    enum EnvStage : uint8_t { ENV_IDLE, ENV_ATTACK, ENV_SUSTAIN, ENV_RELEASE };
    uint8_t envStage_;
    float envLevel_;
    float attackInc_;
    float releaseInc_;
};

#endif
