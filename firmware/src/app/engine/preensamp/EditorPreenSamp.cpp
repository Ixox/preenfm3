/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "EditorPreenSamp.h"

#include <string.h>

#include "PreenSampLogo.h"
#include "PreenSampParams.h"
#include "PreenSampRecorder.h"
#include "PreenSampSample.h"
#include "ScreenEditor.h"
#include "SynthState.h"
#include "Timbre.h"
#include "fatfs.h"

static int appendLiteral(char* buf, int n, const char* text);
static int appendDec(char* buf, int n, uint32_t value);
static void padStatus(char* buf, int& n, int width);

// Font_Large custom glyph (index 98) used as the Record action button label.
#define PREENSAMP_GLYPH_RECORD 130

// Action slot ids (EditorSlotKind::Action). Scoped by kind, so they cannot
// collide with the PreenSampParams ids or with the MIXER_VALUE_* id above.
enum PreenSampAction : uint8_t {
    PREENSAMP_ACTION_BROWSER = 0, // E1 on Play -> Sample
    PREENSAMP_ACTION_ZOOM = 1,    // E4 on Play -> Edit
};

// Name field: the Name page draws the take name here (large font, 10 px per
// char), and the Record page shows the next take name at the same spot.
#define NAME_FIELD_X 8
#define NAME_FIELD_Y 56
static const char* const sampInfoLines[] = {
    "4 voices polyphony",
    "",
    "Stream your samples direct",
    "from the SD card, monitor",
    "the SD pressure indicator.",
    "",
    "Use preferably",
    "32KHz/16bits/Mono/PCM",
    "for better performance.",
    "",
    "Use web editor to",
    "manage your library.",
    nullptr,
};

static void printFixed(FirmwareTftDisplay* tft, const char* text, int width) {
    int len = (int)strlen(text);
    if (len > width) {
        len = width;
    }
    for (int i = 0; i < len; i++) {
        tft->print(text[i]);
    }
    for (int i = len; i < width; i++) {
        tft->print(' ');
    }
}

// clang-format off
// "Sample": sample browser (E1), Root note (E3) and the mixer voice count (E4).
// The browser gets the whole first row so the full sample name can be shown.
static const struct EditorPageState sampLoadState = {
    "Sample",
    { { EditorSlotKind::Action, PREENSAMP_ACTION_BROWSER, 0 }, BUTTON_EMPTY(), BUTTON_SIMPLE_PARAM(0, 0),
        { EditorSlotKind::MixerValue, MIXER_VALUE_NUMBER_OF_VOICES, 0 }, BUTTON_EMPTY(), BUTTON_EMPTY() }
};

// "Env": amplitude envelope.
static const struct EditorPageState sampEnvState = {
    "Env",
    { BUTTON_SIMPLE_PARAM(2, 0), BUTTON_SIMPLE_PARAM(3, 0), BUTTON_SIMPLE_PARAM(1, 0),
      BUTTON_EMPTY(), BUTTON_EMPTY(), BUTTON_EMPTY() }
};

// "Edit": start/end markers + loop mode + view zoom + loop crossfade.
static const struct EditorPageState sampLoopState = {
    "Edit",
    { BUTTON_SIMPLE_PARAM(5, 0), BUTTON_SIMPLE_PARAM(6, 0), BUTTON_SIMPLE_PARAM(4, 0),
      { EditorSlotKind::Action, PREENSAMP_ACTION_ZOOM, 0 }, BUTTON_EMPTY(), BUTTON_SIMPLE_PARAM(7, 0) }
};

static const struct EditorPageButton sampLoadButton = {
    "Sample", BUTTONID_ENGINE_PAGE_1, 1, { &sampLoadState }
};

static const struct EditorPageButton sampEnvButton = {
    "Env", BUTTONID_ENGINE_PAGE_2, 1, { &sampEnvState }
};

static const struct EditorPageButton sampLoopButton = {
    "Edit", BUTTONID_ENGINE_PAGE_3, 1, { &sampLoopState }
};

// Pages in display order: Sample (browser + root note), Edit (start/end/loop +
// view zoom), Env (amplitude envelope).
static const struct EditorMenu sampMenu = {
    "Play",
    3,
    { &sampLoadButton, &sampLoopButton, &sampEnvButton }
};

// "Record": the recorder. Record (page 0) is the entry page: one action button
// starts and stops the capture. Name (page 1) is only reached after a kept take.
static const struct EditorPageState sampNameState = {
    "Name",
    { BUTTON_EMPTY(), BUTTON_EMPTY(), BUTTON_EMPTY(), BUTTON_EMPTY(), BUTTON_EMPTY(), BUTTON_EMPTY() }
};

static const struct EditorPageState sampRecordState = {
    "Record",
    { BUTTON_EMPTY(), BUTTON_EMPTY(), BUTTON_EMPTY(), BUTTON_EMPTY(), BUTTON_EMPTY(), BUTTON_EMPTY() }
};

static const struct EditorPageButton sampNameButton = {
    "Name", BUTTONID_ENGINE_PAGE_2, 1, { &sampNameState }
};

static const struct EditorPageButton sampRecordButton = {
    "Record", BUTTONID_ENGINE_PAGE_1, 1, { &sampRecordState }
};

// Record first: the page must open on the recorder, never on the name editor.
static const struct EditorMenu sampSampleMenu = {
    "Record",
    2,
    { &sampRecordButton, &sampNameButton }
};
// clang-format on

// Parameter ids are exactly the PreenSampParams field order; a MixerValue slot
// carries a MIXER_VALUE_* id instead, so the two namespaces never meet.
static const char* sampParamName(const EditorSlot& slot) {
    if (slot.kind == EditorSlotKind::MixerValue) {
        return "Voices";
    }
    switch (slot.id) {
    case 0:
        return "Root";
    case 1:
        return "Level";
    case 2:
        return "Attack";
    case 3:
        return "Release";
    case 4:
        return "Loop";
    case 5:
        return "Start";
    case 6:
        return "End";
    case 7:
        return "Xfade";
    default:
        return "";
    }
}

EditorPreenSamp::EditorPreenSamp() {
    theme_.headerBackground = COLOR_STEEL_BLUE_DARK;
    theme_.headerInstrumentColor = COLOR_WHITE;
    theme_.headerPresetName = COLOR_WHITE;

    theme_.titleTextColor = COLOR_WHITE;
    theme_.titleBackgroundColor = COLOR_BLACK;

    theme_.infoPopupTitle = COLOR_STEEL_BLUE;

    theme_.pageLabelColor = COLOR_STEEL_BLUE;

    theme_.buttonBackground = COLOR_STEEL_BLUE;
    theme_.buttonBackgroundInactive = COLOR_STEEL_BLUE_DARK;
    theme_.buttonText = COLOR_WHITE;
    theme_.buttonTextInactive = COLOR_GRAY;
    theme_.buttonIndicatorActive = COLOR_WHITE;
    theme_.buttonIndicatorInactive = COLOR_BLACK;

    theme_.oscilloX = 40;
    theme_.oscilloY = 160;
    theme_.oscilloW = 124;
    theme_.oscilloH = 80;

    theme_.meterRect.x = 185;
    theme_.meterRect.y = 160;
    theme_.meterRect.w = 15;
    theme_.meterRect.h = 80;
    theme_.meterVertical = true;
    theme_.meterColors = {COLOR_STEEL_BLUE_DARK, COLOR_ORANGE, COLOR_RED};
    theme_.oscilloTraceColor = COLOR_STEEL_BLUE;
}

