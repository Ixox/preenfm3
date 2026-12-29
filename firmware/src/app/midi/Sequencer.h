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
#include "DrumStep.h"
#include <stdint.h>

class Synth;
class ScreenSequencer;

#define NUMBER_OF_STEP_SEQUENCES 32
#define MAX_STEPS                128
#define NUMBER_OF_PATTERNS       16
#define SEQ_NOTE_NO_OWNER        0xff
#define MIDI_NOTE_COUNT          128

struct SeqPattern {
    uint8_t assignment[NUMBER_OF_TIMBRES]; // sequence index per instrument (0..19)
    uint8_t nameIndex;                     // index into kPatternNames
    uint8_t next;                          // 0 = loop, else 1 + pattern played after this one
    uint8_t loops;                         // plays before going to next, 0 = 1
};

#define SEQ_MAX_PATTERN_LOOPS 4

// When a pattern picked while playing takes over. Saved: 0 must stay the default.
enum SeqChangeMode { SEQ_CHANGE_BAR = 0, SEQ_CHANGE_NOW, SEQ_CHANGE_SEQ, SEQ_CHANGE_COUNT };

// Metronome click. The first five fields are saved with the sequence, the gate
// fields are transient and describe the click currently sounding.
struct SeqMetronome {
    bool on;
    uint8_t volume;     // 0..127
    uint8_t instrument; // 0..NUMBER_OF_TIMBRES-1
    uint8_t noteBar;    // GM 36 = bass drum
    uint8_t noteBeat;   // GM 42 = closed hat
    uint32_t gateOffAt; // HAL_GetTick() deadline, 0 = nothing ringing
    uint8_t gateInstrument;
    uint8_t gateNote;

    void setVolume(int v) {
        volume = (uint8_t)(v < 0 ? 0 : (v > 127 ? 127 : v));
    }
    void setInstrument(int v) {
        instrument = (uint8_t)(v < 0 ? 0 : (v >= NUMBER_OF_TIMBRES ? NUMBER_OF_TIMBRES - 1 : v));
    }
    void setNoteBar(int v) {
        noteBar = (uint8_t)(v < 0 ? 0 : (v > 127 ? 127 : v));
    }
    void setNoteBeat(int v) {
        noteBeat = (uint8_t)(v < 0 ? 0 : (v > 127 ? 127 : v));
    }
};

// Default values applied to a note when it is entered in the step grid.
struct SeqNoteDefaults {
    uint8_t velocity;    // 1..127, notes created with the note encoder
    uint8_t velocityKey; // 0 = use the keyboard velocity, else 1..127
    uint8_t ratchet;     // 1..4
    uint8_t start;       // micro-timing, 0..99 %
    uint8_t end;         // gate length, 1..100 %
    uint8_t proba;       // 1..100 %

    void setVelocity(int v) {
        velocity = (uint8_t)(v < 1 ? 1 : (v > 127 ? 127 : v));
    }
    void setVelocityKey(int v) {
        velocityKey = (uint8_t)(v < 0 ? 0 : (v > 127 ? 127 : v));
    }
    void setRatchet(int v) {
        ratchet = (uint8_t)(v < 1 ? 1 : (v > 4 ? 4 : v));
    }
    void setStart(int v) {
        start = (uint8_t)(v < 0 ? 0 : (v > 99 ? 99 : v));
    }
    void setEnd(int v) {
        end = (uint8_t)(v < 1 ? 1 : (v > 100 ? 100 : v));
    }
    void setProba(int v) {
        proba = (uint8_t)(v < 1 ? 1 : (v > 100 ? 100 : v));
    }
};

#define BITS_PER_BEAT 8
#define MAX_PER_BEAT  (0xff)
#define MAX_TIME      (0xfff)

enum SEQ_VERSION { SEQ_VERSION1 = 1, SEQ_VERSION2, SEQ_VERSION5 = 5 };

#define SEQ_CURRENT_VERSION SEQ_VERSION5

