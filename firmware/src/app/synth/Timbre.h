/*
 * Copyright 2013 Xavier Hosxe
 *
 * Author: Xavier Hosxe (xavier <.> hosxe < a t > gmail.com)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef TIMBRE_H_
#define TIMBRE_H_

#include "Common.h"
#include "MixerState.h"
#include "SharedParams.h"
#include "SynthEngine.h"
#include "TimbreParams.h"
#include "engine/pfm3/Pfm3Param.h"
#include "engine/pfm3/Pfm3Preset.h"
#include "event_scheduler.h"
#include "note_stack.h"

extern float panTable[];

// Reference level of the per-timbre chain: the gain applied to the summed
// voices before the compressor and saturators, which are calibrated around it.
#define TIMBRE_CHAIN_REF 0.2f
class Voice;
class VoicePool;

enum { CLOCK_OFF, CLOCK_INTERNAL, CLOCK_EXTERNAL };

class Timbre {
    friend class Dx7SynthEngine;
    friend class Preenfm3Engine;
    friend class ByosEngine;
    friend class Drum909Engine;
    friend class Tb303Engine;
    friend class FminiEngine;
    friend class PreenSampEngine;
    friend class Jp8000Engine;
    friend class PreenWaveEngine;

public:
    Timbre();
    virtual ~Timbre();
    void init(SynthState* synthState, int timbreNumber);
    void setVoiceNumber(int v, int n);
    void initVoicePointer(int n, Voice* voice);
    void updateArpegiatorInternalClock();
    void cleanNextBlock();
    void prepareMatrixForNewBlock();
    uint8_t voicesNextBlock();
    void glide();
    void voicesToTimbre(float volumeGain);
    void gateFx();

    // PFM3 implementations called by Preenfm3Engine.
    void afterNewParamsLoad();
    void setParamValue(int index, float oldValue, float newValue);
    // Arp/Fx write path: addresses the parameter directly, no flat layout index.
    void setCommonParamValue(CommonParamId cid, float newValue);
    void applyCommonSideEffects(CommonParamId cid, float newValue);
    void setSharedParamFromMidi(CommonParamId cid, float newValue);
    CommonParamId getSharedParamId(SharedParamId param) const;
    bool decodeSharedControlChange(uint8_t cc, uint8_t value, SharedParamId& param, float& scaledValue) const;
    void setPresetNameChar(int index, char c);
    // `notify` is false for internally generated names (engine change, new
    // preset), so the console only reports user-visible renames.
    void setPresetName(const char* name, bool notify = true);
    void setNewPresetName();
    // Arpeggiator and effects, shared by all engines.
    void resetSharedSettings();
    void engineParamChanged(int paramId, int context, float oldValue, float newValue);
    uint32_t getStorageMagic() const;
    uint32_t getStorageBlob(uint8_t* out, uint32_t maxSize);
    bool loadStorageBlob(const uint8_t* in, uint32_t size, uint32_t magic);
    bool loadStorageBlob(const uint8_t* in, uint32_t size, SynthEngineType engine, uint32_t magic);
    int getStorageNameOffset(uint32_t magic) const;
    const char* getStorageDefaultName(uint32_t magic) const;
    void setSharedParams(const TimbreSharedParams& shared);
    void setArpAdvanced(const ArpAdvancedParams& arp);
    void setArpUserPattern(int index, arp_pattern_t pattern);
    void setNewEffectParam(int encoder);
    // Arpegiator
    void arpeggiatorNoteOn(char note, char velocity);
    void arpeggiatorNoteOff(char note);
    void StartArpeggio();
    void StepArpeggio();
    void Start();
    void arpeggiatorSetHoldPedal(uint8_t value);
    void setLatchMode(uint8_t value);
    void setDirection(uint8_t value);
    void setNewBPMValue(float bpm);
    void setArpeggiatorClock(float bpm);
    void resetArpeggiator();
    uint16_t getArpeggiatorPattern() const;
    // Step of the pattern played now, -1 when the arpeggiator does not play.
    int getArpeggiatorStep() const;

    void noteOn(char note, char velocity);
    void noteOff(char note);

    void setEngine(SynthEngineType engine);
    // From the Mixer: going back to the engine this instrument had first gives
    // back its name, arpeggiator and effects.
    void changeEngine(SynthEngineType engine);
    // The next change remembers the engine in use. A preset was loaded.
    static void forgetOriginalEngine() {
        originalEngine_.timbre = 0;
    }
    SynthEngineType getEngine() const {
        return engine_;
    }

    uint8_t getEngineMaxVoices() const {
        return engineImpl_ != nullptr ? engineImpl_->getMaxVoices() : MAX_NUMBER_OF_VOICES;
    }

    uint8_t getEngineInitialVoices() const {
        return engineImpl_ != nullptr ? engineImpl_->initialVoiceCount() : MAX_NUMBER_OF_VOICES;
    }

    int8_t getTimbreNumber() const {
        return timbreNumber_;
    }

    bool supportsDeferredSteal() const {
        return engineImpl_->supportsDeferredSteal();
    }

    bool supportsStepSequencer() const {
        return engineImpl_->supportsStepSequencer();
    }

    uint8_t getDrumCount() const {
        return engineImpl_ != nullptr ? engineImpl_->getDrumCount() : 0;
    }
    void getDrum(int drum, DrumInfo& info) const {
        engineImpl_->getDrum(drum, info);
    }
    int getDrumOfNote(uint8_t note) const {
        return engineImpl_->getDrumOfNote(note);
    }

    bool midiData(const struct MidiData& data);

    void handleSysex(const uint8_t* data, uint16_t size) {
        engineImpl_->handleSysex(data, size);
    }

    bool midiPatchParam(int timbre, int index, struct MidiParamMessage& out) const {
        return engineImpl_->midiPatchParam(timbre, index, out);
    }

    void startNrpnResponse(uint8_t channel, uint16_t address, uint16_t value) {
        engineImpl_->startNrpnResponse(channel, address, value);
    }

    const struct MidiParamMessage* getNextNrpn() {
        return engineImpl_->getNextNrpn();
    }

    bool midiParamFeedback(int paramId, int context, float newValue, struct MidiParamMessage& out) const {
        return engineImpl_->midiParamFeedback(paramId, context, newValue, out);
    }

    void loadDx7Patch(const uint8_t* packedPatch);
    uint8_t* getPatchMemory() {
        return engineImpl_->getPatchMemory();
    }
    void patchMemoryChanged() {
        engineImpl_->patchMemoryChanged();
    }

    void noteOnMPE(uint8_t channel, uint8_t note, uint8_t velocity);
    void noteOffMPE(uint8_t channel, uint8_t note, uint8_t velocityOff);

    inline void engineNoteOn(char note, char velocity) {
        engineImpl_->noteOn(note, velocity);
    }

    inline void engineNoteOff(char note) {
        engineImpl_->noteOff(note);
    }

    // Main-loop (non-ISR) task forwarded to the active engine.
    inline void mainLoopTask() {
        if (engineImpl_ != nullptr) {
            engineImpl_->mainLoopTask();
        }
    }

    void initVoicePool(VoicePool* pool) {
        voicePool_ = pool;
    }

    void numberOfVoicesChanged(uint8_t newNumberOfVoices);
    void trimActiveVoices(int count);

    int getMaxVoices() const {
        return maxVoices_;
    }
    NoteStack& getNoteStack() {
        return note_stack_;
    }
    void processMidiClock() {
        OnMidiClock();
    }
    void applyTimbreFx() {
        fxAfterBlock();
    }
    bool adoptVoiceFromPool(Voice* voice, int voiceIndex) {
        return adoptVoice(voice, voiceIndex);
    }
    void dropVoiceToPool(int voiceIndex) {
        dropVoice(voiceIndex);
    }
    int getNumberOfVoices() const {
        return (int)numberOfVoices_;
    }
    int getVoiceNumber(int index) const {
        return voiceNumber_[index];
    }

    void removeActiveVoice(int voiceIndex);
    void clearActiveVoices();

    void lfoValueChange(int currentRow, int encoder, float newValue);

    void setHoldPedal(int value);

    void resetMatrixDestination(float oldValue);

    void setMatrixSource(enum SourceEnum source, float newValue);
    void setMatrixSourceMPE(uint8_t channel, enum SourceEnum source, float newValue);

    void setMatrixPolyAfterTouch(uint8_t note, float newValue);
    void verifyLfoUsed(int encoder, float oldValue, float newValue);

    void midiClockStop() {
        OnMidiStop();
    }

    void midiClockContinue(int songPosition);
    void midiClockStart();
    void midiClockSongPositionStep(int songPosition);

    uint8_t getPlayMode() const {
        return engineImpl_->getPlayMode();
    }
    void initNewPreset() {
        stopPlayingNow();
        resetSharedSettings();
        engineImpl_->initNewPreset();
        setNewPresetName();
        presetReplaced();
    }
    void randomizePreset(int operatorRandom, int envelopeTypeRandom, int imRandom, int modulationRandom) {
        engineImpl_->randomizePreset(operatorRandom, envelopeTypeRandom, imRandom, modulationRandom);
    }
    const char* const* getRandomizerNames() const {
        return engineImpl_->getRandomizerNames();
    }
    // FX1, FX2 and reverb send, for any engine. 0 = no change, 3 = strongest.
    void randomizeEffects(int effectRandom);
    int getStepSelection(int which) const {
        return engineImpl_->getStepSelection(which);
    }
    void setStepSelection(int which, int step) {
        engineImpl_->setStepSelection(which, step);
    }

    TimbreSharedParams& sharedParams() {
        return sharedParams_[timbreNumber_];
    }
    const TimbreSharedParams& sharedParams() const {
        return sharedParams_[timbreNumber_];
    }

    void updateVoiceMatrix(Voice* voice, int note, int velocity) {
        engineImpl_->updateVoiceMatrix(voice, note, velocity);
    }

    float* getSampleBlock() {
        return sampleBlock_;
    }

    const float* getReverbSendBlock() const {
        return numberOfVoices_ > 0 ? engineImpl_->getReverbSendBlock() : nullptr;
    }

    const float* getSampleBlock() const {
        return sampleBlock_;
    }

    int8_t voiceNumber_[MAX_NUMBER_OF_VOICES];

    // Midi note response
    // Midi Note Scale
    void updateMidiNoteScale(int scale);

    // Do matrix use LFO
    bool isLfoUsed(int lfo) {
        return engineImpl_->isLfoUsed(lfo);
    }

    uint8_t getLowerNote() {
        return lowerNote_;
    }
    float getLowerNoteFrequency() {
        return lowerNoteFrequency_;
    }

    char* getPresetName() {
        return sharedParams().presetName;
    }

    float getNumberOfVoiceInverse() {
        return numberOfVoiceInverse_;
    }

    bool isUnisonMode() {
        return engineImpl_->isUnisonMode();
    }

    // Turns the 0.2 chain reference level into the engine's own voice sum
    // gain. Applied after the compressor and saturation stages so their
    // calibration (thresholds and drive are in dBFS around 0.2) is untouched.
    float getOutputTrim() const {
        return engineImpl_ != nullptr ? (engineImpl_->voiceSumGain() / TIMBRE_CHAIN_REF) : 1.0f;
    }

    void stopPlayingNow();
    void allNoteOff();
    void allNoteOffQuick();
    void allSoundOff();
    void noteOffVoice(Voice* voice);
    void noteOffVoiceQuick(Voice* voice);
    void killVoice(Voice* voice);
    void startVoiceAfterTransfer(Voice* voice, int note, float noteFrequency, uint8_t velocity, float phase, bool alreadyOff);
    void completeVoiceTransfer(Voice* voice, int poolIndex, VoicePool* pool);

    void setMPESetting(uint8_t mpeSetting) {
        mpeSetting_ = mpeSetting;
    }

    uint8_t getMPESetting() {
        return mpeSetting_;
    }

private:
    void clampVoicesToEngineMax();
    int allocateVoice(int note);
    int reuseVoice(int voiceIndex);
    bool adoptVoice(Voice* voice, int voiceIndex);
    void dropVoice(int voiceIndex);
    int countPendingVoices() const;
    bool ensureActiveVoices(int count);
    void clearMpeMapping(int voiceIndex);

    // MiniPal Arpegiator
    void SendLater(uint8_t note, uint8_t velocity, uint8_t when, uint8_t tag);
    void SendScheduledNotes();
    void FlushQueue();
    void Tick();
    void OnMidiContinue();
    void OnMidiStart();
    void OnMidiStop();
    void OnMidiClock();
    void SendNote(uint8_t note, uint8_t velocity, int stepMode = -1);
    void updateArpStrum();
    void stopArpRatchet();
    void updateArpRatchet();
    int getArpStepTicks() const;
    uint16_t getArpeggiatorAccentMask() const;
    int getArpeggiatorPatternLength() const;
    int getArpeggiatorStepMode() const;
    void updateArpPresetCache(int pattern) const;
    void resetArpPatternState();

    /** --------------FX conf--------------  */
    void fxAfterBlock();
