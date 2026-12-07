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
#include <Sequencer.h>

__attribute__((section(".ram_d3"))) SeqMidiAction actions[SEQ_ACTION_SIZE];
__attribute__((section(".ram_d3"))) StepSeqValue stepNotes[NUMBER_OF_STEP_SEQUENCES][MAX_STEPS];

Sequencer::Sequencer() {
    synth_ = nullptr;
    uint32_t stateSize;
    uint8_t* actionBuffer = (uint8_t*)actions;
    // Use actions as a temporary buffer
    getFullDefaultState(actionBuffer, &stateSize, 0);
    setFullState((uint8_t*)actions);

    for (uint32_t i = 0; i < sizeof(actions); i++) {
        actionBuffer[i] = 0;
    }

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
    copyValid_ = false;
    copyCount_ = 0;
    patternClipboardValid_ = false;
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
            synth_->stopArpegiator(i);
            synth_->allNoteOff(i);
        }

        nextActionIndex_[i] = i * 2 + 1;
        previousActionIndex_[i] = i * 2;
        liveActivated_[i] = false;
        solo_[i] = false;
        lastInstrument16bitTimer_[i] = -1;
        lastActions16bitTimer_[i] = -1;
        instrumentGatePending_[i] = false;
        instrumentStepSounded_[i] = false;
        instrumentStepPass_[i] = 0;
        instrumentRatchet_[i] = 0;
        instrumentHitIndex_[i] = 0;
        instrumentStepPlay_[i] = false;

        actions[i * 2].when = 0;
        actions[i * 2].actionType = SEQ_ACTION_NONE;
        actions[i * 2].nextIndex = i * 2 + 1;

        actions[i * 2 + 1].when = actionsTimerMask_[i];
        actions[i * 2 + 1].actionType = SEQ_ACTION_NONE;
        actions[i * 2 + 1].nextIndex = i * 2;
    }

    lastFreeAction_ = NUMBER_OF_TIMBRES * 2;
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

void Sequencer::setActionsBars(int instrument, uint8_t bars) {
    if (bars < 1 || bars > 4 || bars == 3) {
        return;
    }
    actionsBars_[instrument] = bars;
    recomputeInstrumentTimers();
}

void Sequencer::recomputeInstrumentTimers() {
    for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
        int seq = instrumentStepSeq_[i];
        uint8_t bars = sequenceBars_[seq] ? sequenceBars_[seq] : 4;
        instrumentTimerMask_[i] = (uint16_t)((MAX_PER_BEAT + 1) * 4 * bars - 1);
        instrumentShift_[i] = shiftForResolution(sequenceResolution_[seq] ? sequenceResolution_[seq] : 16);

        uint8_t actionBars = actionsBars_[i] ? actionsBars_[i] : 4;
        actionsTimerMask_[i] = (uint16_t)((MAX_PER_BEAT + 1) * 4 * actionBars - 1);

        // action timer needs to be recalculated from scratch
        nextActionTimerOutOfSync_[i] = true;
    }

    // Update the last action of each instrument to the new actions loop limit
    for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
        actions[i * 2 + 1].when = actionsTimerMask_[i];
    }
}

bool Sequencer::updateLiveActivated(uint8_t instrument) {
    bool newActivated = (actions[instrument * 2].nextIndex != instrument * 2 + 1);
    if (unlikely(newActivated != liveActivated_[instrument])) {
        liveActivated_[instrument] = newActivated;
        return true;
    }
    return false;
}

void Sequencer::setExternalClock(bool enable) {
    externalClock_ = enable;
}

void Sequencer::stop() {
    running_ = false;
    metronomeNoteOff();
    for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
        synth_->stopArpegiator(i);
        synth_->allNoteOff(i);
    }
    if (!externalClock_) {
        synth_->midiClockStop(false);
    }
}

void Sequencer::setMuted(uint8_t instrument, bool mute) {
    muted_[instrument] = mute;
    if (mute) {
        synth_->stopArpegiator(instrument);
        synth_->allNoteOff(instrument);
    }
}

void Sequencer::toggleMuted(uint8_t instrument) {
    if (!muted_[instrument]) {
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
        synth_->stopArpegiator(instrument);
        synth_->allNoteOff(instrument);
        transpose_[instrument] = newValue;
    }
}

