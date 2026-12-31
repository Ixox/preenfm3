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

#include "ScreenSequencer.h"
#include "Synth.h"
#include "Timbre.h"
#include "record_input.h"
#include "leds.h"
#include <Sequencer.h>

// Values at any address of the file buffer, even misaligned.
typedef float __attribute__((aligned(1), may_alias)) FileFloat;
typedef uint16_t __attribute__((aligned(1), may_alias)) FileUint16;

__attribute__((section(".ram_d3"))) StepSeqValue stepNotes[NUMBER_OF_STEP_SEQUENCES][MAX_STEPS];

Sequencer::Sequencer() {
    undoSequence_ = -1;
    undoBars_ = 0;
    undoKey_ = 0;
    undoCounter_ = 0;
    liveTake_ = 0;
    synth_ = nullptr;
    uint32_t stateSize;
    uint8_t* stateBuffer = (uint8_t*)stepNotes;
    // Use stepNotes as a temporary buffer for the default state.
    getFullDefaultState(stateBuffer, &stateSize, 0);
    setFullState(stateBuffer);

    for (uint32_t i = 0; i < NUMBER_OF_STEP_SEQUENCES; i++) {
        for (int s = 0; s < MAX_STEPS; s++) {
            stepNotes[i][s].full = 0l;
        }
    }
    for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
        transpose_[i] = 0;
    }
    swing_ = 0;
    precountBars_ = 1;
    metronome_.on = false;
    metronome_.setVolume(100);
    metronome_.setInstrument(5);
    metronome_.setNoteBar(36);
    metronome_.setNoteBeat(42);
    metronome_.gateOffAt = 0;
    metronome_.gateInstrument = 5;
    metronome_.gateNote = 0;
    noteDefaults_.velocity = 100;
    noteDefaults_.velocityKey = 0; // Keyb
    noteDefaults_.ratchet = 1;
    noteDefaults_.start = 0;
    noteDefaults_.end = 100;
    noteDefaults_.proba = 100;
    copyValid_ = false;
    copyCount_ = 0;
    copyDrum_ = -1;
    patternClipboardValid_ = false;
    pendingPattern_ = -1;
    changeMode_ = SEQ_CHANGE_BAR;
    boundaryTimer_ = 0;
    loopCount_ = 0;
    liveChordOpen_ = false;
    liveChordCount_ = 0;
    liveChordHeldMask_ = 0;
    liveChordVelocity_ = 0;
    liveChordInstrument_ = 0;
    liveChordStartStep_ = 0;
    liveChordStartOffset_ = 0;
    resetPatternsToDefault();
    reset(false);
}

Sequencer::~Sequencer() {
}

void Sequencer::setSynth(Synth* synth) {
    synth_ = synth;
}

void Sequencer::setDisplaySequencer(ScreenSequencer* displaySequencer) {
    displaySequencer_ = displaySequencer;
}

void Sequencer::reset(bool synthNoteOff) {
    millisTimer_ = 0;
    current16bitTimer_ = 0;
    previousCurrent16bitTimer_ = MAX_TIME;
    stepNumberOfNotesOn_ = 0;

    for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
        if (synthNoteOff) {
            releaseSoundingNotes(i);
            synth_->stopArpegiator(i);
            synth_->allNoteOff(i);
        }

        lastInstrument16bitTimer_[i] = -1;
        instrumentStepFirst_[i] = true;
        instrumentGatePending_[i] = false;
        instrumentStepSounded_[i] = false;
        for (int n = 0; n < 3; n++) {
            instrumentSoundingNotes_[i][n] = 0;
        }
        instrumentStepPass_[i] = 0;
        instrumentRatchet_[i] = 0;
        instrumentHitIndex_[i] = 0;
        instrumentStepPlay_[i] = false;
        instrumentSlide_[i] = false;
        drumPlay_[i] = {};
    }

    liveChordOpen_ = false;
    liveChordCount_ = 0;
    liveChordHeldMask_ = 0;
    midiTickCounterLastSent_ = 0;

    for (int n = 0; n < MIDI_NOTE_COUNT; n++) {
        noteOwner_[n] = SEQ_NOTE_NO_OWNER;
    }
    metronome_.gateOffAt = 0;
}

static uint8_t shiftForResolution(uint8_t resolution) {
    // 16 steps/bar -> tick >> 6 (64 ticks/step), 32 steps/bar -> tick >> 5
    return resolution == 32 ? 5 : 6;
}

void Sequencer::setSequenceBars(int sequence, uint8_t bars) {
    if (bars < 1 || bars > 4 || bars == 3) {
        return;
    }
    sequenceBars_[sequence] = bars;
    recomputeInstrumentTimers();
}

void Sequencer::setSequenceResolution(int sequence, uint8_t resolution) {
    if (resolution != 16 && resolution != 32) {
        return;
    }
    sequenceResolution_[sequence] = resolution;
    recomputeInstrumentTimers();
}

void Sequencer::recomputeInstrumentTimers() {
    for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
        int seq = instrumentStepSeq_[i];
        uint8_t bars = sequenceBars_[seq] ? sequenceBars_[seq] : 4;
        instrumentTimerMask_[i] = (uint16_t)((MAX_PER_BEAT + 1) * 4 * bars - 1);
        instrumentShift_[i] = shiftForResolution(sequenceResolution_[seq] ? sequenceResolution_[seq] : 16);
    }
}

void Sequencer::setExternalClock(bool enable) {
    externalClock_ = enable;
}

void Sequencer::stop() {
    running_ = false;
    // A pattern still waiting is applied now that nothing plays.
    if (pendingPattern_ >= 0) {
        selectPattern(pendingPattern_);
    }
    liveChordOpen_ = false;
    liveChordCount_ = 0;
    liveChordHeldMask_ = 0;
    metronomeNoteOff();
    for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
        releaseSoundingNotes(i);
        synth_->stopArpegiator(i);
        synth_->allNoteOff(i);
    }
    if (!externalClock_) {
        synth_->midiClockStop(false);
    }
}

void Sequencer::setMuted(uint8_t instrument, bool mute) {
    muted_[instrument] = mute;
    // A soloed instrument keeps playing.
    if (mute && !isInstrumentAudible(instrument)) {
        releaseSoundingNotes(instrument);
        synth_->stopArpegiator(instrument);
        synth_->allNoteOff(instrument);
    }
    displaySequencer_->muteChanged();
}

void Sequencer::setSolo(uint8_t instrument, bool solo) {
    if (solo_[instrument] == solo) {
        return;
    }
    bool wasAudible[NUMBER_OF_TIMBRES];
    for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
        wasAudible[i] = isInstrumentAudible(i);
    }
    solo_[instrument] = solo;
    for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
        if (wasAudible[i] && !isInstrumentAudible(i)) {
            releaseSoundingNotes(i);
            synth_->stopArpegiator(i);
            synth_->allNoteOff(i);
            instrumentRatchet_[i] = 0;
            instrumentHitIndex_[i] = 0;
        }
    }
    displaySequencer_->muteChanged();
}

void Sequencer::toggleMuted(uint8_t instrument) {
    if (!muted_[instrument] && !isAnySolo()) {
        releaseSoundingNotes(instrument);
        synth_->stopArpegiator(instrument);
        synth_->allNoteOff(instrument);
        instrumentGatePending_[instrument] = false;
        instrumentStepSounded_[instrument] = false;
        instrumentRatchet_[instrument] = 0;
        instrumentHitIndex_[instrument] = 0;
    }
    muted_[instrument] = !muted_[instrument];
}

void Sequencer::setTranspose(uint8_t instrument, int16_t newValue) {
    if (likely(newValue > -48 && newValue < 48 && transpose_[instrument] != newValue)) {
        releaseSoundingNotes(instrument);
        synth_->stopArpegiator(instrument);
        synth_->allNoteOff(instrument);
        transpose_[instrument] = newValue;
    }
}

void Sequencer::setTempo(float newTempo) {
    // The position is millisTimer_ * millisInBits_: rescale the timer with the
    // speed so it does not jump, without a sequencer tick in between.
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    const float previousMillisInBits = millisInBits_;
    tempo_ = newTempo;
    oneBitInMillis_ = 60.0f * 1000.0f / newTempo / (MAX_PER_BEAT + 1);
    millisInBits_ = 1 / oneBitInMillis_;
    // Main sequence always 4 bars (16 beats)
    sequenceDuration_ = 60 * 16 * 1000 / tempo_;
    // We must have sent 4 *4 * 24 (384) midi ticks at the end of sequenceDuration
    midiTickCounterInc_ = 384.0f / sequenceDuration_;
    if (millisTimer_ != 0 && previousMillisInBits > 0.0f) {
        millisTimer_ = (uint32_t)(millisTimer_ * previousMillisInBits / millisInBits_ + 0.5f);
    }
    __set_PRIMASK(primask);
}

void Sequencer::setPosition(uint16_t tick) {
    if (precount_ > 0) {
        return;
    }
    if (tick > MAX_TIME) {
        tick = MAX_TIME;
    }

    current16bitTimer_ = tick;
    previousCurrent16bitTimer_ = tick;
    boundaryTimer_ = tick;
    if (externalClock_) {
        midiClockTimer_ = tick;
    } else {
        millisTimer_ = (uint32_t)(tick * oneBitInMillis_);
    }
    songPosition_ = tick >> (BITS_PER_BEAT - 2);
    lastBeat_ = 0xffff;

    for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
        releaseSoundingNotes(i);
        synth_->stopArpegiator(i);
        synth_->allNoteOff(i);

        uint16_t stepTimer = tick & instrumentTimerMask_[i];
        uint8_t step = stepTimer >> instrumentShift_[i];
        instrumentStepIndex_[i] = step;
        instrumentStepFirst_[i] = false;

        lastInstrument16bitTimer_[i] = stepTimer;
        instrumentGatePending_[i] = false;
        instrumentStepSounded_[i] = false;
        instrumentRatchet_[i] = 0;
        instrumentHitIndex_[i] = 0;
        instrumentStepPlay_[i] = false;
        instrumentSlide_[i] = false;
    }
}

void Sequencer::goToBar(uint8_t bar) {
    if (bar < 1 || bar > 4) {
        return;
    }
    setPosition((uint16_t)((bar - 1) * 1024));
    // Land on a bar start: make sure the beat (and the metronome) fires.
    lastBeat_ = 0xffff;
}

void Sequencer::movePosition(int instrument, int deltaTicks) {
    uint16_t loopLen = (uint16_t)(getNumberOfBars(instrument) * 1024);
    uint16_t pos = (current16bitTimer_ & (loopLen - 1)) + deltaTicks;
    pos &= (loopLen - 1);
    setPosition(pos);
}

void Sequencer::start() {
    running_ = true;
    liveTake_++;
    if (!externalClock_ && current16bitTimer_ == 0 && millisTimer_ == 0) {
        if (precountBars_ > 0) {
            // Count in precountBars_ bars.
            precount_ = precountBars_ * 1024 - 1;
        } else {
            // No count-in: start immediately.
            rewind();
            songPosition_ = 0;
            synth_->midiClockStart(false);
            for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
                lastInstrument16bitTimer_[i] = 0;
            }
        }
    } else if (!externalClock_) {
        synth_->midiClockContinue(songPosition_, false);
    }
}

void Sequencer::onMidiContinue(int songPosition) {
    if (externalClock_) {
        if (!extMidiRunning_) {
            extMidiRunning_ = true;
            liveTake_++;
            displaySequencer_->refreshClock();
        }
    }
}

void Sequencer::onMidiStart() {
    if (externalClock_) {
        if (!extMidiRunning_) {
            rewind();
            extMidiRunning_ = true;
            liveTake_++;
            displaySequencer_->refreshClock();
        }
    }
}

void Sequencer::onMidiStop() {
    if (externalClock_) {
        if (extMidiRunning_) {
            extMidiRunning_ = false;
            for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
                releaseSoundingNotes(i);
                synth_->stopArpegiator(i);
                synth_->allNoteOff(i);
            }
            displaySequencer_->refreshClock();
        }
    }
}

void Sequencer::onMidiClock() {
    if (externalClock_ && running_) {
        // We're called 24 times per beat
        // The first clock after a start is the first beat: play, then advance.
        // The margin absorbs the rounding of the sum (a clock is 10.67 ticks).
        mainSequencerTic((uint16_t)(midiClockTimer_ + 0.01f));
        midiClockTimer_ += (256.0f / 24.0f);
        if (midiClockTimer_ > 4095.9f) { // 4 (measures) * 4 (beats) * 256
            midiClockTimer_ = 0.0f;
        }
    }
}

void Sequencer::ticMillis() {
    // if external clock we don't do anything here
    if (externalClock_ || !running_) {
        return;
    }

    uint16_t counter = millisTimer_ * millisInBits_;

    // Main sequencer step
    mainSequencerTic(counter);

    // Change counters and send tic information to synch
    millisTimer_++;

    // Midi tick and song position
    midiTickCounter_ += midiTickCounterInc_;

    // We reach the end of the 4 bars sequence
    if (unlikely(millisTimer_ >= sequenceDuration_)) {
        millisTimer_ = 0;
        songPosition_ = 0;
        midiTickCounter_ = 0.0f;
    }

    // New midi information to send ?
    int midiTickCounterInt = midiTickCounter_;
    if (unlikely(midiTickCounterInt != midiTickCounterLastSent_)) {
        midiTickCounterLastSent_ = midiTickCounterInt;
        synth_->midiTick(false);

        if (unlikely((midiTickCounterInt % 6) == 0)) {
            songPosition_++;
            synth_->midiClockSongPositionStep(songPosition_);
        }
    }
}

void Sequencer::midiClockSetSongPosition(int songPosition) {
    if (!externalClock_) {
        return;
    }
    // One song position is a sixteenth note.
    setPosition((uint16_t)((songPosition << (BITS_PER_BEAT - 2)) % 4096));
    // The next clock plays the step at this position.
    previousCurrent16bitTimer_ = 0xffff;
    for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
        instrumentStepFirst_[i] = true;
    }
}

void Sequencer::metronomeGateCheck() {
    if (metronome_.gateOffAt != 0 && (int32_t)(HAL_GetTick() - metronome_.gateOffAt) >= 0) {
        synth_->metronomeNoteOff(metronome_.gateInstrument, metronome_.gateNote);
        metronome_.gateOffAt = 0;
    }
}

void Sequencer::metronomeNoteOff() {
    if (metronome_.gateOffAt != 0) {
        synth_->metronomeNoteOff(metronome_.gateInstrument, metronome_.gateNote);
        metronome_.gateOffAt = 0;
    }
}

