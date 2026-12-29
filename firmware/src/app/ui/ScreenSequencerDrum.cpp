/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

// Steps page of a drum sequence: one line per drum, one bar at a time.

#include <cstring>

#include "ScreenSequencer.h"
#include "ScreenSequencerPositions.h"
#include "Sequencer.h"
#include "SynthState.h"
#include "TftDisplay.h"

#define DRUM_LANES_TOP   96
#define DRUM_LANES_H     144
#define DRUM_LANE_MAX_H  23
#define DRUM_LABEL_X     10
#define DRUM_LABEL_W     26
#define DRUM_GRID_X      38
#define DRUM_GRID_W      192
#define DRUM_MARKER_Y    240 // green cursor and yellow playhead
#define DRUM_MARKER_H    4

bool ScreenSequencer::isDrumPage() const {
    return seqPage_ == SEQ_PAGE_STEPS && sequencer_->isDrumSequence(synthState_->getCurrentTimbre());
}

// The number of drums changes with the engine.
int ScreenSequencer::selectedDrum() const {
    const int count = sequencer_->getDrumCount(synthState_->getCurrentTimbre());
    return drum_ < count ? drum_ : count - 1;
}

// What the grid on screen shows: when it changes, everything is drawn again.
uint32_t ScreenSequencer::drumGridKey(int instrument) const {
    const int resolution = sequencer_->getInstrumentResolution(instrument);
    return 0x80000000u | ((uint32_t)instrument << 24) | ((uint32_t)sequencer_->getInstrumentStepSeq(instrument) << 16) |
           ((uint32_t)resolution << 8) | (uint32_t)(stepCursor_ / resolution);
}

void ScreenSequencer::markDrumLanes(uint32_t lanes) {
    __atomic_fetch_or(&drumDirtyLanes_, lanes, __ATOMIC_RELAXED);
}

void ScreenSequencer::refreshDrumLane(int drum) {
    markDrumLanes(1u << drum);
    refresh(13, 8);
}

void ScreenSequencer::refreshDrumsByStep(int instrument, int& refreshStatus) {
    // The sequence can be shorter, or coarser, than the last one edited.
    const int resolution = sequencer_->getInstrumentResolution(instrument);
    if (stepSize_ > resolution) {
        stepSize_ = resolution;
    }
    if (stepCursor_ >= sequencer_->getInstrumentLength(instrument)) {
        stepCursor_ = 0;
    }
    stepCursor_ -= stepCursor_ % stepSize_;

    switch (refreshStatus) {
    case 16:
        drawStepFrame(instrument);
        drumGridKey_ = drumGridKey(instrument);
        markDrumLanes(0xffffffff);
        break;
    case 13:
        if (drumGridKey_ != drumGridKey(instrument)) {
            // Another bar: back to 16, the caller decrements.
            refreshStatus = 17;
            break;
        }
        markDrumLanes((1u << drawnDrum_) | (1u << selectedDrum()));
        drawStepPosition();
        drawDrumReadout(instrument);
        break;
    case 12: {
        const uint32_t lanes = drumDirtyLanes_ & ((1u << sequencer_->getDrumCount(instrument)) - 1);
        if (lanes == 0) {
            drawnDrum_ = (uint8_t)selectedDrum();
            __atomic_store_n(&drumDirtyLanes_, 0, __ATOMIC_RELAXED);
            break;
        }
        const int drum = __builtin_ctz(lanes);
        __atomic_fetch_and(&drumDirtyLanes_, ~(1u << drum), __ATOMIC_RELAXED);
        drawDrumLane(instrument, drum);
        refreshStatus++;
        break;
    }
    case 8:
        playheadStep_ = (sequencer_->getPrecount() > 0) ? -1 : sequencer_->getCurrentStep(instrument);
        drawDrumMarkers();
        // Every refresh of the lines ends here: the popup stays on top.
        drawStepPopups();
        break;
    }
}