void Sequencer::setTempo(float newTempo) {
    tempo_ = newTempo;
    oneBitInMillis_ = 60.0f * 1000.0f / newTempo / (MAX_PER_BEAT + 1);
    millisInBits_ = 1 / oneBitInMillis_;
    // Main sequence always 4 bars (16 beats)
    sequenceDuration_ = 60 * 16 * 1000 / tempo_;
    // We must have sent 4 *4 * 24 (384) midi ticks at the end of sequenceDuration
    midiTickCounterInc_ = 384.0f / sequenceDuration_;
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
    if (externalClock_) {
        midiClockTimer_ = tick;
    } else {
        millisTimer_ = (uint32_t)(tick * oneBitInMillis_);
    }
    songPosition_ = tick >> (BITS_PER_BEAT - 2);
    lastBeat_ = 0xffff;

    for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
        synth_->stopArpegiator(i);
        synth_->allNoteOff(i);

        uint16_t stepTimer = tick & instrumentTimerMask_[i];
        uint8_t step = stepTimer >> instrumentShift_[i];
        instrumentStepIndex_[i] = step;

        lastInstrument16bitTimer_[i] = stepTimer;
        lastActions16bitTimer_[i] = tick & actionsTimerMask_[i];
        nextActionTimerOutOfSync_[i] = true;
        instrumentGatePending_[i] = false;
        instrumentStepSounded_[i] = false;
        instrumentRatchet_[i] = 0;
        instrumentHitIndex_[i] = 0;
        instrumentStepPlay_[i] = false;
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
                lastActions16bitTimer_[i] = 0;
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
            displaySequencer_->refreshClock();
        }
    }
}

void Sequencer::onMidiStart() {
    if (externalClock_) {
        if (!extMidiRunning_) {
            rewind();
            extMidiRunning_ = true;
            displaySequencer_->refreshClock();
        }
    }
}

void Sequencer::onMidiStop() {
    if (externalClock_) {
        if (extMidiRunning_) {
            extMidiRunning_ = false;
            for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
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
        midiClockTimer_ += (256.0f / 24.0f);
        if (midiClockTimer_ > 4096.0f) { // 4 (measures) * 4 (beats) * 256
            midiClockTimer_ -= 4096.0f;
        }
        mainSequencerTic(midiClockTimer_);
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
    int midiClockTimerInt = songPosition * 4;
    midiClockTimerInt = midiClockTimerInt % 4096;

    midiClockTimer_ = midiClockTimerInt;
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
            lastActions16bitTimer_[i] = 0;
        }
    }

    current16bitTimer_ = counter;

    // at 120 BPM we're called (.5 / 16 = 0.031ms) 31 times before a new current16bitTimer value
    if (likely(previousCurrent16bitTimer_ == current16bitTimer_)) {
        return;
    } else {
        previousCurrent16bitTimer_ = current16bitTimer_;
    }

    // End the click that is currently sounding.
    metronomeGateCheck();

    displaySequencer_->sequencerStepTic();

    //
    if ((current16bitTimer_ & 0x300) != lastBeat_) {
        lastBeat_ = current16bitTimer_ & 0x300;
        displaySequencer_->displayBeat();
        metronomeBeat();
        HAL_GPIO_WritePin(LED_CONTROL_GPIO_Port, LED_CONTROL_Pin, GPIO_PIN_SET);
        ledTimer_ = HAL_GetTick();
    } else if (unlikely(HAL_GetTick() - ledTimer_ > 100)) {
        // Led remains on during 1/10th of a sec
        HAL_GPIO_WritePin(LED_CONTROL_GPIO_Port, LED_CONTROL_Pin, GPIO_PIN_RESET);
        ledTimer_ = 0Xffffffff;
    }

    for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {

        // Do we have at least one note for this instrument ?
        if (!liveActivated_[i] && !stepSeqActivated_[instrumentStepSeq_[i]]) {
            // if not go to next instrument
            continue;
        }

        int instrument16bitTimer = current16bitTimer_ & instrumentTimerMask_[i];
        int actions16bitTimer = current16bitTimer_ & actionsTimerMask_[i];

        // Did we just changed the number of bars ?
        // Update nextActionIndex to catch up with the new instrument timer
        if (nextActionTimerOutOfSync_[i]) {
            nextActionTimerOutOfSync_[i] = false;
            resyncNextAction(i, actions16bitTimer);
        }

        // Step grid layer
        if (unlikely(lastInstrument16bitTimer_[i] > instrument16bitTimer)) {
            processStepsBetween(i, lastInstrument16bitTimer_[i], instrumentTimerMask_[i]);
            //  loop for regular iteration
            lastInstrument16bitTimer_[i] = 0;
        }
        processStepsBetween(i, lastInstrument16bitTimer_[i], instrument16bitTimer);
        lastInstrument16bitTimer_[i] = instrument16bitTimer;

        // Live take (actions) layer
        if (unlikely(lastActions16bitTimer_[i] > actions16bitTimer)) {
            processActionsBetween(i, lastActions16bitTimer_[i], actionsTimerMask_[i]);
            lastActions16bitTimer_[i] = 0;
        }
        processActionsBetween(i, lastActions16bitTimer_[i], actions16bitTimer);
        lastActions16bitTimer_[i] = actions16bitTimer;
    }
}

