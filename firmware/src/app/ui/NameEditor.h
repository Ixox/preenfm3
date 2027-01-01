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

#include "Canvas.h"
#include "TftDisplay.h"

class FirmwareTftDisplay;

/*
 * Name editor with a keyboard on the screen, for the menus and the Name page of
 * PreenSamp. Encoders 2 and 3 choose a key, which is written at the cursor at
 * once. Encoder 1 moves in the name without any change.
 *
 * The caller owns the character buffer.
 */

enum class NameEditorMode : uint8_t {
    Text, // printable ASCII: capitals, small letters and symbols
    File, // 8.3 safe: A-Z 0-9 - _ and space
};

enum class NameEditorResult : uint8_t {
    Editing,
    Saved,
    Cancelled,
};

struct NameEditorTheme {
    TFT_COLOR background = COLOR_BLACK;
    TFT_COLOR accent = COLOR_RED_LIGHT;
};

class NameEditor : public CanvasPainter {
public:
    // Zones of the canvas: the whole page, or only the name and the keys.
    enum { ZONE_PAGE = 240, ZONE_EDIT };
    // Rows of the page. Nothing is drawn from STATUS_Y.
    static const int TOP = 66, STATUS_Y = 246, BOTTOM = 266;

    void begin(char* buffer, uint8_t length, NameEditorMode mode, const NameEditorTheme& theme);
    void cancel();

    bool isActive() const {
        return active_;
    }
    uint8_t cursor() const {
        return cursor_;
    }
    // Nothing but spaces in the editable part.
    bool isBlank() const;
    // Characters painted, when longer than the editable part (an extension that
    // follows the editable name, for instance).
    void setVisibleLength(uint8_t length) {
        visibleLength_ = length < length_ ? length_ : length;
    }

    void encoderTurned(int encoder, int ticks);
    NameEditorResult buttonPressed(int button);
    // Long press on Clear: empties the name. False for the other buttons.
    bool buttonLongPressed(int button);

    // `painter` passes the zones on to paintCanvas(), when it has drawings of its
    // own in the queue.
    void drawPage(FirmwareTftDisplay* tft, CanvasPainter* painter = nullptr);
    void drawEdit(FirmwareTftDisplay* tft, CanvasPainter* painter = nullptr);
    void paintCanvas(int zone, Canvas& canvas) override;
    // One bottom button (0..5).
    void drawButton(TftDisplay* tft, int button, TFT_COLOR color) const;

private:
    char keyAt(int key) const;
    void moveKey(int ticks);
    void moveRow(int ticks);
    void write(char c);
    void findKey();
    bool isBlankFrom(int position) const;
    void paintName(Canvas& canvas) const;
    void paintKeys(Canvas& canvas) const;
    void paintHints(Canvas& canvas) const;

    char* buffer_ = nullptr;
    uint8_t length_ = 0;
    uint8_t visibleLength_ = 0;
    // `length_` when it is after the last character.
    uint8_t cursor_ = 0;
    uint8_t key_ = 0;
    uint8_t keySet_ = 0;
    NameEditorMode mode_ = NameEditorMode::Text;
    NameEditorTheme theme_;
    bool active_ = false;
};

#endif
