/*
 * Copyright 2020 Xavier Hosxe
 *
 * Author: Xavier Hosxe (xavier <dot> hosxe (at) g m a i l <dot> com)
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
#ifndef MIDI_SEQUENCER_H_
#define MIDI_SEQUENCER_H_

#include "Common.h"
#include <stdint.h>

class Synth;
class ScreenSequencer;

#define SEQ_ACTION_SIZE          3072
#define NUMBER_OF_STEP_SEQUENCES 20
#define MAX_STEPS                128
#define NUMBER_OF_PATTERNS       16

struct SeqPattern {
    uint8_t assignment[NUMBER_OF_TIMBRES]; // sequence index per instrument (0..19)
    uint8_t nameIndex;                     // index into kPatternNames
};

#define SEQ_ACTION_SIZE_INV   (1.0f / (float)SEQ_ACTION_SIZE)
#define SEQ_LAST_ACTION_INDEX SEQ_LAST_ACTION_SIZE - 1

#define BITS_PER_BEAT 8
#define MAX_PER_BEAT  (0xff)
#define MAX_TIME      (0xfff)

enum SEQ_VERSION { SEQ_VERSION1 = 1, SEQ_VERSION2, SEQ_VERSION3 };

#define SEQ_CURRENT_VERSION SEQ_VERSION3

enum SeqMidiActionType { SEQ_ACTION_NONE = 0, SEQ_ACTION_NOTE, SEQ_ACTION_CC, SEQ_ACTION_CLEAR };

struct SeqMidiAction {
    uint16_t when; // 2 bits measure + 2 bits beat + 8 bits
    uint16_t nextIndex;
    uint8_t actionType;
    uint8_t param1;
    uint8_t param2;
    uint8_t unused; // It takes memory even if it does not exist
};

/**
 * unique / values[0..1] = position
 * values[0] = gate        0..127 (0 = full/tie, 127 = shortest)
 * values[1] = probability 0..127 (0 = 100%)
 * values[2] = velocity
 * values[3..5] = 3 notes
 * values[6] = micro-timing (reserved)
 * values[7] = ratchet      (reserved)
 */
union StepSeqValue {
    uint64_t full;
    uint8_t values[8];
    uint16_t unique;
};

class Sequencer {
public:
    Sequencer();
    virtual ~Sequencer();
    void setSynth(Synth* synth);
    void setDisplaySequencer(ScreenSequencer* displaySequencer);

    void getFullState(uint8_t* buffer, uint32_t* size);
    void getFullDefaultState(uint8_t* buffer, uint32_t* size, uint8_t seqNumber);
    void setFullState(uint8_t* buffer);

    void setTempo(float newTempo);

    bool isRunning() {
        return running_;
    }
    void start();
    void stop();

    void setNewSeqValueFromMidi(uint8_t timbre, uint8_t seqValue, uint8_t newValue);