void Sequencer::resyncNextAction(int instrument, uint16_t newInstrumentTimer) {
    uint16_t loopLen = actionsTimerMask_[instrument] + 1;
    // update lastActions16bitTimer[i]
    if (externalClock_) {
        lastActions16bitTimer_[instrument] = newInstrumentTimer - (256.0f / 24.0f);
    } else {
        lastActions16bitTimer_[instrument] = newInstrumentTimer - millisInBits_;
    }
    if (lastActions16bitTimer_[instrument] < 0) {
        lastActions16bitTimer_[instrument] += loopLen;
    } else if (lastActions16bitTimer_[instrument] >= loopLen) {
        lastActions16bitTimer_[instrument] -= loopLen;
    }

    nextActionIndex_[instrument] = instrument * 2;
    while (actions[nextActionIndex_[instrument]].when < lastActions16bitTimer_[instrument]) {
        nextActionIndex_[instrument] = actions[nextActionIndex_[instrument]].nextIndex;
    }
}

void Sequencer::processStepsBetween(int instrument, uint16_t startTimer, uint16_t endTimer) {
    // Release a note cut short by its gate. Modular range test handles the loop wrap.
    if (instrumentGatePending_[instrument]) {
        uint16_t span = endTimer - startTimer;
        uint16_t delta = endTimer - instrumentGateOffTimer_[instrument];
        if (delta < span) {
            for (int n = 0; n < 3; n++) {
                if (instrumentGateNotes_[instrument][n] != 0) {
                    synth_->noteOffFromSequencer(instrument, instrumentGateNotes_[instrument][n] + transpose_[instrument]);
                }
            }
            instrumentGatePending_[instrument] = false;
            instrumentStepSounded_[instrument] = false;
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

        if (instrumentStepIndex_[instrument] != currentIndex) {
            uint8_t previousIndex = instrumentStepIndex_[instrument];
            instrumentStepIndex_[instrument] = currentIndex;
            if (currentIndex < previousIndex) {
                instrumentStepPass_[instrument]++;
            }
            bool currentHasNote = (stepNotes[seqNumber][currentIndex].full & 0xffffff00) != 0l;

            // Tie: a step flagged as a continuation holds the previous step's
            // note instead of retriggering it. The notes must match, so a flag
            // left over after editing a step cannot hold the wrong note.
            bool tie = (currentIndex != 0) && currentHasNote &&
                       (stepNotes[seqNumber][currentIndex].values[0] & STEP_TIE_BIT) &&
                       stepNotes[seqNumber][currentIndex].values[3] == stepNotes[seqNumber][previousIndex].values[3] &&
                       stepNotes[seqNumber][currentIndex].values[4] == stepNotes[seqNumber][previousIndex].values[4] &&
                       stepNotes[seqNumber][currentIndex].values[5] == stepNotes[seqNumber][previousIndex].values[5];

            if (tie) {
                instrumentRatchet_[instrument] = 0; // nothing to fire, keep the held note
            } else {
                // Note off the step that is actually sounding (if it sounded)
                if (instrumentStepSounded_[instrument]) {
                    for (int n = 0; stepNotes[seqNumber][previousIndex].values[3 + n] != 0 && n < 3; n++) {
                        synth_->noteOffFromSequencer(instrument,
                                                     stepNotes[seqNumber][previousIndex].values[3 + n] + transpose_[instrument]);
                    }
                    instrumentStepSounded_[instrument] = false;
                }
                instrumentGatePending_[instrument] = false;

                // Step start tick (with swing bias on odd steps)
                uint16_t stepStart = (uint16_t)(currentIndex << shift);
                if ((currentIndex & 1) && swingTicks > 0) {
                    stepStart += swingTicks;
                }
                instrumentStepStartTimer_[instrument] = stepStart & mask;

                uint8_t ratchet = stepNotes[seqNumber][currentIndex].values[7];
                if (ratchet < 1) {
                    ratchet = 1;
                } else if (ratchet > 4) {
                    ratchet = 4;
                }
                instrumentRatchet_[instrument] = ratchet;
                instrumentHitIndex_[instrument] = 0;
                instrumentStepPlay_[instrument] = ((stepNotes[seqNumber][currentIndex].full & 0xffffff00) != 0l) &&
                                                  probabilityPasses(seqNumber, currentIndex, instrument);
            }
        }

        // Fire any ratchet hits whose (micro-timed) offset has been reached.
        uint8_t ratchet = instrumentRatchet_[instrument];
        uint8_t idx = instrumentStepIndex_[instrument];
        while (instrumentHitIndex_[instrument] < ratchet) {
            uint8_t hit = instrumentHitIndex_[instrument];
            uint16_t slot = ticksPerStep / ratchet;
            uint16_t micro = stepNotes[seqNumber][idx].values[6];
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
                // Stop a still-sounding previous hit before retriggering.
                if (instrumentStepSounded_[instrument]) {
                    for (int n = 0; n < 3; n++) {
                        if (instrumentGateNotes_[instrument][n] != 0) {
                            synth_->noteOffFromSequencer(instrument, instrumentGateNotes_[instrument][n] + transpose_[instrument]);
                        }
                    }
                    instrumentStepSounded_[instrument] = false;
                    instrumentGatePending_[instrument] = false;
                }
                for (int n = 0; stepNotes[seqNumber][idx].values[3 + n] != 0 && n < 3; n++) {
                    synth_->noteOnFromSequencer(instrument, stepNotes[seqNumber][idx].values[3 + n] + transpose_[instrument],
                                                stepNotes[seqNumber][idx].values[2]);
                }
                instrumentStepSounded_[instrument] = true;

                // Arm the gate within the hit slot (gate 0 = full slot, 100 = shortest)
                uint8_t gate = stepNotes[seqNumber][idx].values[0] & ~STEP_TIE_BIT;
                if (gate > 100) {
                    gate = 100;
                }
                if (gate > 0) {
                    uint16_t hitLen = slot - ((gate * slot) / 100);
                    if (hitLen < 1) {
                        hitLen = 1;
                    }
                    uint16_t hitStart = instrumentStepStartTimer_[instrument] + hitOffset;
                    instrumentGateOffTimer_[instrument] = (hitStart + hitLen) & mask;
                    for (int n = 0; n < 3; n++) {
                        instrumentGateNotes_[instrument][n] = stepNotes[seqNumber][idx].values[3 + n];
                    }
                    instrumentGatePending_[instrument] = true;
                }
            }
        }
    }
}