void Sequencer::metronomeBeat() {
    if (!metronome_.on) {
        return;
    }
    // During the count-in the timer counts down, so the bar position comes from
    // the elapsed time (same formula as displayBeat).
    bool barStart;
    if (precount_ > 0) {
        int totalTics = precountBars_ * 1024;
        int beatsElapsed = (int)(((float)totalTics - precount_) / 256.0f);
        barStart = (beatsElapsed % 4) == 0;
    } else {
        barStart = (current16bitTimer_ & 0x300) == 0;
    }

    metronomeNoteOff();
    metronome_.gateInstrument = metronome_.instrument;
    metronome_.gateNote = barStart ? metronome_.noteBar : metronome_.noteBeat;
    metronome_.gateOffAt = HAL_GetTick() + METRONOME_GATE_MS;
    synth_->metronomeNoteOn(metronome_.gateInstrument, metronome_.gateNote, metronome_.volume);
}

void Sequencer::mainSequencerTic(uint16_t counter) {

    if (unlikely(precount_ > 0)) {
        precount_ -= millisInBits_;
        current16bitTimer_ = precount_;
        if ((current16bitTimer_ & 0x300) != lastBeat_) {
            lastBeat_ = current16bitTimer_ & 0x300;
            displaySequencer_->displayBeat();
            metronomeBeat();
        }
        // One gate step per new timer value, like the main path below.
        if (current16bitTimer_ != previousCurrent16bitTimer_) {
            previousCurrent16bitTimer_ = current16bitTimer_;
            metronomeGateCheck();
        }
        if (likely(precount_ > 0)) {
            return;
        }
        rewind();
        counter = 0;
        previousCurrent16bitTimer_ = 1;
        lastBeat_ = 1;
        // Midi clock real start
        if (!externalClock_) {
            songPosition_ = 0;
            synth_->midiClockStart(false);
        }
        for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
            lastInstrument16bitTimer_[i] = 0;
        }
    }

    current16bitTimer_ = counter;

    // at 120 BPM we're called (.5 / 16 = 0.031ms) 31 times before a new current16bitTimer value
    if (likely(previousCurrent16bitTimer_ == current16bitTimer_)) {
        return;
    } else {
        previousCurrent16bitTimer_ = current16bitTimer_;
    }

    // Before anything plays at this tick: a change rewinds or swaps sequences.
    checkPatternChange();

    // End the click that is currently sounding.
    metronomeGateCheck();

    displaySequencer_->sequencerStepTic();

    //
    if ((current16bitTimer_ & 0x300) != lastBeat_) {
        lastBeat_ = current16bitTimer_ & 0x300;
        // A bar starts, unless the position was moved inside its first beat. A MIDI
        // clock is 10.67 ticks.
        if ((current16bitTimer_ & 0x3ff) < 16) {
            recordInputMarkBar(getMeasure());
        }
        displaySequencer_->displayBeat();
        metronomeBeat();
        // One LED per beat, 2-3-5-6, in blue: 32 on the first beat, 16 on the others
        static const uint8_t beatLed[4] = {2, 3, 5, 6};
        const uint8_t beat = lastBeat_ >> 8;
        leds.flash(beatLed[beat], 100, beat == 0 ? 0x000020 : 0x000010);
    }

    for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {

        // Do we have at least one note for this instrument ?
        if (!stepSeqActivated_[instrumentStepSeq_[i]]) {
            // if not go to next instrument
            continue;
        }

        int instrument16bitTimer = current16bitTimer_ & instrumentTimerMask_[i];

        // Step grid layer
        if (unlikely(lastInstrument16bitTimer_[i] > instrument16bitTimer)) {
            processStepsBetween(i, lastInstrument16bitTimer_[i], instrumentTimerMask_[i]);
            //  loop for regular iteration
            lastInstrument16bitTimer_[i] = 0;
        }
        processStepsBetween(i, lastInstrument16bitTimer_[i], instrument16bitTimer);
        lastInstrument16bitTimer_[i] = instrument16bitTimer;
    }
}


void Sequencer::processStepsBetween(int instrument, uint16_t startTimer, uint16_t endTimer) {
    if (isDrums(instrumentStepSeq_[instrument])) {
        processDrumSteps(instrument, endTimer);
        return;
    }

    // Release a note cut short by its gate. Modular range test handles the loop wrap.
    if (instrumentGatePending_[instrument]) {
        uint16_t span = endTimer - startTimer;
        uint16_t delta = endTimer - instrumentGateOffTimer_[instrument];
        if (delta < span) {
            releaseSoundingNotes(instrument);
        }
    }

    if (stepSeqActivated_[instrumentStepSeq_[instrument]] && isInstrumentAudible(instrument)) {
        uint8_t shift = instrumentShift_[instrument];
        uint16_t ticksPerStep = (uint16_t)(1 << shift);
        uint16_t mask = instrumentTimerMask_[instrument];
        // Swing: delay the start of odd steps by a fraction of a step.
        uint16_t swingTicks = swing_ > 0 ? (uint16_t)((swing_ * ticksPerStep) / 100) : 0;
        uint8_t base = endTimer >> shift;
        uint8_t currentIndex = base;
        if (swingTicks > 0 && (base & 1) && ((endTimer & (ticksPerStep - 1)) < swingTicks)) {
            currentIndex = base - 1;
        }
        int seqNumber = instrumentStepSeq_[instrument];

        // After a rewind the playhead sits on step 0 and the index is already
        // 0, so the index comparison alone would never fire that first step.
        bool firstStep = instrumentStepFirst_[instrument];
        if (firstStep || instrumentStepIndex_[instrument] != currentIndex) {
            instrumentStepFirst_[instrument] = false;
            uint8_t previousIndex = instrumentStepIndex_[instrument];
            instrumentStepIndex_[instrument] = currentIndex;
            if (currentIndex < previousIndex) {
                instrumentStepPass_[instrument]++;
            }
            bool currentHasNote = (stepNotes[seqNumber][currentIndex].full & 0xffffff00) != 0l;

            // Tie: a step flagged as a continuation holds the previous step's
            // note instead of retriggering it. The notes must match, so a flag
            // left over after editing a step cannot hold the wrong note.
            bool tie = !firstStep && (currentIndex != 0) && currentHasNote &&
                       (stepNotes[seqNumber][currentIndex].values[0] & STEP_TIE_BIT) &&
                       stepNotes[seqNumber][currentIndex].values[3] == stepNotes[seqNumber][previousIndex].values[3] &&
                       stepNotes[seqNumber][currentIndex].values[4] == stepNotes[seqNumber][previousIndex].values[4] &&
                       stepNotes[seqNumber][currentIndex].values[5] == stepNotes[seqNumber][previousIndex].values[5];

            if (tie) {
                instrumentRatchet_[instrument] = 0; // nothing to fire, keep the held note
                // A tie step can carry the release gate of the held note: arm the
                // note-off inside this step.
                uint8_t tieGate = stepNotes[seqNumber][currentIndex].values[0] & ~STEP_TIE_BIT;
                if (tieGate > 0 && tieGate <= 100 && instrumentStepSounded_[instrument] &&
                    !stepSlidesInto(stepNotes[seqNumber], currentIndex, getInstrumentLength(instrument))) {
                    uint16_t stepStart = (uint16_t)(currentIndex << shift);
                    if ((currentIndex & 1) && swingTicks > 0) {
                        stepStart += swingTicks;
                    }
                    uint16_t hitLen = (uint16_t)((tieGate * ticksPerStep) / 100);
                    if (hitLen < 1) {
                        hitLen = 1;
                    }
                    instrumentGateOffTimer_[instrument] = (stepStart + hitLen) & mask;
                    instrumentGatePending_[instrument] = true;
                }
            } else {
                // Step start tick (with swing bias on odd steps)
                uint16_t stepStart = (uint16_t)(currentIndex << shift);
                if ((currentIndex & 1) && swingTicks > 0) {
                    stepStart += swingTicks;
                }
                instrumentStepStartTimer_[instrument] = stepStart & mask;

                uint8_t ratchet = stepNotes[seqNumber][currentIndex].values[7] & ~STEP_SLIDE_BIT;
                if (ratchet < 1) {
                    ratchet = 1;
                } else if (ratchet > 4) {
                    ratchet = 4;
                }
                instrumentRatchet_[instrument] = ratchet;
                instrumentHitIndex_[instrument] = 0;
                instrumentStepPlay_[instrument] = ((stepNotes[seqNumber][currentIndex].full & 0xffffff00) != 0l) &&
                                                  probabilityPasses(seqNumber, currentIndex, instrument);

                // Release what is still sounding from the previous step, unless
                // that step slides into this one.
                bool slide = !firstStep && currentIndex == previousIndex + 1 && instrumentStepSounded_[instrument] &&
                             instrumentStepPlay_[instrument] &&
                             stepSlidesInto(stepNotes[seqNumber], previousIndex, getInstrumentLength(instrument));
                if (slide) {
                    instrumentSlide_[instrument] = true;
                    instrumentGatePending_[instrument] = false;
                } else {
                    releaseSoundingNotes(instrument);
                }
            }
        }

        // Fire any ratchet hits whose (micro-timed) offset has been reached.
        uint8_t ratchet = instrumentRatchet_[instrument];
        uint8_t idx = instrumentStepIndex_[instrument];
        while (instrumentHitIndex_[instrument] < ratchet) {
            uint8_t hit = instrumentHitIndex_[instrument];
            uint16_t slot = ticksPerStep / ratchet;
            uint16_t micro = (uint16_t)((stepNotes[seqNumber][idx].values[6] * ticksPerStep) / 100);
            if (micro >= ticksPerStep) {
                micro = ticksPerStep - 1;
            }
            uint16_t hitOffset = micro + (uint16_t)hit * slot;
            if (hitOffset >= ticksPerStep) {
                hitOffset = ticksPerStep - 1;
            }
            uint16_t elapsed = (endTimer - instrumentStepStartTimer_[instrument]) & mask;
            if (elapsed < hitOffset) {
                break;
            }
            instrumentHitIndex_[instrument]++;

            if (instrumentStepPlay_[instrument]) {
                // Stop a still-sounding previous hit before retriggering. A
                // slide releases it after the new note-on.
                int16_t held[3] = {0, 0, 0};
                if (instrumentSlide_[instrument]) {
                    instrumentSlide_[instrument] = false;
                    for (int n = 0; n < 3; n++) {
                        held[n] = instrumentSoundingNotes_[instrument][n];
                        instrumentSoundingNotes_[instrument][n] = 0;
                    }
                } else {
                    releaseSoundingNotes(instrument);
                }
                for (int n = 0; n < 3 && stepNotes[seqNumber][idx].values[3 + n] != 0; n++) {
                    int16_t pitch = (int16_t)(stepNotes[seqNumber][idx].values[3 + n] + transpose_[instrument]);
                    instrumentSoundingNotes_[instrument][n] = pitch;
                    // A note slid onto itself is just held: no new attack.
                    if (pitch != held[0] && pitch != held[1] && pitch != held[2]) {
                        synth_->noteOnFromSequencer(instrument, pitch, stepNotes[seqNumber][idx].values[2]);
                    }
                }
                instrumentStepSounded_[instrument] = true;
                for (int n = 0; n < 3; n++) {
                    if (held[n] != 0 && held[n] != instrumentSoundingNotes_[instrument][0] &&
                        held[n] != instrumentSoundingNotes_[instrument][1] && held[n] != instrumentSoundingNotes_[instrument][2]) {
                        synth_->noteOffFromSequencer(instrument, held[n]);
                    }
                }

                // Arm the gate within the hit slot (gate = length, 0 = full slot)
                uint8_t gate = stepNotes[seqNumber][idx].values[0] & ~STEP_TIE_BIT;
                if (gate > 100) {
                    gate = 100;
                }
                bool slidesOn = instrumentHitIndex_[instrument] == ratchet &&
                                stepSlidesInto(stepNotes[seqNumber], idx, getInstrumentLength(instrument));
                if (gate > 0 && !slidesOn) {
                    uint16_t hitLen = (uint16_t)((gate * slot) / 100);
                    if (hitLen < 1) {
                        hitLen = 1;
                    }
                    uint16_t hitStart = instrumentStepStartTimer_[instrument] + hitOffset;
                    instrumentGateOffTimer_[instrument] = (hitStart + hitLen) & mask;
                    instrumentGatePending_[instrument] = true;
                }
            }
        }
    }
}



// From main loop thread
// Different lower priority thread than ticMillis() above
// We save in the stepCurrentInstrument !
void Sequencer::setRecording(uint8_t instrument, bool record) {
    // Exclusive: at most one instrument is armed at a time.
    for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
        recording_[i] = false;
    }
    if (record) {
        recording_[instrument] = true;
    }
}

void Sequencer::toggleRecording(uint8_t instrument) {
    bool wasOn = recording_[instrument];
    for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
        recording_[i] = false;
    }
    recording_[instrument] = !wasOn;
}

void Sequencer::followRecording(uint8_t instrument) {
    // If any instrument is armed, move the (exclusive) arm to the new one.
    bool any = false;
    for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
        if (recording_[i]) {
            any = true;
        }
    }
    if (!any) {
        return;
    }
    for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
        recording_[i] = false;
    }
    recording_[instrument] = true;
}