// Click length in milliseconds.
#define METRONOME_GATE_MS 30

/**
 * values[0] = gate        1..100 % of one step (0 = full), bit 7 = tie
 * values[1] = probability 0..127 (0 = 100%)
 * values[2] = velocity
 * values[3..5] = 3 notes
 * values[6] = micro-timing 0..99 % of one step
 * values[7] = ratchet 1..4, bit 7 = slide
 */
union StepSeqValue {
    uint64_t full;
    uint8_t values[8];
};

// Bit 7 of values[0]: this step continues the previous step's note instead of
// retriggering it. The gate itself uses the low 7 bits.
#define STEP_TIE_BIT 0x80

// Bit 7 of values[7]: this step slides into the next one.
#define STEP_SLIDE_BIT 0x80

// True when `step` slides and the next one has notes to slide to: the new note
// starts before this one is released, so a mono engine does not retrigger.
static inline bool stepSlidesInto(const StepSeqValue* sequence, int step, int length) {
    return step >= 0 && step + 1 < length && (sequence[step].values[7] & STEP_SLIDE_BIT) != 0 &&
           (sequence[step + 1].full & 0xffffff00) != 0;
}

// Actions on the steps under the cursor.
enum StepAction {
    STEP_ACTION_SHIFT, // amount: steps, negative = earlier
    STEP_ACTION_HUMAN, // amount: 0..STEP_HUMAN_MAX, how far from the original
    STEP_ACTION_FILL,  // amount: 0..STEP_FILL_MAX: none, 1/4, off-beat, 1/8, 1/16
    STEP_ACTION_VARY,  // amount: 0..STEP_VARY_MAX changes
    STEP_ACTION_BEAT   // amount: 0..STEP_BEAT_MAX: none, or a style, on all the drums
};
#define STEP_HUMAN_MAX 8
#define STEP_FILL_MAX  4
#define STEP_VARY_MAX  8
#define STEP_BEAT_MAX  8
// The cursor covers one bar at most.
#define STEP_ACTION_MAX_STEPS 32

class Sequencer {
public:
    Sequencer();
    virtual ~Sequencer();
    void setSynth(Synth* synth);
    void setDisplaySequencer(ScreenSequencer* displaySequencer);

    void getFullState(uint8_t* buffer, uint32_t* size);
    void getFullDefaultState(uint8_t* buffer, uint32_t* size, uint8_t seqNumber);
    void setFullState(uint8_t* buffer);
    // Stops, and clears the sequences, the patterns, mute, solo, rec and the
    // name. The tempo, the settings and the copied steps stay.
    void newSequence();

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
        // Force the first beat to be detected whatever the previous one was.
        lastBeat_ = 0xffff;
        // The tick 0 must play, even if it was the last one played.
        previousCurrent16bitTimer_ = 0xffff;
        precount_ = 0.0f;
        boundaryTimer_ = 0;
        loopCount_ = 0;
        for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
            instrumentStepIndex_[i] = 0;
            instrumentStepFirst_[i] = true;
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
    void ticMillis();

    void onMidiContinue(int songPosition);
    void onMidiStart();
    void onMidiStop();
    void onMidiClock();
    void midiClockSetSongPosition(int songPosition);

