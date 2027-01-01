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
 * One engine per timbre, each with its own sample. The PREENSAMP_MAX_VOICES (4)
 * stream voices are a pool shared by all of them, and a stereo voice takes two
 * places. Each voice has its own phase and stream window.
 *
 * The samples, the voice pool and the card are handled by PreenSampSample.
 * Notes, envelopes, modulation and presets are here. Without a file, the engine
 * plays the built-in sample.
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
    void prepareBlock() override;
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

    bool midiData(int timbre, const struct MidiData& data) override;
    void midiClockContinue(int songPosition) override;
    void midiClockStart() override;
    void midiClockSongPositionStep(int songPosition) override;

    void engineParamChanged(int paramId, int context, float oldValue, float newValue) override;
    uint8_t* getPatchMemory() override;
    void patchMemoryChanged() override;

    // The four stream voices are a pool shared by every PreenSamp timbre, so a
    // timbre's maximum is whatever the others left. Derived on the fly, never
    // stored: lowering another timbre frees voices here immediately.
    uint8_t getMaxVoices() const override;

    // Two places for a stereo voice.
    uint8_t placesPerVoice() const override {
        return stereo_ ? 2 : 1;
    }

    // A newly selected timbre takes one voice, or none when the pool is taken.
    uint8_t initialVoiceCount() const override {
        return getMaxVoices() > 0 ? 1 : 0;
    }
    // A sample is already a finished sound at its own level: no polyphony
    // headroom is applied, so a `Gain` of 0 dB plays a full-scale sample at
    // full scale. Four simultaneous voices can therefore reach 4x; the Mix volume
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
    void setDefaultParams();
    void setPosition(int paramId, uint32_t frame);
    float lfoIncrement() const;
    void measureFade();
    int placesLeft() const;
    bool wantsStereo() const;
    void updateStereo();
    void startEnvelope(int i);
    void releaseEnvelope(int i);
    void releaseEntry(int i);
    int entryForVoice(Voice* voice) const;
    int freeEntry() const;

    Timbre* timbre_;
    SynthState* synthState_;
    int timbreNumber_;
    PreenSampPatch params_;
    float bendFactor_ = 1.0f;
    // The sample is stereo, the setting is on and there were two places. Main loop.
    volatile bool stereo_ = false;
    // Voices before a stereo sample lowered them, and the number it left (0 = not lowered).
    uint8_t voicesBefore_ = 0;
    uint8_t loweredTo_ = 0;

    // The start actually used for playback. Latched (Option A): while a start
    // edit is debounced/pending, notes keep using this value (which matches the
    // still-valid preload window); it switches when the preload reloads.
    uint32_t activeStart_;

    // How much the two sides of the loop crossfade are alike, measured by the main
    // loop once the loop is stable. 0 = not at all, or not known yet.
    PreenSampLoop fadeLoop_ = {0, 0, 0};
    uint32_t fadeChangeMs_ = 0;
    volatile float fadeCorrelation_ = 0.0f;
    uint16_t fadeGeneration_ = 0;
    bool fadePending_ = false;

    // Per-voice state. One entry per simultaneously playing voice; the audio
    // ISR writes the shared sample stream state through streamIndex_.
    enum EnvStage : uint8_t { ENV_IDLE, ENV_ATTACK, ENV_DECAY, ENV_SUSTAIN, ENV_RELEASE };
    struct LfoState {
        float phase = 0.0f; // 0..1
        float random = 0.0f;
    };
    struct PreenSampVoice {
        Voice* voice = nullptr; // nullptr = entry free
        int stream = -1;        // sampVoiceAcquire() index, -1 = none
        uint32_t owner = 0;     // of the stream slot when the note took it
        // Read position in the source. One float would lose the fraction, and so
        // the pitch, after a few seconds of sample.
        uint32_t frame = 0;
        float frac = 0.0f; // 0..1
        uint8_t envStage = ENV_IDLE;
        float envLevel = 0.0f;
        float attackInc = 1.0f;
        float releaseInc = 1.0f;
        float velocityGain = 1.0f;
        float lastOut[2] = {0.0f, 0.0f}; // last sample played, left and right
        float fade[2] = {0.0f, 0.0f};    // what remains of the note this one replaced
        float fadeStep[2] = {0.0f, 0.0f};
        int fadeFrames = 0;
        // Env 2 and LFO move once per block.
        uint8_t env2Stage = ENV_IDLE;
        float env2Level = 0.0f;
        float env2ReleaseInc = 1.0f;
        LfoState lfo;
    };
    PreenSampVoice voices_[PREENSAMP_MAX_VOICES];

    static bool ownsStream(const PreenSampVoice& rv);
    static void releaseStream(PreenSampVoice& rv);
    void startEnv2(PreenSampVoice& rv);
    float nextEnv2(PreenSampVoice& rv);
    void applyFx1(PreenSampVoice& rv);
    static void moveLfo(LfoState& lfo, float newPhase);
    float lfoValue(const LfoState& lfo) const;

    // LFO shared by the notes when Restart is off.
    LfoState sharedLfo_;
    float lfoInc_ = 0.0f; // cycles per block

    // Musical position for the synced LFO, in sixteenth notes (0..64). It keeps
    // running at the last tempo when the clock stops.
    volatile float clockPosition_ = 0.0f;
    volatile float clockRate_;
    volatile uint32_t blocksSinceStep_ = 0;
};

#endif