    void rewind() {
        millisTimer_ = 0;
        current16bitTimer_ = 0;
        midiClockTimer_ = 0;
        for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
            instrumentStepIndex_[i] = 0;
            instrumentStepLastUnique_[i] = 0;
            instrumentGatePending_[i] = false;
            instrumentStepSounded_[i] = false;
            instrumentRatchet_[i] = 0;
            instrumentHitIndex_[i] = 0;
        }
    }

    void setPosition(uint16_t tick);
    void goToBar(uint8_t bar);
    void movePosition(int instrument, int deltaTicks);
    uint8_t getCurrentStep(int instrument) {
        uint16_t stepTimer = current16bitTimer_ & instrumentTimerMask_[instrument];
        return stepTimer >> instrumentShift_[instrument];
    }

    void reset(bool synthNoteOff);
    void clear(uint8_t instrument);
    void ticMillis();

    void onMidiContinue(int songPosition);
    void onMidiStart();
    void onMidiStop();
    void onMidiClock();
    void midiClockSetSongPosition(int songPosition);

    void mainSequencerTic(uint16_t counter);
    void insertNote(uint8_t instrument, uint8_t note, uint8_t velocity);
    void changeCurrentNote(int instrument, int stepCursor, int stepSize, int ticks);
    void changeCurrentVelocity(int instrument, int stepCursor, int stepSize, int ticks);
    void changeCurrentGate(int instrument, int stepCursor, int stepSize, int ticks);
    void changeCurrentProbability(int instrument, int stepCursor, int stepSize, int ticks);
    void changeCurrentMicroTiming(int instrument, int stepCursor, int stepSize, int ticks);
    void changeCurrentRatchet(int instrument, int stepCursor, int stepSize, int ticks);
    uint64_t getStepData(int instrument, int stepCursor);

    uint8_t stepGate(int sequence, int step);
    uint8_t stepProbability(int sequence, int step);
    void setStepGate(int sequence, int step, uint8_t gate);
    void setStepProbability(int sequence, int step, uint8_t probability);

    bool isMuted(uint8_t instrument) {
        return muted_[instrument];
    }
    void setMuted(uint8_t instrument, bool mute);

    void toggleMuted(uint8_t instrument);
    void setTranspose(uint8_t instrument, int16_t newValue);

    void toggleSolo(uint8_t instrument);
    void setSoloed(uint8_t instrument, bool solo);
    bool isSoloed(uint8_t instrument) {
        return solo_[instrument];
    }
    bool anySoloed() {
        for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
            if (solo_[i]) {
                return true;
            }
        }
        return false;
    }
    void clearSolo() {
        for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
            solo_[i] = false;
        }
    }
    bool isInstrumentAudible(uint8_t instrument) {
        return !muted_[instrument] && (!anySoloed() || solo_[instrument]);
    }

    bool isRecording(uint8_t instrument) {
        return recording_[instrument];
    }
    void setRecording(uint8_t instrument, bool record);
    void toggleRecording(uint8_t instrument);
    void followRecording(uint8_t instrument);
    bool setSeqActivated(uint8_t instrument);

    bool isSeqActivated(uint8_t instrument) {
        return seqActivated_[instrument];
    }

    bool isStepActivated(uint8_t instrument) {
        int seqNumber = instrumentStepSeq_[instrument];
        return stepActivated_[seqNumber];
    }

    float getPrecount() {
        return precount_;
    }

    uint8_t getSwing() {
        return swing_;
    }
    void setSwing(uint8_t swing) {
        swing_ = swing > 66 ? 66 : swing;
    }
    uint8_t getPrecountBars() {
        return precountBars_;
    }
    void setPrecountBars(uint8_t bars) {
        if (bars == 0 || bars == 1 || bars == 2 || bars == 4) {
            precountBars_ = bars;
        }
    }
    uint8_t getMeasure() {
        return (current16bitTimer_ >> (BITS_PER_BEAT + 2));
    }
    uint8_t getBeat() {
        return ((current16bitTimer_ >> BITS_PER_BEAT) & 0x3) + 1;
    }
    uint8_t getTempo() {
        return tempo_;
    }
    uint8_t getMemory() {
        return 100.0f * ((float)lastFreeAction_) * SEQ_ACTION_SIZE_INV;
    }

    uint8_t getNumberOfBars(int instrument) {
        uint8_t bars = sequenceBars_[instrumentStepSeq_[instrument]];
        return bars == 0 ? 4 : bars;
    }

    uint8_t getSequenceBars(int sequence) {
        return sequenceBars_[sequence] == 0 ? 4 : sequenceBars_[sequence];
    }
    void setSequenceBars(int sequence, uint8_t bars);

    uint8_t getSequenceResolution(int sequence) {
        return sequenceResolution_[sequence] == 0 ? 16 : sequenceResolution_[sequence];
    }
    void setSequenceResolution(int sequence, uint8_t resolution);

    uint8_t getInstrumentShift(int instrument) {
        return instrumentShift_[instrument];
    }

    uint8_t getActionsBars(int instrument) {
        return actionsBars_[instrument] == 0 ? 4 : actionsBars_[instrument];
    }
    void setActionsBars(int instrument, uint8_t bars);

    void recomputeInstrumentTimers();

    bool isExternalClockEnabled() {
        return externalClock_;
    }

    void setExternalClock(bool enable);

    void setStepMode(bool stepMode) {
        cleanCurrentState();
        this->stepMode_ = stepMode;
    }
    void stepClearAll(int instrument);
    bool stepRecordNotes(int instrument, int stepCursor, int stepSize);
    void stepClearPart(int instrument, int stepCursor, int stepSize);
    void copySequence(int instrument, int startStep, int count);
    void pasteSequence(int instrument, int startStep);
    bool hasCopiedSequence() {
        return copyValid_;
    }

    void selectPattern(int slot);
    void copyPattern();
    void pastePattern();
    int getCurrentPattern() {
        return currentPattern_;
    }
    uint8_t getCurrentPatternNameIndex() {
        return patterns_[currentPattern_].nameIndex;
    }
    void setCurrentPatternNameIndex(uint8_t nameIndex) {
        patterns_[currentPattern_].nameIndex = nameIndex;
    }

    StepSeqValue* stepGetSequence(int instrument);
    const char* getSequenceName() {
        return sequenceName_;
    }
    void setSequenceName(const char* newName);
    const char* getSequenceNameInBuffer(char* buffer);
    uint8_t getInstrumentStepSeq(int instrument) {
        return instrumentStepSeq_[instrument];
    }
    void setInstrumentStepSeq(int instrument, int index);

    void cleanCurrentState() {
        // Clean possibly not null value
        tmpStepValue_.full = 0l;
        stepNumberOfNotesOn_ = 0;
    }