void Sequencer::processActionsBetween(int instrument, uint16_t startTimer, uint16_t endTimer) {
    // Play to the end before looping
    // We test activated as we can clear or apply step seq in the middle of this loop
    if (liveActivated_[instrument]) {
        while (actions[nextActionIndex_[instrument]].when >= startTimer && actions[nextActionIndex_[instrument]].when <= endTimer &&
               liveActivated_[instrument]) {
            // actions[nextActionIndex];
            if (isInstrumentAudible(instrument)) {
                switch (actions[nextActionIndex_[instrument]].actionType) {
                case SEQ_ACTION_NOTE:
                    if (actions[nextActionIndex_[instrument]].param2 > 0) {
                        synth_->noteOnFromSequencer(instrument, actions[nextActionIndex_[instrument]].param1 + transpose_[instrument],
                                                    actions[nextActionIndex_[instrument]].param2);
                    } else {
                        synth_->noteOffFromSequencer(instrument, actions[nextActionIndex_[instrument]].param1 + transpose_[instrument]);
                    }
                    break;
                }
            }

            previousActionIndex_[instrument] = nextActionIndex_[instrument];
            nextActionIndex_[instrument] = actions[nextActionIndex_[instrument]].nextIndex;

            if (actions[nextActionIndex_[instrument]].when > actionsTimerMask_[instrument]) {
                // We have events after the actions loop limit, we must loop now
                previousActionIndex_[instrument] = instrument * 2;
                nextActionIndex_[instrument] = instrument * 2;
            }
        }
    }
}