#ifdef FX2_ENABLED
    __attribute__((noinline)) void fx2Flange(float matrixFilterFrequency, float matrixFilterParam2, float gainTmp);
    __attribute__((noinline)) void fx2Chorus(float matrixFilterFrequency, float matrixFilterParam2, float matrixFilterPan, float gainTmp);
    __attribute__((noinline)) void fx2Dimension(float matrixFilterFrequency, float matrixFilterParam2, float gainTmp);
    __attribute__((noinline)) void fx2Doubler(float matrixFilterFrequency, float matrixFilterParam2, float matrixFilterPan, float gainTmp);
    __attribute__((noinline)) void fx2Tripler(float matrixFilterFrequency, float matrixFilterParam2, float matrixFilterPan, float gainTmp);
    __attribute__((noinline)) void fx2Bode(float matrixFilterFrequency, float matrixFilterParam2, float matrixFilterPan, float gainTmp);
    __attribute__((noinline)) void fx2Wide(float matrixFilterFrequency, float matrixFilterParam2, float matrixFilterPan, float gainTmp);
    __attribute__((noinline)) void fx2DelayCrunch(float matrixFilterFrequency, float matrixFilterParam2, float matrixFilterPan,
                                                  float gainTmp);
    __attribute__((noinline)) void fx2PingPong(float matrixFilterFrequency, float matrixFilterParam2, float matrixFilterPan, float gainTmp);
    __attribute__((noinline)) void fx2Diffuser(float matrixFilterFrequency, float matrixFilterParam2, float matrixFilterPan, float gainTmp);
    __attribute__((noinline)) void fx2Grain1(float matrixFilterFrequency, float matrixFilterParam2, float matrixFilterPan, float gainTmp);
    __attribute__((noinline)) void fx2Grain2(float matrixFilterFrequency, float matrixFilterParam2, float matrixFilterPan, float gainTmp);
    __attribute__((noinline)) void fx2StereoBp(float matrixFilterFrequency, float matrixFilterParam2, float matrixFilterPan, float gainTmp);