    void mainSequencerTic(uint16_t counter);
    bool newMidiNote(uint8_t note, uint8_t velocity);
    // The changeCurrent* helpers return true when the tie structure changed and
    // the caller must redraw the whole grid instead of one block.
    bool changeCurrentNote(int instrument, int stepCursor, int stepSize, int ticks);
    bool changeCurrentVelocity(int instrument, int stepCursor, int stepSize, int ticks);
    // Gate and micro-timing belong to the run [start..end]: the gate is stored
    // on `end` (the release step), the micro-timing on `start`.
    bool changeCurrentGate(int instrument, int start, int end, int ticks);
    bool changeCurrentProbability(int instrument, int stepCursor, int stepSize, int ticks);
    bool changeCurrentMicroTiming(int instrument, int start, int end, int ticks);
    bool changeCurrentRatchet(int instrument, int stepCursor, int stepSize, int ticks);
    // Window edits: applied to every tie run that overlaps [first, last), so a
    // large cursor edits all the blocks under it. A run that starts before the
    // window is edited whole. They return false when nothing moved.
    // base: the values before the relative edit, one per step of the cursor's bar.
    bool changeWindowNotes(int instrument, int first, int last, int ticks);
    bool changeWindowVelocity(int instrument, int first, int last, int delta, const uint8_t* base);
    bool changeWindowMicroTiming(int instrument, int first, int last, int delta, const uint8_t* base);
    bool changeWindowGate(int instrument, int first, int last, int delta, const uint8_t* base);
    bool changeWindowProbability(int instrument, int first, int last, int delta, const uint8_t* base);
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