void Sequencer::clear(uint8_t instrument) {

    if (!isLiveActivated(instrument)) {
        return;
    }

    // Clear instrument
    liveActivated_[instrument] = false;

    nextActionIndex_[instrument] = instrument * 2 + 1;
    previousActionIndex_[instrument] = instrument * 2;

    actions[instrument * 2].nextIndex = instrument * 2 + 1;

    bool allInactive = true;
    for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
        if (isLiveActivated(i)) {
            allInactive = false;
        }
    }
    if (allInactive) {
        // Nothing to do
        lastFreeAction_ = NUMBER_OF_TIMBRES * 2;
        return;
    }

    uint16_t index = actions[instrument * 2].nextIndex;
    uint16_t end = instrument * 2 + 1;

    while (index != end) {
        actions[index].actionType = SEQ_ACTION_NONE;
        index = actions[index].nextIndex;
    }

    for (int i = (NUMBER_OF_TIMBRES * 2); i < lastFreeAction_; i++) {
        if (actions[i].actionType == SEQ_ACTION_NONE) {
            // Move next one to this index : i
            int movedFromIndex = 0;
            for (int j = lastFreeAction_ - 1; j > i; j--) {
                if (actions[j].actionType != SEQ_ACTION_NONE) {
                    // move j to i
                    actions[i].when = actions[j].when;
                    actions[i].actionType = actions[j].actionType;
                    actions[i].param1 = actions[j].param1;
                    actions[i].param2 = actions[j].param2;
                    actions[i].nextIndex = actions[j].nextIndex;
                    movedFromIndex = j;
                    actions[j].actionType = SEQ_ACTION_NONE;
                    break;
                }
            }
            if (movedFromIndex == 0) {
                // only SEQ_ACTION_CLEAR so we can finished
                break;
            } else {
                // Update nextActionIndex if needed
                for (int instrument = 0; instrument < NUMBER_OF_TIMBRES; instrument++) {
                    if (nextActionIndex_[instrument] == movedFromIndex) {
                        nextActionIndex_[instrument] = i;
                        break;
                    }
                }
                // Update previous index
                // Can be in the first indexes !
                for (int j = 0; j < lastFreeAction_; j++) {
                    if (actions[j].nextIndex == movedFromIndex) {
                        // update index
                        actions[j].nextIndex = i;
                        break;
                    }
                }
            }
        }
    }
    for (int i = (NUMBER_OF_TIMBRES * 2); i < lastFreeAction_; i++) {
        if (actions[i].actionType == SEQ_ACTION_NONE) {
            lastFreeAction_ = i;
            break;
        }
    }

    synth_->allNoteOff(instrument);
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

        // A step chord is written when its last note is released.
        if (displaySequencer_->isStepRecording()) {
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

    // The screen owns the routing: step recording only while the STEPS page is
    // the visible one, live recording otherwise.
    if (displaySequencer_->isStepRecording()) {
        if (stepNumberOfNotesOn_ < 3) {
            if (stepNumberOfNotesOn_ == 0) {
                tmpStepValue_.values[2] = velocity;
            }
            tmpStepValue_.values[3 + stepNumberOfNotesOn_] = note;
        }
        stepNumberOfNotesOn_++;
    } else if (isRunning() && isRecording(instrument) && precount_ <= 0) {
        // Record if running_ and on the Track Page and current instrument is armed for recording.
        // Save note in live actions
        if (likely(lastFreeAction_ < SEQ_ACTION_SIZE)) {
            SeqMidiAction* newAction = &actions[lastFreeAction_];
            newAction->when = current16bitTimer_ & actionsTimerMask_[instrument];
            newAction->actionType = SEQ_ACTION_NOTE;
            newAction->param1 = note;
            newAction->param2 = velocity;
            newAction->nextIndex = actions[previousActionIndex_[instrument]].nextIndex;
            actions[previousActionIndex_[instrument]].nextIndex = lastFreeAction_;

            previousActionIndex_[instrument] = lastFreeAction_;

            lastFreeAction_++;
            
            if (unlikely(updateLiveActivated(instrument))) {
                displaySequencer_->refreshActivated();
            } else if (unlikely((lastFreeAction_ & 0xF) == 0)) {
                displaySequencer_->refreshMemory();
            }
        }
    }

    // We're in Sequencer (see first step above) So we play the note on current instrument and return true
    synth_->noteOnFromSequencer(instrument, note, velocity);
    return true;
}

/*
 * Returns true if more than one note
 */
bool Sequencer::stepRecordNotes(int instrument, int stepCursor, int stepSize) {
    bool moreThanOneNote;
    int seqNumber = instrumentStepSeq_[instrument];

    for (int s = stepCursor; (s < (stepCursor + stepSize)) && (s < MAX_STEPS); s++) {
        stepNotes[seqNumber][s].full = tmpStepValue_.full;
        // The first step attacks, the following ones continue the same note.
        if (s == stepCursor) {
            stepNotes[seqNumber][s].values[0] &= ~STEP_TIE_BIT;
        } else {
            stepNotes[seqNumber][s].values[0] |= STEP_TIE_BIT;
        }
    }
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
    // Fully clear (full = 0 zeroes unique too) so the step is truly empty and
    // a note can be recreated there.
    for (int s = stepCursor; (s < (stepCursor + stepSize)) && (s < MAX_STEPS); s++) {
        stepNotes[seqNumber][s].full = 0l;
    }
    tmpStepValue_.full = 0l;
    stepNumberOfNotesOn_ = 0;
    instrumentGatePending_[instrument] = false;
    instrumentStepSounded_[instrument] = false;
    instrumentRatchet_[instrument] = 0;
    instrumentHitIndex_[instrument] = 0;
}

StepSeqValue* Sequencer::stepGetSequence(int instrument) {
    int seqNumber = instrumentStepSeq_[instrument];
    return stepNotes[seqNumber];
}

void Sequencer::stepClearAll(int instrument) {
    int seqNumber = instrumentStepSeq_[instrument];
    synth_->stopArpegiator(instrument);
    synth_->allNoteOff(instrument);
    for (int s = 0; s < MAX_STEPS; s++) {
        stepNotes[seqNumber][s].full = 0;
    }
    stepNumberOfNotesOn_ = 0;
    stepSeqActivated_[seqNumber] = false;
    instrumentGatePending_[instrument] = false;
    instrumentStepSounded_[instrument] = false;
    instrumentRatchet_[instrument] = 0;
    instrumentHitIndex_[instrument] = 0;
}

void Sequencer::resetPatternsToDefault() {
    currentPattern_ = 0;
    for (int p = 0; p < NUMBER_OF_PATTERNS; p++) {
        for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
            patterns_[p].assignment[t] = (uint8_t)t;
        }
        patterns_[p].nameIndex = (uint8_t)p;
    }
}