// Returns true if the note was taken over by the sequencer screen, false if the
// Synth should handle it as usual.
bool Sequencer::newMidiNote(uint8_t note, uint8_t velocity) {
    // Note off: send it to the timbre that received the note on, whatever the
    // mode or the selected timbre is by now.
    if (velocity == 0) {
        uint8_t owner = noteOwner_[note];
        if (owner == SEQ_NOTE_NO_OWNER) {
            return false;
        }
        noteOwner_[note] = SEQ_NOTE_NO_OWNER;

        // Release the note from the live chord if it is being recorded there,
        // otherwise commit the step chord when its last note is released.
        bool inLiveChord = false;
        for (int i = 0; i < liveChordCount_; i++) {
            if (liveChordInstrument_ == owner && liveChordNotes_[i] == note) {
                inLiveChord = true;
            }
        }
        if (inLiveChord) {
            liveNoteOff(owner, note);
        } else if (!running_ && displaySequencer_->isStepRecording()) {
            // Can be < 0 when we swap between normal and step mode while playing
            stepNumberOfNotesOn_--;
            if (stepNumberOfNotesOn_ == 0) {
                displaySequencer_->newNoteEntered();
            }
            if (stepNumberOfNotesOn_ < 0) {
                stepNumberOfNotesOn_ = 0;
            }
        }
        synth_->noteOffFromSequencer(owner, note);
        return true;
    }

    // Sequencer is not visible, we don't record anything and tell Synth to play the note as usual.
    if (!displaySequencer_->visible()) {
        return false;
    }

    // We record the current timbre, not the instrument that received the note.
    // And we'll play the note on the current timbre, not the one that received the note.
    uint8_t instrument = synth_->getCurrentTimbre();
    noteOwner_[note] = instrument;

    // Recording only happens on the STEPS page: running records live into the
    // step grid, stopped records at the cursor.
    if (displaySequencer_->isStepRecording() && isRecording(instrument)) {
        if (isDrumSequence(instrument)) {
            if (!running_ || precount_ <= 0) {
                recordDrum(instrument, note, velocity);
            }
        } else if (running_ && precount_ <= 0) {
            liveNoteOn(instrument, note, velocity);
        } else if (!running_) {
            if (stepNumberOfNotesOn_ < 3) {
                if (stepNumberOfNotesOn_ == 0) {
                    // First note of the chord: start from the step-entry
                    // defaults, with Velo K overriding the keyboard velocity
                    // when it is not "Keyb".
                    const SeqNoteDefaults& d = noteDefaults_;
                    tmpStepValue_.full = 0;
                    tmpStepValue_.values[0] = d.end;
                    tmpStepValue_.values[1] = d.proba;
                    tmpStepValue_.values[2] = (d.velocityKey == 0) ? velocity : d.velocityKey;
                    tmpStepValue_.values[6] = d.start;
                    tmpStepValue_.values[7] = d.ratchet;
                }
                tmpStepValue_.values[3 + stepNumberOfNotesOn_] = note;
            }
            stepNumberOfNotesOn_++;
        }
    }

    // We're in Sequencer (see first step above). Play the note on the current
    // instrument unless the sequencer has it silenced (it is still recorded).
    if (isInstrumentAudible(instrument)) {
        synth_->noteOnFromSequencer(instrument, note, velocity);
    }
    return true;
}

// --- Live recording ---------------------------------------------------------
// While the sequencer runs on the STEPS page with an armed instrument, notes are
// written into the step grid at the playhead. A chord is one block of up to 3
// notes that start in the same step and end together.

void Sequencer::liveNoteOn(uint8_t instrument, uint8_t note, uint8_t velocity) {
    uint16_t length = getInstrumentLength(instrument);
    if (length == 0 || length > MAX_STEPS) {
        return;
    }
    uint8_t ticksPerStep = (uint8_t)(1 << instrumentShift_[instrument]);
    uint8_t step = getCurrentStep(instrument);
    uint8_t offset = (uint8_t)(current16bitTimer_ & (ticksPerStep - 1));

    if (liveChordOpen_) {
        if (liveChordInstrument_ == instrument && step == liveChordStartStep_) {
            // Same step: add the note to the chord (up to 3).
            int idx = -1;
            for (int i = 0; i < liveChordCount_; i++) {
                if (liveChordNotes_[i] == note) {
                    idx = i;
                }
            }
            if (idx < 0 && liveChordCount_ < 3) {
                idx = liveChordCount_;
                liveChordNotes_[liveChordCount_++] = note;
            }
            if (idx >= 0) {
                liveChordHeldMask_ |= (uint8_t)(1 << idx);
            }
            return;
        }
        // New note in a later step: write the previous chord first.
        closeLiveChord(step, 0);
    }

    liveChordOpen_ = true;
    liveChordInstrument_ = instrument;
    liveChordStartStep_ = step;
    liveChordStartOffset_ = offset;
    liveChordVelocity_ = velocity;
    liveChordCount_ = 1;
    liveChordHeldMask_ = 1;
    liveChordNotes_[0] = note;
}

void Sequencer::liveNoteOff(uint8_t instrument, uint8_t note) {
    if (!liveChordOpen_ || liveChordInstrument_ != instrument) {
        return;
    }
    int idx = -1;
    for (int i = 0; i < liveChordCount_; i++) {
        if (liveChordNotes_[i] == note) {
            idx = i;
        }
    }
    if (idx < 0) {
        return;
    }
    liveChordHeldMask_ &= (uint8_t)~(1 << idx);
    if (liveChordHeldMask_ != 0) {
        // Other notes of the chord are still held: it keeps its full length.
        return;
    }
    uint8_t ticksPerStep = (uint8_t)(1 << instrumentShift_[instrument]);
    uint8_t step = getCurrentStep(instrument);
    uint8_t offset = (uint8_t)(current16bitTimer_ & (ticksPerStep - 1));
    closeLiveChord(step, offset);
}

void Sequencer::closeLiveChord(uint8_t endStep, uint8_t endOffset) {
    if (!liveChordOpen_) {
        return;
    }
    liveChordOpen_ = false;
    liveChordHeldMask_ = 0;

    uint8_t instrument = liveChordInstrument_;
    uint8_t count = liveChordCount_;
    liveChordCount_ = 0;

    int seqNumber = instrumentStepSeq_[instrument];
    uint16_t length = getInstrumentLength(instrument);
    if (length == 0 || length > MAX_STEPS) {
        return;
    }
    uint8_t ticksPerStep = (uint8_t)(1 << instrumentShift_[instrument]);
    uint8_t start = liveChordStartStep_;
    if (start >= length) {
        start = (uint8_t)(length - 1);
    }

    int lastStep;
    uint8_t gate;
    if (endStep < start || endStep >= length) {
        // Release wrapped past the end: the note runs to the last step.
        lastStep = (int)(length - 1);
        gate = 0;
    } else if (endStep == start) {
        // Released inside the attack step: the gate is the held duration, i.e.
        // the length from the note start (after the micro offset).
        lastStep = start;
        int held = (int)endOffset - (int)liveChordStartOffset_;
        if (held < 0) {
            held = 0;
        }
        gate = (uint8_t)((held * 100) / ticksPerStep);
        if (gate < 1) {
            gate = 1;
        }
    } else if (endOffset == 0) {
        // Released exactly on a step boundary: end at the previous step.
        lastStep = endStep - 1;
        gate = 0;
    } else {
        // Released inside a later step: the length is measured from that step.
        lastStep = endStep;
        gate = (uint8_t)((endOffset * 100) / ticksPerStep);
        if (gate < 1) {
            gate = 1;
        }
    }

    saveUndo(seqNumber, 0x80000000u | liveTake_);

    // Attack step: velocity, chord notes and the note-on offset (micro).
    StepSeqValue& attack = stepNotes[seqNumber][start];
    attack.full = 0;
    attack.values[0] = 0;      // gate full, no tie
    attack.values[1] = 0;      // probability 100%
    attack.values[2] = liveChordVelocity_;
    for (int n = 0; n < 3; n++) {
        attack.values[3 + n] = (n < count) ? liveChordNotes_[n] : 0;
    }
    attack.values[6] = (uint8_t)((liveChordStartOffset_ * 100) / ticksPerStep);
    attack.values[7] = 0;

    // Tie run up to the release step.
    for (int s = start + 1; s <= lastStep; s++) {
        StepSeqValue& v = stepNotes[seqNumber][s];
        v.full = attack.full;
        v.values[0] = STEP_TIE_BIT;
    }
    if (lastStep == start) {
        attack.values[0] = gate;
    } else {
        stepNotes[seqNumber][lastStep].values[0] = (uint8_t)(STEP_TIE_BIT | gate);
    }

    stepSeqActivated_[seqNumber] = true;
    displaySequencer_->refreshEditedSteps(start, lastStep + 1);
}

/*
 * Returns true if more than one note
 */
bool Sequencer::stepRecordNotes(int instrument, int stepCursor, int stepSize) {
    bool moreThanOneNote;
    int seqNumber = instrumentStepSeq_[instrument];

    saveUndo(seqNumber, newUndoKey());

    int last = stepCursor;
    for (int s = stepCursor; (s < (stepCursor + stepSize)) && (s < MAX_STEPS); s++) {
        stepNotes[seqNumber][s].full = tmpStepValue_.full;
        // The first step attacks, the following ones continue the same note.
        stepNotes[seqNumber][s].values[0] = (s == stepCursor) ? 0 : STEP_TIE_BIT;
        stepNotes[seqNumber][s].values[6] = (s == stepCursor) ? tmpStepValue_.values[6] : 0;
        last = s;
    }
    // The gate (sounding length) lives on the last step of the run.
    stepNotes[seqNumber][last].values[0] =
        (uint8_t)((last == stepCursor ? 0 : STEP_TIE_BIT) | (tmpStepValue_.values[0] & ~STEP_TIE_BIT));
    moreThanOneNote = (tmpStepValue_.values[4] > 0);
    tmpStepValue_.full = 0l;
    stepNumberOfNotesOn_ = 0;

    if (unlikely(!stepSeqActivated_[seqNumber])) {
        stepSeqActivated_[seqNumber] = true;
    }
    return moreThanOneNote;
}

void Sequencer::stepClearPart(int instrument, int stepCursor, int stepSize) {
    int seqNumber = instrumentStepSeq_[instrument];
    saveUndo(seqNumber, newUndoKey());
    // Fully clear (full = 0 zeroes unique too) so the step is truly empty and
    // a note can be recreated there.
    for (int s = stepCursor; (s < (stepCursor + stepSize)) && (s < MAX_STEPS); s++) {
        stepNotes[seqNumber][s].full = 0l;
    }
    tmpStepValue_.full = 0l;
    stepNumberOfNotesOn_ = 0;
}

StepSeqValue* Sequencer::stepGetSequence(int instrument) {
    int seqNumber = instrumentStepSeq_[instrument];
    return stepNotes[seqNumber];
}

void Sequencer::saveUndo(int sequence, uint32_t key) {
    if (undoSequence_ == sequence && undoKey_ == key) {
        return;
    }
    for (int s = 0; s < MAX_STEPS; s++) {
        undoSteps_[s] = stepNotes[sequence][s];
    }
    undoActivated_ = stepSeqActivated_[sequence];
    undoDrums_ = isDrums(sequence);
    undoSequence_ = (int8_t)sequence;
    undoKey_ = key;
    undoIsRedo_ = false;
    undoBars_ = 0;
}

int Sequencer::undo(bool& redone) {
    const int sequence = undoSequence_;
    if (sequence < 0) {
        return -1;
    }
    __disable_irq();
    for (int s = 0; s < MAX_STEPS; s++) {
        const StepSeqValue step = stepNotes[sequence][s];
        stepNotes[sequence][s] = undoSteps_[s];
        undoSteps_[s] = step;
    }
    const bool activated = stepSeqActivated_[sequence];
    stepSeqActivated_[sequence] = undoActivated_;
    undoActivated_ = activated;
    if (undoDrums_ != isDrums(sequence)) {
        undoDrums_ = !undoDrums_;
        drumSequences_ ^= 1u << sequence;
        // The step being played is in the other format.
        for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
            if (instrumentStepSeq_[t] == sequence) {
                instrumentRatchet_[t] = 0;
            }
        }
    }
    if (undoBars_ != 0) {
        const uint8_t bars = sequenceBars_[sequence];
        sequenceBars_[sequence] = undoBars_;
        undoBars_ = bars;
        recomputeInstrumentTimers();
    }
    __enable_irq();

    // An emptied sequence is no longer played: release what it left sounding.
    if (!stepSeqActivated_[sequence]) {
        for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
            if (instrumentStepSeq_[t] == sequence) {
                releaseSoundingNotes(t);
            }
        }
    }
    redone = undoIsRedo_;
    undoIsRedo_ = !undoIsRedo_;
    // The next edit saves a new copy.
    undoKey_ = 0;
    return sequence;
}

void Sequencer::stepClearAll(int instrument) {
    int seqNumber = instrumentStepSeq_[instrument];
    if (stepSeqActivated_[seqNumber]) {
        saveUndo(seqNumber, newUndoKey());
    }
    synth_->stopArpegiator(instrument);
    synth_->allNoteOff(instrument);
    for (int s = 0; s < MAX_STEPS; s++) {
        stepNotes[seqNumber][s].full = 0;
    }
    stepNumberOfNotesOn_ = 0;
    stepSeqActivated_[seqNumber] = false;
    drumSequences_ &= ~(1u << seqNumber);
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        if (instrumentStepSeq_[t] == seqNumber) {
            releaseSoundingNotes(t);
        }
    }
    instrumentGatePending_[instrument] = false;
    instrumentStepSounded_[instrument] = false;
    instrumentRatchet_[instrument] = 0;
    instrumentHitIndex_[instrument] = 0;
}

const uint8_t* Sequencer::getSequenceData(int sequence) {
    return (const uint8_t*)stepNotes[sequence];
}

// Make an external step safe for playback: notes packed, values in range.
static StepSeqValue sanitizedStep(const uint8_t* data) {
    StepSeqValue in, out;
    memcpy(in.values, data, sizeof(in.values));
    out.full = 0;
    int count = 0;
    for (int n = 3; n < 6; n++) {
        if (in.values[n] != 0 && in.values[n] <= 127) {
            out.values[3 + count++] = in.values[n];
        }
    }
    if (count == 0) {
        return out;
    }
    uint8_t gate = in.values[0] & ~STEP_TIE_BIT;
    out.values[0] = (uint8_t)((in.values[0] & STEP_TIE_BIT) | (gate > 100 ? 100 : gate));
    out.values[1] = in.values[1] > 100 ? 100 : in.values[1];
    out.values[2] = (in.values[2] == 0 || in.values[2] > 127) ? 100 : in.values[2];
    out.values[6] = in.values[6] > 99 ? 99 : in.values[6];
    const uint8_t ratchet = in.values[7] & ~STEP_SLIDE_BIT;
    out.values[7] = (uint8_t)((in.values[7] & STEP_SLIDE_BIT) | (ratchet > 4 ? 4 : ratchet));
    return out;
}

void Sequencer::writeSequence(int sequence, const uint8_t* data) {
    bool hasNotes = false;
    clearUndo();
    // Playback runs in interrupts and reads stepNotes to send its note-offs:
    // release and replace in one go, or notes can hang.
    __disable_irq();
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        if (instrumentStepSeq_[t] == sequence) {
            releaseSoundingNotes(t);
            synth_->stopArpegiator(t);
            synth_->allNoteOff(t);
            instrumentGatePending_[t] = false;
            instrumentStepSounded_[t] = false;
            instrumentRatchet_[t] = 0;
            instrumentHitIndex_[t] = 0;
        }
    }
    for (int s = 0; s < MAX_STEPS; s++) {
        StepSeqValue step;
        step.full = 0;
        if (data != nullptr) {
            step = sanitizedStep(data + s * sizeof(StepSeqValue));
        }
        stepNotes[sequence][s] = step;
        hasNotes = hasNotes || step.full != 0;
    }
    stepSeqActivated_[sequence] = hasNotes;
    drumSequences_ &= ~(1u << sequence);
    __enable_irq();
}