private:
    void processStepsBetween(int instrument, uint16_t startTimer, uint16_t endTimer);
    void processActionsBetween(int instrument, uint16_t startTimer, uint16_t endTimer);
    void resyncNextAction(int instrument, uint16_t newInstrumentTimer);
    bool probabilityPasses(int sequence, int step, int instrument);
    void loadStateVersion1(uint8_t* buffer);
    void loadStateVersion2(uint8_t* buffer);
    void loadStateVersion3(uint8_t* buffer);
    bool createNewNoteIfNeeded(int instrument, int stepCursor, int stepSize);
    bool createNewNoteIfEmpty(int instrument, int stepCursor, int stepSize);
    char sequenceName_[13];
    uint16_t lastFreeAction_;
    Synth* synth_;
    ScreenSequencer* displaySequencer_;

    bool externalClock_;
    float tempo_;
    float oneBitInMillis_;
    float millisInBits_;
    uint32_t millisTimer_;
    float midiClockTimer_;
    uint16_t current16bitTimer_;
    uint16_t previousCurrent16bitTimer_;
    uint32_t sequenceDuration_;
    bool running_;
    bool extMidiRunning_;
    float precount_;
    uint8_t swing_;        // 0..66, odd-step delay fraction of a step
    uint8_t precountBars_; // 0/1/2/4 count-in bars
    uint16_t lastBeat_;
    uint32_t ledTimer_;

    // Send midi tick and songPosition_ to synth
    // to allow LFO and arpeggiator sync
    float midiTickCounter_;
    int midiTickCounterLastSent_;
    float midiTickCounterInc_;
    int songPosition_;

    // Step sequencer
    bool stepMode_;
    int stepNumberOfNotesOn_;

    // Per instrument
    uint16_t stepUniqueValue_[NUMBER_OF_TIMBRES];
    bool seqActivated_[NUMBER_OF_TIMBRES];
    // Per sequence
    bool stepActivated_[NUMBER_OF_STEP_SEQUENCES];
    uint8_t sequenceBars_[NUMBER_OF_STEP_SEQUENCES];       // 0 = default 4
    uint8_t sequenceResolution_[NUMBER_OF_STEP_SEQUENCES]; // 0 = default 16
    uint16_t nextActionIndex_[NUMBER_OF_TIMBRES];
    uint16_t previousActionIndex_[NUMBER_OF_TIMBRES];
    bool nextActionTimerOutOfSync_[NUMBER_OF_TIMBRES];
    bool recording_[NUMBER_OF_TIMBRES];
    bool muted_[NUMBER_OF_TIMBRES];
    bool solo_[NUMBER_OF_TIMBRES];
    int8_t transpose_[NUMBER_OF_TIMBRES];
    // uint16_t nextLastActionTimer[NUMBER_OF_TIMBRES];;
    uint16_t instrumentTimerMask_[NUMBER_OF_TIMBRES];
    uint16_t lastInstrument16bitTimer_[NUMBER_OF_TIMBRES];
    uint8_t instrumentShift_[NUMBER_OF_TIMBRES];
    uint8_t actionsBars_[NUMBER_OF_TIMBRES]; // 0 = default 4
    uint16_t actionsTimerMask_[NUMBER_OF_TIMBRES];
    uint16_t lastActions16bitTimer_[NUMBER_OF_TIMBRES];
    uint8_t instrumentStepIndex_[NUMBER_OF_TIMBRES];
    uint8_t instrumentStepLastUnique_[NUMBER_OF_TIMBRES];
    // Expression: gate + probability
    uint16_t instrumentGateOffTimer_[NUMBER_OF_TIMBRES];
    bool instrumentGatePending_[NUMBER_OF_TIMBRES];
    bool instrumentStepSounded_[NUMBER_OF_TIMBRES];
    uint8_t instrumentGateNotes_[NUMBER_OF_TIMBRES][3];
    uint8_t instrumentStepPass_[NUMBER_OF_TIMBRES];
    // Micro-timing + ratchet hit scheduling
    uint16_t instrumentStepStartTimer_[NUMBER_OF_TIMBRES];
    uint8_t instrumentRatchet_[NUMBER_OF_TIMBRES];
    uint8_t instrumentHitIndex_[NUMBER_OF_TIMBRES];
    bool instrumentStepPlay_[NUMBER_OF_TIMBRES];
    // Each instrument points to its own step seq
    uint8_t instrumentStepSeq_[NUMBER_OF_TIMBRES];

    // Tmp step seq to store current pressed midi keys
    StepSeqValue tmpStepValue_;

    // Notes clipboard (a copy of the cursor selection)
    StepSeqValue copyBuffer_[MAX_STEPS];
    uint16_t copyCount_;
    bool copyValid_;

    // Patterns
    SeqPattern patterns_[NUMBER_OF_PATTERNS];
    SeqPattern patternClipboard_;
    bool patternClipboardValid_;
    uint8_t currentPattern_;
    void loadCurrentPatternIntoLive();
    void resetPatternsToDefault();
};

#endif /* MIDI_SEQUENCER_H_ */
