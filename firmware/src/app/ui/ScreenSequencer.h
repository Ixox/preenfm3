/*
 * Copyright 2019 Xavier Hosxe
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

#ifndef SCREEN_SEQUENCER
#define SCREEN_SEQUENCER

#include "Common.h"
#include "ScreenTypes.h"

class SynthState;
class TftDisplay;
class Sequencer;
union StepSeqValue;

enum SeqPage {
    SEQ_PAGE_TRACK = 0,
    SEQ_PAGE_STEPS,   // 1
    SEQ_PAGE_GROOVE,  // 2
    SEQ_PAGE_SEQ,     // 3
    SEQ_PAGE_PATTERN, // 4
    SEQ_PAGE_HELP,    // 5
    SEQ_PAGE_COUNT
};

class ScreenSequencer {
public:
    ScreenSequencer();

    void init(SynthState* synthState, TftDisplay* tft) {
        synthState_ = synthState;
        tft_ = tft;
    }
    void newTimbre(int instrument, int& refreshStatus, int& endRefreshStatus);
    void setSequencer(Sequencer* sequencer);
    void refreshSequencerByStep(int instrument, int& refreshStatus, int& endRefreshStatus);
    void displayBeat();
    void slowTick();
    bool getMeterGeometry(int timbre, Rect& rect);
    void encoderTurned(int instrument, int encoder, int ticks);
    void buttonPressed(int instrument, int button);
    void buttonLongPressed(int instrument, int button);
    void encoderTurnedWhileButtonPressed(int encoder, int ticks, int button);
    void* getValuePointer(int valueType, int encoder);
    void setRefreshStatusPointer(int* refreshStatus, int* endRefreshStatus) {
        refreshStatusP_ = refreshStatus;
        endRefreshStatusP_ = endRefreshStatus;
    }
    void refresh(int startRefreshStatus, int endRefreshStatus) {
        // if we're already refreshing we keep the endRefreshStatus
        int rs = *refreshStatusP_;
        int ers = *endRefreshStatusP_;
        if (unlikely(rs != 0)) {
            *endRefreshStatusP_ = MIN(ers, endRefreshStatus);
        } else {
            *endRefreshStatusP_ = endRefreshStatus;
        }
        *refreshStatusP_ = startRefreshStatus;
    }

    // The sequencer screen is the visible one.
    bool visible() const;
    // MIDI notes are written into the step grid only while the STEPS page is
    // shown; everywhere else they go to the live take.
    bool isStepRecording() const;
    // The current instrument has its REC armed
    bool isRecordArmed() const;

    void refreshAllInstruments() {
        if (visible() && seqPage_ == SEQ_PAGE_TRACK) {
            refresh(14, 9);
        }
    }

    void refreshInstrument(int instrument) {
        if (visible() && seqPage_ == SEQ_PAGE_TRACK) {
            refresh(14 - instrument, 14 - instrument);
        }
    }

    void refreshClock() {
        if (visible()) {
            refresh(17, 17);
        }
    }

    void refreshStepSeq() {
        if (visible() && seqPage_ == SEQ_PAGE_STEPS) {
            refresh(16, 0);
        }
    }

    void refreshStepCursor();

    bool canDirectDraw();
    void refreshEditedSteps(int firstStep, int lastStep);
    void refreshStepBlock(int firstStep, int lastStep);
    void refreshStepReadout();

    void refreshPlayButton();

    void newNoteEntered();

    void twoButtonsPressed(int button1, int button2);
    void sequencerStepTic();

    SeqPage getSeqPage() {
        return seqPage_;
    }

    const char* getSequenceName();

    void cleanCurrentState();

    void sequencerWasUpdated(uint8_t timbre, uint8_t seqValue, uint8_t newValue);

private:
    void refreshStepSequencerByStep(int instrument, int& refreshStatus, int& endRefreshStatus);
    void refreshTrackByStep(int instrument, int& refreshStatus, int& endRefreshStatus);
    void refreshOtherPage(int instrument, int& refreshStatus, int& endRefreshStatus);
    void drawGroovePage(int instrument);
    void drawSeqPage(int instrument);
    void drawPatternPage(int instrument);
    void drawHelpPage();
    void drawPatternLine();
    void drawGrooveValue(int instrument, int encoder);
    void drawSeqValue(int instrument, int encoder);
    void drawSeqDefaultsValue(int encoder);
    void drawPatternMappingValue(int inst);
    void drawPatternNameValue();
    void rewindToStart();
    bool refreshSequence(int instrument);
    void drawBottomButton(int index);
    void drawPlayButton();
    bool isEditPage() const;
    SeqPage editPageForState(uint8_t state) const;
    bool editPageHasAltMode(SeqPage page) const;
    void applyTrackAction(int track, int ticks);
    void drawCursorColumn(int step);
    void drawPlayheadColumn(int step);
    void redrawStepBand(int row);
    void syncPlayhead();
    int stepBlockHeight(int barH, int velocity);
    void drawStepBlock(int x, int baseline, int width, int blockH, bool chord, bool mayDrop, int gateLineX, int gateLineW);
    void drawStepBlockAt(int step);
    // Geometry of the tie run containing `step` (bounds/empty checks included).
    struct StepRunGeometry {
        StepSeqValue* sequence;
        int start;
        int end;
        int rowTop;
        int baseline;
        int x;
        int width;
        int resolution;
        int cellW;
        int barH;
    };
    bool stepRunGeometry(int step, StepRunGeometry& g);
    // Tie runs overlapping [first, last): the blocks the cursor covers.
    int stepWindowRunCount(int first, int last);
    // True when the cursor covers several blocks (or one that does not start on
    // the cursor step): the note encoders then apply relative changes to all.
    bool stepWindowIsRelative();
    void applyRelativeStepEdit(int encoder, int ticks);
    int relativeMaxDelta(int encoder) const;
    void checkStepDeltas();
    void resetStepDeltas();
    void displayPopup(int color, const char* text, uint8_t length);
    void drawStepReadout();
    void drawRowFrame(int instrument, int row);
    void redrawRowBlocks(int row);
    void redrawRow(int row);

    TftDisplay* tft_;
    SynthState* synthState_;
    uint8_t valueChangedCounter_[NUMBER_OF_ENCODERS];
    Sequencer* sequencer_;
    int* refreshStatusP_;
    int* endRefreshStatusP_;
    SeqPage seqPage_;
    SeqPage helpPage_;
    uint8_t trackState_;  // Track tab state: 0=INST, 1=SEQ, 2=MUTE
    uint8_t stepState_;   // Steps tab state: 0=Note/Velo/Gate, 1=Prob/Micro/Ratchet
    uint8_t editState_;   // Edit tab state: 0=Groove, 1=Patt, 2=Seq
    uint8_t grooveBottom_; // Groove page focus: 0=clock/groove, 1=metronome
    uint8_t editAltMode_; // Edit page alternate sub-mode (0=normal, 1=association)
    int stepCursor_;
    int stepSize_;
    int stepRedrawSequenceIndex_;
    // Yellow position marker, independent from the edit cursor: it follows the
    // transport (and the beat bar) and is -1 when there is no position.
    int playheadStep_;
    // Relative edit accumulators for E4/E5/E6 when the cursor covers several
    // blocks. Cleared as soon as the cursor window changes.
    int8_t stepDelta_[3];
    int8_t stepDeltaInstrument_;
    int stepDeltaCursor_;
    int stepDeltaSize_;
    uint8_t stepDeltaState_;
    int stepDeltaSeq_;
};

#endif