void Sequencer::setPatternAssignment(int slot, const uint8_t* assignment) {
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        patterns_[slot].assignment[t] = assignment[t];
    }
    if (slot == currentPattern_) {
        loadCurrentPatternIntoLive();
    }
}

void Sequencer::refreshDisplay() {
    if (displaySequencer_->visible()) {
        displaySequencer_->refresh(21, 0);
    }
}

void Sequencer::resetPatternsToDefault() {
    currentPattern_ = 0;
    pendingPattern_ = -1;
    for (int p = 0; p < NUMBER_OF_PATTERNS; p++) {
        for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
            patterns_[p].assignment[t] = (uint8_t)t;
        }
        patterns_[p].nameIndex = (uint8_t)p;
        patterns_[p].next = 0;
        patterns_[p].loops = 0;
    }
}

void Sequencer::releaseSoundingNotes(int instrument) {
    for (int n = 0; n < 3; n++) {
        if (instrumentSoundingNotes_[instrument][n] != 0) {
            synth_->noteOffFromSequencer(instrument, instrumentSoundingNotes_[instrument][n]);
            instrumentSoundingNotes_[instrument][n] = 0;
        }
    }
    for (int d = 0; d < DRUM_STEP_MAX_DRUMS; d++) {
        if (drumPlay_[instrument].sounding[d] != 0) {
            synth_->noteOffFromSequencer(instrument, drumPlay_[instrument].sounding[d]);
            drumPlay_[instrument].sounding[d] = 0;
        }
    }
    instrumentGatePending_[instrument] = false;
    instrumentStepSounded_[instrument] = false;
    instrumentSlide_[instrument] = false;
}

void Sequencer::releaseSequencerNotes(int instrument) {
    // Explicit note-offs first: some engines (303) ignore "all notes off".
    releaseSoundingNotes(instrument);
    synth_->stopArpegiator(instrument);
    synth_->allNoteOff(instrument);
    instrumentGatePending_[instrument] = false;
    instrumentStepSounded_[instrument] = false;
    instrumentRatchet_[instrument] = 0;
    instrumentHitIndex_[instrument] = 0;
}

void Sequencer::loadCurrentPatternIntoLive() {
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        uint8_t seq = patterns_[currentPattern_].assignment[t];
        if (seq < NUMBER_OF_STEP_SEQUENCES) {
            releaseSequencerNotes(t);
            instrumentStepSeq_[t] = seq;
            instrumentStepIndex_[t] = 0;
        }
    }
    recomputeInstrumentTimers();
}

void Sequencer::selectPattern(int slot) {
    if (slot < 0 || slot >= NUMBER_OF_PATTERNS) {
        return;
    }
    const bool playing = running_ && precount_ <= 0 && (!externalClock_ || extMidiRunning_);
    if (playing && changeMode_ != SEQ_CHANGE_NOW) {
        // Picking the playing pattern again cancels the wait.
        pendingPattern_ = (slot == currentPattern_) ? -1 : (int8_t)slot;
        return;
    }
    pendingPattern_ = -1;
    currentPattern_ = (uint8_t)slot;
    loopCount_ = 0;
    loadCurrentPatternIntoLive();
}

// Loop length of what is playing: the longest sequence that has notes.
uint16_t Sequencer::patternMask() {
    uint16_t mask = 0;
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        if (stepSeqActivated_[instrumentStepSeq_[t]] && instrumentTimerMask_[t] > mask) {
            mask = instrumentTimerMask_[t];
        }
    }
    return mask != 0 ? mask : MAX_TIME;
}

void Sequencer::checkPatternChange() {
    const uint16_t previous = boundaryTimer_;
    boundaryTimer_ = current16bitTimer_;

    const uint16_t mask = patternMask();
    const bool patternEnd = (current16bitTimer_ & mask) < (previous & mask);
    const bool barEnd = (current16bitTimer_ & 0x3ff) < (previous & 0x3ff);

    const int pending = pendingPattern_;
    if (pending >= 0) {
        if (changeMode_ == SEQ_CHANGE_NOW || (changeMode_ == SEQ_CHANGE_BAR && barEnd)) {
            switchPattern(pending, false);
        } else if (changeMode_ == SEQ_CHANGE_SEQ && patternEnd) {
            switchPattern(pending, true);
        }
    } else if (patternEnd) {
        const int next = getPatternNext(currentPattern_);
        if (next != currentPattern_ && ++loopCount_ >= getPatternLoops(currentPattern_)) {
            switchPattern(next, true);
        }
    }
}

// Sequencer tick context. fromStart: the new pattern begins at its bar 1.
void Sequencer::switchPattern(int slot, bool fromStart) {
    pendingPattern_ = -1;
    currentPattern_ = (uint8_t)slot;
    loopCount_ = 0;
    loadCurrentPatternIntoLive();

    // A longer pattern could be entered half way: restart the timeline.
    if (fromStart && (current16bitTimer_ & patternMask()) >= 1024) {
        rewind();
        millisTimer_ = 0;
        midiTickCounter_ = 0.0f;
        songPosition_ = 0;
    }
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        instrumentStepFirst_[t] = true;
        lastInstrument16bitTimer_[t] = current16bitTimer_ & instrumentTimerMask_[t];
    }
    if (displaySequencer_->visible()) {
        displaySequencer_->refresh(16, 0);
    }
}

void Sequencer::copyPattern() {
    patternClipboard_ = patterns_[getSelectedPattern()];
    patternClipboardValid_ = true;
}

void Sequencer::pastePattern() {
    if (!patternClipboardValid_) {
        return;
    }
    patterns_[getSelectedPattern()] = patternClipboard_;
    if (pendingPattern_ < 0) {
        loadCurrentPatternIntoLive();
    }
}



void Sequencer::copySequence(int instrument, int startStep, int count, int sequence, int drum) {
    int seqNumber = sequence >= 0 ? sequence : instrumentStepSeq_[instrument];
    int length = getSequenceBars(seqNumber) * getSequenceResolution(seqNumber);
    if (startStep < 0) {
        startStep = 0;
    }
    if (count > (length - startStep)) {
        count = length - startStep;
    }
    if (count < 0) {
        count = 0;
    }
    copyDrums_ = isDrums(seqNumber);
    copyDrum_ = (int8_t)(copyDrums_ ? drum : -1);
    for (int i = 0; i < count; i++) {
        copyBuffer_[i] = stepNotes[seqNumber][startStep + i];
        if (copyDrum_ >= 0) {
            DrumHit hit;
            uint64_t step = 0;
            if (drumStepGet(copyBuffer_[i].full, copyDrum_, hit)) {
                drumStepSet(step, copyDrum_, hit);
            }
            copyBuffer_[i].full = step;
        }
    }
    copyCount_ = (uint16_t)count;
    copyValid_ = true;
}

bool Sequencer::pasteSequence(int instrument, int startStep, int sequence, int drum, bool* full) {
    if (!copyValid_ || copyCount_ == 0) {
        return true;
    }
    int seqNumber = sequence >= 0 ? sequence : instrumentStepSeq_[instrument];
    if (copyDrums_ != isDrums(seqNumber)) {
        if (stepSeqActivated_[seqNumber]) {
            return false;
        }
        // An empty sequence takes the type of the copy.
        saveUndo(seqNumber, newUndoKey());
        drumSequences_ ^= 1u << seqNumber;
    } else {
        saveUndo(seqNumber, newUndoKey());
    }
    int length = getSequenceBars(seqNumber) * getSequenceResolution(seqNumber);
    if (startStep < 0) {
        startStep = 0;
    }
    if (startStep >= length) {
        startStep = 0;
    }

    // Paste the buffer at the cursor, leaving everything else untouched. The
    // first pasted note always attacks so it cannot merge with the surrounding
    // notes; the tie flags inside the block are kept.
    bool firstNote = true;
    for (int i = 0; i < copyCount_ && (startStep + i) < length; i++) {
        StepSeqValue v = copyBuffer_[i];
        if (copyDrum_ >= 0) {
            // One drum: the others of the step stay.
            DrumHit hit;
            if (drumStepGet(v.full, copyDrum_, hit)) {
                uint64_t step = stepNotes[seqNumber][startStep + i].full;
                if (drumStepSet(step, drum >= 0 ? drum : copyDrum_, hit)) {
                    writeDrumStep(seqNumber, startStep + i, step);
                } else if (full != nullptr) {
                    *full = true;
                }
            }
            continue;
        }
        if (copyDrums_) {
            if (v.full != 0) {
                writeDrumStep(seqNumber, startStep + i, v.full);
            }
            continue;
        }
        if ((v.full & 0xffffff00) == 0l) {
            // Empty step: leave the destination as it is.
            continue;
        }
        if (firstNote) {
            v.values[0] &= ~STEP_TIE_BIT;
            firstNote = false;
        }
        stepNotes[seqNumber][startStep + i] = v;
    }

    stepSeqActivated_[seqNumber] = true;
    recomputeInstrumentTimers();
    return true;
}

/*
 * Used to create empty bank
 */
void Sequencer::getFullDefaultState(uint8_t* buffer, uint32_t* size, uint8_t seqNumber) {
    int index = 0;
    buffer[index++] = (uint8_t)SEQ_CURRENT_VERSION;
    // sequenceName
    char defautSequenceName[13] = "Seq \0\0\0\0\0\0\0";
    uint8_t dizaine = seqNumber / 10;
    defautSequenceName[4] = (char)('0' + dizaine);
    defautSequenceName[5] = (char)('0' + (seqNumber - dizaine * 10));

    for (int s = 0; s < 12; s++) {
        buffer[index++] = defautSequenceName[s];
    }
    // isExternalClockEnabled
    buffer[index++] = (uint8_t)0;
    // tempo
    *(FileFloat*)&buffer[index] = 120.0f;
    index += sizeof(float);

    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        // instrumentTimerMask
        *(FileUint16*)&buffer[index] = 4095;
        index += sizeof(uint16_t);
        // recording
        buffer[index++] = 0;
        // muted
        buffer[index++] = 0;
        // instrument Step seq
        buffer[index++] = t;
    }

    for (int t = 0; t < NUMBER_OF_STEP_SEQUENCES; t++) {
        // stepActivated
        buffer[index++] = 0;
    }

    // per-sequence length and resolution (0 = default)
    for (int s = 0; s < NUMBER_OF_STEP_SEQUENCES; s++) {
        buffer[index++] = 0; // sequenceBars_
    }
    for (int s = 0; s < NUMBER_OF_STEP_SEQUENCES; s++) {
        buffer[index++] = 0; // sequenceResolution_
    }

    // groove
    buffer[index++] = 0; // swing
    buffer[index++] = 1; // precount bars

    // patterns (empty = assignment all 0xFF)
    for (int p = 0; p < NUMBER_OF_PATTERNS; p++) {
        for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
            buffer[index++] = 0xFF;
        }
        buffer[index++] = 0xFF; // nameIndex
    }
    buffer[index++] = 0; // current pattern

    // metronome
    buffer[index++] = 0;   // off
    buffer[index++] = 100; // volume
    buffer[index++] = 5;   // instrument
    buffer[index++] = 36;  // note bar: GM bass drum
    buffer[index++] = 42;  // note beat: GM closed hat

    // note defaults (6), pattern Next (16), change mode (1), loops (16), drum
    // sequences (4): 0 = default
    for (int i = 0; i < 6 + 2 * NUMBER_OF_PATTERNS + 1 + 4; i++) {
        buffer[index++] = 0;
    }

    *size = index;
}

void Sequencer::getFullState(uint8_t* buffer, uint32_t* size) {
    int index = 0;
    buffer[index++] = (uint8_t)SEQ_CURRENT_VERSION;
    for (int s = 0; s < 12; s++) {
        buffer[index++] = sequenceName_[s];
    }
    buffer[index++] = (uint8_t)(isExternalClockEnabled() ? 1 : 0);
    *(FileFloat*)&buffer[index] = tempo_;
    index += sizeof(float);
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        *(FileUint16*)&buffer[index] = instrumentTimerMask_[t];
        index += sizeof(uint16_t);
        buffer[index++] = (recording_[t] ? 1 : 0);
        buffer[index++] = (muted_[t] ? 1 : 0);
        buffer[index++] = instrumentStepSeq_[t];
    }

    for (int s = 0; s < NUMBER_OF_STEP_SEQUENCES; s++) {
        buffer[index++] = (stepSeqActivated_[s] ? 1 : 0);
    }

    for (int s = 0; s < NUMBER_OF_STEP_SEQUENCES; s++) {
        buffer[index++] = sequenceBars_[s];
    }
    for (int s = 0; s < NUMBER_OF_STEP_SEQUENCES; s++) {
        buffer[index++] = sequenceResolution_[s];
    }

    // groove
    buffer[index++] = swing_;
    buffer[index++] = precountBars_;

    // patterns
    for (int p = 0; p < NUMBER_OF_PATTERNS; p++) {
        for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
            buffer[index++] = patterns_[p].assignment[t];
        }
        buffer[index++] = patterns_[p].nameIndex;
    }
    buffer[index++] = currentPattern_;

    // metronome
    buffer[index++] = metronome_.on ? 1 : 0;
    buffer[index++] = metronome_.volume;
    buffer[index++] = metronome_.instrument;
    buffer[index++] = metronome_.noteBar;
    buffer[index++] = metronome_.noteBeat;

    // step-entry defaults
    buffer[index++] = noteDefaults_.velocity;
    buffer[index++] = noteDefaults_.velocityKey;
    buffer[index++] = noteDefaults_.ratchet;
    buffer[index++] = noteDefaults_.start;
    buffer[index++] = noteDefaults_.end;
    buffer[index++] = noteDefaults_.proba;

    for (int p = 0; p < NUMBER_OF_PATTERNS; p++) {
        buffer[index++] = patterns_[p].next;
    }
    buffer[index++] = changeMode_;
    for (int p = 0; p < NUMBER_OF_PATTERNS; p++) {
        buffer[index++] = patterns_[p].loops;
    }
    for (int i = 0; i < 4; i++) {
        buffer[index++] = (uint8_t)(drumSequences_ >> (i * 8));
    }

    *size = index;
}

