/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "EditorRompler.h"

#include <string.h>

// Set to 1 to draw the sample waveform. Currently disabled to test whether the
// overview builder (which reads the SD file) interferes with streaming.
#define ROMPLER_WAVEFORM_ENABLED 1

#include "RomplerParams.h"
#include "RomplerSample.h"
#include "ScreenEditor.h"
#include "SynthState.h"
#include "Timbre.h"

static const char* const romplerInfoLines[] = {
    "4 voices polyphony",
    "",
    "Stream your samples direct",
    "from the SD card, monitor",
    "the SD pressure indicator.",
    "",
    "Use preferably",
    "32KHz/16bits/PCM",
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
// "Load": sample browser (E1) + Root note (E4). The browser gets the whole
// first row so the full sample name can be shown.
static const struct EditorPageState romplerLoadState = {
    "Load",
    { { EditorSlotKind::Action, 0, 0 }, BUTTON_EMPTY(), BUTTON_SIMPLE_PARAM(0, 0),
        BUTTON_EMPTY(), BUTTON_EMPTY(), BUTTON_EMPTY() }
};

// "Env": amplitude envelope.
static const struct EditorPageState romplerEnvState = {
    "Env",
    { BUTTON_SIMPLE_PARAM(2, 0), BUTTON_SIMPLE_PARAM(3, 0), BUTTON_SIMPLE_PARAM(1, 0),
      BUTTON_EMPTY(), BUTTON_EMPTY(), BUTTON_EMPTY() }
};

// "Loop": start/end markers + loop mode.
static const struct EditorPageState romplerLoopState = {
    "Loop",
    { BUTTON_SIMPLE_PARAM(5, 0), BUTTON_SIMPLE_PARAM(6, 0), BUTTON_SIMPLE_PARAM(4, 0),
      BUTTON_EMPTY(), BUTTON_EMPTY(), BUTTON_EMPTY() }
};

static const struct EditorPageButton romplerLoadButton = {
    "Load", BUTTONID_ENGINE_PAGE_1, 1, { &romplerLoadState }
};

static const struct EditorPageButton romplerEnvButton = {
    "Env", BUTTONID_ENGINE_PAGE_2, 1, { &romplerEnvState }
};

static const struct EditorPageButton romplerLoopButton = {
    "Loop", BUTTONID_ENGINE_PAGE_3, 1, { &romplerLoopState }
};

static const struct EditorMenu romplerMenu = {
    "Sample",
    3,
    { &romplerLoadButton, &romplerEnvButton, &romplerLoopButton }
};
// clang-format on

static const char* romplerParamName(int id) {
    switch (id) {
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
    default:
        return "";
    }
}

EditorRompler::EditorRompler() {
    theme_.headerBackground = COLOR_GREEN_DARK;
    theme_.headerInstrumentColor = COLOR_BLACK;
    theme_.headerPresetName = COLOR_BLACK;

    theme_.titleTextColor = COLOR_GREEN_DARK;
    theme_.titleBackgroundColor = COLOR_BLACK;

    theme_.infoPopupTitle = COLOR_GREEN;

    theme_.pageLabelColor = COLOR_GREEN;
    theme_.buttonBackground = COLOR_GREEN_DARK;
    theme_.buttonBackgroundInactive = COLOR_GREEN_DARK;
    theme_.buttonText = COLOR_BLACK;
    theme_.buttonTextInactive = COLOR_GRAY_DARK;
    theme_.buttonIndicatorActive = COLOR_WHITE;
    theme_.buttonIndicatorInactive = COLOR_BLACK;

    theme_.oscilloX = 40;
    theme_.oscilloY = 144;
    theme_.oscilloW = 124;
    theme_.oscilloH = 80;

    theme_.meterRect.x = 185;
    theme_.meterRect.y = 144;
    theme_.meterRect.w = 15;
    theme_.meterRect.h = 80;
    theme_.meterVertical = true;
    theme_.meterColors = {COLOR_GREEN_DARK, COLOR_GREEN, COLOR_RED};
}

void EditorRompler::init(ScreenEditor* parent, SynthState* synthState, FirmwareTftDisplay* tft) {
    parent_ = parent;
    synthState_ = synthState;
    tft_ = tft;
    parent->insertEditor(this);
}

SynthEngineType EditorRompler::getEngineType() const {
    return SYNTH_ENGINE_ROMP;
}

const char* EditorRompler::getTitleText() const {
    return "PFM3 Rompler";
}

const struct EditorMenu* EditorRompler::getEngineMenu(int page) const {
    if (page == 0) {
        return &romplerMenu;
    }
    return nullptr;
}

int EditorRompler::getCommonPage(int page) const {
    if (page == 1) {
        return COMMON_PAGE_ARP_FX;
    }
    return COMMON_PAGE_NONE;
}

Timbre* EditorRompler::timbre() {
    return synthState_->getTimbre(currentTimbre());
}

void EditorRompler::clearWaveArea() {
    tft_->fillArea(theme_.oscilloX, theme_.oscilloY, theme_.oscilloW, theme_.oscilloH, COLOR_BLACK);
}

void EditorRompler::drawWaveColumn(int x) {
    const int w = theme_.oscilloW;
    const int col = x * ROMPLER_OVERVIEW_COLS / w;
    int mn = romplerOverviewMin(col);
    int mx = romplerOverviewMax(col);
    const int mid = theme_.oscilloY + theme_.oscilloH / 2;
    const int half = theme_.oscilloH / 2;
    // Once the overview is complete, normalize so quiet samples fill the view.
    // Incremental columns (still building) are drawn with the raw full scale.
    int scale = 128;
    if (romplerOverviewValid()) {
        int peak = romplerOverviewPeak();
        if (peak > 0) {
            scale = peak;
        }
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
    tft_->fillArea(theme_.oscilloX + x, yTop, 1, h, COLOR_BLUE);
}

void EditorRompler::drawWaveform() {
    const int w = theme_.oscilloW;
    for (int x = 0; x < w; x++) {
        drawWaveColumn(x);
    }
}

void EditorRompler::drawMarkers() {
    const RomplerParams* params = (const RomplerParams*)timbre()->getPatchMemory();
    const int w = theme_.oscilloW;
    const int y = theme_.oscilloY;
    const int h = theme_.oscilloH;
    int xStart = (int)params->start * (w - 1) / 127;
    int xEnd = (int)params->end * (w - 1) / 127;

    // Erase the previous marker columns (markers span the full height, so the
    // whole column is cleared, then the stored waveform bar is repainted).
    if (lastStartX_ >= 0 && lastStartX_ != xStart) {
        eraseMarkerColumn(lastStartX_);
    }
    if (lastEndX_ >= 0 && lastEndX_ != xEnd) {
        eraseMarkerColumn(lastEndX_);
    }

    tft_->fillArea(theme_.oscilloX + xStart, y, 1, h, COLOR_YELLOW);
    tft_->fillArea(theme_.oscilloX + xEnd, y, 1, h, COLOR_RED);

    lastStartX_ = xStart;
    lastEndX_ = xEnd;
}

void EditorRompler::eraseMarkerColumn(int x) {
    tft_->fillArea(theme_.oscilloX + x, theme_.oscilloY, 1, theme_.oscilloH, COLOR_BLACK);
    drawWaveColumn(x);
}

void EditorRompler::drawAlgorithm() {
    clearWaveArea();
    lastStartX_ = -1;
    lastEndX_ = -1;
#if ROMPLER_WAVEFORM_ENABLED
    if (romplerOverviewValid()) {
        drawWaveform();
        drawMarkers();
    } else {
        // Show the columns built so far (incremental).
        const int w = theme_.oscilloW;
        int upto = romplerSample().overviewNextCol;
        int xe = upto * w / ROMPLER_OVERVIEW_COLS;
        for (int x = 0; x < xe; x++) {
            drawWaveColumn(x);
        }
    }
#endif
}

void EditorRompler::displayEditorTitle() {
    EditorEngine::displayEditorTitle();
}

void EditorRompler::drawEditorButton(int button, const struct EditorMenu* editMenu, const struct EditorPageButton* page) {
    drawEditorButtonDefault(button, editMenu, page);
}

void EditorRompler::printParameterName(int button, const EditorSlot& slot, const struct EditorMenu* editMenu,
                                       const struct EditorPageButton* page) {
    (void)editMenu;
    (void)page;

    uint8_t x = getEncoderX(button);
    tft_->setCharBackgroundColor(getTheme().backgroundColor);
    tft_->setCharColor(getTheme().paramNameColor);
    tft_->setCursor(x, button > 2 ? LINE_PARAM_NAME2 : LINE_PARAM_NAME1);

    const int width = (button % 3 == 2) ? 5 : 7;
    const char* name;
    if (slot.kind == EditorSlotKind::Action) {
        name = "Sample";
    } else if (slot.kind == EditorSlotKind::Param) {
        name = romplerParamName(slot.id);
    } else {
        name = "";
    }
    printFixed(tft_, name, width);
}

void EditorRompler::displayParamValue(int encoder, TFT_COLOR color) {
    if (color == COLOR_WHITE) {
        color = getTheme().paramValueColor;
    } else if (color == COLOR_YELLOW) {
        color = getTheme().paramValueChangedColor;
    }
    const EditorSlot slot = slotForEncoder(encoder);

    uint8_t x = getEncoderX(encoder);
    tft_->setCursor(x, encoder > 2 ? LINE_PARAM_VALUE2 : LINE_PARAM_VALUE1);
    tft_->setCharBackgroundColor(getTheme().backgroundColor);
    tft_->setCharColor(color);

    if (slot.kind == EditorSlotKind::Action) {
        // Sample browser: show the full base name. An 8.3 base is at most 8
        // chars, which exactly fills E1's 88px large-font column, so all chars
        // of the name are shown without overlapping E2.
        int cur = romplerCurrentSample();
        const char* name = romplerSampleName(cur);
        if (cur < 0 || name[0] == 0) {
            tft_->print("-----   ");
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
        tft_->print("     ");
        return;
    }

    const RomplerParams* params = (const RomplerParams*)timbre()->getPatchMemory();
    int value = 0;
    if (slot.id == 0) {
        value = params->rootNote;
    } else if (slot.id == 1) {
        value = params->level;
    } else if (slot.id == 2) {
        value = params->attack;
    } else if (slot.id == 3) {
        value = params->release;
    } else if (slot.id == 4) {
        value = params->loopMode;
    } else if (slot.id == 5) {
        value = params->start * 100 / 127; // show as %
    } else if (slot.id == 6) {
        value = params->end * 100 / 127; // show as %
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

void EditorRompler::encoderTurned(int encoder, int ticks) {
    const EditorSlot slot = slotForEncoder(encoder);

    if (slot.kind == EditorSlotKind::Action) {
        // Sample browser: step through 0:/samples and load the new file.
        int count = romplerSampleCount();
        if (count <= 0) {
            romplerScanSamples();
            count = romplerSampleCount();
        }
        if (count <= 0) {
            return;
        }
        int cur = romplerCurrentSample();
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
        }
        if (romplerLoadSample(cur)) {
            // New sample: reset the start/end markers to the full file.
            const RomplerParams* params = (const RomplerParams*)timbre()->getPatchMemory();
            if (params->start != 0) {
                synthState_->propagateNewEngineParamValue(currentTimbre(), 5, 0, (float)params->start, 0.0f);
            }
            if (params->end != 127) {
                synthState_->propagateNewEngineParamValue(currentTimbre(), 6, 0, (float)params->end, 127.0f);
            }
            // New sample: rebuild the waveform overview from scratch.
            waveformDirty_ = true;
            displayParamValue(encoder, COLOR_WHITE);
        }
        return;
    }

    if (slot.kind != EditorSlotKind::Param) {
        return;
    }

    const RomplerParams* params = (const RomplerParams*)timbre()->getPatchMemory();
    int oldValue = 0;
    int maxValue = 127;
    if (slot.id == 0) {
        oldValue = params->rootNote;
        maxValue = 127;
    } else if (slot.id == 1) {
        oldValue = params->level;
        maxValue = 127;
    } else if (slot.id == 2) {
        oldValue = params->attack;
        maxValue = 127;
    } else if (slot.id == 3) {
        oldValue = params->release;
        maxValue = 127;
    } else if (slot.id == 4) {
        oldValue = params->loopMode;
        maxValue = 1;
    } else if (slot.id == 5) {
        oldValue = params->start;
        maxValue = 126; // keep start < end (end >= 1)
    } else if (slot.id == 6) {
        oldValue = params->end;
        maxValue = 127;
    } else {
        return;
    }

    int newValue = oldValue + ticks;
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
        // Move the start/end markers.
        if (slot.id == 5 || slot.id == 6) {
            drawMarkers();
        }
    }
}

void EditorRompler::newEngineParamValue(int& refreshStatus, int timbre, int paramId, int context, float oldValue, float newValue) {
    (void)refreshStatus;
    (void)timbre;
    (void)oldValue;
    (void)newValue;

    for (int e = 0; e < NUMBER_OF_ENCODERS; e++) {
        const EditorSlot slot = slotForEncoder(e);
        if (slot.kind == EditorSlotKind::Param && (int)slot.id == paramId && (int)slot.context == context) {
            displayParamValue(e, COLOR_WHITE);
        }
    }
}

void EditorRompler::buttonPressed(int button) {
    struct FullState* fullState = &synthState_->fullState_;
    int mainPage = fullState->mainPage;
    const struct EditorMenu* editMenu = currentEditMenu();
    const struct EditorPageButton* page = currentPage();
    if (editMenu == nullptr || page == nullptr) {
        return;
    }

    switch (button) {
    case BUTTON_SWITCH_EDIT:
    case BUTTON_SWITCH_MENU:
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

    synthState_->propagateNewScreenPage();
}

void EditorRompler::slowTick() {
    // Runs in the SysTick ISR: no SD I/O or blocking work here. Only queue TFT
    // actions. Show the peak stream pressure of the last window, then reset it.
    int pct = romplerPressurePeak();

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
    buf[n++] = 'P';
    buf[n++] = 'r';
    buf[n++] = 'e';
    buf[n++] = 's';
    buf[n++] = 's';
    buf[n++] = 'u';
    buf[n++] = 'r';
    buf[n++] = 'e';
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
    buf[n++] = ' ';
    buf[n++] = ' ';
    buf[n] = 0;

    tft_->setCursorInPixel(60, 240);
    tft_->setCharBackgroundColor(getTheme().backgroundColor);
    tft_->setCharColor(color);
    tft_->printSmallChars(buf);

    // Reset the peak after it has been displayed (next slowTick starts fresh).
    romplerPressureReset();
}

void EditorRompler::mainLoopTask() {
#if !ROMPLER_WAVEFORM_ENABLED
    return;
#endif
    // A sample was reloaded or cleared (e.g. console push/delete): redraw.
    uint16_t gen = romplerLoadGeneration();
    if (gen != lastLoadGen_) {
        lastLoadGen_ = gen;
        waveformDirty_ = true;
        // Refresh the browser name field, but only when encoder 0 is the
        // sample browser (i.e. the ROM main page is showing).
        if (slotForEncoder(0).kind == EditorSlotKind::Action) {
            displayParamValue(0, COLOR_WHITE);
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
        if (romplerOverviewValid()) {
            drawWaveform();
            drawMarkers();
            return;
        }
    }

    if (!romplerOverviewValid()) {
        const int w = theme_.oscilloW;
        int before = romplerSample().overviewNextCol;
        romplerOverviewTask();
        int after = romplerSample().overviewNextCol;
        int xs = before * w / ROMPLER_OVERVIEW_COLS;
        int xe = after * w / ROMPLER_OVERVIEW_COLS;
        for (int x = xs; x < xe; x++) {
            drawWaveColumn(x);
        }
        if (romplerOverviewValid()) {
            drawWaveform(); // fill any rounding gaps
            drawMarkers();
        }
    }
}

static const EditorInfo romplerInfo = {
    "PFM3 Rompler",
    romplerInfoLines,
};

EditorInfo EditorRompler::getInfo() const {
    return romplerInfo;
}

void EditorRompler::refreshOscilloBG() {
    tft_->oscilloBgActionClear();
}
