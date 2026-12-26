/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef FMINI_ENGINE_H_
#define FMINI_ENGINE_H_

#include "Common.h"
#include "FminiDsp.h"
#include "FminiParams.h"
#include "SynthEngine.h"

constexpr uint32_t FMINI_PRESET_MAGIC = 0x464D4E31; // "FMN1"

/*
 * Minimoog-style engine, ported from fmini-1 / Felucca-Engines (MIT).
 *
 * Polyphonic: one ANALOG voice per preenFM3 voice slot. The DSP is fixed point
 * and lives in FminiDsp.c (single translation unit with the vendored sources);
 * this class owns the parameters, the voice allocation and the int32 -> float
 * conversion.
 */
class FminiEngine : public SynthEngine {
public:
    FminiEngine();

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

    void engineParamChanged(int paramId, int context, float oldValue, float newValue) override;
    uint8_t* getPatchMemory() override;
    void patchMemoryChanged() override;

    bool midiData(int timbre, const struct MidiData& data) override;
    bool midiParamFeedback(int paramId, int context, float newValue, struct MidiParamMessage& out) const override;
    bool supportsStepSequencer() const override {
        return false;
    }

    uint32_t getStorageMagic() const override;
    int getStorageNameOffset(uint32_t magic) const override;
    const char* getStorageDefaultName() const override;
    uint32_t getStorageBlob(uint8_t* out, uint32_t maxSize, const TimbreSharedParams& shared) override;
    bool loadStorageBlob(const uint8_t* in, uint32_t size, uint32_t magic) override;

private:
    void applyParams();
    void releaseVoice(Voice* voice);
    void renderVoice(Voice* voice);

    Timbre* timbre_;
    SynthState* synthState_;
    int timbreNumber_;

    struct track* track_;
    FminiParams params_;
};

#endif