void Sequencer::setFullState(uint8_t* buffer) {
    for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
        solo_[i] = false;
    }
    // v1/v2 states do not carry the note defaults: start from the defaults and
    // let the v5 loader override them.
    noteDefaults_.velocity = 100;
    noteDefaults_.velocityKey = 0;
    noteDefaults_.ratchet = 1;
    noteDefaults_.start = 0;
    noteDefaults_.end = 100;
    noteDefaults_.proba = 100;
    pendingPattern_ = -1;
    clearUndo();
    changeMode_ = SEQ_CHANGE_BAR;
    drumSequences_ = 0;

    SEQ_VERSION version = (SEQ_VERSION)buffer[0];
    switch (version) {
    case SEQ_VERSION1:
        loadStateVersion1(buffer);
        break;
    case SEQ_VERSION2:
        loadStateVersion2(buffer);
        break;
    case SEQ_VERSION5:
        loadStateVersion5(buffer);
        break;
    }

    // Recording is exclusive: keep only the current instrument if it was armed.
    // The constructor loads the default state before the Synth is attached.
    if (synth_ != nullptr) {
        uint8_t cur = (uint8_t)synth_->getCurrentTimbre();
        bool curArmed = recording_[cur];
        for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
            recording_[i] = false;
        }
        recording_[cur] = curArmed;
    }
}

void Sequencer::newSequence() {
    pendingPattern_ = -1;
    stop();
    rewind();
    songPosition_ = 0;
    for (int s = 0; s < NUMBER_OF_STEP_SEQUENCES; s++) {
        stepSeqActivated_[s] = false;
        sequenceBars_[s] = 4;
        sequenceResolution_[s] = 16;
        for (int n = 0; n < MAX_STEPS; n++) {
            stepNotes[s][n].full = 0;
        }
    }
    drumSequences_ = 0;
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        muted_[t] = false;
        solo_[t] = false;
        recording_[t] = false;
    }
    tmpStepValue_.full = 0;
    stepNumberOfNotesOn_ = 0;
    clearUndo();
    resetPatternsToDefault();
    loadCurrentPatternIntoLive();
    // Always 12 characters.
    setSequenceName("Seq 00\0\0\0\0\0");
}

void Sequencer::loadStateVersion1(uint8_t* buffer) {
    uint32_t index = 0;
    index++; // VERSION
    for (int s = 0; s < 12; s++) {
        sequenceName_[s] = buffer[index++];
    }
    setExternalClock(buffer[index++] == 1);

    // Needed to load from mem to float !
    uint8_t tempoUint8[4];
    for (int i = 0; i < 4; i++) {
        tempoUint8[i] = buffer[index++];
    }
    float newTempo = *((float*)tempoUint8);
    setTempo(newTempo);

    index += sizeof(uint16_t); // last free action (live take, dropped)
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        index += sizeof(uint16_t); // reserved (former per-instrument unique id)
        instrumentTimerMask_[t] = *(FileUint16*)&buffer[index];
        index += sizeof(uint16_t);
        index++; // liveActivated (dropped)
        stepSeqActivated_[t] = (buffer[index++] == 1);
        recording_[t] = (buffer[index++] == 1);
        muted_[t] = (buffer[index++] == 1);
        // init default Value
        instrumentStepSeq_[t] = t;
    }
    resetPatternsToDefault();
}

void Sequencer::loadStateVersion2(uint8_t* buffer) {
    const int OLD_NUMBER_OF_STEP_SEQUENCES = 12;
    uint32_t index = 0;
    index++; // VERSION
    for (int s = 0; s < 12; s++) {
        sequenceName_[s] = buffer[index++];
    }
    setExternalClock(buffer[index++] == 1);

    // Needed to load from mem to float !
    uint8_t tempoUint8[4];
    for (int i = 0; i < 4; i++) {
        tempoUint8[i] = buffer[index++];
    }
    float newTempo = *((float*)tempoUint8);
    setTempo(newTempo);

    index += sizeof(uint16_t); // last free action (live take, dropped)

    uint16_t oldMask[NUMBER_OF_TIMBRES];
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        index += sizeof(uint16_t); // reserved (former per-instrument unique id)
        oldMask[t] = *(FileUint16*)&buffer[index];
        instrumentTimerMask_[t] = oldMask[t];
        index += sizeof(uint16_t);
        index++; // liveActivated (dropped)
        recording_[t] = (buffer[index++] == 1);
        muted_[t] = (buffer[index++] == 1);
        instrumentStepSeq_[t] = buffer[index++];
    }
    for (int s = 0; s < OLD_NUMBER_OF_STEP_SEQUENCES; s++) {
        stepSeqActivated_[s] = (buffer[index++] == 1);
    }
    for (int s = OLD_NUMBER_OF_STEP_SEQUENCES; s < NUMBER_OF_STEP_SEQUENCES; s++) {
        stepSeqActivated_[s] = false;
    }

    // Old files had one per-instrument length shared by both layers: copy it
    // into the instrument's step sequence.
    for (int s = 0; s < NUMBER_OF_STEP_SEQUENCES; s++) {
        sequenceBars_[s] = 4;
        sequenceResolution_[s] = 32;
    }
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        uint8_t bars = (uint8_t)((oldMask[t] >> (BITS_PER_BEAT + 2)) + 1);
        if (bars < 1 || bars > 4 || bars == 3) {
            bars = 4;
        }
        sequenceBars_[instrumentStepSeq_[t]] = bars;
    }

    resetPatternsToDefault();
    recomputeInstrumentTimers();
}

void Sequencer::loadStateVersion5(uint8_t* buffer) {
    uint32_t index = 0;
    index++; // VERSION
    for (int s = 0; s < 12; s++) {
        sequenceName_[s] = buffer[index++];
    }
    setExternalClock(buffer[index++] == 1);

    uint8_t tempoUint8[4];
    for (int i = 0; i < 4; i++) {
        tempoUint8[i] = buffer[index++];
    }
    float newTempo = *((float*)tempoUint8);
    setTempo(newTempo);

    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        instrumentTimerMask_[t] = *(FileUint16*)&buffer[index];
        index += sizeof(uint16_t);
        recording_[t] = (buffer[index++] == 1);
        muted_[t] = (buffer[index++] == 1);
        instrumentStepSeq_[t] = buffer[index++];
        if (instrumentStepSeq_[t] >= NUMBER_OF_STEP_SEQUENCES) {
            instrumentStepSeq_[t] = (uint8_t)t;
        }
    }
    for (int s = 0; s < NUMBER_OF_STEP_SEQUENCES; s++) {
        stepSeqActivated_[s] = (buffer[index++] == 1);
    }
    for (int s = 0; s < NUMBER_OF_STEP_SEQUENCES; s++) {
        sequenceBars_[s] = buffer[index++];
    }
    for (int s = 0; s < NUMBER_OF_STEP_SEQUENCES; s++) {
        sequenceResolution_[s] = buffer[index++];
    }

    swing_ = buffer[index++];
    if (swing_ > 66) {
        swing_ = 66;
    }
    precountBars_ = buffer[index++];
    if (precountBars_ != 0 && precountBars_ != 1 && precountBars_ != 2 && precountBars_ != 4) {
        precountBars_ = 1;
    }

    for (int p = 0; p < NUMBER_OF_PATTERNS; p++) {
        for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
            uint8_t seq = buffer[index++];
            patterns_[p].assignment[t] = (seq < NUMBER_OF_STEP_SEQUENCES) ? seq : (uint8_t)t;
        }
        uint8_t nameIndex = buffer[index++];
        patterns_[p].nameIndex = (nameIndex < NUMBER_OF_PATTERNS) ? nameIndex : (uint8_t)p;
    }
    uint8_t cur = buffer[index++];
    currentPattern_ = (cur < NUMBER_OF_PATTERNS) ? cur : 0;

    metronome_.on = (buffer[index++] == 1);
    metronome_.setVolume(buffer[index++]);
    metronome_.setInstrument(buffer[index++]);
    metronome_.setNoteBar(buffer[index++]);
    metronome_.setNoteBeat(buffer[index++]);
    metronome_.gateOffAt = 0;

    // Step-entry defaults (0 in an old state means "use the default").
    uint8_t defVelocity = buffer[index++];
    noteDefaults_.setVelocity(defVelocity == 0 ? 100 : defVelocity);
    noteDefaults_.setVelocityKey(buffer[index++]);
    uint8_t defRatchet = buffer[index++];
    noteDefaults_.setRatchet(defRatchet == 0 ? 1 : defRatchet);
    noteDefaults_.setStart(buffer[index++]);
    uint8_t defEnd = buffer[index++];
    noteDefaults_.setEnd(defEnd == 0 ? 100 : defEnd);
    uint8_t defProba = buffer[index++];
    noteDefaults_.setProba(defProba == 0 ? 100 : defProba);

    // Older saves hold zeros here: loop, change on the bar.
    for (int p = 0; p < NUMBER_OF_PATTERNS; p++) {
        uint8_t next = buffer[index++];
        patterns_[p].next = next <= NUMBER_OF_PATTERNS ? next : 0;
    }
    uint8_t mode = buffer[index++];
    changeMode_ = mode < SEQ_CHANGE_COUNT ? mode : (uint8_t)SEQ_CHANGE_BAR;
    for (int p = 0; p < NUMBER_OF_PATTERNS; p++) {
        uint8_t loops = buffer[index++];
        patterns_[p].loops = loops <= SEQ_MAX_PATTERN_LOOPS ? loops : 0;
    }
    // No bit is set in older saves.
    for (int i = 0; i < 4; i++) {
        drumSequences_ |= (uint32_t)buffer[index++] << (i * 8);
    }

    recomputeInstrumentTimers();
}

const char* Sequencer::getSequenceNameInBuffer(char* buffer) {
    SEQ_VERSION version = (SEQ_VERSION)buffer[0];
    switch (version) {
    case SEQ_VERSION1:
        return buffer + 1;
    case SEQ_VERSION2:
        return buffer + 1;
    case SEQ_VERSION5:
        return buffer + 1;
    }
    return "##";
}

void Sequencer::setInstrumentStepSeq(int instrument, int index) {
    releaseSoundingNotes(instrument);
    synth_->stopArpegiator(instrument);
    synth_->allNoteOff(instrument);
    instrumentStepSeq_[instrument] = (uint8_t)index;
    // SEQ-page edits auto-modify the current pattern.
    patterns_[currentPattern_].assignment[instrument] = (uint8_t)index;
    instrumentStepIndex_[instrument] = 0;
    instrumentGatePending_[instrument] = false;
    instrumentStepSounded_[instrument] = false;
    instrumentRatchet_[instrument] = 0;
    instrumentHitIndex_[instrument] = 0;
    recomputeInstrumentTimers();
}

void Sequencer::setSequenceName(const char* newName) {
    for (int n = 0; n < 12; n++) {
        sequenceName_[n] = newName[n];
    }
    sequenceName_[12] = 0;
}

void Sequencer::setNewSeqValueFromMidi(uint8_t timbre, uint8_t seqValue, uint8_t newValue) {
    switch (seqValue) {
    case SEQ_VALUE_PLAY_ALL:
        if (newValue > 0) {
            start();
        } else {
            stop();
        }
        break;
    case SEQ_VALUE_PLAY_INST:
        setMuted(timbre, newValue == 0);
        break;
    case SEQ_VALUE_RECORD_INST:
        setRecording(timbre, newValue > 0);
        break;
    case SEQ_VALUE_SEQUENCE_NUMBER:
        setInstrumentStepSeq(timbre, newValue % NUMBER_OF_STEP_SEQUENCES);
        break;
    case SEQ_VALUE_TRANSPOSE:
        setTranspose(timbre, newValue - 64);
        break;
    };
    displaySequencer_->sequencerWasUpdated(timbre, seqValue, newValue);
}

uint64_t Sequencer::getStepData(int instrument, int stepCursor) {
    int seqNumber = instrumentStepSeq_[instrument];
    return stepNotes[seqNumber][stepCursor].full;
}

bool Sequencer::changeCurrentNote(int instrument, int stepCursor, int stepSize, int ticks) {
    int seqNumber = instrumentStepSeq_[instrument];

    // if no note we create a note if everything is empty bellow
    if (stepNotes[seqNumber][stepCursor].values[3] == 0) {
        return createNewNoteIfEmpty(instrument, stepCursor, stepSize);
    }

    // Don't change if some notes are out of [0-127]
    for (int n = 3; n <= 5; n++) {
        // note 2-5 can be null
        if (stepNotes[seqNumber][stepCursor].values[n] == 0) {
            continue;
        }
        int note = stepNotes[seqNumber][stepCursor].values[n] + ticks;
        // 0 is considered as no note so we don't want 0
        if (note <= 0 || note > 127) {
            return false;
        }
    }
    for (int s = stepCursor; (s < (stepCursor + stepSize)) && (s < MAX_STEPS); s++) {
        for (int n = 3; n <= 5; n++) {
            if (stepNotes[seqNumber][s].values[n] != 0) {
                stepNotes[seqNumber][s].values[n] += ticks;
            }
        }
    }
    return createNewNoteIfNeeded(instrument, stepCursor, stepSize);
}

uint8_t Sequencer::stepGate(int sequence, int step) {
    return stepNotes[sequence][step].values[0] & ~STEP_TIE_BIT;
}

uint8_t Sequencer::stepProbability(int sequence, int step) {
    return stepNotes[sequence][step].values[1];
}

void Sequencer::setStepGate(int sequence, int step, uint8_t gate) {
    uint8_t tie = stepNotes[sequence][step].values[0] & STEP_TIE_BIT;
    stepNotes[sequence][step].values[0] = (uint8_t)(tie | (gate > 100 ? 100 : gate));
}

void Sequencer::setStepProbability(int sequence, int step, uint8_t probability) {
    stepNotes[sequence][step].values[1] = probability > 100 ? 100 : probability;
}

static uint32_t stepHash32(uint32_t value, uint32_t pass) {
    uint32_t h = value * 2654435761u + pass * 40503u;
    h ^= h >> 13;
    h *= 0x5bd1e995u;
    h ^= h >> 15;
    return h;
}

bool Sequencer::probabilityPasses(int sequence, int step, int instrument) {
    uint8_t probability = stepNotes[sequence][step].values[1];
    if (probability == 0 || probability >= 100) {
        return true;
    }
    uint32_t h = stepHash32((uint32_t)sequence * MAX_STEPS + step, instrumentStepPass_[instrument]);
    return (h % 100) < probability;
}

bool Sequencer::changeCurrentGate(int instrument, int start, int end, int ticks) {
    int seqNumber = instrumentStepSeq_[instrument];
    if (start < 0 || end < start || end >= MAX_STEPS) {
        return false;
    }

    // The gate is the sounding length of the run, in percent of one step. It
    // lives on the last step, which is where the release is armed: earlier
    // steps must not cut the held note.
    // Turned past 100 %, the run slides into the next step, whatever it holds.
    uint8_t& last = stepNotes[seqNumber][end].values[7];
    if (last & STEP_SLIDE_BIT) {
        if (ticks < 0) {
            last &= ~STEP_SLIDE_BIT;
        }
        return false;
    }

    int length = stepNotes[seqNumber][end].values[0] & ~STEP_TIE_BIT;
    if (length < 1) {
        length = 100;
    }
    if (ticks > 0 && length >= 100) {
        last |= STEP_SLIDE_BIT;
    }
    length += ticks;
    if (length > 100) {
        length = 100;
    } else if (length < 1) {
        length = 1;
    }
    stepNotes[seqNumber][end].values[0] = (uint8_t)((stepNotes[seqNumber][end].values[0] & STEP_TIE_BIT) | length);
    for (int s = start; s < end; s++) {
        stepNotes[seqNumber][s].values[0] = (s == start) ? 0 : STEP_TIE_BIT;
    }
    return false;
}