void Sequencer::loadCurrentPatternIntoLive() {
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        uint8_t seq = patterns_[currentPattern_].assignment[t];
        if (seq < NUMBER_OF_STEP_SEQUENCES) {
            synth_->stopArpegiator(t);
            synth_->allNoteOff(t);
            instrumentStepSeq_[t] = seq;
            instrumentStepIndex_[t] = 0;
            instrumentGatePending_[t] = false;
            instrumentStepSounded_[t] = false;
            instrumentRatchet_[t] = 0;
            instrumentHitIndex_[t] = 0;
        }
    }
    recomputeInstrumentTimers();
}

void Sequencer::selectPattern(int slot) {
    if (slot < 0 || slot >= NUMBER_OF_PATTERNS) {
        return;
    }
    currentPattern_ = (uint8_t)slot;
    loadCurrentPatternIntoLive();
}

void Sequencer::copyPattern() {
    patternClipboard_ = patterns_[currentPattern_];
    patternClipboardValid_ = true;
}

void Sequencer::pastePattern() {
    if (!patternClipboardValid_) {
        return;
    }
    patterns_[currentPattern_] = patternClipboard_;
    loadCurrentPatternIntoLive();
}

void Sequencer::setSoloed(uint8_t instrument, bool solo) {
    solo_[instrument] = solo;
    // Cut notes on instruments that are no longer audible.
    for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
        if (!isInstrumentAudible(i)) {
            synth_->stopArpegiator(i);
            synth_->allNoteOff(i);
            instrumentGatePending_[i] = false;
            instrumentStepSounded_[i] = false;
            instrumentRatchet_[i] = 0;
            instrumentHitIndex_[i] = 0;
        }
    }
}

void Sequencer::toggleSolo(uint8_t instrument) {
    solo_[instrument] = !solo_[instrument];
    // Cut notes on instruments that are no longer audible.
    for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
        if (!isInstrumentAudible(i)) {
            synth_->stopArpegiator(i);
            synth_->allNoteOff(i);
            instrumentGatePending_[i] = false;
            instrumentStepSounded_[i] = false;
            instrumentRatchet_[i] = 0;
            instrumentHitIndex_[i] = 0;
        }
    }
}

void Sequencer::copySequence(int instrument, int startStep, int count) {
    int seqNumber = instrumentStepSeq_[instrument];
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
    for (int i = 0; i < count; i++) {
        copyBuffer_[i] = stepNotes[seqNumber][startStep + i];
    }
    copyCount_ = (uint16_t)count;
    copyValid_ = true;
}

void Sequencer::pasteSequence(int instrument, int startStep) {
    if (!copyValid_ || copyCount_ == 0) {
        return;
    }
    int seqNumber = instrumentStepSeq_[instrument];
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
    *((float*)&buffer[index]) = 120.0f;
    index += sizeof(float);
    // Last free action
    *((uint16_t*)&buffer[index]) = 12;
    index += sizeof(uint16_t);

    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        // reserved (former per-instrument unique id)
        *((uint16_t*)&buffer[index]) = 0;
        index += sizeof(uint16_t);
        // instrumentTimerMask
        *((uint16_t*)&buffer[index]) = 4095;
        index += sizeof(uint16_t);
        // liveActivated
        buffer[index++] = 0;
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

    // v3: per-sequence length and resolution (0 = default)
    for (int s = 0; s < NUMBER_OF_STEP_SEQUENCES; s++) {
        buffer[index++] = 0; // sequenceBars_
    }
    for (int s = 0; s < NUMBER_OF_STEP_SEQUENCES; s++) {
        buffer[index++] = 0; // sequenceResolution_
    }
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        buffer[index++] = 0; // actionsBars_
    }

    // v3: groove
    buffer[index++] = 0; // swing
    buffer[index++] = 1; // precount bars

    // v3: patterns (empty = assignment all 0xFF)
    for (int p = 0; p < NUMBER_OF_PATTERNS; p++) {
        for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
            buffer[index++] = 0xFF;
        }
        buffer[index++] = 0xFF; // nameIndex
    }

    // v4: metronome
    buffer[index++] = 0;   // off
    buffer[index++] = 100; // volume
    buffer[index++] = 0;   // instrument
    buffer[index++] = 36;  // note bar: GM bass drum
    buffer[index++] = 42;  // note beat: GM closed hat

    *size = index;
}