void ScreenSequencer::drawDrumLane(int instrument, int drum) {
    const int count = sequencer_->getDrumCount(instrument);
    const int laneH = MIN(DRUM_LANES_H / count, DRUM_LANE_MAX_H);
    const int y = DRUM_LANES_TOP + drum * laneH;
    const int resolution = sequencer_->getInstrumentResolution(instrument);
    const int length = sequencer_->getInstrumentLength(instrument);
    const int cellW = DRUM_GRID_W / resolution;
    const int first = stepCursor_ / resolution * resolution;
    const bool selected = (drum == selectedDrum());
    DrumHit hit;

    // The name is bright when the drum plays somewhere in the sequence.
    bool used = false;
    for (int s = 0; s < length && !used; s++) {
        used = sequencer_->getDrumHit(instrument, s, drum, hit);
    }
    const TFT_COLOR labelBackground = selected ? COLOR_YELLOW : COLOR_BLACK;
    tft_->fillArea(DRUM_LABEL_X, y, DRUM_LABEL_W, laneH, labelBackground);
    tft_->setCharBackgroundColor(labelBackground);
    tft_->setCharColor(selected ? COLOR_BLACK : (used ? COLOR_WHITE : COLOR_GRAY));
    tft_->setCursorInPixel(DRUM_LABEL_X + 5, y + (laneH - Font_Small.height + 1) / 2);
    tft_->printSmallChars(sequencer_->getDrumName(instrument, drum));

    tft_->fillArea(DRUM_GRID_X - 1, y, DRUM_GRID_W + 1, laneH - 1, COLOR_BLACK);
    tft_->fillArea(DRUM_GRID_X - 1, y + laneH - 1, DRUM_GRID_W + 1, 1, COLOR_GRAY_DARK);
    for (int b = 0; b <= 4; b++) {
        tft_->fillArea(DRUM_GRID_X + b * DRUM_GRID_W / 4 - 1, y, 1, laneH, COLOR_GRAY);
    }

    const int blockW = cellW > 6 ? cellW - 2 : cellW - 1;
    const int maxH = laneH - 3;
    for (int col = 0; col < resolution; col++) {
        if (!sequencer_->getDrumHit(instrument, first + col, drum, hit)) {
            continue;
        }
        const int blockH = 2 + hit.level * (maxH - 2) / DRUM_STEP_LEVELS;
        const int x = DRUM_GRID_X + col * cellW;
        // One bar per hit of the ratchet, as many as the cell can show.
        const int bars = MIN((int)hit.ratchet, (blockW + 1) / 2);
        for (int i = 0; i < bars; i++) {
            const int left = i * (blockW + 1) / bars;
            const int right = (i + 1) * (blockW + 1) / bars - 1;
            tft_->fillArea(x + left, y + laneH - 1 - blockH, right - left, blockH, hit.chance > 0 ? COLOR_GRAY_LIGHT : COLOR_BLUE_LIGHT);
        }
    }

    if (selected) {
        const int x = DRUM_GRID_X + (stepCursor_ - first) * cellW - 1;
        const int w = stepSize_ * cellW;
        tft_->fillArea(x, y, w, 1, COLOR_GREEN);
        tft_->fillArea(x, y + laneH - 1, w, 1, COLOR_GREEN);
        tft_->fillArea(x, y, 1, laneH, COLOR_GREEN);
        tft_->fillArea(x + w - 1, y, 1, laneH, COLOR_GREEN);
    }
}

// The playhead only shows when it is on the bar of the cursor.
void ScreenSequencer::drawDrumMarkers() {
    const int resolution = sequencer_->getInstrumentResolution(synthState_->getCurrentTimbre());
    const int cellW = DRUM_GRID_W / resolution;
    const int first = stepCursor_ / resolution * resolution;
    tft_->fillArea(DRUM_GRID_X, DRUM_MARKER_Y, DRUM_GRID_W, DRUM_MARKER_H, COLOR_BLACK);
    tft_->fillArea(DRUM_GRID_X + (stepCursor_ - first) * cellW, DRUM_MARKER_Y, stepSize_ * cellW - 2, DRUM_MARKER_H, COLOR_GREEN);
    if (playheadStep_ >= first && playheadStep_ < first + resolution) {
        tft_->fillArea(DRUM_GRID_X + (playheadStep_ - first) * cellW, DRUM_MARKER_Y, cellW - 2, DRUM_MARKER_H, COLOR_YELLOW);
    }
}

// Encoders 4 to 6: the drum, then the first hit under the cursor.
void ScreenSequencer::drawDrumReadout(int instrument) {
    if (actionBoxes_) {
        drawActionBoxes(true);
        return;
    }
    char level[4] = "-";
    char last[5] = "-";
    DrumHit hit;
    bool found = false;
    for (int s = stepCursor_; s < stepCursor_ + stepSize_ && !found; s++) {
        found = sequencer_->getDrumHit(instrument, s, selectedDrum(), hit);
    }
    if (found) {
        int n = 0;
        if (hit.level >= 10) {
            level[n++] = '1';
        }
        level[n++] = (char)('0' + hit.level % 10);
        level[n] = 0;
        n = 0;
        if (stepState_ == 0) {
            const uint8_t percent = drumChanceToPercent(hit.chance);
            if (percent == 100) {
                last[n++] = '1';
            }
            last[n++] = (char)('0' + (percent / 10) % 10);
            last[n++] = (char)('0' + percent % 10);
            // "Prob 100%" is exactly the 9 characters of a box.
            last[n++] = '%';
        } else {
            last[n++] = (char)('0' + hit.ratchet);
        }
        last[n] = 0;
    }
    const TFT_COLOR color = found ? COLOR_WHITE : COLOR_GRAY;
    drawStepBox(0, SEQ_STEP_BOTTOM_Y, "Drum", sequencer_->getDrumName(instrument, selectedDrum()), COLOR_WHITE);
    drawStepBox(1, SEQ_STEP_BOTTOM_Y, "Lvl", level, color);
    drawStepBox(2, SEQ_STEP_BOTTOM_Y, stepState_ == 0 ? "Prob" : "Rat", last, color);
}