void EditorPreenSamp::init(ScreenEditor* parent, SynthState* synthState, FirmwareTftDisplay* tft) {
    parent_ = parent;
    synthState_ = synthState;
    tft_ = tft;
    parent->insertEditor(this);
}

SynthEngineType EditorPreenSamp::getEngineType() const {
    return SYNTH_ENGINE_PREENSAMP;
}

const char* EditorPreenSamp::getTitleText() const {
    return "PreenSamp";
}

const struct EditorMenu* EditorPreenSamp::getEngineMenu(int page) const {
    if (page == 0) {
        return &sampMenu;
    }
    if (page == 1) {
        return &sampSampleMenu;
    }
    return nullptr;
}

int EditorPreenSamp::getCommonPage(int page) const {
    if (page == 2) {
        return COMMON_PAGE_ARP_FX;
    }
    return COMMON_PAGE_NONE;
}

Timbre* EditorPreenSamp::timbre() {
    return synthState_->getTimbre(currentTimbre());
}

void EditorPreenSamp::clearWaveArea() {
    tft_->fillArea(theme_.oscilloX, theme_.oscilloY, theme_.oscilloW, theme_.oscilloH, COLOR_BLACK);
}

void EditorPreenSamp::drawWaveColumn(int x) {
    const int w = theme_.oscilloW;
    const int col = x * PREENSAMP_OVERVIEW_COLS / w;
    int mn = sampOverviewMin(currentTimbre(), col);
    int mx = sampOverviewMax(currentTimbre(), col);
    const int mid = theme_.oscilloY + theme_.oscilloH / 2;
    const int half = theme_.oscilloH / 2;
    // Once the overview is complete, normalize so quiet samples fill the view.
    // Incremental columns (still building) are drawn with the raw full scale.
    // Scale with the window's peak as soon as it is known, including while the
    // window is still being built (overviewPeak keeps the previous value and
    // grows during the build), so the trace never collapses to the raw scale.
    int scale = 128;
    const int peak = sampOverviewPeak(currentTimbre());
    if (peak > 0) {
        scale = peak;
    }
    int yTop = mid - (mx * half / scale);
    int yBot = mid - (mn * half / scale);
    if (yTop > yBot) {
        int t = yTop;
        yTop = yBot;
        yBot = t;
    }
    const int yMin = theme_.oscilloY;
    const int yMax = theme_.oscilloY + theme_.oscilloH - 1;
    if (yTop < yMin) {
        yTop = yMin;
    }
    if (yBot > yMax) {
        yBot = yMax;
    }
    int h = yBot - yTop + 1;
    if (h < 1) {
        h = 1;
    }
    tft_->fillArea(theme_.oscilloX + x, yTop, 1, h, COLOR_STEEL_BLUE_LIGHT);
}

void EditorPreenSamp::drawWaveform() {
    const int w = theme_.oscilloW;
    for (int x = 0; x < w; x++) {
        drawWaveColumn(x);
    }
}

// --- Sample view (zoom / scroll) ------------------------------------------

void EditorPreenSamp::resetView() {
    zoomX10_ = 10;
    viewStart_ = 0;
    viewAnchor_ = 0;
    overviewPending_ = false;
}

uint32_t EditorPreenSamp::viewFrames() const {
    const uint32_t n = sampData(currentTimbre()).frames;
    if (n == 0) {
        return 1;
    }
    uint32_t vf = (uint32_t)(((uint64_t)n * 10u) / zoomX10_);
    if (vf < 1) {
        vf = 1;
    }
    if (vf > n) {
        vf = n;
    }
    return vf;
}

void EditorPreenSamp::clampView() {
    const uint32_t n = sampData(currentTimbre()).frames;
    const uint32_t vf = viewFrames();
    if (n == 0 || vf >= n) {
        viewStart_ = 0;
        return;
    }
    if (viewStart_ > n - vf) {
        viewStart_ = n - vf;
    }
}

// Parameter value (0..PREENSAMP_POS_MAX) -> frame index.
uint32_t EditorPreenSamp::posFromParam(uint16_t v) const {
    const uint32_t n = sampData(currentTimbre()).frames;
    if (n == 0) {
        return 0;
    }
    uint32_t p = sampFrameFromParam(v, n);
    if (p >= n) {
        p = n - 1;
    }
    return p;
}

// Frame index -> display column. May be outside [0, w) when off-screen.
int EditorPreenSamp::xForFrame(uint32_t frame) const {
    const uint32_t vf = viewFrames();
    const int64_t rel = (int64_t)frame - (int64_t)viewStart_;
    return (int)((rel * theme_.oscilloW) / (int64_t)vf);
}

void EditorPreenSamp::scheduleOverview() {
    overviewPending_ = true;
    overviewDueMs_ = HAL_GetTick() + 80;
}

void EditorPreenSamp::afterViewChange() {
    drawAlgorithm(); // clear + repaint from the previous envelope (preview)
    scheduleOverview();
}

// E4: zoom in/out around the anchor marker. The anchor keeps its screen column,
// then the other marker is brought back into view if the zoom pushed it out.
// One detent steps by 0.1 below 2.0x, 0.5 from 2.0x to 10.0x, 2.0 above.
// Going down uses the band just below the current value, so 2.0x steps back to
// 1.9x and 10.0x back to 9.5x instead of skipping over the boundary.
void EditorPreenSamp::applyZoom(int ticks) {
    if (ticks == 0) {
        return;
    }
    const int dir = (ticks > 0) ? 1 : -1;
    const int count = (ticks > 0) ? ticks : -ticks;
    int z = (int)zoomX10_;
    for (int k = 0; k < count; k++) {
        const int band = (dir > 0) ? z : (z - 1);
        const int step = (band < 20) ? 1 : ((band < 100) ? 5 : 20);
        z += dir * step;
        if (z < 10) {
            z = 10;
            break;
        }
        if (z > 1000) {
            z = 1000;
            break;
        }
    }
    if (z == (int)zoomX10_) {
        return;
    }

    const PreenSampParams* params = (const PreenSampParams*)timbre()->getPatchMemory();
    const uint32_t n = sampData(currentTimbre()).frames;
    const uint32_t anchorFrame = viewAnchor_ ? posFromParam(params->end) : posFromParam(params->start);

    // Preserve the anchor's *fractional* position in the window. Going through
    // an integer screen column and back loses up to a pixel on every detent,
    // which accumulates into a visible drift; one division on the frame domain
    // keeps the column exactly where it was.
    const uint32_t vfOld = viewFrames();
    const uint32_t vsOld = viewStart_;

    zoomX10_ = (uint16_t)z;
    viewStart_ = 0;
    clampView();

    if (n > 0) {
        const uint32_t vf = viewFrames();
        const int64_t rel = (int64_t)anchorFrame - (int64_t)vsOld;
        int64_t vs = (int64_t)anchorFrame - (rel * (int64_t)vf) / (int64_t)vfOld;
        if (vs < 0) {
            vs = 0;
        }
        if (vf < n && (uint64_t)vs > (uint64_t)(n - vf)) {
            vs = (int64_t)(n - vf);
        }
        viewStart_ = (uint32_t)vs;
    }

    afterViewChange();
}

