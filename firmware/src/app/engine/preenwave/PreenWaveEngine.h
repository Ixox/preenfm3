/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef PREENWAVE_ENGINE_H_
#define PREENWAVE_ENGINE_H_

#include "Common.h"
#include "PreenWaveDsp.h"
#include "PreenWaveParams.h"
#include "SynthEngine.h"

// "PWV1".
constexpr uint32_t PREENWAVE_PRESET_MAGIC = 0x50575631;
// "PWT2": without the names of the files.
constexpr uint32_t PREENWAVE_OLD_PRESET_MAGIC = 0x50575432;

/*
 * PreenWave: two wavetable oscillators, sub, noise and a stereo filter, with 3
 * envelopes, 3 LFOs and a matrix. At most PW_MAX_VOICES voices play at once,
 * over all the instruments, and fewer when their CPU cost is over budget (see
 * the costs in PreenWaveEngine.cpp). See doc/preenwave_engine.md.
 */
class PreenWaveEngine : public SynthEngine {
public:
    PreenWaveEngine();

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
    void prepareBlock() override;
    void glide() override {
    }
    void gateFx() override {
    }
    void setMatrixSource(SourceEnum source, float value) override;
    void setMatrixSourceMPE(uint8_t channel, SourceEnum source, float value) override;
    void resetMatrixDestination(float oldValue) override {
    }
    void setMatrixPolyAfterTouch(uint8_t note, float value) override;
    void noteOnMpe(uint8_t channel, uint8_t note, uint8_t velocity) override;
    void noteOffMpe(uint8_t channel, uint8_t note, uint8_t velocity) override;

    void engineParamChanged(int paramId, int context, float oldValue, float newValue) override;
    uint8_t* getPatchMemory() override;
    void patchMemoryChanged() override;

    bool midiData(int timbre, const struct MidiData& data) override;
    bool midiParamFeedback(int paramId, int context, float newValue, struct MidiParamMessage& out) const override;
    void midiClockContinue(int songPosition) override;
    void midiClockStart() override;
    void midiClockStop() override;
    void midiClockSongPositionStep(int songPosition) override;
    uint8_t getMaxVoices() const override {
        return PW_MAX_VOICES;
    }
    // +2 dB: closer to PFM3, with room for big chords.
    float voiceSumGain() const override {
        return 0.25f;
    }
    bool supportsStepSequencer() const override {
        return false;
    }

    uint32_t getStorageMagic() const override;
    int getStorageNameOffset(uint32_t magic) const override;
    const char* getStorageDefaultName() const override;
    uint32_t getStorageBlob(uint8_t* out, uint32_t maxSize, const TimbreSharedParams& shared) override;
    bool loadStorageBlob(const uint8_t* in, uint32_t size, uint32_t magic) override;

    // The last note played that still sounds, or nullptr. For the editor.
    const PreenWaveVoice* lastVoice() const;
    // Chooses a .wav file for an oscillator. PW_TABLE must then be set to
    // PW_FACTORY_TABLES. Main loop only.
    void setFile(int osc, const char* name);
    PreenWaveFileState getFileState(int osc) const {
        return fileState_[osc];
    }
    // The table heard, or shown while a file is loaded.
    const int16_t* getTable(int osc) const {
        return patch_.osc[osc].table;
    }
    // The file used by an oscillator of an instrument, or nullptr.
    static const char* wantedFile(int timbre, int osc);
    // Gives the loaded files to all the instruments.
    static void findTables();

    // Phase of the LFO common to all the notes. For the editor.
    float lfoPhase(int lfo) const {
        return patch_.lfo[lfo].phase;
    }

private:
    void updatePatch();
    void setParamFromMidi(int paramId, float value);
    bool setParamFromCc(int paramId, int ccValue);
    void findTable(int osc);
    void setRandomParam(int paramId, float value);
    void randomizeOscillators(int amount);
    void randomizeEnvelopes(int type);
    void randomizeFilter(int amount);
    void randomizeModulation(int amount);
    bool isActive(int osc) const;
    bool isTarget(int dest) const {
        return (targets_ >> dest & 1) != 0;
    }
    int voiceCost(int copiesA, int copiesB) const;
    int fixedCost() const;
    int voicesCost(const PreenWaveEngine* except, int& voices) const;
    int roomFor(int cost) const;
    bool makeRoom(int cost);
    void keepBudget();
    void fadeVoice(Voice* voice);
    void startVoice(Voice* voice, int note, int velocity);
    void playNote(int note, int velocity, int channel);
    void stopNote(int note, int channel);
    void applyMode();
    void playMono(int note, int velocity, int channel, bool tied);
    void moveVoice(Voice* voice, int note, int channel);
    void copyMpe(int slot);
    void startGlide(Voice* voice, float from, bool tied);
    Voice* monoVoice() const;
    void holdNote(int note, int velocity, int channel);
    bool dropNote(int note, int channel);
    void silence(Voice* voice);
    float noteFrequency(int note) const;
    void releaseVoice(Voice* voice);

    Timbre* timbre_;
    SynthState* synthState_;
    int timbreNumber_;
    PreenWaveParams params_;
    PreenWavePatch patch_;
    volatile bool patchChanged_;
    const int16_t* fileTable_[2];
    PreenWaveFileState fileState_[2];
    uint32_t targets_; // one bit for each target of the connections
    // Tempo, measured between two steps of the clock.
    uint32_t blocksSinceStep_;
    bool clockRuns_;
    // Mode of the notes played now: PW_MODE from the next note or block.
    int mode_;
    float lastFrequency_; // of the last note, 0 before the first one
    // Keys down, the last one at the end.
    struct HeldNote {
        uint8_t note, velocity;
        int8_t channel; // MPE, or -1
    };
    static const int kMaxHeld = 16;
    HeldNote held_[kMaxHeld];
    int heldCount_;
    static PreenWaveVoice voiceStates_[MAX_NUMBER_OF_VOICES];

    // What the budget must know of each voice, by slot.
    struct VoiceUse {
        PreenWaveEngine* owner; // nullptr when the voice is silent or fading
        uint32_t order;
        float tailLeft, tailRight; // last sample of the note it replaces
        int8_t channel;            // MPE, or -1
    };
    static VoiceUse use_[MAX_NUMBER_OF_VOICES];
    static uint32_t nextOrder_;
    static PreenWaveEngine* instances_[NUMBER_OF_TIMBRES];

    // Kept for the next note of the channel. MPE is only for one instrument.
    struct MpeChannel {
        float pressure, bend, slide;
    };
    static MpeChannel mpe_[16];
};

#endif
