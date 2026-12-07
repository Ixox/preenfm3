/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef EDITOR_ROMPLER_H_
#define EDITOR_ROMPLER_H_

#include "EditorEngine.h"

class Timbre;

/*
 * ROMP engine editor. Phase 1: one "ROM" page with Root note / Level / Loop.
 * The sample browser and streaming controls come in Phase 4.
 */
class EditorRompler : public EditorEngine {
public:
    EditorRompler();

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
    void refreshOscilloBG() override;
    bool wantsLiveOscillo() const override {
        return false; // ROM draws its own sample waveform instead.
    }
    EditorInfo getInfo() const override;

private:
    Timbre* timbre();
    void clearWaveArea();
    void drawWaveColumn(int col);
    void drawWaveform();
    void drawMarkers();
    void eraseMarkerColumn(int x);

    bool waveformDirty_ = true; // needs (re)draw / overview refresh
    uint16_t lastLoadGen_ = 0;  // last romplerLoadGeneration() seen
    int lastStartX_ = -1;       // previous marker columns (to erase on move)
    int lastEndX_ = -1;
};

#endif