// Switch 4 on the Edit page: fit the view to the start/end selection. The zoom
// is rounded *down* to an allowed value, so the window is typically a little
// wider than the selection and both markers sit inside rather than on the very
// edges.
void EditorPreenSamp::zoomToSelection() {
    const uint32_t n = sampData(currentTimbre()).frames;
    if (n == 0) {
        return;
    }
    const PreenSampParams* params = (const PreenSampParams*)timbre()->getPatchMemory();
    const uint32_t s = posFromParam(params->start);
    const uint32_t e = posFromParam(params->end);
    const uint32_t sel = (e > s) ? (e - s) : 1;

    // Largest allowed zoom whose window still contains the selection. The +1
    // keeps the end marker strictly inside the window.
    uint32_t zmax = (uint32_t)(((uint64_t)n * 10u) / (uint64_t)(sel + 1u));
    if (zmax < 10) {
        zmax = 10;
    } else if (zmax > 1000) {
        zmax = 1000;
    }
    uint32_t z;
    if (zmax >= 100) {
        z = 100 + ((zmax - 100) / 20) * 20;
    } else if (zmax >= 20) {
        z = 20 + ((zmax - 20) / 5) * 5;
    } else {
        z = zmax;
    }

    zoomX10_ = (uint16_t)z;
    viewAnchor_ = 0;
    viewStart_ = s;
    clampView();
    afterViewChange();
}

// Returns true when the window moved (a full redraw is then needed).
bool EditorPreenSamp::followCursor(bool endMarker) {
    const PreenSampParams* params = (const PreenSampParams*)timbre()->getPatchMemory();
    const uint32_t n = sampData(currentTimbre()).frames;
    const uint32_t vf = viewFrames();
    if (n == 0 || vf >= n) {
        viewStart_ = 0;
        return false;
    }
    const uint32_t pos = endMarker ? posFromParam(params->end) : posFromParam(params->start);
    if (pos >= viewStart_ && pos < viewStart_ + vf) {
        return false; // still inside: the view does not move
    }
    if (pos < viewStart_) {
        // Left of the window: re-enter from the right edge.
        viewStart_ = (pos >= vf - 1) ? (pos - (vf - 1)) : 0;
    } else {
        // Right of the window: re-enter from the left edge.
        viewStart_ = pos;
    }
    clampView();
    return true;
}

void EditorPreenSamp::drawMarkers() {
    const PreenSampParams* params = (const PreenSampParams*)timbre()->getPatchMemory();
    const int w = theme_.oscilloW;
    const int y = theme_.oscilloY;
    const int h = theme_.oscilloH;
    const int xStart = xForFrame(posFromParam(params->start));
    const int xEnd = xForFrame(posFromParam(params->end));
    const bool startIn = (xStart >= 0 && xStart < w);
    const bool endIn = (xEnd >= 0 && xEnd < w);

    // The anchored marker (the zoom pivot) is drawn 2 px wide.
    const int startW = (viewAnchor_ == 0) ? 2 : 1;
    const int endW = (viewAnchor_ == 1) ? 2 : 1;
    const bool widthChanged = (startW != (int)lastStartW_) || (endW != (int)lastEndW_);

    // Erase the previous marker columns (markers span the full height, so the
    // whole column is cleared, then the stored waveform bar is repainted).
    if (lastStartX_ >= 0 && (lastStartX_ != xStart || widthChanged)) {
        for (int i = 0; i < lastStartW_; i++) {
            if (lastStartX_ + i < w) {
                eraseMarkerColumn(lastStartX_ + i);
            }
        }
    }
    if (lastEndX_ >= 0 && (lastEndX_ != xEnd || widthChanged)) {
        for (int i = 0; i < lastEndW_; i++) {
            if (lastEndX_ + i < w) {
                eraseMarkerColumn(lastEndX_ + i);
            }
        }
    }

    if (startIn) {
        const int x = (xStart + startW > w) ? (w - startW) : xStart;
        tft_->fillArea(theme_.oscilloX + x, y, startW, h, COLOR_YELLOW);
    }
    if (endIn) {
        const int x = (xEnd + endW > w) ? (w - endW) : xEnd;
        tft_->fillArea(theme_.oscilloX + x, y, endW, h, COLOR_RED);
    }

    lastStartX_ = startIn ? xStart : -1;
    lastEndX_ = endIn ? xEnd : -1;
    lastStartW_ = (uint8_t)startW;
    lastEndW_ = (uint8_t)endW;
}

void EditorPreenSamp::eraseMarkerColumn(int x) {
    tft_->fillArea(theme_.oscilloX + x, theme_.oscilloY, 1, theme_.oscilloH, COLOR_BLACK);
    drawWaveColumn(x);
}

// A timbre whose PreenSamp maximum is 0 has no voice left in the shared pool:
// the framework mutes it (numberOfVoices forced to 0). Say so where the waveform
// would be, with the line telling where the allocation can be changed.
void EditorPreenSamp::drawVoicesBlocked() {
    // Small font is 8 px wide and the waveform area is 160 px: 19 characters
    // per line, hence the wrap.
    static const char* const lines[] = {
        "All 4 voices are",
        "already taken.",
        "",
        "Modify the voice",
        "allocation in the",
        "Mixer.",
    };
    const int x = theme_.oscilloX;
    const int y = theme_.oscilloY;

    tft_->fillArea(theme_.oscilloX, theme_.oscilloY, theme_.oscilloW, theme_.oscilloH, COLOR_BLACK);
    tft_->setCharBackgroundColor(COLOR_BLACK);
    for (int i = 0; i < 6; i++) {
        tft_->setCharColor(i < 2 ? COLOR_YELLOW : COLOR_WHITE);
        tft_->setCursorInPixel(x, y + i * 14);
        tft_->printSmallChars(lines[i]);
    }

    lastStartX_ = -1;
    lastEndX_ = -1;
}

void EditorPreenSamp::drawAlgorithm() {
    clearWaveArea();
    lastStartX_ = -1;
    lastEndX_ = -1;
    if (recordPageActive_) {
        return;
    }
    if (timbre()->getEngineMaxVoices() == 0) {
        drawVoicesBlocked();
        return;
    }
    if (sampOverviewValid(currentTimbre())) {
        drawWaveform();
        drawMarkers();
    } else {
        // Show the columns built so far (incremental).
        const int w = theme_.oscilloW;
        int upto = sampData(currentTimbre()).overviewNextCol;
        int xe = upto * w / PREENSAMP_OVERVIEW_COLS;
        for (int x = 0; x < xe; x++) {
            drawWaveColumn(x);
        }
    }
}

void EditorPreenSamp::displayEditorTitle() {
#ifdef IMAGE_PREENSAMP
    // 240x100 band in the theme colour (COLOR_STEEL_BLUE = 0x383c55) with the
    // logo centred inside it.
    tft_->fillArea(0, 40, 240, 100, COLOR_STEEL_BLUE);
    tft_->drawLogoAt(&preensampLogo, (uint8_t)((240 - preensampLogo.width) / 2),
                     40 + (100 - preensampLogo.height) / 2);
#else
    EditorEngine::displayEditorTitle();
#endif
}

