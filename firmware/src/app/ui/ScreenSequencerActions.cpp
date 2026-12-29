/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

// Steps page, notes and drums: the copy popup, and the actions of the
// encoders while Steps or Edit is held.

#include <cstring>

#include "ScreenSequencer.h"
#include "ScreenSequencerPositions.h"
#include "Sequencer.h"
#include "SynthState.h"
#include "TftDisplay.h"

// Longer than a press that changes the state of the page.
#define ACTION_BOXES_DELAY_MS 250

bool ScreenSequencer::isStepMenuOpen() const {
    return stepMenu_ != STEP_MENU_NONE && isDrumPage();
}

void ScreenSequencer::openStepMenu(StepMenu menu) {
    stepMenu_ = menu;
    menuDrum_ = (uint8_t)selectedDrum();
    menuStep_ = (uint8_t)stepCursor_;
    refresh(16, 0);
}

void ScreenSequencer::closeStepMenu() {
    stepMenu_ = STEP_MENU_NONE;
    refresh(16, 0);
}

// Every refresh of the steps ends here: the popups stay on top.
void ScreenSequencer::drawStepPopups() {
    if (isStepMenuOpen()) {
        char text[13] = "Copy ";
        formatStepSize(text + 5, sequencer_->getInstrumentResolution(synthState_->getCurrentTimbre()));
        drawPopupBox(COLOR_GREEN, text, (uint8_t)strlen(text), SEQ_POPUP_LOW_Y);
    }
    if (popupText_[0] != 0) {
        drawPendingPopup();
    }
}

// The steps under the cursor, or its bar when the cursor is a single step.
void ScreenSequencer::actionWindow(int instrument, int& first, int& count) const {
    first = stepCursor_;
    count = stepSize_;
    if (stepSize_ == 1) {
        count = sequencer_->getInstrumentResolution(instrument);
        first = stepCursor_ / count * count;
    }
}

// Main loop. Steps or Edit held long enough: the boxes show the actions.
void ScreenSequencer::setHeldButton(int button) {
    if (button != heldButton_) {
        heldButton_ = (int8_t)button;
        heldSince_ = HAL_GetTick();
    }
    if (likely(button != BUTTON_SWITCH_2 && button != BUTTON_SWITCH_3) || !visible() || seqPage_ != SEQ_PAGE_STEPS || isStepMenuOpen()) {
        if (unlikely(actionBoxes_)) {
            showActionBoxes(false, actionEdit_);
        }
    } else if (HAL_GetTick() - heldSince_ >= ACTION_BOXES_DELAY_MS) {
        showActionBoxes(true, button == BUTTON_SWITCH_3);
    }
    refreshHeldLabels();
}

uint8_t ScreenSequencer::heldLabels() const {
    if (likely(!actionBoxes_) || seqPage_ != SEQ_PAGE_STEPS) {
        return 0;
    }
    if (actionEdit_) {
        return HELD_LABEL_EDIT;
    }
    uint8_t labels = HELD_LABEL_STEPS;
    if (sequencer_->hasUndo()) {
        labels |= HELD_LABEL_SAVED | (sequencer_->isUndoRedo() ? HELD_LABEL_REDO : 0);
    }
    if (sequencer_->isRecording((uint8_t)synthState_->getCurrentTimbre())) {
        labels |= HELD_LABEL_ARMED;
    }
    return labels;
}

// Draws the six buttons again when they change.
void ScreenSequencer::refreshHeldLabels() {
    const uint8_t labels = heldLabels();
    if (likely(labels == heldLabels_)) {
        return;
    }
    if (visible() && !isStepMenuOpen()) {
        if (tft_->getNumberOfPendingActions() > 100) {
            return;
        }
        for (int index = 0; index < 6; index++) {
            drawBottomButton(index);
        }
    }
    heldLabels_ = labels;
}

void ScreenSequencer::showActionBoxes(bool shown, bool edit) {
    if (actionBoxes_ == shown && actionEdit_ == edit) {
        return;
    }
    actionBoxes_ = shown;
    actionEdit_ = edit;
    if (visible() && seqPage_ == SEQ_PAGE_STEPS) {
        // A refresh in flight goes through 13 later.
        refresh(*refreshStatusP_ > 13 ? *refreshStatusP_ : 13, 8);
    }
}

// Undo key of a turn: the same button and encoder on the same steps.
uint32_t ScreenSequencer::actionKey(int instrument, int encoder) const {
    const uint32_t key = 0x10000000u | (actionEdit_ ? 0x08000000u : 0) | ((uint32_t)encoder << 24);
    if (encoder == 0) {
        // Bars: the whole sequence.
        return key;
    }
    const int drum = (isDrumPage() && !actionEdit_) ? selectedDrum() : -1;
    int first, count;
    actionWindow(instrument, first, count);
    return key | ((uint32_t)(drum + 1) << 16) | ((uint32_t)stepSize_ << 8) | (uint32_t)first;
}

