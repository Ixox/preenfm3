/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "NameEditor.h"

#include <string.h>

#include "FirmwareTftDisplay.h"
#include "ParamCell.h"

static const int kColumns = 10;
static const int kRows = 4;
static const int kKeys = kColumns * kRows;
static const int kKeySets = 3;

// The '.' is not in the names of files. The space is at the same place in all.
static const char keySets[kKeySets][kKeys + 1] = {
    "ABCDEFGHIJ"
    "KLMNOPQRST"
    "UVWXYZ -_."
    "0123456789",
    "abcdefghij"
    "klmnopqrst"
    "uvwxyz -_."
    "0123456789",
    "!\"#$%&'()*"
    "+,/:;<=>?@"
    "[\\]^`{ |}~"
    "0123456789",
};

static const int kNameY = 68, kNameH = 26;
static const int kPanelX = 4, kPanelY = 101, kPanelW = 232, kPanelH = 99;
static const int kKeyX = 10, kKeyY = 105, kKeyPitchX = 22, kKeyPitchY = 23, kKeyW = 21, kKeyH = 22;
static const int kHintY = 209, kHintW = 77, kHintH = 33, kHintPitchX = 81;

static const CanvasColor kWhite = canvasRgb(0xffffff);
static const CanvasColor kBlack = canvasRgb(0x000000);
static const CanvasColor kGray = canvasRgb(0x9aa0a6);
static const CanvasColor kBorder = canvasRgb(0x373a3e);

void NameEditor::begin(char* buffer, uint8_t length, NameEditorMode mode, const NameEditorTheme& theme) {
    buffer_ = buffer;
    length_ = length;
    visibleLength_ = length;
    cursor_ = 0;
    key_ = 0;
    keySet_ = 0;
    mode_ = mode;
    theme_ = theme;
    active_ = buffer != nullptr && length > 0;
    for (int k = 0; active_ && k < length_; k++) {
        if (buffer_[k] == 0) {
            buffer_[k] = ' ';
        }
    }
    if (active_) {
        findKey();
    }
}

void NameEditor::cancel() {
    active_ = false;
}

bool NameEditor::isBlank() const {
    return isBlankFrom(0);
}

bool NameEditor::isBlankFrom(int position) const {
    for (int k = position; k < length_; k++) {
        if (buffer_[k] != ' ' && buffer_[k] != 0) {
            return false;
        }
    }
    return true;
}

// 0 when there is no such key.
char NameEditor::keyAt(int key) const {
    const char c = keySets[keySet_][key];
    return mode_ == NameEditorMode::File && c == '.' ? 0 : c;
}

static int limit(int value, int max) {
    return value < 0 ? 0 : value > max ? max : value;
}

void NameEditor::moveKey(int ticks) {
    key_ = (uint8_t)limit(key_ + ticks, kKeys - 1);
    if (keyAt(key_) == 0) {
        key_ = (uint8_t)(key_ + (ticks > 0 ? 1 : -1));
    }
}

void NameEditor::moveRow(int ticks) {
    key_ = (uint8_t)(limit(key_ / kColumns + ticks, kRows - 1) * kColumns + key_ % kColumns);
    if (keyAt(key_) == 0) {
        key_--;
    }
}

void NameEditor::encoderTurned(int encoder, int ticks) {
    if (!active_) {
        return;
    }
    if (encoder == 0) {
        cursor_ = (uint8_t)limit(cursor_ + ticks, length_);
        findKey();
    } else if (encoder == 1) {
        moveKey(ticks);
        write(keyAt(key_));
    } else if (encoder == 2) {
        moveRow(ticks);
        write(keyAt(key_));
    }
}

void NameEditor::write(char c) {
    if (cursor_ < length_) {
        buffer_[cursor_] = c;
    }
}

// Selects the key of the character at the cursor, in the current set if it is
// there. A space keeps the last key.
void NameEditor::findKey() {
    if (cursor_ >= length_ || buffer_[cursor_] == ' ') {
        return;
    }
    const int sets = mode_ == NameEditorMode::File ? 1 : kKeySets;
    for (int k = 0; k < sets; k++) {
        const int set = (keySet_ + k) % sets;
        const char* key = strchr(keySets[set], buffer_[cursor_]);
        if (key != nullptr) {
            keySet_ = (uint8_t)set;
            key_ = (uint8_t)(key - keySets[set]);
            return;
        }
    }
}

NameEditorResult NameEditor::buttonPressed(int button) {
    if (!active_) {
        return NameEditorResult::Cancelled;
    }
    switch (button) {
    case 0:
        return NameEditorResult::Saved;
    case 1:
        if (mode_ == NameEditorMode::File) {
            return NameEditorResult::Cancelled;
        }
        {
            // The character at the cursor follows, when it is the selected key.
            const bool selected = cursor_ < length_ && buffer_[cursor_] == keyAt(key_);
            keySet_ = (uint8_t)((keySet_ + 1) % kKeySets);
            if (selected) {
                write(keyAt(key_));
            }
        }
        break;
    case 2:
        write(' ');
        break;
    case 3:
        // Backwards after the end of the name.
        if (cursor_ > 0 && isBlankFrom(cursor_)) {
            cursor_--;
        }
        memmove(buffer_ + cursor_, buffer_ + cursor_ + 1, length_ - 1 - cursor_);
        buffer_[length_ - 1] = ' ';
        findKey();
        break;
    case 4:
        if (cursor_ < length_) {
            memmove(buffer_ + cursor_ + 1, buffer_ + cursor_, length_ - 1 - cursor_);
            buffer_[cursor_] = ' ';
        }
        break;
    case 5:
        write(keyAt(key_));
        if (cursor_ < length_) {
            cursor_++;
        }
        break;
    default:
        break;
    }
    return NameEditorResult::Editing;
}