void EditorPreenSamp::drawEditorButton(int button, const struct EditorMenu* editMenu, const struct EditorPageButton* page) {
    // Name page: a pure action keypad. Save and Cancel act on the take, the
    // other four edit the character, so none of them is a page selector.
    if (nameEditor_.isActive() && button <= BUTTON_SWITCH_6) {
        static const char* const labels[6] = {"Save", "Cancel", "' '", "'0'", "'A'", ">"};
        tft_->drawSimpleBorderButton(labels[button], 270, 29, (uint8_t)button, COLOR_WHITE, COLOR_GREEN);
        return;
    }
    // Edit page: switches 4/5/6 are actions, not page selectors. They are drawn
    // as green-bordered black buttons, they never change the page.
    if (page == &sampLoopButton && button >= BUTTON_SWITCH_4) {
        tft_->drawSimpleBorderButton(button == BUTTON_SWITCH_4 ? "Zoom" : "", 270, 29, (uint8_t)button, COLOR_GRAY,
                                     COLOR_GREEN);
        return;
    }
    // Record page: switch 1 is the record disc, switch 2 appears as Cancel only
    // while a take is running. The other slots are empty action buttons: the
    // Name page must not be reachable from here.
    if (page == &sampRecordButton) {
        if (button == BUTTON_SWITCH_1) {
            static const char recordGlyph[] = {(char)PREENSAMP_GLYPH_RECORD, 0};
            tft_->drawSimpleBorderButton(recordGlyph, 270, 29, (uint8_t)button, COLOR_RED, COLOR_GREEN);
        } else if (button == BUTTON_SWITCH_2 && sampRecorderActive()) {
            tft_->drawSimpleBorderButton("Cancel", 270, 29, (uint8_t)button, COLOR_WHITE, COLOR_GREEN);
        } else {
            tft_->drawSimpleBorderButton(nullptr, 270, 29, (uint8_t)button, COLOR_WHITE, COLOR_GREEN);
        }
        return;
    }

    drawEditorButtonDefault(button, editMenu, page);
}

void EditorPreenSamp::printParameterName(int button, const EditorSlot& slot, const struct EditorMenu* editMenu,
                                       const struct EditorPageButton* page) {
    (void)editMenu;
    (void)page;

    tft_->setCharBackgroundColor(getTheme().backgroundColor);
    tft_->setCharColor(getTheme().paramNameColor);
    setRowCursor(button, false);

    const int width = (button % 3 == 2) ? 5 : 7;
    const char* name;
    if (slot.kind == EditorSlotKind::Action) {
        name = (slot.id == PREENSAMP_ACTION_ZOOM) ? "Zoom" : "Sample";
    } else if (slot.kind == EditorSlotKind::Param || slot.kind == EditorSlotKind::MixerValue) {
        name = sampParamName(slot);
    } else {
        // Empty slot: write nothing. The 7-space field used to land on the
        // first parameter row (y=60), whose top rows overlap the name field
        // (y=48, 16 px high) drawn by preparePage(), and erased its bottom rows.
        // The page clear already covers this row, so there is no stale text.
        return;
    }
    printFixed(tft_, name, width);
}

void EditorPreenSamp::displayParamValueImpl(int encoder, bool changed) {
    const TFT_COLOR color = themeValueColor(changed);
    const EditorSlot slot = slotForEncoder(encoder);

    setRowCursor(encoder, true);
    tft_->setCharBackgroundColor(getTheme().backgroundColor);
    tft_->setCharColor(color);

    if (slot.kind == EditorSlotKind::MixerValue) {
        // A mixer value, not a preset parameter: read it from the mixer bank.
        const int voices = synthState_->mixerState_.instrumentState_[currentTimbre()].numberOfVoices;
        tft_->print(voices);
        for (int i = 1; i < 5; i++) {
            tft_->print(' ');
        }
        return;
    }

    if (slot.kind == EditorSlotKind::Action && slot.id == PREENSAMP_ACTION_ZOOM) {
        // View zoom: "1.0x" .. "9.5x", then whole numbers "10x" .. "100x" (the
        // step above 10.0x is 2.0x, so there is no decimal to show).
        char buf[8];
        int n = 0;
        if (zoomX10_ >= 100) {
            n = appendDec(buf, n, (uint32_t)(zoomX10_ / 10));
        } else {
            buf[n++] = (char)('0' + (zoomX10_ / 10));
            buf[n++] = '.';
            buf[n++] = (char)('0' + (zoomX10_ % 10));
        }
        buf[n++] = 'x';
        buf[n] = 0;
        printFixed(tft_, buf, 5);
        return;
    }

    if (slot.kind == EditorSlotKind::Action && timbre()->getEngineMaxVoices() == 0) {
        // Blocked: the page explains why in the waveform area, the browser row
        // shows nothing selectable.
        tft_->print("-       ");
        return;
    }

    if (slot.kind == EditorSlotKind::Action) {
        // Sample browser: show the full base name. An 8.3 base is at most 8
        // chars, which exactly fills E1's 88px large-font column, so all chars
        // of the name are shown without overlapping E2.
        int cur = sampCurrentSample(currentTimbre());
        const char* name = sampSampleName(cur);
        if (cur < 0 || name[0] == 0) {
            tft_->print("-       ");
        } else {
            // Base name only (drop the ".wav" extension), padded to 8.
            char buf[9];
            int k = 0;
            while (name[k] != 0 && name[k] != '.' && k < 8) {
                buf[k] = name[k];
                k++;
            }
            while (k < 8) {
                buf[k++] = ' ';
            }
            buf[8] = 0;
            tft_->print(buf);
        }
        return;
    }

    if (slot.kind != EditorSlotKind::Param) {
        // Empty slot: nothing to show, and nothing to erase (the page clear
        // covers this row).
        return;
    }

    const PreenSampParams* params = (const PreenSampParams*)timbre()->getPatchMemory();
    if (slot.id == 4) {
        printFixed(tft_, params->loopMode == PREENSAMP_LOOP_FORWARD ? "On" : "Off", 5);
        return;
    }
    if (slot.id == 7) {
        printFixed(tft_, params->xfade ? "Yes" : "No", 5);
        return;
    }
    int value = 0;
    if (slot.id == 0) {
        value = params->rootNote;
    } else if (slot.id == 1) {
        value = params->level;
    } else if (slot.id == 2) {
        value = params->attack;
    } else if (slot.id == 3) {
        value = params->release;
    } else if (slot.id == 5) {
        value = (int)posFromParam(params->start); // sample position
    } else if (slot.id == 6) {
        value = (int)posFromParam(params->end); // sample position
    }
    tft_->print(value);
    int digits = 1;
    int v = value;
    while (v >= 10) {
        v /= 10;
        digits++;
    }
    for (int i = digits; i < 5; i++) {
        tft_->print(' ');
    }
}

