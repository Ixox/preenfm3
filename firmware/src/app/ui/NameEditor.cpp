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

// 8.3 safe characters for file names, in cycling order.
static const char fileChars[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_";
#define FILE_CHARS_COUNT ((int)(sizeof(fileChars) - 1))

static char nextChar(char c, int ticks, NameEditorMode mode) {
    if (mode == NameEditorMode::File) {
        int index = 0;
        for (int i = 0; i < FILE_CHARS_COUNT; i++) {
            if (fileChars[i] == c) {
                index = i;
                break;
            }
        }
        index += ticks;
        while (index < 0) {
            index += FILE_CHARS_COUNT;
        }
        index %= FILE_CHARS_COUNT;
        return fileChars[index];
    }

    int value = (uint8_t)c + ticks;
    if (value > 127) {
        value = 127;
    } else if (value < 32) {
        value = 32;
    }
    return (char)value;
}

void NameEditor::begin(char* buffer, uint8_t length, NameEditorMode mode, const NameEditorTheme& theme) {
    buffer_ = buffer;
    length_ = length;
    cursor_ = 0;
    visibleLength_ = length;
    mode_ = mode;
    theme_ = theme;
    active_ = buffer != nullptr && length > 0;
}

void NameEditor::cancel() {
    active_ = false;
}

void NameEditor::setCursor(uint8_t cursor) {
    if (cursor < length_) {
        cursor_ = cursor;
    }
}

NameEditorResult NameEditor::encoderTurned(int encoder, int ticks) {
    if (!active_) {
        return NameEditorResult::Cancelled;
    }
    if (ticks != 0) {
        if (encoder == 0) {
            int next = (int)cursor_ + ticks;
            if (next < 0) {
                next = 0;
            } else if (next >= (int)length_) {
                next = (int)length_ - 1;
            }
            cursor_ = (uint8_t)next;
        } else if (encoder == 3) {
            buffer_[cursor_] = nextChar(buffer_[cursor_], ticks, mode_);
        }
    }
    return NameEditorResult::Editing;
}

NameEditorResult NameEditor::buttonPressed(int button) {
    if (!active_) {
        return NameEditorResult::Cancelled;
    }
    switch (button) {
    case 0:
        return NameEditorResult::Saved;
    case 1:
        buffer_[cursor_] = ' ';
        return NameEditorResult::Editing;
    case 2:
        buffer_[cursor_] = '0';
        return NameEditorResult::Editing;
    case 3:
        buffer_[cursor_] = 'A';
        return NameEditorResult::Editing;
    case 4:
        buffer_[cursor_] = (mode_ == NameEditorMode::File) ? 'A' : 'a';
        return NameEditorResult::Editing;
    case 5:
        // Next character, copying the current one (same behaviour as MENU).
        if (cursor_ + 1 < length_) {
            const char c = buffer_[cursor_];
            cursor_ = (uint8_t)(cursor_ + 1);
            buffer_[cursor_] = c;
        }
        return NameEditorResult::Editing;
    default:
        return NameEditorResult::Editing;
    }
}

void NameEditor::drawName(TftDisplay* tft) const {
    if (!active_) {
        return;
    }
    tft->setCharBackgroundColor(theme_.background);
    for (int k = 0; k < visibleLength_; k++) {
        if (theme_.pixelCursor) {
            tft->setCursorInPixel((uint8_t)(theme_.x + k * 10), theme_.y);
        } else {
            tft->setCursor((uint8_t)(theme_.x + k), theme_.y);
        }
        const char c = buffer_[k];
        if (k == cursor_) {
            tft->setCharBackgroundColor(theme_.selectedBackground);
            tft->setCharColor(theme_.selectedText);
            tft->print(c == ' ' ? '_' : c);
        } else {
            tft->setCharBackgroundColor(theme_.background);
            tft->setCharColor(theme_.text);
            tft->print(c == 0 ? ' ' : c);
        }
    }
}

void NameEditor::drawButton(TftDisplay* tft, int button) const {
    if (!active_) {
        return;
    }
    static const char* const labels[6] = {"Save", "' '", "'0'", "'A'", "'a'", ">"};
    if (button < 0 || button > 5) {
        return;
    }
    if (button == 0) {
        tft->drawButton(labels[0], theme_.buttonY, theme_.buttonDy, (uint8_t)button, 0, 1, theme_.buttonBackground,
                        theme_.buttonText, theme_.buttonText);
    } else {
        tft->drawSimpleButton(labels[button], theme_.buttonY, theme_.buttonDy, (uint8_t)button,
                              button == 5 ? theme_.buttonText : theme_.secondaryButtonText, theme_.buttonBackground);
    }
}
