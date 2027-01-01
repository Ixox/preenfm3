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
#include "PreenSampAnalysis.h"
#include "PreenSampRecorder.h"

class Timbre;

/*
 * PreenSamp engine editor: the Sound pages (sample, markers, envelopes,
 * modulation) and the Record pages (recorder, name of the take).
 */
class EditorPreenSamp : public EditorEngine {
public:
    EditorPreenSamp();

    void init(ScreenEditor* parent, SynthState* synthState, FirmwareTftDisplay* tft) override;
    SynthEngineType getEngineType() const override;
    const char* getTitleText() const override;
    const struct EditorMenu* getEngineMenu(int page) const override;
    int getCommonPage(int page) const override;
    int getParentPage(int page) const override;
    void drawAlgorithm() override;
    void displayEditorTitle() override;
    const TftLogo* getLogo() const override;
#ifdef PREENSAMP_LITE
    bool isLite() const override {
        return true;
    }
#endif
    void drawEditorButton(int button, const struct EditorMenu* editMenu, const struct EditorPageButton* page) override;
    void readParamCell(int encoder, ParamCell& cell) override;
    void encoderTurned(int encoder, int ticks) override;
    void newEngineParamValue(int& refreshStatus, int timbre, int paramId, int context, float oldValue, float newValue) override;
    void buttonPressed(int button) override;
    void buttonLongPressed(int instrument, int button) override;
    void slowTick() override;
    void mainLoopTask() override;
    void preparePage() override;
    void refreshOscilloBG() override;
    bool getMeterGeometry(int timbre, Rect& rect) override;
    bool getPageInfo(char* text) const override;
    void paintCanvas(int zone, Canvas& canvas) override;
    bool wantsLiveOscillo() const override {
        return false; // the sampler draws its own sample waveform instead.
    }
    EditorInfo getInfo() const override;

private:
    Timbre* timbre();
    void readActionCell(int action, ParamCell& cell);

    enum { ZONE_WAVE = ZONE_EDITOR, ZONE_RECORD_BOX, ZONE_RECORD_STATUS, ZONE_RECORD_SCOPE };
    void requestWave(bool force);
    CanvasColor panelColor() const;
    void paintWave(Canvas& canvas);
    void paintMarker(Canvas& canvas, int marker, int x, CanvasColor color);
    void paintVoicesBlocked(Canvas& canvas);
    void paintRecordScope(Canvas& canvas);
    void setStatus(const char* text, TFT_COLOR color, const char* warning = "");
    void paintStatus(Canvas& canvas);

    // Sample menu (Name / Record pages).
    void enterNamePage();
    void enterRecordPage();
    void leaveSamplerPages();
    void reconcilePageState();
    void goBackToRecordPage();
    void goToSoundPage();
    void leaveNamePage();
    void cancelNamedTake(int mainPage);
    void commitRename();
    void drawRecordStatus();
    void openNamePage();
    bool isRecordSource(int source) const;
    void prepareRecordMonitor();
    void updateRecordMonitor();
    void displaySDLoad();
    void refreshSlot(EditorSlotKind kind, int id);
    void findRoot();
    void normalize();
    void snapLoopStart();
    void showMovedMarker(int marker);
    void normalizeTask();
    void cancelNormalize();
    void setGain(int gain);
    void showMessage(const char* text);
    bool onRecordMainPage() const;
    void drawEmptyValue();

    NameEditor nameEditor_;
    char nameBuffer_[9] = {0};
    bool recordPageActive_ = false;
    bool namePageActive_ = false;
    // Last key drawn on the status lines (SD Load %, or record state + seconds
    // + drops). -1 forces a repaint, which preparePage() uses after the page is
    // cleared.
    int lastStatusValue_ = -1;
    char statusText_[23] = "";
    char statusWarning_[16] = ""; // in red after the text
    TFT_COLOR statusColor_ = COLOR_GREEN;
    PreenSampPeakSearch peakSearch_;
    // Last Snap, to undo it.
    uint32_t snapFrom_ = 0;
    uint32_t snapTo_ = 0;
    uint32_t snapEnd_ = 0;
    uint16_t snapGeneration_ = 0;
    int8_t snapTimbre_ = -1; // -1 = nothing to undo
    uint8_t messageTicks_ = 0; // slow ticks left for the message on the status line
    // Record page: meter of the source and incoming waveform.
    uint32_t lastMonitorMs_ = 0;
    float meterLevel_ = 0.0f;
    float heldPeak_ = 0.0f;
    uint32_t heldPeakMs_ = 0;
    int lastPeakText_ = 0;
    uint8_t recordScopeX_ = 0;
    float recordScopeLevel_ = 0.0f;
    bool recordScopeShown_ = false;
    PreenSampRecorderState lastRecState_ = PREENSAMP_REC_IDLE;
    // Page key (menu << 4 | editPage) last prepared; 0xFF = nothing yet, so the
    // first draw counts as a page entry.
    uint8_t lastPreparedPage_ = 0xFF;

    bool waveQueued_ = false;   // the box of the waveform waits in the TFT queue
    bool waveformDirty_ = true; // needs (re)draw / overview refresh
    uint16_t lastLoadGen_ = 0;  // last sampLoadGeneration() seen
    uint8_t lastVoices_ = 0;    // last voice count seen: a stereo sample can lower it
    enum { MARKER_START, MARKER_END, MARKER_LOOP_START, MARKER_COUNT };

    // Sample view (Sound/Trim). View state only: never stored in the preset.
    void resetView();
    void clampView();
    uint32_t viewFrames() const;
    uint32_t maxZoomX10() const;
    int xForFrame(uint32_t frame) const;
    void applyZoom(int ticks);
    int viewAnchor();
    uint32_t markerFrame(int marker);
    bool followCursor();
    void fitView(uint32_t s, uint32_t e);
    void zoomToSelection();
    void afterViewChange();
    void scheduleOverview();

    uint32_t zoomX10_ = 10;     // 1.0x .. maxZoomX10()
    uint32_t viewStart_ = 0;    // first frame of the visible window
    uint8_t viewAnchor_ = MARKER_START; // last marker moved
    bool lastBlocked_ = false;  // last "no voice left" state drawn
    bool overviewPending_ = false;
    uint32_t overviewDueMs_ = 0;
};

#endif