bool Sequencer::changeCurrentProbability(int instrument, int stepCursor, int stepSize, int ticks) {
    int seqNumber = instrumentStepSeq_[instrument];

    // return if no note
    if (stepNotes[seqNumber][stepCursor].values[3] == 0) {
        return false;
    }

    for (int s = stepCursor; (s < (stepCursor + stepSize)) && (s < MAX_STEPS); s++) {
        if (stepNotes[seqNumber][s].values[3] != 0) {
            // 0 is the stored "100 %": normalise it so the top of the range
            // does not wrap to 1 % and blocks instead.
            int newValue = stepNotes[seqNumber][s].values[1];
            if (newValue < 1) {
                newValue = 100;
            }
            newValue += ticks;
            if (newValue > 100) {
                newValue = 100;
            } else if (newValue < 1) {
                newValue = 1;
            }
            stepNotes[seqNumber][s].values[1] = (uint8_t)newValue;
        }
    }
    return false;
}

bool Sequencer::changeCurrentMicroTiming(int instrument, int start, int end, int ticks) {
    int seqNumber = instrumentStepSeq_[instrument];
    if (start < 0 || end < start || end >= MAX_STEPS) {
        return false;
    }

    // Micro-timing is the note-on offset, in percent of one step, and only the
    // attack step of the run uses it.
    int newValue = stepNotes[seqNumber][start].values[6] + ticks;
    if (newValue > 99) {
        newValue = 99;
    } else if (newValue < 0) {
        newValue = 0;
    }
    stepNotes[seqNumber][start].values[6] = (uint8_t)newValue;
    for (int s = start + 1; s <= end; s++) {
        stepNotes[seqNumber][s].values[6] = 0;
    }
    return false;
}

bool Sequencer::changeCurrentRatchet(int instrument, int stepCursor, int stepSize, int ticks) {
    int seqNumber = instrumentStepSeq_[instrument];

    // return if no note
    if (stepNotes[seqNumber][stepCursor].values[3] == 0) {
        return false;
    }

    for (int s = stepCursor; (s < (stepCursor + stepSize)) && (s < MAX_STEPS); s++) {
        if (stepNotes[seqNumber][s].values[3] != 0) {
            int newValue = stepNotes[seqNumber][s].values[7] & ~STEP_SLIDE_BIT;
            if (newValue < 1) {
                newValue = 1;
            }
            newValue += ticks;
            if (newValue < 1) {
                newValue = 1;
            } else if (newValue > 4) {
                newValue = 4;
            }
            stepNotes[seqNumber][s].values[7] = (uint8_t)((stepNotes[seqNumber][s].values[7] & STEP_SLIDE_BIT) | newValue);
        }
    }
    return false;
}

bool Sequencer::changeCurrentVelocity(int instrument, int stepCursor, int stepSize, int ticks) {
    int seqNumber = instrumentStepSeq_[instrument];

    // return if no note
    if (stepNotes[seqNumber][stepCursor].values[3] == 0) {
        return false;
    }

    // Must be int for >127 and negative test
    for (int s = stepCursor; (s < (stepCursor + stepSize)) && (s < MAX_STEPS); s++) {
        if (stepNotes[seqNumber][s].values[2] != 0) {
            int newValue = stepNotes[seqNumber][s].values[2] + ticks;
            if (newValue > 127) {
                newValue = 127;
            } else if (newValue < 1) {
                // No zero so that it can be edited
                newValue = 1;
            }
            stepNotes[seqNumber][s].values[2] = newValue;
        }
    }
    return createNewNoteIfNeeded(instrument, stepCursor, stepSize);
}

// --- Window edits -----------------------------------------------------------
// A window edit is applied to every tie run that overlaps [first, last). Runs
// never cross a bar, so a run is found by walking inside its bar only.

// True when step `s` continues the note of step `s - 1` in the same bar.
static bool stepContinuesPrevious(const StepSeqValue* sequence, int s, int resolution) {
    if (s <= 0 || (s % resolution) == 0) {
        return false;
    }
    if ((sequence[s].full & 0xffffff00) == 0l || (sequence[s - 1].full & 0xffffff00) == 0l) {
        return false;
    }
    if ((sequence[s].values[0] & STEP_TIE_BIT) == 0) {
        return false;
    }
    return sequence[s].values[3] == sequence[s - 1].values[3] && sequence[s].values[4] == sequence[s - 1].values[4] &&
           sequence[s].values[5] == sequence[s - 1].values[5];
}

struct SeqStepRun {
    int start;
    int end;
};

// Next non-empty run at or after `s` and before `last`; `s` is advanced past it.
static bool nextStepRun(const StepSeqValue* sequence, int& s, int last, int resolution, SeqStepRun& run) {
    while (s < last) {
        if ((sequence[s].full & 0xffffff00) == 0l) {
            s++;
            continue;
        }
        int rowStart = (s / resolution) * resolution;
        int rowEnd = rowStart + resolution;
        run.start = s;
        while (run.start > rowStart && stepContinuesPrevious(sequence, run.start, resolution)) {
            run.start--;
        }
        run.end = s;
        while (run.end + 1 < rowEnd && stepContinuesPrevious(sequence, run.end + 1, resolution)) {
            run.end++;
        }
        s = run.end + 1;
        return true;
    }
    return false;
}

// Notes stay in 1..127: if one of them would leave the range nothing moves, so
// the intervals of a chord are preserved.
bool Sequencer::changeWindowNotes(int instrument, int first, int last, int ticks) {
    int seqNumber = instrumentStepSeq_[instrument];
    int resolution = getInstrumentResolution(instrument);
    int length = getInstrumentLength(instrument);
    if (last > length) {
        last = length;
    }
    StepSeqValue* sequence = stepNotes[seqNumber];

    SeqStepRun run;
    int s = first;
    while (nextStepRun(sequence, s, last, resolution, run)) {
        for (int st = run.start; st <= run.end; st++) {
            for (int n = 3; n <= 5; n++) {
                if (sequence[st].values[n] == 0) {
                    continue;
                }
                int note = sequence[st].values[n] + ticks;
                // 0 is considered as no note so we don't want 0
                if (note <= 0 || note > 127) {
                    return false;
                }
            }
        }
    }

    s = first;
    while (nextStepRun(sequence, s, last, resolution, run)) {
        for (int st = run.start; st <= run.end; st++) {
            for (int n = 3; n <= 5; n++) {
                if (sequence[st].values[n] != 0) {
                    sequence[st].values[n] = (uint8_t)(sequence[st].values[n] + ticks);
                }
            }
        }
    }
    return true;
}

bool Sequencer::changeWindowVelocity(int instrument, int first, int last, int delta, const uint8_t* base) {
    int seqNumber = instrumentStepSeq_[instrument];
    int resolution = getInstrumentResolution(instrument);
    int length = getInstrumentLength(instrument);
    if (last > length) {
        last = length;
    }
    StepSeqValue* sequence = stepNotes[seqNumber];

    bool changed = false;
    SeqStepRun run;
    int s = first;
    while (nextStepRun(sequence, s, last, resolution, run)) {
        for (int st = run.start; st <= run.end; st++) {
            if (sequence[st].values[2] == 0) {
                continue;
            }
            int newValue = base[st % resolution] + delta;
            if (newValue > 127) {
                newValue = 127;
            } else if (newValue < 1) {
                // No zero so that it can be edited
                newValue = 1;
            }
            if (newValue != sequence[st].values[2]) {
                sequence[st].values[2] = (uint8_t)newValue;
                changed = true;
            }
        }
    }
    return changed;
}

// Micro-timing only lives on the attack step of a run.
bool Sequencer::changeWindowMicroTiming(int instrument, int first, int last, int delta, const uint8_t* base) {
    int seqNumber = instrumentStepSeq_[instrument];
    int resolution = getInstrumentResolution(instrument);
    int length = getInstrumentLength(instrument);
    if (last > length) {
        last = length;
    }
    StepSeqValue* sequence = stepNotes[seqNumber];

    bool changed = false;
    SeqStepRun run;
    int s = first;
    while (nextStepRun(sequence, s, last, resolution, run)) {
        int newValue = base[run.start % resolution] + delta;
        if (newValue > 99) {
            newValue = 99;
        } else if (newValue < 0) {
            newValue = 0;
        }
        if (newValue != sequence[run.start].values[6]) {
            sequence[run.start].values[6] = (uint8_t)newValue;
            changed = true;
        }
        for (int st = run.start + 1; st <= run.end; st++) {
            sequence[st].values[6] = 0;
        }
    }
    return changed;
}

// The gate is the sounding length of the run, in percent of one step. It lives
// on the last step, which is where the release is armed.
bool Sequencer::changeWindowGate(int instrument, int first, int last, int delta, const uint8_t* base) {
    int seqNumber = instrumentStepSeq_[instrument];
    int resolution = getInstrumentResolution(instrument);
    int length = getInstrumentLength(instrument);
    if (last > length) {
        last = length;
    }
    StepSeqValue* sequence = stepNotes[seqNumber];

    bool changed = false;
    SeqStepRun run;
    int s = first;
    while (nextStepRun(sequence, s, last, resolution, run)) {
        int gate = base[run.end % resolution] & ~STEP_TIE_BIT;
        if (gate < 1) {
            gate = 100;
        }
        gate += delta;
        if (gate > 100) {
            gate = 100;
        } else if (gate < 1) {
            gate = 1;
        }
        if (gate != (sequence[run.end].values[0] & ~STEP_TIE_BIT)) {
            changed = true;
        }
        sequence[run.end].values[0] = (uint8_t)((sequence[run.end].values[0] & STEP_TIE_BIT) | gate);
        // Earlier steps must not cut the held note.
        for (int st = run.start; st < run.end; st++) {
            sequence[st].values[0] = (st == run.start) ? 0 : STEP_TIE_BIT;
        }
    }
    return changed;
}

bool Sequencer::changeWindowProbability(int instrument, int first, int last, int delta, const uint8_t* base) {
    int seqNumber = instrumentStepSeq_[instrument];
    int resolution = getInstrumentResolution(instrument);
    int length = getInstrumentLength(instrument);
    if (last > length) {
        last = length;
    }
    StepSeqValue* sequence = stepNotes[seqNumber];

    bool changed = false;
    SeqStepRun run;
    int s = first;
    while (nextStepRun(sequence, s, last, resolution, run)) {
        for (int st = run.start; st <= run.end; st++) {
            if (sequence[st].values[3] == 0) {
                continue;
            }
            // 0 is the stored "100 %": normalise it so the top of the range
            // does not wrap to 1 % and blocks instead.
            int newValue = base[st % resolution];
            if (newValue < 1) {
                newValue = 100;
            }
            newValue += delta;
            if (newValue > 100) {
                newValue = 100;
            } else if (newValue < 1) {
                newValue = 1;
            }
            if (newValue != sequence[st].values[1]) {
                sequence[st].values[1] = (uint8_t)newValue;
                changed = true;
            }
        }
    }
    return changed;
}

/*
 * We check limit
 * If everything is the same, we're in the middle of a bigger note -> yes we must create a new note (new uniqueId)
 */
bool Sequencer::createNewNoteIfNeeded(int instrument, int stepCursor, int stepSize) {
    int seqNumber = instrumentStepSeq_[instrument];

    // A step that continues the previous note must attack when edited: clear
    // its tie flag so it retriggers as its own note.
    if (stepNotes[seqNumber][stepCursor].values[0] & STEP_TIE_BIT) {
        stepNotes[seqNumber][stepCursor].values[0] &= ~STEP_TIE_BIT;
        return true;
    }
    return false;
}

/*
 * We check that everything is empty bellow the cursor
 * If empty we create a 64/100 note
 */
bool Sequencer::createNewNoteIfEmpty(int instrument, int stepCursor, int stepSize) {
    int seqNumber = instrumentStepSeq_[instrument];

    // All steps must be empty (no note bytes).
    for (int s = stepCursor; (s < (stepCursor + stepSize)) && (s < MAX_STEPS); s++) {
        if ((stepNotes[seqNumber][s].full & 0xffffff00) != 0l) {
            return false;
        }
    }

    // New note from the step-entry defaults.
    const SeqNoteDefaults& d = noteDefaults_;
    StepSeqValue newNote;
    newNote.full = 0;
    newNote.values[1] = d.proba;
    newNote.values[2] = d.velocity;
    newNote.values[3] = 64;
    newNote.values[6] = d.start;
    newNote.values[7] = d.ratchet;

    int last = stepCursor;
    for (int s = stepCursor; (s < (stepCursor + stepSize)) && (s < MAX_STEPS); s++) {
        stepNotes[seqNumber][s] = newNote;
        // The attack holds, the continuations only carry the tie bit, and the
        // gate (sounding length) lives on the last step of the run.
        stepNotes[seqNumber][s].values[0] = (s == stepCursor) ? 0 : STEP_TIE_BIT;
        stepNotes[seqNumber][s].values[6] = (s == stepCursor) ? d.start : 0;
        last = s;
    }
    stepNotes[seqNumber][last].values[0] = (uint8_t)((last == stepCursor ? 0 : STEP_TIE_BIT) | d.end);
    // Activate the step sequence so playback includes these encoder-created
    // notes (the keyboard path does the same in stepRecordNotes()).
    if (!stepSeqActivated_[seqNumber]) {
        stepSeqActivated_[seqNumber] = true;
    }
    return true;
}

// --- Drum sequences ---------------------------------------------------------

bool Sequencer::isDrumSequence(int instrument, int sequence) {
    if (sequence < 0) {
        sequence = instrumentStepSeq_[instrument];
    }
    return isDrums(sequence) || (!stepSeqActivated_[sequence] && synth_->getTimbre(instrument)->getDrumCount() > 0);
}

int Sequencer::getDrumCount(int instrument) {
    const int count = synth_->getTimbre(instrument)->getDrumCount();
    return count > 0 ? count : DRUM_STEP_MAX_DRUMS;
}