void EditorPreenSamp::encoderTurned(int encoder, int ticks) {
    if (nameEditor_.isActive()) {
        nameEditor_.encoderTurned(encoder, ticks);
        nameEditor_.drawName(tft_);
        return;
    }
    const EditorSlot slot = slotForEncoder(encoder);

    // No voice in the shared pool: the timbre is inactive. Nothing is editable,
    // in particular the sample cannot be changed while it cannot be played.
    if (timbre()->getEngineMaxVoices() == 0) {
        return;
    }

    if (slot.kind == EditorSlotKind::Action && slot.id == PREENSAMP_ACTION_ZOOM) {
        applyZoom(ticks);
        displayParamValue(encoder);
        return;
    }

    if (slot.kind == EditorSlotKind::Action) {
        // Sample browser: step through 0:/samples and load the new file.
        int count = sampCount();
        if (count <= 0) {
            sampScanSamples();
            count = sampCount();
        }
        if (count <= 0) {
            return;
        }
        const int previous = sampCurrentSample(currentTimbre());
        int cur = previous;
        if (cur < 0) {
            cur = 0; // first selection
        } else {
            cur += ticks;
            // Clamp at both ends: do not wrap around the list.
            if (cur < 0) {
                cur = 0;
            } else if (cur >= count) {
                cur = count - 1;
            }
            if (cur == previous) {
                // Already on the first/last entry: nothing to do, and reloading
                // the same file would reset the markers and redraw for nothing.
                return;
            }
        }
        if (sampLoadSample(currentTimbre(), cur)) {
            // New sample: reset the start/end markers to the full file.
            const PreenSampParams* params = (const PreenSampParams*)timbre()->getPatchMemory();
            if (params->start != 0) {
                synthState_->propagateNewEngineParamValue(currentTimbre(), 5, 0, (float)params->start, 0.0f);
            }
            if (params->end != PREENSAMP_POS_MAX) {
                synthState_->propagateNewEngineParamValue(currentTimbre(), 6, 0, (float)params->end,
                                                          (float)PREENSAMP_POS_MAX);
            }
            // New sample: back to 1.0x on the full file, rebuild the overview.
            resetView();
            waveformDirty_ = true;
            displayParamValue(encoder);
        }
        return;
    }

    if (slot.kind == EditorSlotKind::MixerValue) {
        // Mixer value, not a preset parameter: go through the same path as the
        // Mixer page so the pool clamp and the neighbour re-clamp apply exactly
        // the same way. The mixer may clamp further, so always re-read.
        const int timbreNumber = currentTimbre();
        const int oldValue = synthState_->mixerState_.instrumentState_[timbreNumber].numberOfVoices;
        const int maxValue = timbre()->getEngineMaxVoices();
        int newValue = oldValue + ticks;
        if (newValue < 0) {
            newValue = 0;
        } else if (newValue > maxValue) {
            newValue = maxValue;
        }
        if (newValue != oldValue) {
            // "From external": Synth applies it through the same mixer path (pool
            // clamp + neighbour re-clamp), and the mixer screen is only repainted
            // when it is the screen showing.
            synthState_->propagateNewMixerValueFromExternal(timbreNumber, MIXER_VALUE_NUMBER_OF_VOICES, (float)oldValue,
                                                            (float)newValue);
        }
        displayParamValue(encoder);
        return;
    }

    // Empty / Custom / Region slots have no editable value (their id is 0, which
    // would otherwise be read as rootNote).
    if (slot.kind != EditorSlotKind::Param) {
        return;
    }

    const PreenSampParams* params = (const PreenSampParams*)timbre()->getPatchMemory();
    int oldValue = 0;
    int maxValue = 127;
    if (slot.id == 0) {
        oldValue = params->rootNote;
        maxValue = 127;
    } else if (slot.id == 1) {
        oldValue = params->level;
        maxValue = 200; // 100 = unity, 200 = +6 dB
    } else if (slot.id == 2) {
        oldValue = params->attack;
        maxValue = 127;
    } else if (slot.id == 3) {
        oldValue = params->release;
        maxValue = 127;
    } else if (slot.id == 4) {
        oldValue = params->loopMode;
        maxValue = 1;
    } else if (slot.id == 7) {
        oldValue = params->xfade;
        maxValue = 1;
    } else if (slot.id == 5) {
        oldValue = params->start;
        maxValue = PREENSAMP_POS_MAX - 1; // keep start < end
    } else if (slot.id == 6) {
        oldValue = params->end;
        maxValue = PREENSAMP_POS_MAX;
    } else {
        return;
    }

    // Moving a marker: one detent covers one pixel of the visible window, so
    // the resolution follows the zoom. At 1.0x this is the old feel exactly.
    int step = 1;
    if (slot.id == 5 || slot.id == 6) {
        const uint32_t n = sampData(currentTimbre()).frames ? sampData(currentTimbre()).frames : 1;
        const uint64_t units = ((uint64_t)(PREENSAMP_POS_MAX + 1) * viewFrames()) / ((uint64_t)n * 127u);
        step = (int)(units > 1u ? units : 1u);
    }

    int newValue = oldValue + ticks * step;
    if (newValue < 0) {
        newValue = 0;
    } else if (newValue > maxValue) {
        newValue = maxValue;
    }
    if (slot.id == 6 && newValue < 1) {
        newValue = 1; // end must stay after start
    }
    if (newValue != oldValue) {
        synthState_->propagateNewEngineParamValue(currentTimbre(), slot.id, slot.context, (float)oldValue, (float)newValue);
        // Move the start/end markers; the window scrolls only once the moving
        // cursor leaves it, and then re-centres on that cursor.
        if (slot.id == 5 || slot.id == 6) {
            viewAnchor_ = (slot.id == 6) ? 1 : 0;
            if (followCursor(slot.id == 6)) {
                afterViewChange();
            } else {
                drawMarkers();
            }
        }
    }
}

void EditorPreenSamp::newEngineParamValue(int& refreshStatus, int timbre, int paramId, int context, float oldValue, float newValue) {
    (void)refreshStatus;
    (void)timbre;
    (void)oldValue;
    (void)newValue;

    for (int e = 0; e < NUMBER_OF_ENCODERS; e++) {
        const EditorSlot slot = slotForEncoder(e);
        if (slot.kind == EditorSlotKind::Param && (int)slot.id == paramId && (int)slot.context == context) {
            displayParamValue(e);
        }
    }
}

void EditorPreenSamp::buttonPressed(int button) {
    struct FullState* fullState = &synthState_->fullState_;
    int mainPage = fullState->mainPage;
    const struct EditorMenu* editMenu = currentEditMenu();
    const struct EditorPageButton* page = currentPage();
    if (editMenu == nullptr || page == nullptr) {
        return;
    }

    // Name page: a pure action keypad. Save renames and returns to the recorder,
    // Cancel deletes the take and returns to the recorder.
    if (nameEditor_.isActive() && button <= BUTTON_SWITCH_6) {
        if (button == BUTTON_SWITCH_2) {
            cancelNamedTake(mainPage);
            return;
        }

        int mapped = -1;
        switch (button) {
        case BUTTON_SWITCH_1:
            mapped = 0; // Save
            break;
        case BUTTON_SWITCH_3:
            mapped = 1; // space
            break;
        case BUTTON_SWITCH_4:
            mapped = 2; // '0'
            break;
        case BUTTON_SWITCH_5:
            mapped = 3; // 'A'
            break;
        case BUTTON_SWITCH_6:
            mapped = 5; // next character
            break;
        default:
            break;
        }

        if (mapped >= 0) {
            const NameEditorResult result = nameEditor_.buttonPressed(mapped);
            if (result == NameEditorResult::Saved) {
                // Save leaves the Name page for Play, whatever commitRename()
                // decided (renamed, unchanged, or nothing to rename).
                commitRename();
                goToPlayPage();
            } else {
                nameEditor_.drawName(tft_);
            }
        }
        return;
    }

    // Record page: the action buttons. Switch 1 starts/stops the take, switch 2
    // cancels it. Menu/Edit must still leave the page.
    if (page == &sampRecordButton && button <= BUTTON_SWITCH_6) {
        if (button == BUTTON_SWITCH_1) {
            if (sampRecorderActive()) {
                sampRecorderShutdown();
                if (sampRecorderTakeKept()) {
                    // The take is on the card and loaded: offer the name editor.
                    leaveSamplerPages();
                    setEditPageSelected(mainPage, 1);
                    editPage_ = 1;
                    enterNamePage();
                }
            } else {
                // Start also clears a previous error.
                sampRecorderStart(currentTimbre());
            }
            lastStatusValue_ = -1;
        } else if (button == BUTTON_SWITCH_2) {
            if (sampRecorderActive()) {
                sampRecorderCancel();
                sampRecorderShutdown();
                lastStatusValue_ = -1;
            }
        }
        return;
    }

    // Name page: its page button goes back to the recorder.
    if (editMenu == &sampSampleMenu && button == BUTTON_SWITCH_1) {
        leaveSamplerPages();
        setEditPageSelected(mainPage, 0);
        editPage_ = 0;
        enterRecordPage();
        return;
    }

    // Edit page: switch 4 fits the view to the start/end selection.
    if (page == &sampLoopButton && button == BUTTON_SWITCH_4) {
        zoomToSelection();
        return;
    }

    switch (button) {
    case BUTTON_SWITCH_EDIT:
    case BUTTON_SWITCH_MENU:
        leaveSamplerPages();
        fullState->mainPage = -1;
        break;
    case BUTTON_SWITCH_1:
    case BUTTON_SWITCH_2:
    case BUTTON_SWITCH_3:
    case BUTTON_SWITCH_4:
    case BUTTON_SWITCH_5:
    case BUTTON_SWITCH_6:
        if (editPage_ == button) {
            if (page->stateCount > 0) {
                uint8_t& state = buttonStateRef(page->buttonId);
                state = (state + 1) % page->stateCount;
            }
        } else if (button < editMenu->buttonCount) {
            if (editMenu->buttons[button]->stateCount > 0) {
                setEditPageSelected(mainPage, button);
                editPage_ = button;
            }
        }
        break;
    }
}

