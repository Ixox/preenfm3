/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "EditorPreenSamp.h"

#include <math.h>
#include <string.h>

#include "PreenSampLogo.h"
#include "PreenSampParams.h"
#include "PreenSampRecorder.h"
#include "PreenSampSample.h"
#include "ScreenEditor.h"
#include "ScreenSequencer.h"
#include "SynthState.h"
#include "Timbre.h"
#include "fatfs.h"
#include "preenfm3.h"
#include "record_input.h"

static int appendLiteral(char* buf, int n, const char* text);
static int appendDec(char* buf, int n, uint32_t value);
static void padStatus(char* buf, int& n, int width);

// Font_Large custom glyph (index 98) used as the Record action button label.
#define PREENSAMP_GLYPH_RECORD 130

// Action slot ids (EditorSlotKind::Action). Scoped by kind, so they cannot
// collide with the PreenSampParams ids or with the MIXER_VALUE_* ids.
enum PreenSampAction : uint8_t {
    PREENSAMP_ACTION_BROWSER = 0, // E1 on Sound -> Sample
    PREENSAMP_ACTION_ZOOM = 1,    // E6 on Sound -> Trim
    PREENSAMP_ACTION_SOURCE = 2,  // E1 on Record
    PREENSAMP_ACTION_BARS = 3,    // E2 on Record
    PREENSAMP_ACTION_CHANNELS = 4, // E3 on Record
};