// Encoders 4 to 6. The first three are those of the note page.
void ScreenSequencer::drumEncoderTurned(int instrument, int encoder, int ticks) {
    const int drum = selectedDrum();
    const int last = stepCursor_ + stepSize_;
    if (encoder == 3) {
        const int count = sequencer_->getDrumCount(instrument);
        const int next = drum + ticks;
        drum_ = (uint8_t)(next < 0 ? 0 : (next >= count ? count - 1 : next));
        refresh(13, 8);
        return;
    }
    // One undo for the successive turns of an encoder on the same hits.
    sequencer_->saveUndo(sequencer_->getInstrumentStepSeq(instrument),
                         0x20000000u | ((uint32_t)stepState_ << 24) | ((uint32_t)encoder << 20) | ((uint32_t)drum << 16) |
                             ((uint32_t)stepSize_ << 8) | (uint32_t)stepCursor_);
    switch (encoder) {
    case 4:
        if (!sequencer_->changeDrumLevel(instrument, drum, stepCursor_, last, ticks)) {
            showPopup("6 max");
        }
        break;
    case 5: // probability (state 1) / ratchet (state 2)
        if (stepState_ == 0) {
            sequencer_->changeDrumChance(instrument, drum, stepCursor_, last, ticks);
        } else {
            sequencer_->changeDrumRatchet(instrument, drum, stepCursor_, last, ticks);
        }
        break;
    }
    refreshDrumLane(drum);
}

// Button 5, as on the note page: removes the hits of the drum under the cursor, or
// moves forward when there is none.
void ScreenSequencer::deleteDrumOrMove(int instrument) {
    const int drum = selectedDrum();
    DrumHit hit;
    for (int s = stepCursor_; s < stepCursor_ + stepSize_; s++) {
        if (sequencer_->getDrumHit(instrument, s, drum, hit)) {
            sequencer_->toggleDrumHits(instrument, drum, stepCursor_, stepCursor_ + stepSize_);
            refreshDrumLane(drum);
            return;
        }
    }
    stepCursor_ += stepSize_;
    if (stepCursor_ >= sequencer_->getInstrumentLength(instrument)) {
        stepCursor_ = 0;
    }
    refreshStepCursor();
}

void ScreenSequencer::drawCopyMenuButton(int index) {
    const char* label = nullptr;
    if (index == 0) {
        label = sequencer_->getDrumName(synthState_->getCurrentTimbre(), menuDrum_);
    } else if (index == 1) {
        label = "All";
    }
    // The tabs are a little wider than this button.
    tft_->fillArea((index % 3) * 80, SEQ_TABS_Y + (index > 2 ? SEQ_TABS_DY : 0), 80, 21, COLOR_BLACK);
    tft_->drawSimpleBorderButton(label, SEQ_TABS_Y, SEQ_TABS_DY, index, COLOR_GREEN, COLOR_GRAY_DARK);
}

// Button 1: the drum, button 2: all of them. The others only close the popup.
void ScreenSequencer::copyMenuButton(int instrument, int index) {
    if (index > 1) {
        closeStepMenu();
        return;
    }
    stepMenu_ = STEP_MENU_NONE;
    sequencer_->copySequence(instrument, menuStep_, stepSize_, -1, index == 0 ? menuDrum_ : -1);
    char text[12] = "All copied";
    if (index == 0) {
        strcpy(text, sequencer_->getDrumName(instrument, menuDrum_));
        strcat(text, " copied");
    }
    // In place of the question: only the buttons are drawn again until it closes.
    drawPopupBox(COLOR_GREEN, text, (uint8_t)strlen(text), SEQ_POPUP_LOW_Y);
    popupTicks_ = 4;
    refresh(6, 0);
}

// May run in an interrupt: the drawing is left to the main loop.
void ScreenSequencer::drumRecorded(int drum, bool full) {
    drum_ = (uint8_t)drum;
    markDrumLanes(1u << drum);
    refreshEditedSteps(stepCursor_, stepCursor_ + 1);
    if (full) {
        showPopup("6 max");
    }
}