    // Solo wins over mute, and is not saved.
    bool isInstrumentAudible(uint8_t instrument) {
        return isAnySolo() ? solo_[instrument] : !muted_[instrument];
    }
    bool isSoloed(uint8_t instrument) {
        return solo_[instrument];
    }
    bool isAnySolo() {
        for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
            if (solo_[i]) {
                return true;
            }
        }
        return false;
    }
    void setSolo(uint8_t instrument, bool solo);

    bool isRecording(uint8_t instrument) {
        return recording_[instrument];
    }
    void setRecording(uint8_t instrument, bool record);
    void toggleRecording(uint8_t instrument);
    void followRecording(uint8_t instrument);

    bool isStepSeqActivated(uint8_t instrument) {
        int seqNumber = instrumentStepSeq_[instrument];
        return stepSeqActivated_[seqNumber];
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
    SeqMetronome& metronome() {
        return metronome_;
    }
    SeqNoteDefaults& noteDefaults() {
        return noteDefaults_;
    }
    const SeqNoteDefaults& noteDefaults() const {
        return noteDefaults_;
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
    uint16_t getTimerPosition() {
        return current16bitTimer_;
    }
    uint8_t getTempo() {
        return tempo_;
    }
    // As the internal clock plays it.
    float getBarMillis() {
        return (float)sequenceDuration_ * 0.25f;
    }

    uint8_t getNumberOfBars(int instrument) {
        uint8_t bars = sequenceBars_[instrumentStepSeq_[instrument]];
        return bars == 0 ? 4 : bars;
    }

    uint8_t getInstrumentResolution(int instrument) {
        return getSequenceResolution(instrumentStepSeq_[instrument]);
    }

    uint16_t getInstrumentLength(int instrument) {
        return getNumberOfBars(instrument) * getInstrumentResolution(instrument);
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

    void recomputeInstrumentTimers();

    bool isExternalClockEnabled() {
        return externalClock_;
    }

    void setExternalClock(bool enable);

    // Whole sequence access (USB console). data: MAX_STEPS * 8 bytes, nullptr clears.
    void writeSequence(int sequence, const uint8_t* data);
    const uint8_t* getSequenceData(int sequence);
    void setPatternAssignment(int slot, const uint8_t* assignment);
    const SeqPattern& getPattern(int slot) {
        return patterns_[slot];
    }
    void refreshDisplay();

    void stepClearAll(int instrument);

    // One level of undo on the steps of one sequence. Edits sharing the same key
    // are taken back together.
    void saveUndo(int sequence, uint32_t key);
    // The next saveUndo() with this key saves nothing.
    bool isUndoSaved(int sequence, uint32_t key) const {
        return undoSequence_ == sequence && undoKey_ == key;
    }
    bool hasUndo() const {
        return undoSequence_ >= 0;
    }
    // The next undo() redoes.
    bool isUndoRedo() const {
        return undoIsRedo_;
    }
    uint32_t newUndoKey() {
        return ++undoCounter_;
    }
    void clearUndo() {
        undoSequence_ = -1;
    }
    // Swaps the saved copy with the sequence: called again, it redoes. Returns
    // the sequence, or -1 if there is nothing to undo.
    int undo(bool& redone);
    bool stepRecordNotes(int instrument, int stepCursor, int stepSize);
    void stepClearPart(int instrument, int stepCursor, int stepSize);
    // sequence: -1 = the one of the instrument, also for the drums below.
    // drum: only this one, -1 = all of them.
    void copySequence(int instrument, int startStep, int count, int sequence = -1, int drum = -1);
    // False when the copy is of the other type (notes or drums).
    // drum: the line that takes a single copied drum, -1 = the same one. full is
    // set when a step could not take it.
    bool pasteSequence(int instrument, int startStep, int sequence = -1, int drum = -1, bool* full = nullptr);

    // Drum sequences: the steps are packed as in DrumStep.h.
    // An empty sequence of a drum engine is one too, before its first hit.
    bool isDrumSequence(int instrument, int sequence = -1);
    // Converts the steps, with the drums of the instrument. Drums to notes keeps
    // 3 hits per step.
    void setDrumSequence(int instrument, bool drums, int sequence = -1);
    int getDrumCount(int instrument);
    const char* getDrumName(int instrument, int drum);
    bool getDrumHit(int instrument, int step, int drum, DrumHit& hit);
    // Edits of one drum on the steps [first, last). False when a step was full.
    bool toggleDrumHits(int instrument, int drum, int first, int last);
    bool changeDrumLevel(int instrument, int drum, int first, int last, int ticks);
    void changeDrumRatchet(int instrument, int drum, int first, int last, int ticks);
    void changeDrumChance(int instrument, int drum, int first, int last, int ticks);
    void clearDrum(int instrument, int drum);

    // They start from the steps saved by saveUndo(), so an amount of 0 gives them
    // back. drum: only this one, -1 = all of them; ignored for notes. The same
    // seed gives the same random values. False when a full step lost or refused a
    // hit.
    bool applyStepAction(int instrument, StepAction action, int drum, int first, int count, int amount, uint32_t seed);
    // 1, 2 or 4 times the length saved by the undo, with the content repeated.
    // False, and no change, over 4 bars.
    bool repeatSequence(int instrument, int times);
    static const char* getBeatName(int beat);

    void selectPattern(int slot);
    void copyPattern();
    void pastePattern();
    bool hasCopiedPattern() {
        return patternClipboardValid_;
    }
    int getCurrentPattern() {
        return currentPattern_;
    }
    // Completed plays of the current pattern, before it chains to the next one.
    int getLoopCount() {
        return loopCount_;
    }
    uint8_t getPatternNameIndex(int slot) {
        return patterns_[slot].nameIndex;
    }
    // The pattern shown and edited: the one waiting to play, else the current one.
    int getSelectedPattern() {
        int pending = pendingPattern_;
        return pending >= 0 ? pending : currentPattern_;
    }
    bool isPatternPending() {
        return pendingPattern_ >= 0;
    }
    uint8_t getCurrentPatternNameIndex() {
        return patterns_[getSelectedPattern()].nameIndex;
    }
    void setCurrentPatternNameIndex(uint8_t nameIndex) {
        patterns_[getSelectedPattern()].nameIndex = nameIndex;
    }
    int getPatternNext(int slot) {
        return patterns_[slot].next == 0 ? slot : patterns_[slot].next - 1;
    }
    void setPatternNext(int slot, int next) {
        patterns_[slot].next = (next == slot) ? 0 : (uint8_t)(next + 1);
    }
    int getPatternLoops(int slot) {
        return patterns_[slot].loops == 0 ? 1 : patterns_[slot].loops;
    }
    void setPatternLoops(int slot, int loops) {
        patterns_[slot].loops = (uint8_t)(loops < 1 ? 1 : (loops > SEQ_MAX_PATTERN_LOOPS ? SEQ_MAX_PATTERN_LOOPS : loops));
    }
    SeqChangeMode getChangeMode() {
        return (SeqChangeMode)changeMode_;
    }
    void setChangeMode(SeqChangeMode mode) {
        changeMode_ = (uint8_t)mode;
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
        liveChordOpen_ = false;
        liveChordCount_ = 0;
        liveChordHeldMask_ = 0;
    }

private:
    void processStepsBetween(int instrument, uint16_t startTimer, uint16_t endTimer);
    bool probabilityPasses(int sequence, int step, int instrument);
    void metronomeBeat();
    void metronomeGateCheck();
    void metronomeNoteOff();
    void loadStateVersion1(uint8_t* buffer);
    void loadStateVersion2(uint8_t* buffer);
    void loadStateVersion5(uint8_t* buffer);
    bool createNewNoteIfNeeded(int instrument, int stepCursor, int stepSize);
    bool createNewNoteIfEmpty(int instrument, int stepCursor, int stepSize);
    // Live recording into the step grid (STEPS page + running + armed).
    void liveNoteOn(uint8_t instrument, uint8_t note, uint8_t velocity);
    void liveNoteOff(uint8_t instrument, uint8_t note);
    void closeLiveChord(uint8_t endStep, uint8_t endOffset);

    bool isDrums(int sequence) const {
        return (drumSequences_ >> sequence) & 1;
    }
    void processDrumSteps(int instrument, uint16_t endTimer);
    int drumOfNote(int instrument, uint8_t note);
    uint8_t drumNote(int instrument, int drum);
    DrumHit defaultDrumHit(uint8_t velocity) const;
    void startDrumSequence(int sequence);
    bool applyBeat(int instrument, int beat, int first, int count, int resolution, uint32_t seed, StepSeqValue* w);
    bool applyDrumAction(int sequence, StepAction action, int drum, int first, int count, int amount, uint32_t seed, StepSeqValue* w);
    void applyNoteAction(StepAction action, int first, int count, int amount, uint32_t seed, int resolution, const StepSeqValue* base,
                         StepSeqValue* w);
    void writeDrumStep(int sequence, int step, uint64_t value);
    bool addDrumHits(int instrument, int drum, int first, int last);
    void recordDrum(uint8_t instrument, uint8_t note, uint8_t velocity);

    char sequenceName_[13];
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
    SeqMetronome metronome_;
    SeqNoteDefaults noteDefaults_;

    // Send midi tick and songPosition_ to synth
    // to allow LFO and arpeggiator sync
    float midiTickCounter_;
    int midiTickCounterLastSent_;
    float midiTickCounterInc_;
    int songPosition_;

    // Step sequencer
    int stepNumberOfNotesOn_;
    // Timbre that received the note-on for each midi note, so the note-off is
    // sent to the same one even after a mode or timbre change.
    uint8_t noteOwner_[MIDI_NOTE_COUNT];

    // Per instrument
    // Per sequence
    bool stepSeqActivated_[NUMBER_OF_STEP_SEQUENCES]; // notes in the step grid
    uint8_t sequenceBars_[NUMBER_OF_STEP_SEQUENCES];       // 0 = default 4
    uint8_t sequenceResolution_[NUMBER_OF_STEP_SEQUENCES]; // 0 = default 16
    uint32_t drumSequences_;                               // bit n = sequence n is a drum sequence
    bool recording_[NUMBER_OF_TIMBRES];
    bool muted_[NUMBER_OF_TIMBRES];
    bool solo_[NUMBER_OF_TIMBRES];
    int8_t transpose_[NUMBER_OF_TIMBRES];
    // uint16_t nextLastActionTimer[NUMBER_OF_TIMBRES];;
    uint16_t instrumentTimerMask_[NUMBER_OF_TIMBRES];
    uint16_t lastInstrument16bitTimer_[NUMBER_OF_TIMBRES];
    uint8_t instrumentShift_[NUMBER_OF_TIMBRES];
    uint8_t instrumentStepIndex_[NUMBER_OF_TIMBRES];
    // Fire the step at the current timer even though the index did not change
    // (the step under the playhead after a rewind). Cleared by setPosition().
    bool instrumentStepFirst_[NUMBER_OF_TIMBRES];
    // Expression: gate + probability
    uint16_t instrumentGateOffTimer_[NUMBER_OF_TIMBRES];
    bool instrumentGatePending_[NUMBER_OF_TIMBRES];
    bool instrumentStepSounded_[NUMBER_OF_TIMBRES];
    // Pitches actually sent to the synth and not released yet, transpose included
    // (0 = none). Note-offs never re-read the step: it can change while it sounds.
    int16_t instrumentSoundingNotes_[NUMBER_OF_TIMBRES][3];
    uint8_t instrumentStepPass_[NUMBER_OF_TIMBRES];
    // Micro-timing + ratchet hit scheduling
    uint16_t instrumentStepStartTimer_[NUMBER_OF_TIMBRES];
    uint8_t instrumentRatchet_[NUMBER_OF_TIMBRES];
    uint8_t instrumentHitIndex_[NUMBER_OF_TIMBRES];
    bool instrumentStepPlay_[NUMBER_OF_TIMBRES];
    // The sounding notes are released after the next note-on, not before.
    bool instrumentSlide_[NUMBER_OF_TIMBRES];
    // Each instrument points to its own step seq
    uint8_t instrumentStepSeq_[NUMBER_OF_TIMBRES];

    // The drum step being played: a copy, so an edit is heard at the next pass.
    struct DrumPlay {
        uint64_t step;
        uint8_t fired[DRUM_STEP_MAX_DRUMS];    // hits already played, ratchet included
        uint8_t sounding[DRUM_STEP_MAX_DRUMS]; // notes to release, 0 = none
        uint16_t skipDrums;                    // just played by hand on skipStep
        uint8_t skipStep;
    };
    DrumPlay drumPlay_[NUMBER_OF_TIMBRES];

    // Tmp step seq to store current pressed midi keys
    StepSeqValue tmpStepValue_;

    // Live chord being recorded into the step grid. It is written when the last
    // key is released.
    bool liveChordOpen_;
    uint8_t liveChordCount_;     // notes in the chord (0..3)
    uint8_t liveChordHeldMask_;  // bit n = liveChordNotes_[n] still held
    uint8_t liveChordNotes_[3];  // chord notes
    uint8_t liveChordVelocity_;  // first note's velocity
    uint8_t liveChordStartStep_; // step where the chord started
    uint8_t liveChordStartOffset_;
    uint8_t liveChordInstrument_;

    // Notes clipboard (a copy of the cursor selection)
    StepSeqValue copyBuffer_[MAX_STEPS];
    uint16_t copyCount_;
    bool copyValid_;
    bool copyDrums_;
    int8_t copyDrum_; // the only drum copied, -1 = all

    // Patterns
    SeqPattern patterns_[NUMBER_OF_PATTERNS];
    SeqPattern patternClipboard_;
    bool patternClipboardValid_;
    uint8_t currentPattern_;
    volatile int8_t pendingPattern_; // -1 = none
    uint8_t changeMode_;             // SeqChangeMode
    uint16_t boundaryTimer_;         // previous tick, to detect bar and pattern ends
    uint8_t loopCount_;              // completed plays of the current pattern
    uint16_t patternMask();
    void checkPatternChange();
    void switchPattern(int slot, bool fromStart);
    void releaseSequencerNotes(int instrument);
    void releaseSoundingNotes(int instrument);
    StepSeqValue undoSteps_[MAX_STEPS];
    int8_t undoSequence_;
    bool undoActivated_;
    bool undoDrums_;
    bool undoIsRedo_;
    uint8_t undoBars_; // length before repeatSequence(), 0 = not changed
    uint32_t undoKey_;
    uint32_t undoCounter_;
    uint32_t liveTake_;
    void loadCurrentPatternIntoLive();
    void resetPatternsToDefault();
};

#endif /* MIDI_SEQUENCER_H_ */