const char* Sequencer::getDrumName(int instrument, int drum) {
    Timbre* timbre = synth_->getTimbre(instrument);
    if (drum >= timbre->getDrumCount()) {
        return kGmDrums[drum].name;
    }
    DrumInfo info;
    timbre->getDrum(drum, info);
    return info.name;
}

uint8_t Sequencer::drumNote(int instrument, int drum) {
    Timbre* timbre = synth_->getTimbre(instrument);
    if (drum >= timbre->getDrumCount()) {
        return kGmDrums[drum].note;
    }
    DrumInfo info;
    timbre->getDrum(drum, info);
    return info.note;
}

int Sequencer::drumOfNote(int instrument, uint8_t note) {
    Timbre* timbre = synth_->getTimbre(instrument);
    return timbre->getDrumCount() > 0 ? timbre->getDrumOfNote(note) : gmDrumOfNote(note);
}

bool Sequencer::getDrumHit(int instrument, int step, int drum, DrumHit& hit) {
    const int sequence = instrumentStepSeq_[instrument];
    return isDrums(sequence) && drumStepGet(stepNotes[sequence][step].full, drum, hit);
}

// Sequencer tick context. No gate, tie or micro-timing: a drum is released at the
// end of its step.
void Sequencer::processDrumSteps(int instrument, uint16_t endTimer) {
    if (!isInstrumentAudible(instrument)) {
        return;
    }
    const int sequence = instrumentStepSeq_[instrument];
    const uint8_t shift = instrumentShift_[instrument];
    const uint16_t ticksPerStep = (uint16_t)(1 << shift);
    const uint16_t mask = instrumentTimerMask_[instrument];
    const uint16_t swingTicks = (uint16_t)((swing_ * ticksPerStep) / 100);
    uint8_t index = endTimer >> shift;
    if ((index & 1) && (endTimer & (ticksPerStep - 1)) < swingTicks) {
        index--;
    }
    DrumPlay& play = drumPlay_[instrument];

    if (instrumentStepFirst_[instrument] || instrumentStepIndex_[instrument] != index) {
        instrumentStepFirst_[instrument] = false;
        if (index < instrumentStepIndex_[instrument]) {
            instrumentStepPass_[instrument]++;
        }
        instrumentStepIndex_[instrument] = index;
        releaseSoundingNotes(instrument);

        instrumentStepStartTimer_[instrument] = (uint16_t)((index << shift) + ((index & 1) ? swingTicks : 0)) & mask;
        instrumentRatchet_[instrument] = 1;
        play.step = stepNotes[sequence][index].full;
        for (int d = 0; d < DRUM_STEP_MAX_DRUMS; d++) {
            play.fired[d] = 0;
            DrumHit hit;
            if (!drumStepGet(play.step, d, hit)) {
                continue;
            }
            const uint32_t h = stepHash32((uint32_t)(sequence * MAX_STEPS + index) * DRUM_STEP_MAX_DRUMS + d, instrumentStepPass_[instrument]);
            const bool skip = play.skipStep == index && ((play.skipDrums >> d) & 1);
            if (skip || h % 100 >= drumChanceToPercent(hit.chance)) {
                play.fired[d] = 4;
            }
        }
        play.skipDrums = 0;
    }

    // 0 after a stop, a move or a sequence change: wait for the next step.
    if (instrumentRatchet_[instrument] == 0) {
        return;
    }
    const uint16_t elapsed = (endTimer - instrumentStepStartTimer_[instrument]) & mask;
    for (int d = 0; d < DRUM_STEP_MAX_DRUMS; d++) {
        DrumHit hit;
        if (!drumStepGet(play.step, d, hit)) {
            continue;
        }
        while (play.fired[d] < hit.ratchet && elapsed >= play.fired[d] * ticksPerStep / hit.ratchet) {
            play.fired[d]++;
            if (play.sounding[d] != 0) {
                synth_->noteOffFromSequencer(instrument, play.sounding[d]);
            }
            play.sounding[d] = drumNote(instrument, d);
            synth_->noteOnFromSequencer(instrument, play.sounding[d], drumLevelToVelocity(hit.level));
        }
    }
}

DrumHit Sequencer::defaultDrumHit(uint8_t velocity) const {
    DrumHit hit;
    hit.level = drumVelocityToLevel(velocity);
    hit.ratchet = noteDefaults_.ratchet;
    hit.chance = drumPercentToChance(noteDefaults_.proba);
    return hit;
}

// First hit of an empty sequence.
void Sequencer::startDrumSequence(int sequence) {
    if (!isDrums(sequence)) {
        for (int s = 0; s < MAX_STEPS; s++) {
            stepNotes[sequence][s].full = 0;
        }
        drumSequences_ |= 1u << sequence;
    }
    stepSeqActivated_[sequence] = true;
}

// The tick interrupt must not read a half written step.
void Sequencer::writeDrumStep(int sequence, int step, uint64_t value) {
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    stepNotes[sequence][step].full = value;
    __set_PRIMASK(primask);
}

bool Sequencer::addDrumHits(int instrument, int drum, int first, int last) {
    const int sequence = instrumentStepSeq_[instrument];
    startDrumSequence(sequence);
    const DrumHit hit = defaultDrumHit(noteDefaults_.velocity);
    bool added = true;
    for (int s = first; s < last && s < MAX_STEPS; s++) {
        uint64_t step = stepNotes[sequence][s].full;
        if (drumStepSet(step, drum, hit)) {
            writeDrumStep(sequence, s, step);
        } else {
            added = false;
        }
    }
    return added;
}

bool Sequencer::toggleDrumHits(int instrument, int drum, int first, int last) {
    const int sequence = instrumentStepSeq_[instrument];
    saveUndo(sequence, newUndoKey());
    bool found = false;
    for (int s = first; s < last && s < MAX_STEPS; s++) {
        DrumHit hit;
        if (getDrumHit(instrument, s, drum, hit)) {
            found = true;
            writeDrumStep(sequence, s, drumStepRemove(stepNotes[sequence][s].full, drum));
        }
    }
    return found || addDrumHits(instrument, drum, first, last);
}

bool Sequencer::changeDrumLevel(int instrument, int drum, int first, int last, int ticks) {
    const int sequence = instrumentStepSeq_[instrument];
    bool found = false;
    for (int s = first; s < last && s < MAX_STEPS; s++) {
        DrumHit hit;
        if (!getDrumHit(instrument, s, drum, hit)) {
            continue;
        }
        found = true;
        uint64_t step = stepNotes[sequence][s].full;
        const int level = hit.level + ticks;
        if (level < 1 && last - first == 1) {
            step = drumStepRemove(step, drum);
        } else {
            hit.level = (uint8_t)(level < 1 ? 1 : (level > DRUM_STEP_LEVELS ? DRUM_STEP_LEVELS : level));
            drumStepSet(step, drum, hit);
        }
        writeDrumStep(sequence, s, step);
    }
    return found || ticks < 0 || addDrumHits(instrument, drum, first, last);
}

// The hits under the cursor all take the value of the first one, changed.
void Sequencer::changeDrumRatchet(int instrument, int drum, int first, int last, int ticks) {
    const int sequence = instrumentStepSeq_[instrument];
    int value = 0;
    for (int s = first; s < last && s < MAX_STEPS; s++) {
        DrumHit hit;
        if (getDrumHit(instrument, s, drum, hit)) {
            if (value == 0) {
                value = hit.ratchet + ticks;
                value = value < 1 ? 1 : (value > 4 ? 4 : value);
            }
            hit.ratchet = (uint8_t)value;
            uint64_t step = stepNotes[sequence][s].full;
            drumStepSet(step, drum, hit);
            writeDrumStep(sequence, s, step);
        }
    }
}

void Sequencer::changeDrumChance(int instrument, int drum, int first, int last, int ticks) {
    const int sequence = instrumentStepSeq_[instrument];
    int value = -1;
    for (int s = first; s < last && s < MAX_STEPS; s++) {
        DrumHit hit;
        if (getDrumHit(instrument, s, drum, hit)) {
            if (value < 0) {
                value = hit.chance - ticks;
                value = value < 0 ? 0 : (value > 3 ? 3 : value);
            }
            hit.chance = (uint8_t)value;
            uint64_t step = stepNotes[sequence][s].full;
            drumStepSet(step, drum, hit);
            writeDrumStep(sequence, s, step);
        }
    }
}

void Sequencer::clearDrum(int instrument, int drum) {
    const int sequence = instrumentStepSeq_[instrument];
    if (!isDrums(sequence)) {
        return;
    }
    saveUndo(sequence, newUndoKey());
    for (int s = 0; s < MAX_STEPS; s++) {
        writeDrumStep(sequence, s, drumStepRemove(stepNotes[sequence][s].full, drum));
    }
}

// Adds a played drum to the step under the cursor (stopped), or to the closest
// step (running).
void Sequencer::recordDrum(uint8_t instrument, uint8_t note, uint8_t velocity) {
    const int drum = drumOfNote(instrument, note);
    if (drum < 0) {
        return;
    }
    const int sequence = instrumentStepSeq_[instrument];
    int target;
    DrumHit hit;
    if (running_) {
        const uint8_t shift = instrumentShift_[instrument];
        const uint16_t timer = current16bitTimer_ + (1 << (shift - 1));
        target = (timer & instrumentTimerMask_[instrument]) >> shift;
        hit.level = drumVelocityToLevel(velocity);
        hit.ratchet = 1;
        hit.chance = 0;
        saveUndo(sequence, 0x80000000u | liveTake_);
    } else {
        target = displaySequencer_->getStepCursor();
        hit = defaultDrumHit(noteDefaults_.velocityKey == 0 ? velocity : noteDefaults_.velocityKey);
        // The drums of a chord are taken back together.
        saveUndo(sequence, stepNumberOfNotesOn_ == 0 ? newUndoKey() : undoCounter_);
        stepNumberOfNotesOn_++;
    }

    startDrumSequence(sequence);
    uint64_t step = stepNotes[sequence][target].full;
    DrumHit previous;
    if (drumStepGet(step, drum, previous)) {
        hit.ratchet = previous.ratchet;
        hit.chance = previous.chance;
    }
    const bool added = drumStepSet(step, drum, hit);
    if (added) {
        writeDrumStep(sequence, target, step);
        // The step starts in a moment: this drum was already heard.
        if (running_ && target != instrumentStepIndex_[instrument]) {
            DrumPlay& play = drumPlay_[instrument];
            if (play.skipStep != target) {
                play.skipStep = (uint8_t)target;
                play.skipDrums = 0;
            }
            play.skipDrums |= (uint16_t)(1u << drum);
        }
    }
    displaySequencer_->drumRecorded(drum, !added && !running_);
}

void Sequencer::setDrumSequence(int instrument, bool drums, int sequence) {
    if (sequence < 0) {
        sequence = instrumentStepSeq_[instrument];
    }
    if (isDrums(sequence) == drums) {
        return;
    }
    saveUndo(sequence, newUndoKey());

    __disable_irq();
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        if (instrumentStepSeq_[t] == sequence) {
            releaseSoundingNotes(t);
            instrumentRatchet_[t] = 0;
        }
    }
    for (int s = 0; s < MAX_STEPS; s++) {
        const StepSeqValue in = stepNotes[sequence][s];
        StepSeqValue out;
        out.full = 0;
        if (drums) {
            // A tied step has no attack.
            for (int n = 3; n < 6 && (in.values[0] & STEP_TIE_BIT) == 0; n++) {
                const int drum = in.values[n] != 0 ? drumOfNote(instrument, in.values[n]) : -1;
                if (drum >= 0) {
                    const uint8_t ratchet = in.values[7] & ~STEP_SLIDE_BIT;
                    DrumHit hit;
                    hit.level = drumVelocityToLevel(in.values[2]);
                    hit.ratchet = ratchet < 1 ? 1 : (ratchet > 4 ? 4 : ratchet);
                    hit.chance = drumPercentToChance(in.values[1]);
                    drumStepSet(out.full, drum, hit);
                }
            }
        } else {
            int count = 0;
            for (int d = 0; d < DRUM_STEP_MAX_DRUMS && count < 3; d++) {
                DrumHit hit;
                if (drumStepGet(in.full, d, hit)) {
                    out.values[3 + count++] = drumNote(instrument, d);
                    // One velocity, ratchet and probability per step: the highest.
                    const uint8_t percent = drumChanceToPercent(hit.chance);
                    const uint8_t velocity = drumLevelToVelocity(hit.level);
                    out.values[1] = percent > out.values[1] ? percent : out.values[1];
                    out.values[2] = velocity > out.values[2] ? velocity : out.values[2];
                    out.values[7] = hit.ratchet > out.values[7] ? hit.ratchet : out.values[7];
                }
            }
        }
        stepNotes[sequence][s] = out;
    }
    drumSequences_ ^= 1u << sequence;
    __enable_irq();
}

// --- Step actions -----------------------------------------------------------
// Only run by a button or an encoder: cold makes them small, not fast.

static uint32_t nextRandom(uint32_t& state) {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state >> 8;
}

// -range..range, rounded: the same random value grows with the range.
static int randomOffset(uint32_t& state, int range) {
    const int r = (int)(nextRandom(state) % 201) - 100;
    return (r * range + (r < 0 ? -50 : 50)) / 100;
}

static bool isFillStep(int step, int amount, int resolution) {
    const int beat = resolution / 4;
    switch (amount) {
    case 1:
        return step % beat == 0;
    case 2:
        return step % beat == beat / 2;
    case 3:
        return step % (beat / 2) == 0;
    case 4:
        return step % (beat / 4) == 0;
    default:
        return false;
    }
}

static inline bool stepHasNotes(const StepSeqValue& step) {
    return (step.full & 0xffffff00) != 0;
}

__attribute__((cold)) bool Sequencer::applyStepAction(int instrument, StepAction action, int drum, int first, int count, int amount,
                                                      uint32_t seed) {
    const int sequence = instrumentStepSeq_[instrument];
    if (first < 0 || count < 1 || count > STEP_ACTION_MAX_STEPS || first + count > MAX_STEPS) {
        return true;
    }
    if ((action == STEP_ACTION_FILL || action == STEP_ACTION_BEAT) && amount > 0 && isDrumSequence(instrument)) {
        startDrumSequence(sequence);
    }
    const StepSeqValue* base = undoSteps_;
    // The step after the selection too: it can lose the note it continued.
    const int last = first + count;
    StepSeqValue w[STEP_ACTION_MAX_STEPS + 1];
    for (int i = 0; i <= count; i++) {
        w[i].full = (first + i < MAX_STEPS) ? base[first + i].full : 0;
    }
    // xorshift stops at 0.
    seed = stepHash32(seed, 1) | 1;

    bool done = true;
    if (action == STEP_ACTION_BEAT) {
        if (amount > 0 && isDrums(sequence)) {
            done = applyBeat(instrument, amount, first, count, getSequenceResolution(sequence), seed, w);
        }
    } else if (isDrums(sequence)) {
        done = applyDrumAction(sequence, action, drum, first, count, amount, seed, w);
    } else {
        applyNoteAction(action, first, count, amount, seed, getSequenceResolution(sequence), base, w);
    }
    for (int i = 0; i <= count && first + i < MAX_STEPS; i++) {
        if (i < count || (last % getSequenceResolution(sequence)) != 0) {
            writeDrumStep(sequence, first + i, w[i].full);
        }
    }
    return done;
}