#endif
    void initFx();
    float delayInterpolation(float readPos, float buffer[], int bufferLenM1);
    float delayInterpolation2(float readPos, float buffer[], int bufferLenM1, int offset);
    __attribute__((noinline)) float delayInterpolationHermite(float readPos, const float buffer[], int bufferLenM1, int offset);
    float hermiteInterpolation(float frac, float xm1, float x0, float x1, float x2);
    float iirFilter(float x, float a0, float* yn1, float* yn2, float* xn1, float* xn2);

    int prevFx2Type_ = 0;
    bool newNotePlayed_ = false;

#define delayBufferSize 2048

#ifdef FX2_ENABLED
    static float delayBuffer[NUMBER_OF_TIMBRES][delayBufferSize];
    float* delayBuffer_;
#endif

    float param1S_ = 0;
    float matrixFilterFrequencyS_ = 0;
    float param2S_ = 0;
    float delaySize1_ = 0, delaySize2_ = 0, delaySize3_ = 0;
    float feedback_ = 0;
    float shift_ = 0, shift2_ = 0;
    int delayWritePos_ = 0;
    float delayWritePosF_ = 0;
    float delayReadPos_ = 0;
    float delayReadPos2_ = 0;
    float delayReadFrac_ = 0;
    float delayReadFrac2_ = 0;

    float low1_ = 0, band1_ = 0;
    float low2_ = 0, band2_ = 0;
    float low3_ = 0, band3_ = 0;
    float low4_ = 0, band4_ = 0;
    float low5_ = 0, band5_ = 0;
    float low6_ = 0, band6_ = 0;

    float feedbackInput_ = 0;

    // hp filter
    float hp_in_y0_ = 0;
    float hp_in_y1_ = 0;
    float hp_in_x1_ = 0;
    float hp_in2_y0_ = 0;
    float hp_in2_y1_ = 0;
    float hp_in2_x1_ = 0;

    // allpass filters
    float _ly1_ = 0;
    float _lx1_ = 0;
    float _ly2_ = 0;
    float _lx2_ = 0;

    // frequency shifter / lowpass filter (hb1 - hb3) / allpass hb4 / hipass hb5
    float hb1_x1_ = 0, hb1_x2_ = 0, hb1_y1_ = 0, hb1_y2_ = 0;
    float hb2_x1_ = 0, hb2_x2_ = 0, hb2_y1_ = 0, hb2_y2_ = 0;
    float hb3_x1_ = 0, hb3_x2_ = 0, hb3_y1_ = 0, hb3_y2_ = 0;
    float hb4_x1_ = 0, hb4_x2_ = 0, hb4_y1_ = 0, hb4_y2_ = 0;
    float hb5_x1_ = 0, hb5_x2_ = 0, hb5_y1_ = 0, hb5_y2_ = 0;
    float hb6_x1_ = 0, hb6_x2_ = 0, hb6_y1_ = 0, hb6_y2_ = 0;
    float hb7_x1_ = 0, hb7_x2_ = 0, hb7_y1_ = 0, hb7_y2_ = 0;
    float hb8_x1_ = 0, hb8_x2_ = 0, hb8_y1_ = 0, hb8_y2_ = 0;
    float* hb_x1_[8] = {&hb1_x1_, &hb2_x1_, &hb3_x1_, &hb4_x1_, &hb5_x1_, &hb6_x1_, &hb7_x1_, &hb8_x1_};
    float* hb_x2_[8] = {&hb1_x2_, &hb2_x2_, &hb3_x2_, &hb4_x2_, &hb5_x2_, &hb6_x2_, &hb7_x2_, &hb8_x2_};
    float* hb_y1_[8] = {&hb1_y1_, &hb2_y1_, &hb3_y1_, &hb4_y1_, &hb5_y1_, &hb6_y1_, &hb7_y1_, &hb8_y1_};
    float* hb_y2_[8] = {&hb1_y2_, &hb2_y2_, &hb3_y2_, &hb4_y2_, &hb5_y2_, &hb6_y2_, &hb7_y2_, &hb8_y2_};
    float phase1_ = 0;
    float samplen1_ = 0;

    // diffuser
    int inputWritePos1_ = 0;
    int inputWritePos2_ = 0;
    int inputWritePos3_ = 0;
    int inputWritePos4_ = 0;
    int inputWritePos5_ = 0;
    const int inputBufferLen1_ = 126;
    const int inputBufferLen2_ = 180;
    const int inputBufferLen3_ = 204;
    const int inputBufferLen4_ = 245;
    const int inputBufferLen5_ = 269;

    // granulator
    enum GRAIN_PARAMS { GRAIN_RAMP = 0, GRAIN_POS, GRAIN_SIZE, GRAIN_CURRENT_SHIFT, GRAIN_NEXT_SHIFT, GRAIN_INC, GRAIN_VOL, GRAIN_PAN };

    uint8_t grainNext_ = 0, grainPrev_ = 0;
    float grainTable_[3][8] = {{1, 1, 1, 0, 0, 0, 1, 0.5f}, {1, 1, 1, 0, 0, 0, 1, 0.5f}, {1, 1, 1, 0, 0, 0, 1, 0.5f}};
    float lockA_, lockB_, loopSize_ = 20;

    /** --------------end of FX conf--------------  */

    int8_t timbreNumber_;
    SynthEngineType engine_;
    SynthEngine* engineImpl_;
    // Engine-neutral per-timbre parameters: arpeggiator, FX1/FX2 rows and
    // preset name. Static because Timbre lives in DTCMRAM and this block is
    // too large to inline; the array itself is placed in .ram_d1.
    static TimbreSharedParams sharedParams_[NUMBER_OF_TIMBRES];
    // What the last instrument whose engine was changed had before. The engines
    // keep their own parameters. One for all the instruments, to save memory.
    struct OriginalEngine {
        TimbreSharedParams params;
        uint8_t timbre; // + 1, 0 = nothing remembered
        uint8_t engine;
    };
    static OriginalEngine originalEngine_;
    void presetReplaced() {
        if (originalEngine_.timbre == timbreNumber_ + 1) {
            forgetOriginalEngine();
        }
    }
    // Note-to-frequency scale (MTS) table for this instrument. Engines need
    // it to start notes, so it is the only MixerState they read.
    struct MixerState* mixerState_;
    SynthState* synthState_;
    float sampleBlock_[BLOCK_SIZE * 2];
    float* sbMax_;
    float numberOfVoiceInverse_;
    // numberOfVoices_ is the number of voices currently owned by this timbre.
    // maxVoices_ is the configured polyphony limit from the mixer.
    float numberOfVoices_;
    int maxVoices_;
    VoicePool* voicePool_;

    float mixerGain_;
    Voice* voices_[MAX_NUMBER_OF_VOICES];
    int8_t mpeChannelVoice_[16];
    bool holdPedal_;
    int8_t lastPlayedNote_;

    // Arpeggiator

    // TO REFACTOR
    float ticksPerSecond_;
    float ticksEveryNCalls_;
    int ticksEveyNCallsInteger_;

    float arpegiatorStep_;
    NoteStack note_stack_;
    EventScheduler event_scheduler_;

    uint8_t running_;
    uint8_t latch_;
    uint8_t tick_;
    uint8_t idle_ticks_;
    uint16_t bitmask_;
    int8_t current_direction_;
    int8_t current_octave_;
    int8_t current_step_;
    int8_t start_step_;
    uint8_t ignore_note_off_messages_;
    uint8_t recording_;
    uint8_t chord_cycle_;
    uint16_t extClockCounter_;
    float extBlocksPerTick_;

    float arpRatchetSubBlocks_;
    float arpRatchetGateBlocks_;
    float arpRatchetTotalBlocks_;
    float arpRatchetElapsedBlocks_;
    float arpRatchetSubElapsed_;
    uint8_t arpRatchetNotes_[8];
    uint8_t arpRatchetCount_;
    uint8_t arpRatchetVelocity_;
    uint8_t arpRatchetHitIndex_;
    uint8_t arpRatchetSubDiv_;
    int8_t arpRatchetSign_;
    bool arpRatchetGateOpen_;
    bool arpRatchetActive_;

    uint8_t arpStrumNotes_[8];
    uint8_t arpStrumVelocities_[8];
    uint16_t arpStrumDelay_[8];
    uint8_t arpStrumCount_;
    uint8_t arpPendingStepMode_;
    float arpSwingStepScale_;

    mutable uint8_t arpPresetCachePattern_;
    mutable uint8_t arpPresetCacheSeed_;
    mutable uint16_t arpPresetCacheAcc_;
    mutable uint16_t arpPresetCacheTie_;
    mutable uint16_t arpPresetCacheOct_;
    mutable uint16_t arpPresetCacheRt_;
    mutable uint16_t arpPresetCacheOctDown_;
    mutable uint16_t arpPresetCacheDyad_;
    mutable uint16_t arpPresetCacheChord_;
    mutable uint16_t arpPresetCacheSlap_;

    uint8_t lowerNote_;
    float lowerNoteFrequency_;
    bool lowerNoteReleased_;
    // static
    static uint32_t voiceIndex_;

    uint8_t mpeSetting_;
};

#endif /* TIMBRE_H_ */
