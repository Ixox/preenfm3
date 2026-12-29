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

// Note name with its octave: "C-4", "F#-2". buf holds 5 characters.
void formatNote(char* buf, int midiNote);

// Popup of the Steps page that waits for a button.
enum StepMenu { STEP_MENU_NONE = 0, STEP_MENU_COPY };

// The six buttons while Steps or Edit is held. 0: the usual ones.
#define HELD_LABEL_EDIT  0x01
#define HELD_LABEL_STEPS 0x02
// With Steps
#define HELD_LABEL_SAVED 0x04 // there is something to undo
#define HELD_LABEL_REDO  0x08 // the next undo redoes
#define HELD_LABEL_ARMED 0x10 // recording is on

#define SEQ_POPUP_Y       76
#define SEQ_POPUP_LOW_Y   200 // close to the buttons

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
    // From an interrupt the request is only recorded: see mainLoopTask().
    void refresh(int startRefreshStatus, int endRefreshStatus);
    // Main loop: does the drawing requested by the sequencer interrupts.
    void mainLoopTask();

    // The sequencer screen is the visible one.
    bool visible() const;
    // MIDI notes are written into the step grid only while the STEPS page is
    // shown; everywhere else they go to the live take.
    bool isStepRecording() const;
    // The current instrument has its REC armed
    bool isRecordArmed() const;
    bool isCurrentMuted() const;
    // The instrument LED shows the mute state
    void muteChanged();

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
    // A drum was played and added to the sequence, or not: 6 per step.
    void drumRecorded(int drum, bool full);
    int getStepCursor() const {
        return stepCursor_;
    }

    void twoButtonsPressed(int button1, int button2);
    // Main loop, at every pass: the button held down, -1 = none.
    void setHeldButton(int button);
    // Steps or Edit held: the boxes show what the encoders do with it.
    bool showsActionBoxes() const {
        return actionBoxes_;
    }
    // HELD_LABEL_ bits of the buttons on screen.
    uint8_t getHeldLabels() const {
        return heldLabels_;
    }
    // Bars of the beat bar with the content of the grid. Bits 0..3: on screen,
    // bits 4..7: goes on from the bar before. 0: not the Steps page.
    uint8_t getBeatBlocks() const {
        return beatBlocks_;
    }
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
    // The two blocks are drawn in separate refresh steps.
    void drawGroovePage(int instrument, bool bottom);
    void drawSeqPage(int instrument, bool bottom);
    void drawPatternPage(bool bottom);
    void drawHelpPage(int step);
    void drawHeaderClock();
    void drawHeaderPattern();
    uint32_t headerKey() const;
    void drawTrackRow(int instrument, int inst);
    void drawTrackStrip(int inst);
    void drawStepPosition();
    void drawTrackCells(int instrument);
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
    void clearStepBand(int instrument, int row);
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
    void undo();
    void saveStepUndo(int instrument, int encoder);
    void showPopup(const char* text, int y = SEQ_POPUP_Y);
    void drawPendingPopup();
    void drawPopupBox(int color, const char* text, uint8_t length, int y);
    void drawStepReadout();
    void drawRowFrame(int instrument, int row);
    void redrawRowBlocks(int row);
    void redrawRow(int row);
    void drawStepFrame(int instrument);
    void drawStepBox(int cell, int y, const char* label, const char* value, int color);
    void formatStepSize(char* size, int resolution) const;

    // Drum steps page (ScreenSequencerDrum.cpp)
    bool isDrumPage() const;
    uint8_t beatBlocks() const;
    void drawBeatBlocks(uint8_t blocks);
    int selectedDrum() const;
    uint32_t drumGridKey(int instrument) const;
    void markDrumLanes(uint32_t lanes);
    void refreshDrumLane(int drum);
    void refreshDrumsByStep(int instrument, int& refreshStatus);
    void drawDrumLane(int instrument, int drum);
    void drawDrumMarkers();
    void drawDrumReadout(int instrument);
    void drumEncoderTurned(int instrument, int encoder, int ticks);
    void deleteDrumOrMove(int instrument);
    void drawCopyMenuButton(int index);
    void copyMenuButton(int instrument, int index);

    // Popups and actions of the Steps page (ScreenSequencerActions.cpp)
    bool isStepMenuOpen() const;
    void openStepMenu(StepMenu menu);
    void closeStepMenu();
    void drawStepPopups();
    void actionEncoderTurned(int instrument, int encoder, int ticks);
    uint32_t actionKey(int instrument, int encoder) const;
    void showActionBoxes(bool shown, bool edit);
    uint8_t heldLabels() const;
    void refreshHeldLabels();
    void drawHeldButton(int index, uint8_t labels);
    void drawActionBoxes(bool bottom);
    void drawActionBox(int instrument, int encoder);
    void changeBars(int instrument, int ticks);
    void actionWindow(int instrument, int& first, int& count) const;

    TftDisplay* tft_;
    SynthState* synthState_;
    uint8_t valueChangedCounter_[NUMBER_OF_ENCODERS];
    Sequencer* sequencer_;
    int* refreshStatusP_;
    int* endRefreshStatusP_;
    SeqPage seqPage_;
    SeqPage helpPage_;
    uint8_t trackState_;  // Track tab state: 0=INST, 1=SEQ, 2=MUTE
    uint8_t stepState_;   // Steps tab state: 0=Note/Velo/Ratchet, 1=Micro/Gate/Prob; drums: 0=Prob, 1=Ratchet
    uint8_t editState_;   // Edit tab state: 0=Groove, 1=Patt, 2=Seq
    uint8_t grooveBottom_; // Groove page focus: 0=clock/groove, 1=metronome
    uint8_t shownSequence_; // SEQ page: the sequence shown, any of them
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
    // Values of the cursor's bar before the current relative edit, and the
    // encoder they belong to (-1 = none).
    uint8_t stepBase_[32];
    int8_t stepBaseEncoder_;
    // Only the main loop may feed the TFT action ring.
    // Volume shown in the Track page cell.
    float drawnVolume_;
    // Slow ticks before the undo popup closes, 0 = not shown.
    uint8_t popupTicks_;
    // Popup to draw once the refresh in flight is over, empty if none.
    char popupText_[12];
    uint32_t headerKey_;
    uint8_t beatBlocks_; // drawn on the beat bar
    // 1/8 column of the Track page beat bar cursor.
    int beatColumn_;
    volatile uint32_t pendingDraw_;
    volatile int pendingFirstStep_;
    volatile int pendingLastStep_;
    // Drum steps page
    volatile uint8_t drum_; // selected line
    uint8_t drawnDrum_;     // line that shows the cursor on screen
    uint32_t drumGridKey_;
    uint32_t drumDirtyLanes_; // lines to draw again
    // Steps page popups
    uint8_t stepMenu_; // StepMenu
    // Drum and step when the popup opened: recording can move the selection.
    uint8_t menuDrum_;
    uint8_t menuStep_;
    int8_t actionAmount_;  // of the encoder being turned
    bool actionBoxes_;
    bool actionEdit_;      // Edit held: all the drums. Steps held: the selected one
    int8_t heldButton_;
    uint8_t heldLabels_;   // on screen
    uint32_t heldSince_;   // tick
    uint8_t popupY_;
    bool helpSecondPage_;
    uint32_t actionSeed_;
};

#endif
