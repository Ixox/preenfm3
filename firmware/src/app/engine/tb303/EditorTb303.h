/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef EDITOR_TB303_H_
#define EDITOR_TB303_H_

#include "EditorEngine.h"

class Timbre;

/*
 * TB-303 editor: three engine pages (303 / DEVIL / DRIVE) plus the shared Arp/Fx page.
 */
class EditorTb303 : public EditorEngine {
public:
    EditorTb303();

    void init(ScreenEditor* parent, SynthState* synthState, FirmwareTftDisplay* tft) override;
    SynthEngineType getEngineType() const override;
    const char* getTitleText() const override;
    const struct EditorMenu* getEngineMenu(int page) const override;
    int getCommonPage(int page) const override;
    void displayEditorTitle() override;
    const TftLogo* getLogo() const override;
    void drawAlgorithm() override;
    void drawEditorButton(int button, const struct EditorMenu* editMenu, const struct EditorPageButton* page) override;
    void printParameterName(int button, const EditorSlot& slot, const struct EditorMenu* editMenu,
                            const struct EditorPageButton* page) override;
    void displayParamValueImpl(int encoder, bool changed) override;
    void encoderTurned(int encoder, int ticks) override;
    void newEngineParamValue(int& refreshStatus, int timbre, int paramId, int context, float oldValue, float newValue) override;
    void buttonPressed(int button) override;
    void slowTick() override;
    void refreshOscilloBG() override;
    EditorInfo getInfo() const override;

private:
    int currentTimbre() const;
    Timbre* timbre();

    // Static "303" label on the main page; only its colour cycles.
    uint8_t algoColorPhase_ = 0;
};

#endif