void EditorPreenSamp::slowTick() {
    // Runs in thread mode (250 ms slow tick): no SD I/O or blocking work here,
    // only TFT actions are queued.
    if (synthState_->fullState_.mainPage < 0) {
        return; // main menu: no status line to draw
    }
    // Catch a page change that happened without a draw (e.g. another engine took
    // the screen). Skipped while the TFT ring is busy: leaving the Record page
    // flushes and closes the take.
    if (tft_->getNumberOfPendingActions() < 100) {
        reconcilePageState();
    }
    if (onRecordMainPage()) {
        drawRecordStatus();
        // The Cancel button only exists while a take runs: redraw the button row
        // when the recorder changes state (a start is applied by the main loop,
        // after the button press has already refreshed the page).
        if (editPage_ == 0) {
            const PreenSampRecorderState st = sampRecorderState();
            if (st != lastRecState_) {
                lastRecState_ = st;
                synthState_->propagateNewScreenPage();
            }
        }
        return;
    }
    displaySDLoad();
}

bool EditorPreenSamp::onRecordMainPage() const {
    return currentEditMenu() == &sampSampleMenu;
}

// SD read-cost gauge: the worst read of any timbre since the last tick. Only
// repainted when the value changes, so a steady load costs nothing. It owns both
// status lines: the second one is blanked so no DROP count survives a visit to
// the Record page.
void EditorPreenSamp::displaySDLoad() {
    const int pct = sampLoadPeak();

    if (pct != lastStatusValue_) {
        lastStatusValue_ = pct;

        TFT_COLOR color = COLOR_GREEN;
        if (pct >= 90) {
            color = COLOR_RED;
        } else if (pct >= 50) {
            color = COLOR_YELLOW;
        }

        char buf[23];
        int n = 0;
        buf[n++] = 'S';
        buf[n++] = 'D';
        buf[n++] = ' ';
        buf[n++] = 'L';
        buf[n++] = 'o';
        buf[n++] = 'a';
        buf[n++] = 'd';
        buf[n++] = ':';
        buf[n++] = ' ';
        if (pct >= 100) {
            buf[n++] = '1';
            buf[n++] = '0';
            buf[n++] = '0';
        } else {
            if (pct >= 10) {
                buf[n++] = (char)('0' + pct / 10);
            }
            buf[n++] = (char)('0' + pct % 10);
        }
        buf[n++] = '%';
        padStatus(buf, n, 12);

        tft_->setCursorInPixel(60, getStatusMessagePosY());
        tft_->setCharBackgroundColor(getTheme().backgroundColor);
        tft_->setCharColor(color);
        tft_->printSmallChars(buf);
    }

    // Reset the peak after it has been read (next tick starts a fresh window).
    sampLoadReset();
}

void EditorPreenSamp::reconcilePageState() {
    const struct EditorMenu* editMenu = currentEditMenu();

    // Page key: editPage_ 0/1 exists in both menus (Play: Sample/Edit, Record:
    // Record/Name), so the menu is part of the key.
    const uint8_t page = (uint8_t)((editMenu == &sampSampleMenu ? 0x10 : 0) + editPage_);
    if (page == lastPreparedPage_) {
        return;
    }

    // Page entry, whatever route got here: the main menu restores the last
    // sub-page through ScreenEditor's setEditPage(), which never calls
    // buttonPressed().
    if (editMenu == &sampSampleMenu && editPage_ == 0) {
        enterRecordPage();
    } else {
        leaveSamplerPages();
    }
    lastPreparedPage_ = page;
}

void EditorPreenSamp::preparePage() {
    // Entering or leaving the Record page arms/disarms the recorder. Done here
    // too, because this is the only hook that sees a page restored by the main
    // menu; the same call from slowTick()/mainLoopTask() makes the state
    // independent of being drawn.
    reconcilePageState();
    const struct EditorMenu* editMenu = currentEditMenu();

    // A page switch does not clear the screen: refresh step 20 only wipes the
    // param block, the label band and the button row, so the status lines would
    // keep the previous page's text until the next slow tick. Repaint them here.
    lastStatusValue_ = -1;
    nameFieldState_ = -1; // the page clear wiped the name field too
    if (onRecordMainPage()) {
        drawRecordStatus();
    } else {
        displaySDLoad();
    }

    if (editMenu != &sampSampleMenu) {
        return;
    }
    if (editPage_ == 1) {
        // Name page: re-arm after a save/cancel so it always shows the name of
        // the loaded take.
        if (!nameEditor_.isActive()) {
            enterNamePage();
        }
        if (nameEditor_.isActive()) {
            nameEditor_.drawName(tft_);
        } else {
            tft_->setCharBackgroundColor(getTheme().backgroundColor);
            tft_->setCharColor(getTheme().paramNameColor);
            tft_->setCursorInPixel(8, 48);
            tft_->print("-----");
        }
    }
}