// In place of the usual boxes, 9 characters at most in each.
void ScreenSequencer::drawActionBoxes(bool bottom) {
    const int instrument = synthState_->getCurrentTimbre();
    if (bottom) {
        for (int encoder = 3; encoder < 6; encoder++) {
            drawActionBox(instrument, encoder);
        }
        return;
    }
    if (actionEdit_) {
        const char bars[2] = {(char)('0' + sequencer_->getNumberOfBars(instrument)), 0};
        drawStepBox(0, SEQ_STEP_TOP_Y, "Bars", bars, COLOR_WHITE);
        tft_->fillArea(SEQ_STEP_BOX_X + SEQ_STEP_BOX_DX, SEQ_STEP_TOP_Y, SEQ_STEP_BOX_W, SEQ_STEP_BOX_H, COLOR_BLUE_VERY_DARK);
    } else {
        drawStepBox(0, SEQ_STEP_TOP_Y, "Move", "1/16", COLOR_WHITE);
        drawStepBox(1, SEQ_STEP_TOP_Y, "Move", "1/4", COLOR_WHITE);
    }
    drawActionBox(instrument, 2);
}

// Encoders 3 to 6: the action and its amount.
void ScreenSequencer::drawActionBox(int instrument, int encoder) {
    static const char* const kNames[] = {"Vary", "Shift", "Human", "Fill"};
    static const char* const kFillNames[] = {"0", "1/4", "offb", "1/8", "1/16"};
    const bool saved = sequencer_->isUndoSaved(sequencer_->getInstrumentStepSeq(instrument), actionKey(instrument, encoder));
    const int amount = saved ? actionAmount_ : 0;
    char value[5] = "0";
    if (encoder == 5) {
        strcpy(value, (actionEdit_ && isDrumPage()) ? Sequencer::getBeatName(amount) : kFillNames[amount]);
    } else if (amount != 0) {
        const int absolute = amount < 0 ? -amount : amount;
        int n = 0;
        if (encoder == 3) {
            value[n++] = amount < 0 ? '-' : '+';
        }
        if (absolute >= 10) {
            value[n++] = (char)('0' + absolute / 10);
        }
        value[n++] = (char)('0' + absolute % 10);
        value[n] = 0;
    }
    drawStepBox(encoder % 3, encoder < 3 ? SEQ_STEP_TOP_Y : SEQ_STEP_BOTTOM_Y, kNames[encoder - 2], value,
                amount != 0 ? COLOR_WHITE : COLOR_GRAY);
}

// Edit held, encoder 1: the content repeated 1, 2 or 4 times.
void ScreenSequencer::changeBars(int instrument, int ticks) {
    const int sequence = sequencer_->getInstrumentStepSeq(instrument);
    const uint32_t key = actionKey(instrument, 0);
    if (!sequencer_->isUndoSaved(sequence, key)) {
        // Nothing to do: keep the previous undo.
        if (ticks < 0 || sequencer_->getSequenceBars(sequence) >= 4) {
            return;
        }
        sequencer_->saveUndo(sequence, key);
        actionAmount_ = 0;
    }
    const int amount = actionAmount_ + (ticks > 0 ? 1 : -1);
    if (amount < 0 || !sequencer_->repeatSequence(instrument, 1 << amount)) {
        return;
    }
    actionAmount_ = (int8_t)amount;
    if (stepCursor_ >= sequencer_->getInstrumentLength(instrument)) {
        stepCursor_ = 0;
    }
    refresh(16, 7);
}

// Encoders 3 to 6: Vary, Shift, Human and Fill. Steps held: the selected drum,
// Edit held: all of them. The amount counts from the steps saved by the undo when
// the turn began: 0 gives them back.
void ScreenSequencer::actionEncoderTurned(int instrument, int encoder, int ticks) {
    const bool drums = isDrumPage();
    const int drum = (drums && !actionEdit_) ? selectedDrum() : -1;
    const int sequence = sequencer_->getInstrumentStepSeq(instrument);
    int first, count;
    actionWindow(instrument, first, count);

    const uint32_t key = actionKey(instrument, encoder);
    const bool started = sequencer_->isUndoSaved(sequence, key);
    const int previous = started ? actionAmount_ : 0;
    int amount = previous + (ticks > 0 ? 1 : -1);
    StepAction action = STEP_ACTION_SHIFT;
    if (encoder == 3) {
        amount %= count;
    } else {
        int max = STEP_VARY_MAX;
        action = STEP_ACTION_VARY;
        if (encoder == 4) {
            max = STEP_HUMAN_MAX;
            action = STEP_ACTION_HUMAN;
        } else if (encoder == 5) {
            const bool beat = drums && actionEdit_;
            max = beat ? STEP_BEAT_MAX : STEP_FILL_MAX;
            action = beat ? STEP_ACTION_BEAT : STEP_ACTION_FILL;
        }
        amount = amount < 0 ? 0 : (amount > max ? max : amount);
        // Nothing to take back: keep the previous undo.
        if (!started && amount == 0) {
            return;
        }
    }
    if (!started) {
        sequencer_->saveUndo(sequence, key);
    }
    if (previous == 0) {
        // Another random result each time it leaves 0.
        actionSeed_ = actionSeed_ * 31 + HAL_GetTick() + 1;
    }
    actionAmount_ = (int8_t)amount;
    if (!sequencer_->applyStepAction(instrument, action, drum, first, count, amount, actionSeed_)) {
        // Away from the line of the drum.
        showPopup("6 max", (drums && drum < 6) ? SEQ_POPUP_LOW_Y : SEQ_POPUP_Y);
    }
    if (drums) {
        markDrumLanes(drum >= 0 ? 1u << drum : 0xffffffff);
        refresh(13, 8);
    } else {
        refresh(16, 7);
    }
}