__attribute__((cold)) bool Sequencer::applyDrumAction(int sequence, StepAction action, int drum, int first, int count, int amount, uint32_t seed, StepSeqValue* w) {
    bool done = true;
    DrumHit hit;
    switch (action) {
    case STEP_ACTION_SHIFT: {
        StepSeqValue in[STEP_ACTION_MAX_STEPS];
        for (int i = 0; i < count; i++) {
            in[i] = w[i];
        }
        for (int i = 0; i < count; i++) {
            const uint64_t from = in[((i - amount) % count + count) % count].full;
            if (drum < 0) {
                w[i].full = from;
                continue;
            }
            w[i].full = drumStepRemove(w[i].full, drum);
            if (drumStepGet(from, drum, hit) && !drumStepSet(w[i].full, drum, hit)) {
                done = false;
            }
        }
        break;
    }
    case STEP_ACTION_HUMAN:
        for (int i = 0; i < count; i++) {
            for (int d = 0; d < DRUM_STEP_MAX_DRUMS; d++) {
                if ((drum >= 0 && d != drum) || !drumStepGet(w[i].full, d, hit)) {
                    continue;
                }
                const int level = hit.level + randomOffset(seed, amount);
                hit.level = (uint8_t)(level < 1 ? 1 : (level > DRUM_STEP_LEVELS ? DRUM_STEP_LEVELS : level));
                drumStepSet(w[i].full, d, hit);
            }
        }
        break;
    case STEP_ACTION_FILL: {
        DrumHit model = defaultDrumHit(noteDefaults_.velocity);
        for (int i = 0; i < count; i++) {
            if (drumStepGet(w[i].full, drum, model)) {
                break;
            }
        }
        for (int i = 0; i < count; i++) {
            if (isFillStep(first + i, amount, getSequenceResolution(sequence)) && !drumStepGet(w[i].full, drum, hit) &&
                !drumStepSet(w[i].full, drum, model)) {
                done = false;
            }
        }
        break;
    }
    case STEP_ACTION_VARY:
        for (int c = 0; c < amount; c++) {
            // One of the drums that play here.
            uint32_t mask = 0;
            for (int i = 0; i < count; i++) {
                mask |= (uint32_t)w[i].full & 0xfff;
            }
            if (drum >= 0) {
                mask &= 1u << drum;
            }
            if (mask == 0) {
                break;
            }
            for (int n = nextRandom(seed) % __builtin_popcount(mask); n > 0; n--) {
                mask &= mask - 1;
            }
            const int d = __builtin_ctz(mask);

            uint8_t hits[STEP_ACTION_MAX_STEPS];
            uint8_t rooms[STEP_ACTION_MAX_STEPS];
            int hitCount = 0;
            int roomCount = 0;
            for (int i = 0; i < count; i++) {
                if (drumStepGet(w[i].full, d, hit)) {
                    hits[hitCount++] = (uint8_t)i;
                } else if (drumStepCount(w[i].full) < DRUM_STEP_MAX_HITS) {
                    rooms[roomCount++] = (uint8_t)i;
                }
            }
            const int source = hits[nextRandom(seed) % hitCount];
            drumStepGet(w[source].full, d, hit);
            // Removes, adds or moves; the next one when it cannot.
            const int first3 = nextRandom(seed) % 3;
            for (int t = 0; t < 3; t++) {
                const int change = (first3 + t) % 3;
                if (change == 0 && hitCount > 1) {
                    w[source].full = drumStepRemove(w[source].full, d);
                    break;
                }
                if (change == 1 && roomCount > 0) {
                    // Softer than the others.
                    hit.level = (uint8_t)((hit.level * 3 + 3) / 4);
                    drumStepSet(w[rooms[nextRandom(seed) % roomCount]].full, d, hit);
                    break;
                }
                if (change == 2) {
                    const int side = (nextRandom(seed) & 1) ? 1 : -1;
                    int target = -1;
                    for (int r = 0; r < roomCount; r++) {
                        if (rooms[r] == source + side || (target < 0 && rooms[r] == source - side)) {
                            target = rooms[r];
                        }
                    }
                    if (target >= 0) {
                        w[source].full = drumStepRemove(w[source].full, d);
                        drumStepSet(w[target].full, d, hit);
                        break;
                    }
                }
            }
        }
        break;
    default:
        break;
    }
    return done;
}

// base: the whole sequence before the action, to follow the tied notes that
// cross the edges of the selection.
__attribute__((cold)) void Sequencer::applyNoteAction(StepAction action, int first, int count, int amount, uint32_t seed, int resolution,
                                const StepSeqValue* base, StepSeqValue* w) {
    switch (action) {
    case STEP_ACTION_SHIFT: {
        if (amount % count == 0) {
            break;
        }
        StepSeqValue in[STEP_ACTION_MAX_STEPS];
        for (int i = 0; i < count; i++) {
            in[i] = w[i];
        }
        // A note tied over an edge is cut there: it attacks again.
        in[0].values[0] &= ~STEP_TIE_BIT;
        for (int i = 0; i < count; i++) {
            w[i] = in[((i - amount) % count + count) % count];
        }
        w[0].values[0] &= ~STEP_TIE_BIT;
        w[count].values[0] &= ~STEP_TIE_BIT;
        break;
    }
    case STEP_ACTION_HUMAN: {
        int velocity = 0;
        for (int i = 0; i < count; i++) {
            if (!stepHasNotes(w[i])) {
                continue;
            }
            if (!stepContinuesPrevious(base, first + i, resolution)) {
                velocity = randomOffset(seed, amount * 6);
                // Later only, and not after the end of a short note.
                const int gate = w[i].values[0] & ~STEP_TIE_BIT;
                const int limit = (gate == 0 ? 100 : gate) / 2;
                const int start = w[i].values[6] + (int)(nextRandom(seed) % 101) * amount * 2 / 100;
                if (w[i].values[6] < limit) {
                    w[i].values[6] = (uint8_t)(start > limit ? limit : start);
                }
            }
            const int value = w[i].values[2] + velocity;
            w[i].values[2] = (uint8_t)(value < 1 ? 1 : (value > 127 ? 127 : value));
        }
        break;
    }
    case STEP_ACTION_FILL:
    case STEP_ACTION_VARY:
        for (int c = 0; c < (action == STEP_ACTION_FILL ? 1 : amount); c++) {
            // The notes that are whole inside the selection.
            uint8_t starts[STEP_ACTION_MAX_STEPS];
            uint8_t sizes[STEP_ACTION_MAX_STEPS];
            uint8_t rooms[STEP_ACTION_MAX_STEPS];
            int noteCount = 0;
            int roomCount = 0;
            for (int i = 0; i < count; i++) {
                if (!stepHasNotes(w[i])) {
                    rooms[roomCount++] = (uint8_t)i;
                    continue;
                }
                const bool outside = i == 0 && stepContinuesPrevious(base, first, resolution);
                const int start = i;
                while (i + 1 < count && stepContinuesPrevious(w, i + 1, MAX_STEPS)) {
                    i++;
                }
                const bool crosses = i + 1 == count && stepContinuesPrevious(base, first + count, resolution);
                if (!outside && !crosses) {
                    starts[noteCount] = (uint8_t)start;
                    sizes[noteCount++] = (uint8_t)(i + 1 - start);
                }
            }
            if (noteCount == 0) {
                break;
            }
            const int source = action == STEP_ACTION_FILL ? 0 : nextRandom(seed) % noteCount;
            const int start = starts[source];
            // On one step, with its end, and no slide.
            StepSeqValue note = w[start];
            note.values[0] = w[start + sizes[source] - 1].values[0] & ~STEP_TIE_BIT;
            note.values[7] &= ~STEP_SLIDE_BIT;

            if (action == STEP_ACTION_FILL) {
                for (int r = 0; r < roomCount; r++) {
                    if (isFillStep(first + rooms[r], amount, resolution)) {
                        w[rooms[r]] = note;
                        w[rooms[r] + 1].values[0] &= ~STEP_TIE_BIT;
                    }
                }
                break;
            }

            const int first3 = nextRandom(seed) % 3;
            for (int t = 0; t < 3; t++) {
                const int change = (first3 + t) % 3;
                int target = -1;
                if (change == 0 && noteCount > 1) {
                    for (int i = 0; i < sizes[source]; i++) {
                        w[start + i].full = 0;
                    }
                    break;
                }
                if (change == 1 && roomCount > 0) {
                    target = rooms[nextRandom(seed) % roomCount];
                    note.values[2] = (uint8_t)((note.values[2] * 3 + 3) / 4);
                } else if (change == 2 && sizes[source] == 1) {
                    const int side = (nextRandom(seed) & 1) ? 1 : -1;
                    for (int r = 0; r < roomCount; r++) {
                        if (rooms[r] == start + side || (target < 0 && rooms[r] == start - side)) {
                            target = rooms[r];
                        }
                    }
                    if (target >= 0) {
                        w[start].full = 0;
                    }
                }
                if (target >= 0) {
                    w[target] = note;
                    // The next note must not become its continuation.
                    w[target + 1].values[0] &= ~STEP_TIE_BIT;
                    break;
                }
            }
        }
        break;
    default:
        break;
    }
}

bool Sequencer::repeatSequence(int instrument, int times) {
    const int sequence = instrumentStepSeq_[instrument];
    const int bars = undoBars_ != 0 ? undoBars_ : getSequenceBars(sequence);
    if (bars * times > 4) {
        return false;
    }
    const int length = bars * getSequenceResolution(sequence);
    for (int s = 0; s < MAX_STEPS; s++) {
        writeDrumStep(sequence, s, undoSteps_[s < length * times ? s % length : s].full);
    }
    undoBars_ = (uint8_t)bars;
    setSequenceBars(sequence, (uint8_t)(bars * times));
    return true;
}

// One bar of 16 steps. X: always, loud. x: always. 1..9: 10 to 90 % of the time,
// soft. The notes are the General MIDI ones.
struct BeatLine {
    uint8_t note;
    const char* steps;
};
#define BEAT_LINES DRUM_STEP_MAX_HITS

struct Beat {
    const char* name; // 4 letters
    BeatLine lines[BEAT_LINES];
};

static const Beat kBeats[STEP_BEAT_MAX] = {
    {"Hous",
     {{36, "X...X...X...X..."},   // bass drum
      {39, "....X.......X..2"},   // clap
      {46, "..X...X...X...X."},   // open hat
      {42, "x..3x..3x..3x..3"},   // closed hat
      {37, "...3..3....3..3."},   // rimshot
      {45, "..........2..2.2"}}}, // tom
    {"Tech",
     {{36, "X...X...X...X..."},
      {42, "xxXxxxXxxxXxxxXx"},
      {37, "...x..4...x..4.."},
      {46, "..3...3...3...X."},
      {39, "....3.......x..."},
      {41, "......2...3...32"}}},
    {"Rock",
     {{36, "X......3X.4....."},
      {38, "....X.......X..2"},
      {42, "X.x.X.x.X.x.X.x."},
      {46, "..............4."},
      {49, "4..............."},
      {41, ".............223"}}},
    {"Funk",
     {{36, "X.x...4...X..4.."},
      {38, "....X..4.4..X..4"},
      {42, "XxxxXxxxXxxxXxxx"},
      {46, ".......3......4."},
      {39, "............3..."},
      {37, "...2......2....."}}},
    {"Hip",
     {{36, "X......4..X..3.."},
      {38, "....X.......X..."},
      {39, "....4.......4..."},
      {42, "X.x.X.x3X.x.X3x."},
      {46, "..........3...3."},
      {37, "...2.....2.....2"}}},
    {"Elec",
     {{36, "X.....X...X.4..."},
      {39, "....X.......X..3"},
      {42, "x.xxx.xxx.xxx.xx"},
      {56, "x.3x3.x.3.x3x..3"},   // cowbell
      {46, "..............4."},
      {48, "...........2.33."}}},
    {"DnB",
     {{36, "X.........X..2.."},
      {38, "....X..4.4..X..3"},
      {42, "X.x.X.x.X.x.X.x."},
      {46, "......3.......4."},
      {51, "3.2.3.2.3.2.3.2."},   // ride
      {37, ".......2..2....."}}},
    {"Rand",
     {{36, "X.1.4.2371324.12"},
      {38, "1..18..2.2.18.13"},
      {42, "8384838483848384"},
      {46, "..4...4...4...5."},
      {39, "....3..1....3..2"},
      {45, "1.21.2.11.2.1.32"}}},
};

const char* Sequencer::getBeatName(int beat) {
    return beat < 1 || beat > STEP_BEAT_MAX ? "0" : kBeats[beat - 1].name;
}

// The drums that already play in the selection are left alone.
__attribute__((cold)) bool Sequencer::applyBeat(int instrument, int beat, int first, int count, int resolution, uint32_t seed,
                                                StepSeqValue* w) {
    bool done = true;
    uint32_t used = 0;
    for (int i = 0; i < count; i++) {
        used |= (uint32_t)w[i].full & 0xfff;
    }
    const int stepSize = resolution / 16;
    for (int l = 0; l < BEAT_LINES; l++) {
        const BeatLine& line = kBeats[beat - 1].lines[l];
        const int drum = drumOfNote(instrument, line.note);
        if (drum < 0 || ((used >> drum) & 1) != 0) {
            continue;
        }
        used |= 1u << drum;
        for (int i = 0; i < count; i++) {
            const int step = (first + i) % resolution;
            const char c = line.steps[step / stepSize];
            if (step % stepSize != 0 || c == '.') {
                continue;
            }
            const bool soft = c != 'X' && c != 'x';
            if (soft && (int)(nextRandom(seed) % 10) >= c - '0') {
                continue;
            }
            DrumHit hit;
            hit.level = (uint8_t)((c == 'X' ? 14 : (soft ? 6 : 10)) + randomOffset(seed, soft ? 2 : 1));
            hit.ratchet = 1;
            hit.chance = 0;
            if (!drumStepSet(w[i].full, drum, hit)) {
                done = false;
            }
        }
    }
    return done;
}
