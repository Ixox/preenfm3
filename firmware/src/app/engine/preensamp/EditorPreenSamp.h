/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef EDITOR_PREENSAMP_H_
#define EDITOR_PREENSAMP_H_

#include "EditorEngine.h"
#include "NameEditor.h"
#include "PreenSampRecorder.h"

class Timbre;

/*
 * PreenSamp engine editor. Phase 1: one page with Root note / Level / Loop.
 * The sample browser and streaming controls come in Phase 4.
 */
class EditorPreenSamp : public EditorEngine {
public:
    EditorPreenSamp();

    void init(ScreenEditor* parent, SynthState* synthState, FirmwareTftDisplay* tft) override;
    SynthEngineType getEngineType() const override;
    const char* getTitleText() const override;
    const struct EditorMenu* getEngineMenu(int page) const override;
    int getCommonPage(int page) const override;
    void drawAlgorithm() override;
    void displayEditorTitle() override;
    void drawEditorButton(int button, const struct EditorMenu* editMenu, const struct EditorPageButton* page) override;
    void printParameterName(int button, const EditorSlot& slot, const struct EditorMenu* editMenu,
                            const struct EditorPageButton* page) override;
    void displayParamValueImpl(int encoder, bool changed) override;
    void encoderTurned(int encoder, int ticks) override;
    void newEngineParamValue(int& refreshStatus, int timbre, int paramId, int context, float oldValue, float newValue) override;
    void buttonPressed(int button) override;
    void slowTick() override;
    void mainLoopTask() override;
    void preparePage() override;
    void refreshOscilloBG() override;
    bool wantsLiveOscillo() const override {
        return false; // the sampler draws its own sample waveform instead.
    }
    EditorInfo getInfo() const override;

private:
    Timbre* timbre();
    void clearWaveArea();
    void drawWaveColumn(int col);
    void drawWaveform();
    void drawMarkers();
    void eraseMarkerColumn(int x);

    // Sample menu (Name / Record pages).
    void enterNamePage();
    void enterRecordPage();
    void leaveSamplerPages();
    void reconcilePageState();
    void goBackToRecordPage();
    void goToPlayPage();
    void leaveNamePage();
    void cancelNamedTake(int mainPage);
    void commitRename();
    void drawRecordStatus();
    void drawNextTakeName();
    void clearNameField();
    void displaySDLoad();
    bool onRecordMainPage() const;
    void drawEmptyValue();
    void drawVoicesBlocked();

    NameEditor nameEditor_;
    char nameBuffer_[9] = {0};
    bool recordPageActive_ = false;
    bool namePageActive_ = false;
    // Last key drawn on the status lines (SD Load %, or record state + seconds
    // + drops). -1 forces a repaint, which preparePage() uses after the page is
    // cleared.
    int lastStatusValue_ = -1;
    uint8_t recordBlinkCounter_ = 0; // advances on every drawRecordStatus() call
    int lastBlinkColor_ = COLOR_NONE; // last colour filled in the recording area
    int nameFieldState_ = -1;         // name field content: -1 unknown, 0 blank, 1 next name
    PreenSampRecorderState lastRecState_ = PREENSAMP_REC_IDLE;
    // Page key (menu << 4 | editPage) last prepared; 0xFF = nothing yet, so the
    // first draw counts as a page entry.
    uint8_t lastPreparedPage_ = 0xFF;

    bool waveformDirty_ = true; // needs (re)draw / overview refresh
    uint16_t lastLoadGen_ = 0;  // last sampLoadGeneration() seen
    int lastStartX_ = -1;       // previous marker columns (to erase on move)
    int lastEndX_ = -1;
    uint8_t lastStartW_ = 1;    // marker widths actually painted
    uint8_t lastEndW_ = 1;

    // Sample view (Play/Loop). View state only: never stored in the preset.
    void resetView();
    void clampView();
    uint32_t viewFrames() const;
    uint32_t posFromParam(uint16_t v) const;
    int xForFrame(uint32_t frame) const;
    void applyZoom(int ticks);
    bool followCursor(bool endMarker);
    void zoomToSelection();
    void afterViewChange();
    void scheduleOverview();

    uint16_t zoomX10_ = 10;     // 1.0x .. 100.0x, step 0.1 / 0.5 / 2.0 by range
    uint32_t viewStart_ = 0;    // first frame of the visible window
    uint8_t viewAnchor_ = 0;    // 0 = start marker, 1 = end marker
    bool lastBlocked_ = false;  // last "no voice left" state drawn
    bool overviewPending_ = false;
    uint32_t overviewDueMs_ = 0;
};

#endif
