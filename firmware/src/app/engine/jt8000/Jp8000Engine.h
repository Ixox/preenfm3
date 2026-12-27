/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef JP8000_ENGINE_H_
#define JP8000_ENGINE_H_

#include "Common.h"
#include "Jp8000Params.h"
#include "SynthEngine.h"

class JpCore;
class Timbre;
class SynthState;
class Voice;

/*
 * JP-8000 virtual analog engine, ported from bk40-home/Jteensy8000.
 * One shared JT voice pool: only the timbre that owns it renders.
 */
class Jp8000Engine : public SynthEngine {
public:
    Jp8000Engine();

    void init(Timbre* timbre, SynthState* synthState) override;
    void afterNewParamsLoad() override;
    // The core's voices are quiet so the FX are not overdriven: x3 here.
    float voiceSumGain() const override {
        return 0.6f;
    }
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

    void engineParamChanged(int paramId, int context, float oldValue, float newValue) override;
    uint8_t* getPatchMemory() override;
    void patchMemoryChanged() override;
    bool supportsStepSequencer() const override {
        return false;
    }
    // SynthCore runs its own arpeggiator, so Timbre must hand it raw notes
    // instead of running preenFM3's arp first.
    bool usesOwnArpeggiator() const override {
        return true;
    }
    // Unison needs several voices for the same note, so a repeated note takes a
    // fresh voice instead of restarting the one already playing it.
    bool reusesSameNoteVoice() const override {
        return false;
    }
    uint8_t getMaxVoices() const override;
    uint8_t getPlayMode() const override;
    bool midiData(int timbre, const struct MidiData& data) override;
    void handleSysex(const uint8_t* data, uint16_t size) override;
    bool midiParamFeedback(int paramId, int context, float newValue, struct MidiParamMessage& out) const override;
    bool midiPatchParam(int timbre, int index, struct MidiParamMessage& out) const override;

    uint32_t getStorageMagic() const override;
    int getStorageNameOffset(uint32_t magic) const override;
    const char* getStorageDefaultName() const override;
    uint32_t getStorageBlob(uint8_t* out, uint32_t maxSize, const TimbreSharedParams& shared) override;
    bool loadStorageBlob(const uint8_t* in, uint32_t size, uint32_t magic) override;

private:
    void applyParams();
    void syncParamsFromStore();
    void applyAllocatorParams(int paramId);
    bool ownsCore() const;

    Voice* claimVoice(int note);
    bool isOurs(Voice* voice) const;

    Timbre* timbre_;
    SynthState* synthState_;
    int timbreNumber_;
    // Render until the core is idle, whatever the voices are doing.
    bool awake_ = false;
    uint8_t killedCount_ = 0;
    Jp8000Params params_;
};

#endif