void EditorPreenSamp::mainLoopTask() {
    // The main menu draws no page: forget the page key so coming back counts as
    // an entry, and force the Record main page to reopen on the recorder (never
    // on the name editor). It still shows the waveform, so the overview must be
    // built there too: waiting for a page button left the area blank until the
    // sample page had been opened once.
    if (synthState_->fullState_.mainPage < 0) {
        lastPreparedPage_ = 0xFF;
        setEditPageSelected(1, 0);
    } else {
        // Thread mode, so the SD work it may trigger (flushing and closing a
        // take) is safe here. Keeps the page state independent of being drawn.
        reconcilePageState();
    }

    // Recording owns the SD card and the shared staging: no overview building.
    if (recordPageActive_) {
        return;
    }

    // The voice pool can change from another timbre's Mixer page: refresh the
    // blocked banner when the state flips.
    const bool blocked = (timbre()->getEngineMaxVoices() == 0);
    if (blocked != lastBlocked_) {
        lastBlocked_ = blocked;
        waveformDirty_ = true;
    }

    // The view changed: rebuild the envelope for the new window once the user
    // stops turning the encoder.
    if (overviewPending_ && (int32_t)(HAL_GetTick() - overviewDueMs_) >= 0) {
        overviewPending_ = false;
        sampOverviewReset(currentTimbre(), viewStart_, viewFrames());
        waveformDirty_ = true;
    }
    // A sample was reloaded or cleared (e.g. console push/delete): redraw.
    uint16_t gen = sampLoadGeneration(currentTimbre());
    if (gen != lastLoadGen_) {
        lastLoadGen_ = gen;
        waveformDirty_ = true;
        // Refresh the browser name field, but only when encoder 0 is the
        // sample browser (i.e. the sample main page is showing).
        if (slotForEncoder(0).kind == EditorSlotKind::Action) {
            displayParamValue(0);
        }
    }

    // Build the waveform overview lazily and paint it in small steps so the UI
    // never stalls. Skip while the TFT action ring is busy.
    if (tft_->getNumberOfPendingActions() >= 100) {
        return;
    }

    if (waveformDirty_) {
        clearWaveArea();
        waveformDirty_ = false;
        lastStartX_ = -1;
        lastEndX_ = -1;
        if (sampOverviewValid(currentTimbre())) {
            drawWaveform();
            drawMarkers();
            return;
        }
    }

    if (!sampOverviewValid(currentTimbre())) {
        const int w = theme_.oscilloW;
        int before = sampData(currentTimbre()).overviewNextCol;
        sampOverviewTask(currentTimbre());
        int after = sampData(currentTimbre()).overviewNextCol;
        int xs = before * w / PREENSAMP_OVERVIEW_COLS;
        int xe = after * w / PREENSAMP_OVERVIEW_COLS;
        for (int x = xs; x < xe; x++) {
            drawWaveColumn(x);
        }
        // Keep the markers on screen while the envelope rebuilds: the columns
        // drawn above overwrite them.
        drawMarkers();
        if (sampOverviewValid(currentTimbre())) {
            drawWaveform(); // fill any rounding gaps
            drawMarkers();
        }
    }
}

// --- Sample menu: Name / Record -------------------------------------------

