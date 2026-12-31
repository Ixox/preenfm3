/*
 * Copyright 2013 Xavier Hosxe
 *
 * Author: Xavier Hosxe (xavier . hosxe (at) gmail . com)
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

#ifndef SYNTH_H_
#define SYNTH_H_

#include "Timbre.h"
#include "Voice.h"
#include "VoicePool.h"

#include "SynthParamListener.h"
#include "SynthStateAware.h"
#include "dwt.h"

#include "SimpleComp.h"

#define UINT_MAX               4294967295
#define NUMBER_OF_STORED_NOTES 6

// Bus limiter: ceiling a hair below full scale (-0.5 dBFS) and the one block
// release coefficient (~60 ms at the 1497 Hz block rate). The ceiling is a
// 24-bit full scale fraction: the DAC buffers hold 24-bit samples shifted left
// by 8, and busLimit() compares against them in the 24-bit domain.
#define BUS_LIMITER_CEILING (0.94406088f * 8388607.0f)
#define BUS_LIMITER_RELEASE 0.98893f

// Mixer volume is stored in dB. Clamped both ways: the state is read before the
// first mixer load, so the value must not be trusted yet.
static inline float dBToLinear(float db) {
    if (!(db > MIXER_VOLUME_MIN_DB)) {
        db = MIXER_VOLUME_MIN_DB;
    } else if (db > MIXER_VOLUME_MAX_DB) {
        db = MIXER_VOLUME_MAX_DB;
    }
    return powf(10.0f, db * 0.05f);
}

class Sequencer;

class Synth : public SynthParamListener, public SynthStateAware {
public:
    Synth(void);
    virtual ~Synth(void);

    void setSynthState(SynthState* synthState) {
        SynthStateAware::setSynthState(synthState);
        init(synthState);
    }

    void setSequencer(Sequencer* sequencer) {
        this->sequencer_ = sequencer;
    }

    void noteOn(int timbre, char note, char velocity);
    void noteOff(int timbre, char note);
    void noteOnFromSequencer(uint8_t timbre, int16_t note, uint8_t velocity);
    void noteOffFromSequencer(uint8_t timbre, int16_t note);
    // Metronome click: goes straight to the engine so it never feeds the arp.
    void metronomeNoteOn(uint8_t timbre, uint8_t note, uint8_t velocity) {
        timbres_[timbre].engineNoteOn((char)note, (char)velocity);
    }
    void metronomeNoteOff(uint8_t timbre, uint8_t note) {
        timbres_[timbre].engineNoteOff((char)note);
    }
    void stopArpegiator(int timbre);
    void allNoteOff(int timbre);
    void allNoteOffQuick(int timbre);
    void allSoundOff();
    void allSoundOff(int timbre);
    bool isPlaying();
    uint8_t buildNewSampleBlock(int32_t* buffer1, int32_t* buffer2, int32_t* buffer3);
    // Bus limiter, called after the USB playback is summed in (see preenfm3.cpp)
    // so the DAC never sees anything over the ceiling.
    void limitOutputs(int32_t* buffer1, int32_t* buffer2, int32_t* buffer3);

    // Overide SynthParamListener
    void playNote(int timbreNumber, char note, char velocity) {
        noteOn(timbreNumber, note, velocity);
    }
    void stopNote(int timbreNumber, char note) {
        if (note != 0) {
            noteOff(timbreNumber, note);
        }
    }

    void newMixerValueFromExternal(int timbre, int mixerValueType, float oldValue, float newValue) {
        newMixerValue(mixerValueType, timbre, oldValue, newValue);
    }

    void newEngineParamValue(int timbre, int paramId, int context, float oldValue, float newValue);
    void newEngineParamValueFromExternal(int timbre, int paramId, int context, float oldValue, float newValue) {
        newEngineParamValue(timbre, paramId, context, oldValue, newValue);
    }
    void newMixerValue(uint8_t mixerValue, uint8_t timbre, float oldValue, float newValue);
    void setCompressorThreshold(int timbre, int thresholdDb);
    void newMixerEdit(int oldButton, int newButton) {
    }

    void newTimbre(int timbre);

    void beforeNewParamsLoad(int timbre);
    void afterNewParamsLoad(int timbre);
    void afterNewMixerLoad();

    // Re-apply the voice cap of every timbre using an engine with a shared voice
    // pool, after one of them changed its count: their maximum is derived from
    // what the others hold.
    void reclampSharedVoices(int changedTimbre);
    void showAlgo() {
    }
    void showIMInformation() {
    }

    void midiClockSetSongPosition(int songPosition, bool tellSequencer);
    void midiClockContinue(int songPosition, bool tellSequencer);
    void midiClockStart(bool tellSequencer);
    void midiClockStop(bool tellSequencer);
    void midiTick(bool tellSequencer);

    void midiClockSongPositionStep(int songPosition) {
        for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
            timbres_[t].midiClockSongPositionStep(songPosition);
        }
    }

    Timbre* getTimbre(int timbre) {
        return &timbres_[timbre];
    }

    Timbre* getTimbres() {
        return timbres_;
    }

    void setNewMixerValueFromMidi(int timbre, int mixerValue, float newValue);
    void setNewSeqValueFromMidi(uint8_t timbre, uint8_t seqValue, uint8_t newValue);
    void loadPresetFromMidi(int timbre, int bank, int bankLSB, int patchNumber);
    void setHoldPedal(int timbre, int value);

    void setCurrentInstrument(int value);
    int getCurrentTimbre() {
        return synthState_->getCurrentTimbre();
    }

    // For Oscilloscope to sync refresh
    uint8_t getLowerNote(int t) {
        return this->timbres_[t].getLowerNote();
    }

    float getLowerNoteFrequency(int t) {
        return this->timbres_[t].getLowerNoteFrequency();
    }

    uint8_t getNumberOfPlayingVoices() {
        return numberOfPlayingVoices_;
    }

    float getCpuUsage() {
        return cpuUsage_;
    }

    // Called after each block with the CPU it used (100 = no time left): stops
    // notes when it is too high.
    void protectCpu(float cpuPercent);
    // True once after notes were stopped.
    bool consumeNotesStopped() {
        const bool stopped = notesStopped_;
        notesStopped_ = false;
        return stopped;
    }

    chunkware_simple::SimpleComp& getCompInstrument(int t) {
        return instrumentCompressor_[t];
    }

private:
    // Called by setSynthState
    void init(SynthState* synthState);
    void mixAndPan(int32_t* dest, float* source, float& pan, float sampleMultipler);
    void processPendingTransfers();

    Voice voices_[MAX_NUMBER_OF_VOICES];
    VoicePool voicePool_;
    Timbre timbres_[NUMBER_OF_TIMBRES];

    // Cpu usage
    uint32_t totalCyclesUsedInSynth_;
    uint16_t cptCpuUsage_;
    uint8_t numberOfPlayingVoices_;
    float cpuUsage_;
    float totalNumberofCyclesInv_;
    CYCCNT_buffer cycles_all_;

    // Cpu protection
    int findVoiceToStop();
    bool isStopping(int v) {
        return (stoppingVoices_ & (1u << v)) != 0;
    }
    float cpuSum_;
    uint32_t stoppingVoices_; // one bit per voice: stopped, still fading
    uint8_t cpuSumCount_;
    uint8_t blocksSinceStop_;
    // Set by the audio ISR, read by the main loop.
    volatile bool notesStopped_;

    // Sequencer
    Sequencer* sequencer_;

    // remember notes before changing timbre
    char noteBeforeNewParalsLoad_[NUMBER_OF_STORED_NOTES];
    char velocityBeforeNewParalsLoad_[NUMBER_OF_STORED_NOTES];

    float smoothPan_[NUMBER_OF_TIMBRES];
    float smoothVolume_[NUMBER_OF_TIMBRES];
    // Mixer volume is stored in dB; this is the linear gain it maps to, so the
    // audio loop never has to call pow().
    float volumeLinear_[NUMBER_OF_TIMBRES];
    float* fxSample_;

    chunkware_simple::SimpleComp instrumentCompressor_[NUMBER_OF_TIMBRES];

    // Bus limiter: one gain per DAC output buffer, the last thing before the
    // DAC clamp so the summed mix never truncates.
    float busLimiterGain_[3];
    void busLimit(int32_t* buffer, int count, int index);
};

#endif