void Sequencer::getFullState(uint8_t* buffer, uint32_t* size) {
    int index = 0;
    buffer[index++] = (uint8_t)SEQ_CURRENT_VERSION;
    for (int s = 0; s < 12; s++) {
        buffer[index++] = sequenceName_[s];
    }
    buffer[index++] = (uint8_t)(isExternalClockEnabled() ? 1 : 0);
    *((float*)&buffer[index]) = tempo_;
    index += sizeof(float);
    *((uint16_t*)&buffer[index]) = lastFreeAction_;
    index += sizeof(uint16_t);
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        *((uint16_t*)&buffer[index]) = 0; // reserved (former per-instrument unique id)
        index += sizeof(uint16_t);
        *((uint16_t*)&buffer[index]) = instrumentTimerMask_[t];
        index += sizeof(uint16_t);
        buffer[index++] = (liveActivated_[t] ? 1 : 0);
        buffer[index++] = (recording_[t] ? 1 : 0);
        buffer[index++] = (muted_[t] ? 1 : 0);
        buffer[index++] = instrumentStepSeq_[t];
    }

    for (int s = 0; s < NUMBER_OF_STEP_SEQUENCES; s++) {
        buffer[index++] = (stepSeqActivated_[s] ? 1 : 0);
    }

    // v3: per-sequence length and resolution, per-instrument live-take length
    for (int s = 0; s < NUMBER_OF_STEP_SEQUENCES; s++) {
        buffer[index++] = sequenceBars_[s];
    }
    for (int s = 0; s < NUMBER_OF_STEP_SEQUENCES; s++) {
        buffer[index++] = sequenceResolution_[s];
    }
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        buffer[index++] = actionsBars_[t];
    }

    // v3: groove
    buffer[index++] = swing_;
    buffer[index++] = precountBars_;

    // v3: patterns
    for (int p = 0; p < NUMBER_OF_PATTERNS; p++) {
        for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
            buffer[index++] = patterns_[p].assignment[t];
        }
        buffer[index++] = patterns_[p].nameIndex;
    }
    buffer[index++] = currentPattern_;

    // v4: metronome
    buffer[index++] = metronome_.on ? 1 : 0;
    buffer[index++] = metronome_.volume;
    buffer[index++] = metronome_.instrument;
    buffer[index++] = metronome_.noteBar;
    buffer[index++] = metronome_.noteBeat;

    *size = index;
}

void Sequencer::setFullState(uint8_t* buffer) {
    // Solo is transient: never loaded from disk.
    clearSolo();
    SEQ_VERSION version = (SEQ_VERSION)buffer[0];
    switch (version) {
    case SEQ_VERSION1:
        loadStateVersion1(buffer);
        break;
    case SEQ_VERSION2:
        loadStateVersion2(buffer);
        break;
    case SEQ_VERSION3:
        loadStateVersion3(buffer);
        break;
    case SEQ_VERSION4:
        loadStateVersion4(buffer);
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

    lastFreeAction_ = *((uint16_t*)&buffer[index]);
    index += sizeof(uint16_t);
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        index += sizeof(uint16_t); // reserved (former per-instrument unique id)
        instrumentTimerMask_[t] = *((uint16_t*)(&buffer[index]));
        index += sizeof(uint16_t);
        liveActivated_[t] = (buffer[index++] == 1);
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

    lastFreeAction_ = *((uint16_t*)&buffer[index]);
    index += sizeof(uint16_t);

    uint16_t oldMask[NUMBER_OF_TIMBRES];
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        index += sizeof(uint16_t); // reserved (former per-instrument unique id)
        oldMask[t] = *((uint16_t*)(&buffer[index]));
        instrumentTimerMask_[t] = oldMask[t];
        index += sizeof(uint16_t);
        liveActivated_[t] = (buffer[index++] == 1);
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

    // Migration to v3: both layers shared one per-instrument length before,
    // so copy it into the instrument's step sequence and the live-take length.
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
        actionsBars_[t] = bars;
    }

    resetPatternsToDefault();
    recomputeInstrumentTimers();
}

void Sequencer::loadStateVersion3(uint8_t* buffer) {
    loadStateVersion3Body(buffer);
    recomputeInstrumentTimers();
}

// Reads the v3 state and returns the index of the next unread byte.
uint32_t Sequencer::loadStateVersion3Body(uint8_t* buffer) {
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

    lastFreeAction_ = *((uint16_t*)&buffer[index]);
    index += sizeof(uint16_t);
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        index += sizeof(uint16_t); // reserved (former per-instrument unique id)
        instrumentTimerMask_[t] = *((uint16_t*)(&buffer[index]));
        index += sizeof(uint16_t);
        liveActivated_[t] = (buffer[index++] == 1);
        recording_[t] = (buffer[index++] == 1);
        muted_[t] = (buffer[index++] == 1);
        instrumentStepSeq_[t] = buffer[index++];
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
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        actionsBars_[t] = buffer[index++];
    }
    // v3: groove (older v3 files leave these zeroed)
    swing_ = buffer[index++];
    if (swing_ > 66) {
        swing_ = 66;
    }
    precountBars_ = buffer[index++];
    if (precountBars_ != 0 && precountBars_ != 1 && precountBars_ != 2 && precountBars_ != 4) {
        precountBars_ = 1;
    }

    // v3: patterns
    for (int p = 0; p < NUMBER_OF_PATTERNS; p++) {
        for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
            uint8_t seq = buffer[index++];
            // Old files wrote 0xFF for unused patterns; default to identity.
            patterns_[p].assignment[t] = (seq < NUMBER_OF_STEP_SEQUENCES) ? seq : (uint8_t)t;
        }
        uint8_t nameIndex = buffer[index++];
        patterns_[p].nameIndex = (nameIndex < NUMBER_OF_PATTERNS) ? nameIndex : (uint8_t)p;
    }
    // Older v3 files zero-fill here -> currentPattern_ stays 0.
    uint8_t cur = buffer[index++];
    currentPattern_ = (cur < NUMBER_OF_PATTERNS) ? cur : 0;

    return index;
}

