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
    void commitRename();
    void drawRecordStatus();
    void drawEmptyValue();

    NameEditor nameEditor_;
    char nameBuffer_[9] = {0};
    bool recordPageActive_ = false;
    bool namePageActive_ = false;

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
    bool overviewPending_ = false;
    uint32_t overviewDueMs_ = 0;
};

#endif
