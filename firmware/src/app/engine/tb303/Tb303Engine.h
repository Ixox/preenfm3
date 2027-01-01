/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef TB303_ENGINE_H_
#define TB303_ENGINE_H_

#include "SynthEngine.h"
#include "Tb303Params.h"
#include "drive.h"
#include "open303/rosic_Open303.h"

constexpr uint32_t TB303_PRESET_MAGIC = 0x54333033; // "T303"

// Instruments that can use the 303 at the same time, one synth each.
#define TB303_SYNTHS 2

struct Tb303Synth {
    rosic::Open303 engine;
    drive::Drive drive;
};

/*
 * Monophonic TB-303 acid engine (Open303 + Devilfish mods + drive).
 *
 * One carrier voice per timbre (getMaxVoices() == 1). Open303 is monophonic;
 * accent is velocity >= 100 and slide is a note-on arriving before the previous
 * note-off, both handled inside Open303::noteOn().
 *
 * The band-limited wavetables are shared, const, in flash (see
 * open303/rosic_MipMappedWaveTable.h, TB303_STATIC_TABLES); only the small
 * filter/envelope state is per instance.
 */
class Tb303Engine : public SynthEngine {
public:
    Tb303Engine();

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
    bool midiData(int timbre, const struct MidiData& data) override;
    bool midiParamFeedback(int paramId, int context, float newValue, struct MidiParamMessage& out) const override;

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
    template <class Engine, int PLACES> friend class EnginePlaces;

    bool isSelected() const;
    void placeLost();
    void takeSynth();
    void applyAllParams();
    void applyParam(int paramId);
    void applyDevilMods();

    Timbre* timbre_;
    SynthState* synthState_;
    int timbreNumber_;

    Tb303Params params_;
    Tb303Synth* synth_; // nullptr when the instrument has none
    Voice* carrier_;

    // Decay range depends on the Devilfish switch (stock vs Devilfish).
    double decayMin_;
    double decayMax_;
};

#endif