bool NameEditor::buttonLongPressed(int button) {
    if (!active_ || button != 2) {
        return false;
    }
    memset(buffer_, ' ', length_);
    cursor_ = 0;
    return true;
}

void NameEditor::drawPage(FirmwareTftDisplay* tft, CanvasPainter* painter) {
    if (active_) {
        tft->drawCanvas(painter != nullptr ? painter : this, ZONE_PAGE, TOP, BOTTOM - TOP);
    }
}

void NameEditor::drawEdit(FirmwareTftDisplay* tft, CanvasPainter* painter) {
    if (active_) {
        tft->drawCanvas(painter != nullptr ? painter : this, ZONE_EDIT, TOP, kPanelY + kPanelH - TOP);
    }
}

void NameEditor::paintCanvas(int zone, Canvas& canvas) {
    if (!active_ || (zone != ZONE_PAGE && zone != ZONE_EDIT)) {
        return;
    }
    canvas.fill(0, TOP, Canvas::WIDTH, BOTTOM - TOP, canvasShade(theme_.background, 100));
    paintName(canvas);
    paintKeys(canvas);
    if (zone == ZONE_PAGE) {
        paintHints(canvas);
    }
    canvas.clearClip();
}

// One box for each character. The extension has none: it does not change.
void NameEditor::paintName(Canvas& canvas) const {
    const int pitch = visibleLength_ > 8 ? 19 : 27;
    const int left = (Canvas::WIDTH - visibleLength_ * pitch + 3) / 2;
    const CanvasColor accent = canvasShade(theme_.accent, 100);
    const CanvasColor tile = canvasShade(theme_.accent, 20);
    for (int k = 0; k < visibleLength_; k++) {
        const int x = left + k * pitch;
        const bool selected = k == cursor_ && k < length_;
        if (k < length_) {
            paintPanel(canvas, x, kNameY, pitch - 3, kNameH, selected ? accent : tile, selected ? accent : tile);
            canvas.clearClip();
        }
        const char text[2] = {buffer_[k], 0};
        canvas.text(text, x + (pitch - 3 - Font_Large.width) / 2 + 1, kNameY + 5, selected ? kBlack : k < length_ ? kWhite : kGray,
                    Font_Large);
    }
    if (cursor_ >= length_) {
        canvas.fill(left + length_ * pitch - 2, kNameY, 2, kNameH, accent);
    }
}

void NameEditor::paintKeys(Canvas& canvas) const {
    const CanvasColor accent = canvasShade(theme_.accent, 100);
    paintPanel(canvas, kPanelX, kPanelY, kPanelW, kPanelH, kBorder, canvasShade(theme_.accent, 5));
    canvas.clearClip();
    for (int key = 0; key < kKeys; key++) {
        const char c = keyAt(key);
        if (c == 0) {
            continue;
        }
        const int x = kKeyX + key % kColumns * kKeyPitchX;
        const int y = kKeyY + key / kColumns * kKeyPitchY;
        const bool selected = key == key_;
        if (selected) {
            paintPanel(canvas, x, y, kKeyW, kKeyH, accent, accent);
            canvas.clearClip();
        }
        const CanvasColor color = selected ? kBlack : kWhite;
        if (c == ' ') {
            canvas.fill(x + 5, y + 15, 11, 1, color);
            canvas.fill(x + 5, y + 12, 1, 3, color);
            canvas.fill(x + 15, y + 12, 1, 3, color);
        } else {
            const char text[2] = {c, 0};
            canvas.text(text, x + 6, y + 3, color, Font_Large);
        }
    }
}

void NameEditor::paintHints(Canvas& canvas) const {
    static const char* const names[3] = {"Enc 1", "Enc 2", "Enc 3"};
    static const char* const actions[3] = {"Position", "< Key >", "Row"};
    const CanvasColor tile = canvasShade(theme_.accent, 6);
    for (int k = 0; k < 3; k++) {
        const int x = k * kHintPitchX + 1;
        paintPanel(canvas, x, kHintY, kHintW, kHintH, tile, tile);
        canvas.clearClip();
        canvas.text(names[k], x + 5, kHintY + 4, kGray);
        canvas.text(actions[k], x + 5, kHintY + 18, canvasShade(theme_.accent, 100));
    }
}

void NameEditor::drawButton(TftDisplay* tft, int button, TFT_COLOR color) const {
    if (!active_ || button < 0 || button > 5) {
        return;
    }
    static const char* const labels[6] = {"Save", "Cancel", "Clear", "Delete", "Insert", "Type"};
    if (button == 1 && mode_ == NameEditorMode::Text) {
        // drawButton() writes in upper case.
        static const char keys[] = "ABC/abc";
        tft->drawButton((uint8_t)button, BUTTON_TYPE_ACTION, "", color);
        tft->setCharColor(COLOR_WHITE);
        tft->setCharBackgroundColor(COLOR_BLACK);
        tft->setCursorInPixel(TFT_BUTTON_X(button) + (TFT_BUTTON_WIDTH - (int)(sizeof(keys) - 1) * Font_Small.stepX) / 2,
                              TFT_BUTTON_Y(button) + 7);
        tft->printSmallChars(keys);
        return;
    }
    ButtonType type = BUTTON_TYPE_ACTION;
    if (button == 0 && mode_ == NameEditorMode::Text && isBlank()) {
        type = BUTTON_TYPE_DISABLED;
    }
    tft->drawButton((uint8_t)button, type, labels[button], color);
}