// Name field: the Name page draws the take name here (large font, 10 px per char).
#define NAME_FIELD_X 8
#define NAME_FIELD_Y 56
static const char* const sampInfoLines[] = {
    "4 voices, 2 in stereo",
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

// Record page: level meter and incoming waveform.
#define REC_METER_X 8
#define REC_METER_Y 124
#define REC_METER_W 224
#define REC_METER_H 12
#define REC_FILE_X  148
#define REC_SCOPE_X 20
#define REC_SCOPE_W 200
// Values of lastPeakText_ that are not dB.
#define PEAK_TEXT_CLIP    1
#define PEAK_TEXT_SILENCE -100
#define PEAK_TEXT_NONE    -1000

// Above the six buttons of the main page, so it is only reached from Sound.
static const int PREENSAMP_PAGE_ARP_FX = 6;

// clang-format off
// "Sample": sample browser (E1), Root note (E3), the mixer voice count (E4), stereo
// (E5) and the fine tuning, below the root (E6).
// The browser gets the whole first row so the full sample name can be shown.
static const struct EditorPageState sampLoadState = {
    "Sample",
    { { EditorSlotKind::Action, PREENSAMP_ACTION_BROWSER, 0 }, BUTTON_EMPTY(), BUTTON_SIMPLE_PARAM(0, 0),
        { EditorSlotKind::MixerValue, MIXER_VALUE_NUMBER_OF_VOICES, 0 }, BUTTON_SIMPLE_PARAM(PREENSAMP_PARAM_STEREO, 0),
        BUTTON_SIMPLE_PARAM(PREENSAMP_PARAM_FINE, 0) }
};

// "Env": amplitude envelope.
static const struct EditorPageState sampEnvState = {
    "Env",
    { BUTTON_SIMPLE_PARAM(2, 0), BUTTON_SIMPLE_PARAM(3, 0), BUTTON_SIMPLE_PARAM(PREENSAMP_PARAM_GAIN, 0),
      BUTTON_SIMPLE_PARAM(PREENSAMP_PARAM_VELO, 0), BUTTON_EMPTY(), BUTTON_EMPTY() }
};

// "Env2" and "Lfo": FX1 modulation.
static const struct EditorPageState sampEnv2State = {
    "Env2",
    { BUTTON_SIMPLE_PARAM(PREENSAMP_PARAM_ENV2_ATTACK, 0), BUTTON_SIMPLE_PARAM(PREENSAMP_PARAM_ENV2_DECAY, 0),
      BUTTON_SIMPLE_PARAM(PREENSAMP_PARAM_ENV2_SUSTAIN, 0), BUTTON_SIMPLE_PARAM(PREENSAMP_PARAM_ENV2_RELEASE, 0),
      BUTTON_SIMPLE_PARAM(PREENSAMP_PARAM_ENV2_DEST, 0), BUTTON_SIMPLE_PARAM(PREENSAMP_PARAM_ENV2_AMOUNT, 0) }
};

static const struct EditorPageState sampLfoState = {
    "Lfo",
    { BUTTON_SIMPLE_PARAM(PREENSAMP_PARAM_LFO_SHAPE, 0), BUTTON_SIMPLE_PARAM(PREENSAMP_PARAM_LFO_SPEED, 0),
      BUTTON_SIMPLE_PARAM(PREENSAMP_PARAM_LFO_SYNC, 0), BUTTON_SIMPLE_PARAM(PREENSAMP_PARAM_LFO_RESTART, 0),
      BUTTON_SIMPLE_PARAM(PREENSAMP_PARAM_LFO_DEST, 0), BUTTON_SIMPLE_PARAM(PREENSAMP_PARAM_LFO_AMOUNT, 0) }
};

// "Trim": start/end markers. "Loop": loop start, end, loop mode and crossfade. Both have
// the zoom of the view.
static const struct EditorPageState sampTrimState = {
    "Trim",
    { BUTTON_SIMPLE_PARAM(5, 0), BUTTON_SIMPLE_PARAM(6, 0), BUTTON_EMPTY(), BUTTON_EMPTY(), BUTTON_EMPTY(),
      { EditorSlotKind::Action, PREENSAMP_ACTION_ZOOM, 0 } }
};

static const struct EditorPageState sampLoopState = {
    "Loop",
    { BUTTON_SIMPLE_PARAM(PREENSAMP_PARAM_LOOP_START, 0), BUTTON_SIMPLE_PARAM(6, 0), BUTTON_SIMPLE_PARAM(4, 0),
      BUTTON_SIMPLE_PARAM(7, 0), BUTTON_EMPTY(), { EditorSlotKind::Action, PREENSAMP_ACTION_ZOOM, 0 } }
};

static const struct EditorPageButton sampLoadButton = {
    "Sample", BUTTONID_ENGINE_PAGE_1, 1, { &sampLoadState }
};

static const struct EditorPageButton sampEnvButton = {
    "Env", BUTTONID_ENGINE_PAGE_4, 1, { &sampEnvState }
};

static const struct EditorPageButton sampModButton = {
    "Mod", BUTTONID_ENGINE_PAGE_5, 2, { &sampEnv2State, &sampLfoState }
};

// Opens the shared page, see buttonPressed(): never selected, so it has no state.
static const struct EditorPageButton sampArpFxButton = {
    "Arp/Fx", BUTTONID_ONLY_ONE_STATE, 1, { nullptr }
};

static const struct EditorPageButton sampTrimButton = {
    "Trim", BUTTONID_ENGINE_PAGE_3, 2, { &sampTrimState, &sampLoopState }
};

// Pages in display order: Sample (browser + root note), Trim (start/end, loop, view
// zoom), Env (amplitude envelope), Mod (FX1 modulation), Arp/Fx.
static const struct EditorMenu sampMenu = {
    "Sound",
    5,
    { &sampLoadButton, &sampTrimButton, &sampEnvButton, &sampModButton, &sampArpFxButton }
};

// "Record": the recorder. Record (page 0) is the entry page: one action button
// starts and stops the capture. Name (page 1) is only reached after a kept take.
static const struct EditorPageState sampNameState = {
    "Name",
    { BUTTON_EMPTY(), BUTTON_EMPTY(), BUTTON_EMPTY(), BUTTON_EMPTY(), BUTTON_EMPTY(), BUTTON_EMPTY() }
};

static const struct EditorPageState sampRecordState = {
    "Record",
    { { EditorSlotKind::Action, PREENSAMP_ACTION_SOURCE, 0 }, { EditorSlotKind::Action, PREENSAMP_ACTION_BARS, 0 },
      { EditorSlotKind::Action, PREENSAMP_ACTION_CHANNELS, 0 }, BUTTON_EMPTY(), BUTTON_EMPTY(), BUTTON_EMPTY() }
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

// Parameter ids are those of PreenSampParamId; a MixerValue slot
// carries a MIXER_VALUE_* id instead, so the two namespaces never meet.
static const char* sampParamName(const EditorSlot& slot) {
    if (slot.kind == EditorSlotKind::MixerValue) {
        return "Voices";
    }
    switch (slot.id) {
    case 0:
        return "Root";
    case PREENSAMP_PARAM_GAIN:
        return "Gain";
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
    case PREENSAMP_PARAM_LOOP_START:
        return "LoopSt";
    case PREENSAMP_PARAM_FINE:
        return "Fine";
    case PREENSAMP_PARAM_STEREO:
        return "Stereo";
    case PREENSAMP_PARAM_VELO:
        return "Velo";
    case PREENSAMP_PARAM_ENV2_ATTACK:
        return "Attack";
    case PREENSAMP_PARAM_ENV2_DECAY:
        return "Decay";
    case PREENSAMP_PARAM_ENV2_SUSTAIN:
        return "Sust";
    case PREENSAMP_PARAM_ENV2_RELEASE:
        return "Release";
    case PREENSAMP_PARAM_ENV2_DEST:
    case PREENSAMP_PARAM_LFO_DEST:
        return "Fx1";
    case PREENSAMP_PARAM_ENV2_AMOUNT:
    case PREENSAMP_PARAM_LFO_AMOUNT:
        return "Amt";
    case PREENSAMP_PARAM_LFO_SHAPE:
        return "Shape";
    case PREENSAMP_PARAM_LFO_SPEED:
        return "Speed";
    case PREENSAMP_PARAM_LFO_SYNC:
        return "Sync";
    case PREENSAMP_PARAM_LFO_RESTART:
        return "Restart";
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
    if (page == PREENSAMP_PAGE_ARP_FX) {
        return COMMON_PAGE_ARP_FX;
    }
    return COMMON_PAGE_NONE;
}

int EditorPreenSamp::getParentPage(int page) const {
    return page == PREENSAMP_PAGE_ARP_FX ? 0 : -1;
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
    viewAnchor_ = MARKER_START;
    overviewPending_ = false;
}

uint32_t EditorPreenSamp::viewFrames() const {
    const uint32_t n = sampData(currentTimbre()).frames;
    if (n == 0) {
        return 1;
    }
    uint32_t vf = (uint32_t)(((uint64_t)n * 10u) / zoomX10_);
    if (vf < (uint32_t)theme_.oscilloW) {
        vf = (uint32_t)theme_.oscilloW;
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

// Frame index -> display column. May be outside [0, w) when off-screen.
int EditorPreenSamp::xForFrame(uint32_t frame) const {
    const uint32_t vf = viewFrames();
    const int64_t rel = (int64_t)frame - (int64_t)viewStart_;
    return (int)((rel * theme_.oscilloW) / (int64_t)vf);
}

// Marker followed by the zoom.
int EditorPreenSamp::viewAnchor() {
    const PreenSampParams* params = (const PreenSampParams*)timbre()->getPatchMemory();
    if (viewAnchor_ == MARKER_LOOP_START && params->loopMode == PREENSAMP_LOOP_ONESHOT) {
        viewAnchor_ = MARKER_START; // it is not shown any more
    }
    return viewAnchor_;
}

uint32_t EditorPreenSamp::markerFrame(int marker) {
    const PreenSampPatch* params = (const PreenSampPatch*)timbre()->getPatchMemory();
    const uint32_t n = sampData(currentTimbre()).frames;
    uint32_t frame = params->pos.start;
    if (marker == MARKER_END) {
        frame = params->pos.end;
    } else if (marker == MARKER_LOOP_START) {
        frame = sampLoopStart(*params);
    }
    // The end can be just after the last frame: keep its line on the screen.
    return frame < n ? frame : (n > 0 ? n - 1 : 0);
}

void EditorPreenSamp::forgetMarkers() {
    for (int m = 0; m < MARKER_COUNT; m++) {
        lastMarkerX_[m] = -1;
    }
}

void EditorPreenSamp::scheduleOverview() {
    overviewPending_ = true;
    overviewDueMs_ = HAL_GetTick() + 80;
}

void EditorPreenSamp::afterViewChange() {
    drawAlgorithm(); // clear + repaint from the previous envelope (preview)
    scheduleOverview();
}

// One sample per pixel: there is nothing more to see beyond.
uint32_t EditorPreenSamp::maxZoomX10() const {
    const uint32_t w = (uint32_t)theme_.oscilloW;
    const uint32_t z = (uint32_t)(((uint64_t)sampData(currentTimbre()).frames * 10u + w - 1) / w);
    return z > 10 ? z : 10;
}

// Zoom step of one detent, from a given zoom up to the next line.
struct ZoomBand {
    uint32_t from;
    uint32_t step;
};

static const ZoomBand& zoomBand(uint32_t zoomX10) {
    static const ZoomBand bands[] = {{10, 1}, {20, 5}, {100, 20}, {1000, 200}, {10000, 2000}, {100000, 20000}};
    int b = (int)(sizeof(bands) / sizeof(bands[0])) - 1;
    while (b > 0 && zoomX10 < bands[b].from) {
        b--;
    }
    return bands[b];
}

// E6: zoom in/out around the anchor marker, which keeps its screen column. Going
// down uses the band just below the current value, so 2.0x steps back to 1.9x and
// 10.0x back to 9.5x instead of skipping over the boundary.
void EditorPreenSamp::applyZoom(int ticks) {
    if (ticks == 0) {
        return;
    }
    const int dir = (ticks > 0) ? 1 : -1;
    const int count = (ticks > 0) ? ticks : -ticks;
    const uint32_t zmax = maxZoomX10();
    uint32_t z = zoomX10_;
    for (int k = 0; k < count; k++) {
        if (dir > 0) {
            z += zoomBand(z).step;
            if (z >= zmax) {
                z = zmax;
                break;
            }
        } else if (z > 10) {
            const ZoomBand& band = zoomBand(z - 1);
            z = z > band.from + band.step ? z - band.step : band.from;
        }
    }
    if (z == zoomX10_) {
        return;
    }

    const uint32_t n = sampData(currentTimbre()).frames;
    const uint32_t anchorFrame = markerFrame(viewAnchor());

    // Preserve the anchor's *fractional* position in the window. Going through
    // an integer screen column and back loses up to a pixel on every detent,
    // which accumulates into a visible drift; one division on the frame domain
    // keeps the column exactly where it was.
    const uint32_t vfOld = viewFrames();
    const uint32_t vsOld = viewStart_;

    zoomX10_ = z;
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

// Fit the view to the frames s..e. The zoom is rounded *down* to an allowed value,
// so the window is typically a little wider than the selection and both markers sit
// inside rather than on the very edges.
void EditorPreenSamp::fitView(uint32_t s, uint32_t e) {
    const uint32_t n = sampData(currentTimbre()).frames;
    const uint32_t sel = (e > s) ? (e - s) : 1;

    // Largest allowed zoom whose window still contains the selection. The +1
    // keeps the end marker strictly inside the window.
    uint32_t zmax = (uint32_t)(((uint64_t)n * 10u) / (uint64_t)(sel + 1u));
    if (zmax < 10) {
        zmax = 10;
    }
    if (zmax >= maxZoomX10()) {
        zoomX10_ = maxZoomX10();
    } else {
        const ZoomBand& band = zoomBand(zmax);
        zoomX10_ = band.from + ((zmax - band.from) / band.step) * band.step;
    }
    viewStart_ = s;
    clampView();
}

// Switch 6 on the Trim page: fit start..end, or loop start..end when the view
// already shows the first one.
void EditorPreenSamp::zoomToSelection() {
    if (sampData(currentTimbre()).frames == 0) {
        return;
    }
    const PreenSampParams* params = (const PreenSampParams*)timbre()->getPatchMemory();
    const uint32_t oldZoom = zoomX10_;
    const uint32_t oldStart = viewStart_;

    viewAnchor_ = MARKER_START;
    fitView(markerFrame(MARKER_START), markerFrame(MARKER_END));
    if (params->loopMode != PREENSAMP_LOOP_ONESHOT && zoomX10_ == oldZoom && viewStart_ == oldStart) {
        fitView(markerFrame(MARKER_LOOP_START), markerFrame(MARKER_END));
        if (zoomX10_ != oldZoom || viewStart_ != oldStart) {
            viewAnchor_ = MARKER_LOOP_START;
        }
    }
    afterViewChange();
}

// Returns true when the window moved (a full redraw is then needed).
bool EditorPreenSamp::followCursor() {
    const uint32_t n = sampData(currentTimbre()).frames;
    const uint32_t vf = viewFrames();
    if (n == 0 || vf >= n) {
        viewStart_ = 0;
        return false;
    }
    const uint32_t pos = markerFrame(viewAnchor());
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
    const int anchor = viewAnchor();
    int x[MARKER_COUNT];
    int width[MARKER_COUNT];

    for (int m = 0; m < MARKER_COUNT; m++) {
        x[m] = xForFrame(markerFrame(m));
        if (x[m] < 0 || x[m] >= w || (m == MARKER_LOOP_START && params->loopMode == PREENSAMP_LOOP_ONESHOT)) {
            x[m] = -1;
        }
        // The anchored marker (the zoom pivot) is drawn 2 px wide.
        width[m] = (m == anchor) ? 2 : 1;
        if (x[m] + width[m] > w) {
            x[m] = w - width[m];
        }
        // Erase the previous marker columns (markers span the full height, so the
        // whole column is cleared, then the stored waveform bar is repainted).
        if (lastMarkerX_[m] >= 0 && (lastMarkerX_[m] != x[m] || lastMarkerW_[m] != width[m])) {
            for (int i = 0; i < lastMarkerW_[m]; i++) {
                eraseMarkerColumn(lastMarkerX_[m] + i);
            }
        }
    }

    // The loop start first: it is under the start marker when both are the same.
    static const uint8_t order[MARKER_COUNT] = {MARKER_LOOP_START, MARKER_START, MARKER_END};
    static const TFT_COLOR colors[MARKER_COUNT] = {COLOR_YELLOW, COLOR_RED, COLOR_GREEN};
    for (int k = 0; k < MARKER_COUNT; k++) {
        const int m = order[k];
        if (x[m] >= 0) {
            tft_->fillArea(theme_.oscilloX + x[m], theme_.oscilloY, width[m], theme_.oscilloH, colors[m]);
        }
        lastMarkerX_[m] = x[m];
        lastMarkerW_[m] = (uint8_t)width[m];
    }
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

    forgetMarkers();
}

void EditorPreenSamp::drawAlgorithm() {
    clearWaveArea();
    forgetMarkers();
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

const TftLogo* EditorPreenSamp::getLogo() const {
#ifdef IMAGE_PREENSAMP
    return &preensampLogo;
#else
    return nullptr;
#endif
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
    // Sample, Env and Trim pages: switch 6 is an action, not a page selector. It is drawn
    // as a green-bordered black button.
    if (page == &sampLoadButton && button == BUTTON_SWITCH_6) {
        tft_->drawSimpleBorderButton("Find", 270, 29, (uint8_t)button, COLOR_GRAY, COLOR_GREEN);
        return;
    }
    if (page == &sampEnvButton && button == BUTTON_SWITCH_6) {
        tft_->drawSimpleBorderButton("Norm", 270, 29, (uint8_t)button, COLOR_GRAY, COLOR_GREEN);
        return;
    }
    if (page == &sampTrimButton && button == BUTTON_SWITCH_6) {
        tft_->drawSimpleBorderButton(buttonStateRef(BUTTONID_ENGINE_PAGE_3) == 0 ? "Fit" : "Snap", 270, 29, (uint8_t)button, COLOR_GRAY, COLOR_GREEN);
        return;
    }
    // Record page: switch 1 is the record disc, switch 2 appears as Cancel only
    // while a take is running. The other slots are empty: the Name page must not
    // be reachable from here.
    if (page == &sampRecordButton) {
        if (button == BUTTON_SWITCH_1) {
            static const char recordGlyph[] = {(char)PREENSAMP_GLYPH_RECORD, 0};
            tft_->drawSimpleBorderButton(recordGlyph, 270, 29, (uint8_t)button, COLOR_RED, COLOR_GREEN);
        } else if (button == BUTTON_SWITCH_2 && sampRecorderActive()) {
            tft_->drawSimpleBorderButton("Cancel", 270, 29, (uint8_t)button, COLOR_WHITE, COLOR_GREEN);
        } else {
            tft_->drawButton("", 270, 29, button, 0, 0, theme_.buttonBackgroundInactive, theme_.buttonText,
                             theme_.buttonTextInactive, theme_.buttonIndicatorActive, theme_.buttonIndicatorInactive);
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
        static const char* const names[] = {"Sample", "Zoom", "Source", "Bars", "Chan"};
        name = names[slot.id];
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

static void formatModValue(char* buf, const PreenSampModParams& mod, int id) {
    static const char* const shapes[PREENSAMP_LFO_SHAPE_COUNT] = {"Sin", "Tri", "Saw", "Square", "Rand"};
    static const char* const divisions[PREENSAMP_LFO_DIV_COUNT] = {"4 Bar", "2 Bar", "1 Bar", "1/2",   "1/4",  "1/4T",
                                                                   "1/8",   "1/8T",  "1/16",  "1/16T", "1/32"};
    static const char* const dests[PREENSAMP_DEST_COUNT] = {"Param1", "Param2", "Mix"};
    const int value = sampModGet(mod, id);
    int n = 0;
    switch (id) {
    case PREENSAMP_PARAM_ENV2_DEST:
    case PREENSAMP_PARAM_LFO_DEST:
        n = appendLiteral(buf, n, dests[value]);
        break;
    case PREENSAMP_PARAM_LFO_SHAPE:
        n = appendLiteral(buf, n, shapes[value]);
        break;
    case PREENSAMP_PARAM_LFO_SYNC:
    case PREENSAMP_PARAM_LFO_RESTART:
        n = appendLiteral(buf, n, value ? "On" : "Off");
        break;
    case PREENSAMP_PARAM_LFO_SPEED:
        if (mod.lfoSync) {
            n = appendLiteral(buf, n, divisions[sampLfoDivision(value)]);
        } else {
            // Hz: "0.05" .. "20.00"
            const uint32_t centiHz = (uint32_t)(sampLfoHz(value) * 100.0f + 0.5f);
            n = appendDec(buf, n, centiHz / 100u);
            buf[n++] = '.';
            buf[n++] = (char)('0' + (centiHz / 10u) % 10u);
            buf[n++] = (char)('0' + centiHz % 10u);
        }
        break;
    default:
        if (value < 0) {
            buf[n++] = '-';
        }
        n = appendDec(buf, n, (uint32_t)(value < 0 ? -value : value));
        break;
    }
    buf[n] = 0;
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
        // View zoom: "1.0x" .. "9.5x", then "10x" .. "9999x", then "10kx" .. to
        // stay in 5 characters.
        char buf[8];
        int n = 0;
        if (zoomX10_ >= 100000) {
            n = appendDec(buf, n, zoomX10_ / 10000);
            buf[n++] = 'k';
        } else if (zoomX10_ >= 100) {
            n = appendDec(buf, n, zoomX10_ / 10);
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

    if (slot.kind == EditorSlotKind::Action && slot.id == PREENSAMP_ACTION_SOURCE) {
        const int source = sampRecorderSource();
        char buf[8] = "USB";
        if (source == RECORD_INPUT_SOURCE_MIX) {
            appendLiteral(buf, 0, "Mix");
        } else if (source != RECORD_INPUT_SOURCE_USB) {
            const int n = appendLiteral(buf, 0, "Inst ");
            buf[n] = (char)('0' + source);
            buf[n + 1] = 0;
        }
        printFixed(tft_, buf, 7);
        return;
    }

    if (slot.kind == EditorSlotKind::Action && slot.id == PREENSAMP_ACTION_CHANNELS) {
        printFixed(tft_, sampRecorderStereo() ? "Ster" : "Mono", 5);
        return;
    }

    if (slot.kind == EditorSlotKind::Action && slot.id == PREENSAMP_ACTION_BARS) {
        char buf[4] = "Off";
        const int bars = sampRecorderBars();
        if (bars != 0) {
            buf[0] = (char)('0' + bars);
            buf[1] = 0;
        }
        printFixed(tft_, buf, 7);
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

    if (sampIsModParam(slot.id)) {
        const PreenSampModParams& mod = ((const PreenSampPatch*)timbre()->getPatchMemory())->mod;
        char buf[8];
        formatModValue(buf, mod, slot.id);
        // The third column is 5 characters wide.
        printFixed(tft_, buf, (encoder % 3 == 2) ? 5 : 7);
        return;
    }

    const PreenSampParams* params = (const PreenSampParams*)timbre()->getPatchMemory();
    if (slot.id == 4) {
        printFixed(tft_, params->loopMode == PREENSAMP_LOOP_FORWARD ? "On" : "Off", 5);
        return;
    }
    // The third column is 5 characters wide.
    const int width = (encoder % 3 == 2) ? 5 : 7;
    if ((slot.id == 7 || slot.id == PREENSAMP_PARAM_LOOP_START) && params->loopMode == PREENSAMP_LOOP_ONESHOT) {
        printFixed(tft_, "-", width); // no loop
        return;
    }
    if (slot.id == 7) {
        const uint32_t rate = sampData(currentTimbre()).sampleRate;
        if (params->xfade == PREENSAMP_XFADE_OFF || rate == 0) {
            printFixed(tft_, "Off", width);
            return;
        }
        char buf[14];
        int n = appendDec(buf, 0, (sampXfadeFrames(params->xfade) * 1000u + rate / 2) / rate);
        n = appendLiteral(buf, n, " ms");
        buf[n] = 0;
        printFixed(tft_, buf, width);
        return;
    }
    if (slot.id == PREENSAMP_PARAM_GAIN) {
        // dB: "Off", "-40.0" .. "+40.0"
        const int gain = ((const PreenSampPatch*)params)->tuning.gain;
        char buf[8];
        int n = 0;
        if (gain <= PREENSAMP_GAIN_OFF) {
            n = appendLiteral(buf, n, "Off");
        } else {
            const uint32_t tenths = (uint32_t)(gain < 0 ? -gain : gain);
            if (gain != 0) {
                buf[n++] = gain < 0 ? '-' : '+';
            }
            n = appendDec(buf, n, tenths / 10u);
            buf[n++] = '.';
            buf[n++] = (char)('0' + tenths % 10u);
        }
        buf[n] = 0;
        printFixed(tft_, buf, width);
        return;
    }
    if (slot.id == PREENSAMP_PARAM_STEREO) {
        const bool stereo = ((const PreenSampPatch*)params)->tuning.stereo != 0;
        printFixed(tft_, sampData(currentTimbre()).channels != 2 ? "-" : (stereo ? "On" : "Off"), width);
        return;
    }
    if (slot.id == PREENSAMP_PARAM_FINE) {
        const int fine = ((const PreenSampPatch*)params)->tuning.fine;
        char buf[8];
        int n = 0;
        if (fine != 0) {
            buf[n++] = fine < 0 ? '-' : '+';
        }
        n = appendDec(buf, n, (uint32_t)(fine < 0 ? -fine : fine));
        buf[n] = 0;
        printFixed(tft_, buf, width);
        return;
    }
    if (slot.id == 0) {
        char buf[5];
        formatNote(buf, params->rootNote);
        printFixed(tft_, buf, width);
        return;
    }
    int value = 0;
    if (slot.id == 2) {
        value = params->attack;
    } else if (slot.id == 3) {
        value = params->release;
    } else if (slot.id == 5) {
        value = (int)markerFrame(MARKER_START); // sample position
    } else if (slot.id == 6) {
        value = (int)((const PreenSampPatch*)params)->pos.end; // sample position
    } else if (slot.id == PREENSAMP_PARAM_LOOP_START) {
        value = (int)markerFrame(MARKER_LOOP_START); // sample position
    }
    tft_->print(value);
    int digits = 1;
    int v = value;
    while (v >= 10) {
        v /= 10;
        digits++;
    }
    for (int i = digits; i < width; i++) {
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
    cancelNormalize();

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

    if (slot.kind == EditorSlotKind::Action && slot.id == PREENSAMP_ACTION_BARS) {
        const int bars = sampRecorderBars();
        const int next = ticks > 0 ? (bars == 0 ? 1 : bars * 2) : bars / 2;
        sampRecorderSetBars(next > 8 ? 8 : next);
        displayParamValue(encoder);
        return;
    }

    if (slot.kind == EditorSlotKind::Action && slot.id == PREENSAMP_ACTION_CHANNELS) {
        sampRecorderSetStereo(ticks > 0);
        displayParamValue(encoder);
        return;
    }

    if (slot.kind == EditorSlotKind::Action && slot.id == PREENSAMP_ACTION_SOURCE) {
        // PreenSamp is silent on this page: skip the instruments that use it.
        const int step = ticks > 0 ? 1 : -1;
        int source = sampRecorderSource() + step;
        while (source > RECORD_INPUT_SOURCE_USB && source < RECORD_INPUT_SOURCE_MIX && !isRecordSource(source)) {
            source += step;
        }
        if (source >= RECORD_INPUT_SOURCE_USB && source <= RECORD_INPUT_SOURCE_MIX) {
            sampRecorderSetSource(source);
            displayParamValue(encoder);
        }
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
        // Skip the files that cannot be read; back to the previous one if none can.
        const int step = cur < previous ? -1 : 1;
        bool loaded = sampLoadSample(currentTimbre(), cur);
        while (!loaded && cur + step >= 0 && cur + step < count) {
            cur += step;
            loaded = sampLoadSample(currentTimbre(), cur);
        }
        if (!loaded) {
            if (previous >= 0 && sampLoadSample(currentTimbre(), previous)) {
                // The markers are kept: preload again from the start marker.
                sampMarkPreloadDirty(currentTimbre(), markerFrame(MARKER_START), HAL_GetTick());
            }
            return;
        }
        if (cur != previous) {
            // New sample: reset the markers to the full file.
            const PreenSampPatch* params = (const PreenSampPatch*)timbre()->getPatchMemory();
            if (params->pos.loopStart != 0) {
                synthState_->propagateNewEngineParamValue(currentTimbre(), PREENSAMP_PARAM_LOOP_START, 0,
                                                          (float)params->pos.loopStart, 0.0f);
            }
            if (params->pos.start != 0) {
                synthState_->propagateNewEngineParamValue(currentTimbre(), 5, 0, (float)params->pos.start, 0.0f);
            }
            synthState_->propagateNewEngineParamValue(currentTimbre(), 6, 0, (float)params->pos.end,
                                                      (float)sampData(currentTimbre()).frames);
            if (params->tuning.fine != 0) {
                synthState_->propagateNewEngineParamValue(currentTimbre(), PREENSAMP_PARAM_FINE, 0,
                                                          (float)params->tuning.fine, 0.0f);
            }
            if (params->tuning.gain != 0) {
                synthState_->propagateNewEngineParamValue(currentTimbre(), PREENSAMP_PARAM_GAIN, 0,
                                                          (float)params->tuning.gain, 0.0f);
            }
            // On when there is enough place for it, see PreenSampEngine.
            synthState_->propagateNewEngineParamValue(currentTimbre(), PREENSAMP_PARAM_STEREO, 0,
                                                      (float)params->tuning.stereo,
                                                      sampData(currentTimbre()).channels == 2 ? 1.0f : 0.0f);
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

    if (sampIsModParam(slot.id)) {
        const PreenSampModParams& mod = ((const PreenSampPatch*)timbre()->getPatchMemory())->mod;
        const int before = sampModGet(mod, slot.id);
        int after = before + ticks;
        if (slot.id == PREENSAMP_PARAM_LFO_SPEED && mod.lfoSync) {
            // One detent per note division.
            int division = sampLfoDivision(before) + ticks;
            if (division < 0) {
                division = 0;
            } else if (division >= PREENSAMP_LFO_DIV_COUNT) {
                division = PREENSAMP_LFO_DIV_COUNT - 1;
            }
            after = sampLfoSpeedForDivision(division);
        }
        if (after < sampModMin(slot.id)) {
            after = sampModMin(slot.id);
        } else if (after > sampModMax(slot.id)) {
            after = sampModMax(slot.id);
        }
        if (after != before) {
            synthState_->propagateNewEngineParamValue(currentTimbre(), slot.id, slot.context, (float)before, (float)after);
        }
        return;
    }

    const PreenSampParams* params = (const PreenSampParams*)timbre()->getPatchMemory();
    if ((slot.id == 7 || slot.id == PREENSAMP_PARAM_LOOP_START) && params->loopMode == PREENSAMP_LOOP_ONESHOT) {
        return;
    }
    const PreenSampPatch* patch = (const PreenSampPatch*)params;
    if (slot.id == PREENSAMP_PARAM_STEREO) {
        const int before = patch->tuning.stereo;
        const int after = ticks > 0 ? 1 : 0;
        if (sampData(currentTimbre()).channels != 2 || after == before) {
            return;
        }
        synthState_->propagateNewEngineParamValue(currentTimbre(), slot.id, slot.context, (float)before, (float)after);
        if (patch->tuning.stereo != after) {
            showMessage("1 voice left");
        }
        return;
    }
    const uint32_t frames = sampData(currentTimbre()).frames;
    int marker = -1;
    int oldValue = 0;
    int minValue = 0;
    int maxValue = 127;
    if (slot.id == 0) {
        oldValue = params->rootNote;
        maxValue = 127;
    } else if (slot.id == PREENSAMP_PARAM_FINE) {
        oldValue = patch->tuning.fine;
        minValue = -PREENSAMP_FINE_MAX;
        maxValue = PREENSAMP_FINE_MAX;
    } else if (slot.id == PREENSAMP_PARAM_GAIN) {
        oldValue = patch->tuning.gain;
        minValue = PREENSAMP_GAIN_OFF;
        maxValue = PREENSAMP_GAIN_MAX;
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
        // From the shortest to the longest.
        static const uint8_t kOrder[PREENSAMP_XFADE_COUNT] = {PREENSAMP_XFADE_OFF, PREENSAMP_XFADE_128, PREENSAMP_XFADE_256,
                                                              PREENSAMP_XFADE_512, PREENSAMP_XFADE_1024};
        int rank = 0;
        while (rank < PREENSAMP_XFADE_COUNT - 1 && kOrder[rank] != params->xfade) {
            rank++;
        }
        rank += ticks;
        rank = rank < 0 ? 0 : (rank < PREENSAMP_XFADE_COUNT ? rank : PREENSAMP_XFADE_COUNT - 1);
        if (kOrder[rank] != params->xfade) {
            synthState_->propagateNewEngineParamValue(currentTimbre(), slot.id, slot.context, (float)params->xfade,
                                                      (float)kOrder[rank]);
        }
        return;
    } else if (slot.id == 5) {
        marker = MARKER_START;
        oldValue = (int)patch->pos.start;
        maxValue = (int)frames - 1; // keep start < end
    } else if (slot.id == 6) {
        marker = MARKER_END;
        oldValue = (int)patch->pos.end;
        minValue = 1; // end must stay after start
        maxValue = (int)frames;
    } else if (slot.id == PREENSAMP_PARAM_LOOP_START) {
        marker = MARKER_LOOP_START;
        oldValue = (int)sampLoopStart(*patch);
        minValue = (int)patch->pos.start;
        maxValue = (int)patch->pos.end - 1;
    } else {
        return;
    }

    // Moving a marker: one detent covers one pixel of the visible window, so
    // the resolution follows the zoom, down to one frame.
    int step = 1;
    if (marker >= 0) {
        if (frames == 0) {
            return;
        }
        step = (int)(viewFrames() / (uint32_t)theme_.oscilloW);
        if (step < 1) {
            step = 1;
        }
    }

    int newValue = oldValue + ticks * step;
    if (slot.id == PREENSAMP_PARAM_GAIN) {
        // Norm gives tenths of dB: back on the steps of 0.5 dB.
        const int fromOff = oldValue - PREENSAMP_GAIN_OFF + (ticks < 0 ? PREENSAMP_GAIN_STEP - 1 : 0);
        newValue = PREENSAMP_GAIN_OFF + (fromOff / PREENSAMP_GAIN_STEP + ticks) * PREENSAMP_GAIN_STEP;
    }
    if (newValue > maxValue) {
        newValue = maxValue;
    }
    if (newValue < minValue) {
        newValue = minValue;
    }
    if (newValue != oldValue) {
        synthState_->propagateNewEngineParamValue(currentTimbre(), slot.id, slot.context, (float)oldValue, (float)newValue);
        // Move the markers; the window scrolls only once the moving
        // cursor leaves it, and then re-centres on that cursor.
        if (marker >= 0) {
            showMovedMarker(marker);
        } else if (slot.id == 4) {
            drawMarkers(); // shows or hides the loop start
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
        } else if (paramId == PREENSAMP_PARAM_LFO_SYNC && slot.kind == EditorSlotKind::Param &&
                   slot.id == PREENSAMP_PARAM_LFO_SPEED) {
            displayParamValue(e); // Hz <-> note division
        } else if (slot.kind == EditorSlotKind::Param &&
                   ((slot.id == PREENSAMP_PARAM_LOOP_START && (paramId == 4 || paramId == 5 || paramId == 6)) ||
                    (slot.id == 7 && paramId == 4))) {
            displayParamValue(e); // "-" without a loop; start and end can push the loop start
        }
    }
}

// Sets the root note and the fine tuning from the sound: the loop if there is one,
// else what is between the markers. When that is already done, one octave higher: many
// sounds play an octave below their key.
void EditorPreenSamp::findRoot() {
    const int t = currentTimbre();
    if (timbre()->getEngineMaxVoices() == 0) {
        return;
    }
    const PreenSampPatch* patch = (const PreenSampPatch*)timbre()->getPatchMemory();
    const bool loop = patch->loopMode == PREENSAMP_LOOP_FORWARD;
    int note = 0;
    int cents = 0;
    if (!sampFindRoot(t, loop ? sampLoopStart(*patch) : patch->pos.start, patch->pos.end, note, cents)) {
        showMessage("No pitch");
        return;
    }
    if (note + 12 <= 127) {
        const bool found = patch->rootNote == note && patch->tuning.fine == cents;
        if (found) {
            note += 12;
        }
        showMessage(found ? "Again: -1 oct" : "Again: +1 oct");
    }
    synthState_->propagateNewEngineParamValue(t, 0, 0, (float)patch->rootNote, (float)note);
    synthState_->propagateNewEngineParamValue(t, PREENSAMP_PARAM_FINE, 0, (float)patch->tuning.fine, (float)cents);
}

// Sets the gain so that the loudest point between the markers is at full scale. When
// that is already done, back to 0 dB. While it searches, cancels.
void EditorPreenSamp::normalize() {
    if (peakSearch_.running) {
        cancelNormalize();
        return;
    }
    const int t = currentTimbre();
    const PreenSampPatch* patch = (const PreenSampPatch*)timbre()->getPatchMemory();
    const PreenSampSample& s = sampData(t);
    if (timbre()->getEngineMaxVoices() == 0 || !s.loaded || patch->pos.end <= patch->pos.start ||
        patch->pos.start >= s.frames) {
        return;
    }
    const bool stereo = patch->tuning.stereo != 0 && s.channels == 2;
    const bool sameSelection = peakSearch_.peak > 0 && peakSearch_.sample == t && !peakSearch_.failed &&
                               peakSearch_.generation == sampLoadGeneration(t) &&
                               peakSearch_.start == patch->pos.start && peakSearch_.end == patch->pos.end &&
                               peakSearch_.stereo == stereo;
    if (sameSelection) {
        const int gain = sampGainForPeak(peakSearch_.peak);
        setGain(patch->tuning.gain == gain ? 0 : gain);
        return;
    }
    sampPeakSearchStart(peakSearch_, t, patch->pos.start, patch->pos.end, stereo);
}

void EditorPreenSamp::showMovedMarker(int marker) {
    viewAnchor_ = (uint8_t)marker;
    if (followCursor()) {
        afterViewChange();
    } else {
        drawMarkers();
    }
}

// Moves the loop start to the nearby frame that follows the end best. Pressed again,
// puts it back.
void EditorPreenSamp::snapLoopStart() {
    const int t = currentTimbre();
    if (timbre()->getEngineMaxVoices() == 0) {
        return;
    }
    const PreenSampPatch* patch = (const PreenSampPatch*)timbre()->getPatchMemory();
    if (patch->loopMode == PREENSAMP_LOOP_ONESHOT) {
        showMessage("Loop is off");
        return;
    }
    const uint32_t from = sampLoopStart(*patch);
    const uint16_t generation = sampLoadGeneration(t);
    uint32_t to = from;
    if (snapTimbre_ == t && snapTo_ == from && snapEnd_ == patch->pos.end && snapGeneration_ == generation) {
        to = snapFrom_;
        snapTimbre_ = -1;
    } else if (!sampFindLoopStart(t, patch->pos.start, from, patch->pos.end, to)) {
        showMessage("No match");
        return;
    } else if (to == from) {
        showMessage("Best place");
        return;
    } else {
        snapTimbre_ = (int8_t)t;
        snapFrom_ = from;
        snapTo_ = to;
        snapEnd_ = patch->pos.end;
        snapGeneration_ = generation;
    }
    synthState_->propagateNewEngineParamValue(t, PREENSAMP_PARAM_LOOP_START, 0, (float)from, (float)to);
    showMovedMarker(MARKER_LOOP_START);
}

void EditorPreenSamp::cancelNormalize() {
    if (peakSearch_.running) {
        peakSearch_.running = false;
        peakSearch_.failed = true;
        messageTicks_ = 0;
    }
}

void EditorPreenSamp::setGain(int gain) {
    const PreenSampPatch* patch = (const PreenSampPatch*)timbre()->getPatchMemory();
    synthState_->propagateNewEngineParamValue(currentTimbre(), PREENSAMP_PARAM_GAIN, 0, (float)patch->tuning.gain,
                                              (float)gain);
}

void EditorPreenSamp::normalizeTask() {
    if (!peakSearch_.running) {
        return;
    }
    if (peakSearch_.sample != currentTimbre() || synthState_->fullState_.mainPage != 0 ||
        currentPage() != &sampEnvButton) {
        cancelNormalize();
        return;
    }
    sampPeakSearchTask(peakSearch_);
    if (peakSearch_.running) {
        return;
    }
    messageTicks_ = 0;
    if (peakSearch_.failed) {
        showMessage("Read error");
    } else if (peakSearch_.peak == 0) {
        showMessage("Silence");
    } else {
        setGain(sampGainForPeak(peakSearch_.peak));
    }
}

// Shown for 2 seconds in place of the SD load.
void EditorPreenSamp::showMessage(const char* text) {
    char buf[23];
    int n = appendLiteral(buf, 0, text);
    padStatus(buf, n, 13);
    tft_->setCursorInPixel(60, getStatusMessagePosY());
    tft_->setCharBackgroundColor(getTheme().backgroundColor);
    tft_->setCharColor(COLOR_YELLOW);
    tft_->printSmallChars(buf);
    messageTicks_ = 8;
    lastStatusValue_ = -1;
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
                // Save leaves the Name page for Sound, whatever commitRename()
                // decided (renamed, unchanged, or nothing to rename).
                commitRename();
                goToSoundPage();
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
                    openNamePage();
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

    // Sample page: switch 6 finds the root note.
    if (page == &sampLoadButton && button == BUTTON_SWITCH_6) {
        findRoot();
        return;
    }

    // Env page: switch 6 sets the gain from the loudest point.
    if (page == &sampEnvButton && button == BUTTON_SWITCH_6) {
        normalize();
        return;
    }

    // Trim page: switch 6 fits the view to the start/end selection. Loop page: it moves
    // the loop start to the best place.
    if (page == &sampTrimButton && button == BUTTON_SWITCH_6) {
        if (buttonStateRef(BUTTONID_ENGINE_PAGE_3) == 0) {
            zoomToSelection();
        } else {
            snapLoopStart();
        }
        return;
    }

    if (editMenu == &sampMenu && button == BUTTON_SWITCH_5) {
        fullState->mainPage = PREENSAMP_PAGE_ARP_FX;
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
                // The take ended by itself.
                if (st == PREENSAMP_REC_IDLE && sampRecorderTakeKept()) {
                    openNamePage();
                }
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
    if (peakSearch_.running) {
        char buf[16];
        int n = appendLiteral(buf, 0, "Norm: ");
        const uint32_t done = peakSearch_.next - peakSearch_.start;
        n = appendDec(buf, n, (uint32_t)((uint64_t)done * 100u / (peakSearch_.end - peakSearch_.start)));
        buf[n++] = '%';
        buf[n] = 0;
        showMessage(buf);
        sampLoadReset();
        return;
    }
    if (messageTicks_ > 0) {
        messageTicks_--;
        sampLoadReset();
        return;
    }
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
        padStatus(buf, n, 13); // "SD Load: 100%"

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

    // Page key: editPage_ 0/1 exists in both menus (Sound: Sample/Trim, Record:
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
    if (onRecordMainPage()) {
        drawRecordStatus();
        if (editPage_ == 0) {
            drawRecordFile();
            prepareRecordMonitor();
        }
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

// Displays a value again if the page shows it.
void EditorPreenSamp::refreshSlot(EditorSlotKind kind, int id) {
    for (int e = 0; e < NUMBER_OF_ENCODERS; e++) {
        const EditorSlot slot = slotForEncoder(e);
        if (slot.kind == kind && (int)slot.id == id) {
            displayParamValue(e);
        }
    }
}

void EditorPreenSamp::mainLoopTask() {
    normalizeTask();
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
        updateRecordMonitor();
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
        clampView();
        if (zoomX10_ > 10) {
            scheduleOverview(); // the new overview is the whole sample
        }
        // Refresh the browser name field, but only when encoder 0 is the
        // sample browser (i.e. the sample main page is showing).
        if (slotForEncoder(0).kind == EditorSlotKind::Action) {
            displayParamValue(0);
        }
        refreshSlot(EditorSlotKind::Param, PREENSAMP_PARAM_STEREO);
    }
    const uint8_t voices = synthState_->mixerState_.instrumentState_[currentTimbre()].numberOfVoices;
    if (voices != lastVoices_) {
        lastVoices_ = voices;
        refreshSlot(EditorSlotKind::MixerValue, MIXER_VALUE_NUMBER_OF_VOICES);
    }

    // Build the waveform overview lazily and paint it in small steps so the UI
    // never stalls. Skip while the TFT action ring is busy.
    if (tft_->getNumberOfPendingActions() >= 100) {
        return;
    }

    if (waveformDirty_) {
        if (recordScopeShown_) {
            // It is wider than the waveform and covers the level meter.
            recordScopeShown_ = false;
            tft_->fillArea(REC_SCOPE_X, theme_.oscilloY, REC_SCOPE_W, theme_.oscilloH, theme_.backgroundColor);
            forceCompRedraw(currentTimbre());
        }
        clearWaveArea();
        waveformDirty_ = false;
        forgetMarkers();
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
            // The scale is only known now: remove what was drawn with the previous one.
            clearWaveArea();
            forgetMarkers();
            drawWaveform();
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
    if (cur[0] == 0 || !sampIsTake(currentTimbre())) {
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

// From the Record page, after a take.
void EditorPreenSamp::openNamePage() {
    leaveSamplerPages();
    setEditPageSelected(1, 1);
    editPage_ = 1;
    enterNamePage();
}

void EditorPreenSamp::enterRecordPage() {
    lastRecState_ = sampRecorderState();
    recordPageActive_ = true;
    lastStatusValue_ = -1;    // paint the status lines once on the fresh page
    // Silence playback while the page is open, but do not start anything: the
    // take begins when the Record action button is pressed.
    sampEnterSamplerMode();
    if (!isRecordSource(sampRecorderSource())) {
        sampRecorderSetSource(RECORD_INPUT_SOURCE_USB);
    }
    sampRecorderMonitor(true);
    recordScopeShown_ = true;
    recordScopeX_ = 0;
    tft_->fillArea(REC_SCOPE_X, theme_.oscilloY, REC_SCOPE_W, theme_.oscilloH, COLOR_BLACK);
    forgetMarkers();
}

void EditorPreenSamp::leaveSamplerPages() {
    if (nameEditor_.isActive()) {
        nameEditor_.cancel();
    }
    namePageActive_ = false;
    if (recordPageActive_) {
        sampRecorderShutdown();
        sampRecorderMonitor(false);
        sampExitSamplerMode();
        recordPageActive_ = false;
        waveformDirty_ = true;
    }
}

// Tear the name editor down. The caller then picks the destination page
// (goToSoundPage() after Save, goBackToRecordPage() after Cancel).
void EditorPreenSamp::leaveNamePage() {
    nameEditor_.cancel();
    namePageActive_ = false;
    waveformDirty_ = true;
    lastLoadGen_ = sampLoadGeneration(currentTimbre());
}

// Leave the Record main page for Sound, on the sample browser: the take that was
// just kept is the one selected there, so the user lands where it is used.
void EditorPreenSamp::goToSoundPage() {
    setEditPageSelected(0, 0);   // Sound opens on its Sample sub-page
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

    // Only the take just recorded can be renamed, never another sample.
    const char* current = sampLoadedSampleName(currentTimbre());
    if (current[0] == 0 || !sampIsTake(currentTimbre())) {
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
        sampLoadSampleByName(currentTimbre(), newBase);
    } else {
        sampLoadSampleByName(currentTimbre(), oldPath + strlen("0:/samples/"));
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
    // Never delete anything but the take just recorded.
    if (current[0] != 0 && sampIsTake(currentTimbre())) {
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

// An instrument that uses PreenSamp makes no sound while the page is open.
bool EditorPreenSamp::isRecordSource(int source) const {
    return source == RECORD_INPUT_SOURCE_USB || source == RECORD_INPUT_SOURCE_MIX ||
           synthState_->mixerState_.instrumentState_[source - 1].engine != SYNTH_ENGINE_PREENSAMP;
}

bool EditorPreenSamp::getMeterGeometry(int timbre, Rect& rect) {
    // The Record page has its own meter, of the source.
    if (onRecordMainPage() && editPage_ == 0) {
        return false;
    }
    return EditorEngine::getMeterGeometry(timbre, rect);
}

// Name of the take, or of the next one, without its extension: right of the page name.
void EditorPreenSamp::drawRecordFile() {
    char base[9];
    const char* name = sampRecorderNextName();
    int k = 0;
    while (k < 8 && name[k] != 0 && name[k] != '.') {
        base[k] = name[k];
        k++;
    }
    base[k] = 0;
    const EditorTheme& theme = getTheme();
    tft_->setCursorInPixel(REC_FILE_X, theme.paramY);
    tft_->setCharBackgroundColor(theme.pageLabelBackground != COLOR_NONE ? theme.pageLabelBackground : theme.backgroundColor);
    tft_->setCharColor(theme.pageLabelColor);
    tft_->print(base);
}

// Fixed parts of the meter, after the page was cleared.
void EditorPreenSamp::prepareRecordMonitor() {
    tft_->setCharBackgroundColor(getTheme().backgroundColor);
    tft_->setCharColor(getTheme().paramNameColor);
    setRowCursor(3, false);
    tft_->print("Level");
    lastMeterPixels_ = -1;
    lastPeakText_ = PEAK_TEXT_NONE;
}

// Meter and incoming waveform of the source, 25 times per second.
void EditorPreenSamp::updateRecordMonitor() {
    const uint32_t now = HAL_GetTick();
    if (now - lastMonitorMs_ < 40u || tft_->getNumberOfPendingActions() > 0 || !onRecordMainPage() || editPage_ != 0 ||
        synthState_->fullState_.synthMode != SYNTH_MODE_EDITOR) {
        return;
    }
    lastMonitorMs_ = now;

    const float peak = (float)sampRecorderPeak() * (1.0f / 32767.0f);

    // The bar falls slowly, the number stays one second on the loudest peak.
    meterLevel_ = peak > meterLevel_ * 0.85f ? peak : meterLevel_ * 0.85f;
    const float db = meterLevel_ > 0.001f ? 20.0f * log10f(meterLevel_) : -(float)METER_DB_RANGE;
    const int pixels = (int)((db + (float)METER_DB_RANGE) * (float)REC_METER_W / (float)METER_DB_RANGE);
    if (pixels != lastMeterPixels_) {
        lastMeterPixels_ = pixels;
        const MeterColors colors = {COLOR_GREEN, COLOR_YELLOW, COLOR_RED};
        tft_->drawLevelMetter(REC_METER_X, REC_METER_Y, REC_METER_W, REC_METER_H, colors, db, false, 0.0f, 0.0f,
                              false);
    }

    if (peak >= heldPeak_ || now - heldPeakMs_ > 1000u) {
        heldPeak_ = peak;
        heldPeakMs_ = now;
    }
    const int text = heldPeak_ >= 1.0f ? PEAK_TEXT_CLIP : (heldPeak_ > 0.001f ? (int)lrintf(20.0f * log10f(heldPeak_)) : PEAK_TEXT_SILENCE);
    if (text != lastPeakText_) {
        lastPeakText_ = text;
        char buf[8];
        int n = 0;
        if (text == PEAK_TEXT_CLIP) {
            n = appendLiteral(buf, n, "CLIP");
        } else if (text == PEAK_TEXT_SILENCE) {
            n = appendLiteral(buf, n, "-- dB");
        } else {
            if (text < 0) {
                buf[n++] = '-';
            }
            n = appendDec(buf, n, (uint32_t)-text);
            n = appendLiteral(buf, n, " dB");
        }
        buf[n] = 0;
        tft_->setCharBackgroundColor(getTheme().backgroundColor);
        tft_->setCharColor(text == PEAK_TEXT_CLIP ? COLOR_RED : getTheme().paramNameColor);
        setRowCursor(4, false);
        printFixed(tft_, buf, 7);
    }

    // One column, then a red line that shows where the drawing is. Square root:
    // the quiet sounds stay visible.
    const int half = theme_.oscilloH / 2 - 1;
    const int height = (int)(sqrtf(peak) * (float)half);
    const uint8_t x = (uint8_t)(REC_SCOPE_X + recordScopeX_);
    tft_->fillArea(x, theme_.oscilloY, 1, theme_.oscilloH, COLOR_BLACK);
    tft_->fillArea(x, theme_.oscilloY + half - height, 1, 2 * height + 1,
                   sampRecorderState() == PREENSAMP_REC_RECORDING ? COLOR_RED : COLOR_GRAY);
    recordScopeX_ = (uint8_t)((recordScopeX_ + 1) % REC_SCOPE_W);
    // The next column erases the first pixel of the line, the next line covers the
    // second one.
    tft_->fillArea((uint8_t)(REC_SCOPE_X + recordScopeX_), theme_.oscilloY, recordScopeX_ + 1 < REC_SCOPE_W ? 2 : 1,
                   theme_.oscilloH, COLOR_RED);
}

void EditorPreenSamp::drawRecordStatus() {
    const PreenSampRecorderState st = sampRecorderState();
    const uint32_t drops = sampRecorderDropped();
    // Line 1: state and duration. Folding the state and the drop count into the
    // key makes every change repaint, including transitions where `secs` has not
    // moved (WAITING -> REC 0:00, REC -> STOP, REC -> SD ERR). `secs` stays
    // below 3600: a take is at most ~524 s.
    uint32_t secs = 0;
    if (st == PREENSAMP_REC_RECORDING) {
        secs = sampRecorderFrames() / PREENSAMP_REC_SAMPLE_RATE;
    }
    const bool noUsb = sampRecorderNoUsb();
    const int statusKey = (int)(secs + (uint32_t)st * 3600u + (noUsb ? 1800u : 0u) + drops * 14400u);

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
            n = appendLiteral(line, n, noUsb ? "WAIT USB" : (sampRecorderBars() != 0 ? "WAIT BAR" : "WAITING"));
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
