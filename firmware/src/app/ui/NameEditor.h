/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef NAME_EDITOR_H_
#define NAME_EDITOR_H_

#include <stdint.h>

#include "TftDisplay.h"

/*
 * Reusable name / text editor for the firmware screens.
 *
 * The caller owns the character buffer. The editor only handles the cursor, the
 * character selection and the save/cancel buttons, so the same interaction is
 * used by the MENU create/rename flows and the ROM sample name page.
 *
 * Firmware only: it lives in firmware/src/app/ui and is not part of preen_lib,
 * so the bootloader binary never contains it.
 */

enum class NameEditorMode : uint8_t {
    Text, // printable ASCII 32..127 (preset, mixer, sequence names)
    File, // 8.3 safe: A-Z 0-9 - _ and space
};

enum class NameEditorResult : uint8_t {
    Editing,
    Saved,
    Cancelled,
};

struct NameEditorTheme {
    TFT_COLOR background = COLOR_BLACK;
    TFT_COLOR text = COLOR_WHITE;
    TFT_COLOR selectedText = COLOR_RED;
    TFT_COLOR selectedBackground = COLOR_BLACK;
    TFT_COLOR buttonBackground = COLOR_RED_DARK;
    TFT_COLOR buttonText = COLOR_WHITE;
    TFT_COLOR secondaryButtonText = COLOR_RED;
    uint8_t x = 4;         // name field position
    uint16_t y = 9;
    bool pixelCursor = false; // true: x/y are pixels, false: character grid
    uint16_t buttonY = 270;
    uint8_t buttonDy = 29;
};

class NameEditor {
public:
    void begin(char* buffer, uint8_t length, NameEditorMode mode, const NameEditorTheme& theme);
    void cancel();

    bool isActive() const {
        return active_;
    }
    char* text() const {
        return buffer_;
    }
    uint8_t length() const {
        return length_;
    }
    uint8_t cursor() const {
        return cursor_;
    }
    void setCursor(uint8_t cursor);
    // Characters painted, when longer than the editable part (an extension that
    // follows the editable name, for instance).
    void setVisibleLength(uint8_t length) {
        visibleLength_ = length < length_ ? length_ : length;
    }

    NameEditorResult encoderTurned(int encoder, int ticks);
    NameEditorResult buttonPressed(int button);

    // Name field only (no buttons).
    void drawName(TftDisplay* tft) const;
    uint8_t visibleLength() const {
        return visibleLength_;
    }
    // One bottom button (0..5).
    void drawButton(TftDisplay* tft, int button) const;

private:
    char* buffer_ = nullptr;
    uint8_t length_ = 0;
    uint8_t visibleLength_ = 0;
    uint8_t cursor_ = 0;
    NameEditorMode mode_ = NameEditorMode::Text;
    NameEditorTheme theme_;
    bool active_ = false;
};

#endif
