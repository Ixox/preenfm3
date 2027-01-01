/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef DRUM909_ENGINE_H_
#define DRUM909_ENGINE_H_

#include "Drum909Params.h"
#include "SynthEngine.h"

constexpr uint32_t DRUM909_PRESET_MAGIC = 0x44393039;    // "D909", before the 808 models
constexpr uint32_t DRUM909_PRESET_MAGIC_V2 = 0x44393042; // "D90B"

struct drum909;

// Instruments that can use the 909 at the same time, one kit each.
#define DRUM909_KITS 2

/*
 * 9W9 TR-909 drum engine, with 808 models.
 *
 * The whole kit is carried by one voice (getMaxVoices() == 1). The carrier is
 * claimed on the first note and reused by later notes; the DSP rendering and
 * the 44.1 -> 47916 resampling come in Phase 5.
 */
class Drum909Engine : public SynthEngine {
public:
    Drum909Engine();

    void init(Timbre* timbre, SynthState* synthState) override;
    void afterNewParamsLoad() override;
    void initNewPreset() override;
    const char* const* getRandomizerNames() const override;
    void randomizePreset(int operatorRandom, int envelopeTypeRandom, int imRandom, int modulationRandom) override;
    void bindVoice(Voice* voice) override;
    void noteOn(char note, char velocity) override;
    void noteOff(char note) override;
    void killVoice(Voice* voice) override;
    void noteOffVoice(Voice* voice) override;
    void noteOffVoiceQuick(Voice* voice) override;
    uint8_t voicesNextBlock() override;
    const float* getReverbSendBlock() const override {
        return reverbSend_ ? reverbBlock_ : nullptr;
    }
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

    uint8_t getMaxVoices() const override {
        return 1;
    }
    bool supportsStepSequencer() const override {
        return false;
    }
    uint8_t getDrumCount() const override;
    void getDrum(int drum, DrumInfo& info) const override;
    int getDrumOfNote(uint8_t note) const override;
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
    template <class Engine, int PLACES> friend class EnginePlaces;

    // At most 30 samples left when a chunk is added.
    static const int kResampleRing = 64;
    static const int kResampleMask = 63;
    static const int kResampleChunk = 32;

    bool isSelected() const;
    void placeLost();
    void takeKit();
    void applyParams();
    void setDefaults();
    void clampParams();
    void resetResampler();

    Timbre* timbre_;
    SynthState* synthState_;
    int timbreNumber_;
    Drum909Params params_;
    Voice* carrier_;
    struct drum909* kit_; // nullptr when the instrument has none

    // 44.1 kHz 909 -> PREENFM_FREQUENCY resampler state.
    float ringL_[kResampleRing];
    float ringR_[kResampleRing];
    float ringRev_[kResampleRing];
    uint32_t ringHead_;
    uint32_t ringTail_;
    float phase_;

    // Reverb sends of the drums, summed.
    float reverbBlock_[BLOCK_SIZE];
    bool reverbSend_;
};

#endif