void Sequencer::loadStateVersion4(uint8_t* buffer) {
    uint32_t index = loadStateVersion3Body(buffer);

    metronome_.on = (buffer[index++] == 1);
    metronome_.setVolume(buffer[index++]);
    metronome_.setInstrument(buffer[index++]);
    metronome_.setNoteBar(buffer[index++]);
    metronome_.setNoteBeat(buffer[index++]);
    metronome_.gateOffAt = 0;

    recomputeInstrumentTimers();
}

const char* Sequencer::getSequenceNameInBuffer(char* buffer) {
    SEQ_VERSION version = (SEQ_VERSION)buffer[0];
    switch (version) {
    case SEQ_VERSION1:
        return buffer + 1;
    case SEQ_VERSION2:
        return buffer + 1;
    case SEQ_VERSION3:
        return buffer + 1;
    case SEQ_VERSION4:
        return buffer + 1;
    }
    return "##";
}

void Sequencer::setInstrumentStepSeq(int instrument, int index) {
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

bool Sequencer::changeCurrentGate(int instrument, int stepCursor, int stepSize, int ticks) {
    int seqNumber = instrumentStepSeq_[instrument];

    // return if no note
    if (stepNotes[seqNumber][stepCursor].values[3] == 0) {
        return false;
    }

    for (int s = stepCursor; (s < (stepCursor + stepSize)) && (s < MAX_STEPS); s++) {
        if (stepNotes[seqNumber][s].values[3] != 0) {
            // Gate is a percentage 0..100 (0 = full/tie, 100 = shortest).
            int newValue = (stepNotes[seqNumber][s].values[0] & ~STEP_TIE_BIT) + ticks;
            if (newValue > 100) {
                newValue = 100;
            } else if (newValue < 0) {
                newValue = 0;
            }
            stepNotes[seqNumber][s].values[0] =
                (uint8_t)((stepNotes[seqNumber][s].values[0] & STEP_TIE_BIT) | newValue);
        }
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
            int newValue = stepNotes[seqNumber][s].values[1] + ticks;
            if (newValue > 100) {
                newValue = 100;
            } else if (newValue < 0) {
                newValue = 0;
            }
            stepNotes[seqNumber][s].values[1] = (uint8_t)newValue;
        }
    }
    return false;
}

bool Sequencer::changeCurrentMicroTiming(int instrument, int stepCursor, int stepSize, int ticks) {
    int seqNumber = instrumentStepSeq_[instrument];

    // return if no note
    if (stepNotes[seqNumber][stepCursor].values[3] == 0) {
        return false;
    }

    for (int s = stepCursor; (s < (stepCursor + stepSize)) && (s < MAX_STEPS); s++) {
        if (stepNotes[seqNumber][s].values[3] != 0) {
            int newValue = stepNotes[seqNumber][s].values[6] + ticks;
            if (newValue > 127) {
                newValue = 127;
            } else if (newValue < 0) {
                newValue = 0;
            }
            stepNotes[seqNumber][s].values[6] = (uint8_t)newValue;
        }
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
            int newValue = stepNotes[seqNumber][s].values[7];
            if (newValue < 1) {
                newValue = 1;
            }
            newValue += ticks;
            if (newValue < 1) {
                newValue = 1;
            } else if (newValue > 4) {
                newValue = 4;
            }
            stepNotes[seqNumber][s].values[7] = (uint8_t)newValue;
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

    // Create new Note (gate 0 = full, probability 0 = 100%)
    StepSeqValue newNote;
    newNote.full = 0;
    newNote.values[2] = 100;
    newNote.values[3] = 64;
    for (int s = stepCursor; (s < (stepCursor + stepSize)) && (s < MAX_STEPS); s++) {
        stepNotes[seqNumber][s] = newNote;
        if (s != stepCursor) {
            stepNotes[seqNumber][s].values[0] |= STEP_TIE_BIT;
        }
    }
    // Activate the step sequence so playback includes these encoder-created
    // notes (the keyboard path does the same in stepRecordNotes()).
    if (!stepSeqActivated_[seqNumber]) {
        stepSeqActivated_[seqNumber] = true;
    }
    return true;
}