static bool sameNameNoCaseLocal(const char* a, const char* b) {
    while (*a != 0 && *b != 0) {
        char ca = *a;
        char cb = *b;
        if (ca >= 'a' && ca <= 'z') {
            ca = (char)(ca - 'a' + 'A');
        }
        if (cb >= 'a' && cb <= 'z') {
            cb = (char)(cb - 'a' + 'A');
        }
        if (ca != cb) {
            return false;
        }
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static void buildSamplePath(char* out, const char* base) {
    int n = 0;
    const char* dir = "0:/samples/";
    while (dir[n] != 0) {
        out[n] = dir[n];
        n++;
    }
    for (int i = 0; base[i] != 0 && i < 12; i++) {
        out[n++] = base[i];
    }
    out[n] = 0;
}

void EditorPreenSamp::enterNamePage() {
    namePageActive_ = false;
    nameEditor_.cancel();

    const char* cur = sampLoadedSampleName(currentTimbre());
    if (cur[0] == 0) {
        return; // no sample: the page shows "-----" and ignores keys
    }

    for (int i = 0; i < 8; i++) {
        nameBuffer_[i] = ' ';
    }
    nameBuffer_[8] = 0;
    int k = 0;
    while (cur[k] != 0 && cur[k] != '.' && k < 8) {
        char c = cur[k];
        if (c >= 'a' && c <= 'z') {
            c = (char)(c - 'a' + 'A');
        }
        nameBuffer_[k] = c;
        k++;
    }

    NameEditorTheme theme;
    theme.background = getTheme().backgroundColor;
    theme.text = COLOR_WHITE;
    theme.selectedText = COLOR_YELLOW;
    theme.selectedBackground = COLOR_BLACK;
    theme.buttonBackground = COLOR_GREEN_DARK;
    theme.buttonText = COLOR_BLACK;
    theme.secondaryButtonText = COLOR_GREEN;
    theme.x = NAME_FIELD_X;
    theme.y = NAME_FIELD_Y;
    theme.pixelCursor = true;
    theme.buttonY = 270;
    theme.buttonDy = 29;

    nameEditor_.begin(nameBuffer_, 8, NameEditorMode::File, theme);
    namePageActive_ = true;
}

void EditorPreenSamp::enterRecordPage() {
    recordPageActive_ = true;
    recordBlinkCounter_ = 0;  // first fill is red
    lastBlinkColor_ = COLOR_NONE;
    lastStatusValue_ = -1;    // paint the status lines once on the fresh page
    nameFieldState_ = -1;     // and the next take name
    // Silence playback while the page is open, but do not start anything: the
    // take begins when the Record action button is pressed.
    sampEnterSamplerMode();
    clearWaveArea();
    lastStartX_ = -1;
    lastEndX_ = -1;
}

void EditorPreenSamp::leaveSamplerPages() {
    if (nameEditor_.isActive()) {
        nameEditor_.cancel();
    }
    namePageActive_ = false;
    if (recordPageActive_) {
        sampRecorderShutdown();
        sampExitSamplerMode();
        recordPageActive_ = false;
        waveformDirty_ = true;
    }
}

// Tear the name editor down. The caller then picks the destination page
// (goToPlayPage() after Save, goBackToRecordPage() after Cancel).
void EditorPreenSamp::leaveNamePage() {
    nameEditor_.cancel();
    namePageActive_ = false;
    waveformDirty_ = true;
    lastLoadGen_ = sampLoadGeneration(currentTimbre());
}

// Leave the Record main page for Play, on the sample browser: the take that was
// just kept is the one selected there, so the user lands where it is used.
void EditorPreenSamp::goToPlayPage() {
    setEditPageSelected(0, 0);   // Play opens on its Sample sub-page
    editPage_ = 0;
    synthState_->fullState_.mainPage = 0;
}

void EditorPreenSamp::commitRename() {
    // Trim trailing spaces.
    int len = 8;
    while (len > 0 && (nameBuffer_[len - 1] == ' ' || nameBuffer_[len - 1] == 0)) {
        len--;
    }
    if (len == 0) {
        // Nothing to rename: keep the RECnnnnn name and go back.
        leaveNamePage();
        return;
    }
    nameBuffer_[len] = 0;

    const char* current = sampLoadedSampleName(currentTimbre());
    if (current[0] == 0) {
        leaveNamePage();
        return;
    }

    char newBase[13];
    for (int i = 0; i < len; i++) {
        newBase[i] = nameBuffer_[i];
    }
    newBase[len] = '.';
    newBase[len + 1] = 'W';
    newBase[len + 2] = 'A';
    newBase[len + 3] = 'V';
    newBase[len + 4] = 0;

    // Unchanged name (case-insensitive): nothing to do on the card.
    if (sameNameNoCaseLocal(current, newBase)) {
        leaveNamePage();
        return;
    }

    char oldPath[24];
    char newPath[24];
    buildSamplePath(oldPath, current);
    buildSamplePath(newPath, newBase);

    // Stop playback and release every file handle before renaming.
    sampEnterSamplerMode();
    sampClearCurrent(currentTimbre());

    const FRESULT fr = f_rename(oldPath, newPath);

    sampInvalidateSamples();
    sampScanSamples();
    if (fr == FR_OK) {
        const int index = sampFindSampleByName(newBase);
        if (index >= 0) {
            sampLoadSample(currentTimbre(), index);
        }
    } else {
        const int index = sampFindSampleByName(current);
        if (index >= 0) {
            sampLoadSample(currentTimbre(), index);
        }
    }
    sampExitSamplerMode();

    leaveNamePage();
}

// Name page -> Record page. Only the page is switched: preparePage() sees the
// key change and re-enters the Record page, rebuilding its state.
void EditorPreenSamp::goBackToRecordPage() {
    setEditPageSelected(1, 0);
    editPage_ = 0;
}

// Name page "Cancel": delete the take and go back to the recorder.
void EditorPreenSamp::cancelNamedTake(int mainPage) {
    (void)mainPage;
    const char* current = sampLoadedSampleName(currentTimbre());
    if (current[0] != 0) {
        char path[24];
        buildSamplePath(path, current);
        sampEnterSamplerMode();
        sampClearCurrent(currentTimbre());
        f_unlink(path);
        sampInvalidateSamples();
        sampScanSamples();
        sampExitSamplerMode();
    }
    leaveNamePage();
    goBackToRecordPage();
}

static int appendLiteral(char* buf, int n, const char* text) {
    while (*text != 0) {
        buf[n++] = *text++;
    }
    return n;
}

static int appendDec(char* buf, int n, uint32_t value) {
    char digits[10];
    int k = 0;
    do {
        digits[k++] = (char)('0' + (value % 10u));
        value /= 10u;
    } while (value != 0);
    while (k > 0) {
        buf[n++] = digits[--k];
    }
    return n;
}

// Fixed-width field so a shorter status never leaves a stale tail from the
// previous one (e.g. the "SD Load: 12%" gauge that used to share this spot).
static void padStatus(char* buf, int& n, int width) {
    while (n < width) {
        buf[n++] = ' ';
    }
    buf[n] = 0;
}

void EditorPreenSamp::drawNextTakeName() {
    // Name the next take will use, drawn where the Name page shows it once the
    // take is finished: same origin and same large font, so the field does not
    // jump when the page switches.
    const char* name = sampRecorderNextName();
    if (name == nullptr || name[0] == 0) {
        return;
    }
    // Base name only, the extension is noise here.
    char base[9];
    int k = 0;
    while (k < 8 && name[k] != 0 && name[k] != '.') {
        base[k] = name[k];
        k++;
    }
    // Fixed 8-char field so a shorter name leaves no stale tail.
    while (k < 8) {
        base[k++] = ' ';
    }
    base[k] = 0;

    tft_->setCharBackgroundColor(getTheme().backgroundColor);
    tft_->setCharColor(COLOR_WHITE);
    tft_->setCursorInPixel(NAME_FIELD_X, NAME_FIELD_Y);
    tft_->print(base);
}

void EditorPreenSamp::clearNameField() {
    tft_->setCharBackgroundColor(getTheme().backgroundColor);
    tft_->setCursorInPixel(NAME_FIELD_X, NAME_FIELD_Y);
    tft_->print("        ");
}

void EditorPreenSamp::drawRecordStatus() {
    const PreenSampRecorderState st = sampRecorderState();
    const uint32_t drops = sampRecorderDropped();
    const bool recording = (st == PREENSAMP_REC_RECORDING);

    // Name field: shows the next take name while idle, blank while recording
    // (the take already owns that name). -1 forces a repaint after a page clear.
    const int nameFieldWanted = recording ? 0 : 1;
    if (nameFieldWanted != nameFieldState_) {
        nameFieldState_ = nameFieldWanted;
        if (nameFieldWanted == 1) {
            drawNextTakeName();
        } else {
            clearNameField();
        }
    }

    // Blink the waveform area while recording: red on even counts, black on odd
    // ones, repainted only when the colour actually changes (so every other
    // tick, 500 ms per phase). When the recorder is not running the area is
    // cleared once and left to the sample waveform.
    TFT_COLOR blinkColor = COLOR_BLACK;
    if (recording && (recordBlinkCounter_ & 0x01) == 0) {
        blinkColor = (((recordBlinkCounter_ >> 1) & 0x01) == 0) ? COLOR_RED : COLOR_BLACK;
    }
    if (blinkColor != lastBlinkColor_) {
        lastBlinkColor_ = blinkColor;
        const int pad = 10;
        tft_->fillArea(theme_.oscilloX + pad, theme_.oscilloY + pad, theme_.oscilloW - 2 * pad, theme_.oscilloH - 2 * pad,
                       blinkColor);
    }
    recordBlinkCounter_++;

    // Line 1: state and duration. Folding the state and the drop count into the
    // key makes every change repaint, including transitions where `secs` has not
    // moved (WAIT USB -> REC 0:00, REC -> STOP, REC -> SD ERR). `secs` stays
    // below 3600: the 32 MiB data cap is ~524 s at 64 KB/s.
    uint32_t secs = 0;
    if (st == PREENSAMP_REC_RECORDING) {
        secs = sampRecorderFrames() / PREENSAMP_REC_SAMPLE_RATE;
    }
    const int statusKey = (int)(secs + (uint32_t)st * 3600u + drops * 1800u);

    if (statusKey != lastStatusValue_) {
        lastStatusValue_ = statusKey;

        // One status line: the state, then the drop count right after it in red.
        // The tail is always printed (padded with spaces) so a count falling back
        // to 0 erases the previous one.
        char line[32];
        int n = 0;
        if (st == PREENSAMP_REC_ERROR) {
            n = appendLiteral(line, n, "SD ERR");
        } else if (st == PREENSAMP_REC_WAITING) {
            n = appendLiteral(line, n, "WAIT USB");
        } else if (st == PREENSAMP_REC_RECORDING) {
            n = appendLiteral(line, n, "REC ");
            n = appendDec(line, n, secs / 60u);
            line[n++] = ':';
            const uint32_t ss = secs % 60u;
            line[n++] = (char)('0' + ss / 10u);
            line[n++] = (char)('0' + ss % 10u);
        }  else  {
            n = appendLiteral(line, n, "Press Record");
        }

        // Pad the state to 9 columns ("REC 10:23"): the drop segment is printed
        // at a fixed column after it, so it can never leave a tail behind.
        padStatus(line, n, 9);
        tft_->setCursorInPixel(60, getStatusMessagePosY());
        tft_->setCharBackgroundColor(getTheme().backgroundColor);
        tft_->setCharColor(COLOR_GREEN);
        tft_->printSmallChars(line);
        // Fixed column for the drop count: the state is padded to 9 ("REC
        // 10:23"), so the red segment always starts at the same x and can erase
        // the previous count when it falls back to 0.
        n = 0;
        if (drops > 0) {
            n = appendLiteral(line, n, "  DROP ");
            n = appendDec(line, n, drops);
        }
        padStatus(line, n, 12);
        tft_->setCharColor(COLOR_RED);
        tft_->printSmallChars(line);
    }
}

static const EditorInfo sampInfo = {
    "PreenSamp",
    sampInfoLines,
};

EditorInfo EditorPreenSamp::getInfo() const {
    return sampInfo;
}

void EditorPreenSamp::refreshOscilloBG() {
    tft_->oscilloBgActionClear();
}
