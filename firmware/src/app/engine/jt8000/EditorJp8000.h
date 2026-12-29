/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef EDITOR_JP8000_H_
#define EDITOR_JP8000_H_

#include "EditorEngine.h"
#include "EditorParamPage.h"
#include "Jp8000Pages.h"

class Timbre;

/*
 * JT-8000 editor: six main pages of six buttons, each button carrying one state
 * per facet of the object it names. The tables are generated from params.yaml;
 * see tools/gen_jp8000_params.py.
 */
// Derives from EditorParamPage, not EditorEngine, for one reason: the FX
// page's REV button holds a *shared* slot (the reverb send into the host's
// global reverb, TimbreSharedParams::reverbSend). That base already knows how
// to describe and edit CONTEXT_COMMON slots; everything engine-specific is
// still overridden here.
class EditorJp8000 : public EditorParamPage {
public:
    EditorJp8000();

    void init(ScreenEditor* parent, SynthState* synthState, FirmwareTftDisplay* tft) override;
    SynthEngineType getEngineType() const override;
    const char* getTitleText() const override;
    const struct EditorMenu* getEngineMenu(int page) const override;
    void drawEditorButton(int button, const struct EditorMenu* editMenu, const struct EditorPageButton* page) override;
    void printPageHeader() override;
    void displayEditorTitle() override;
    const TftLogo* getLogo() const override;
    void printParameterName(int button, const EditorSlot& slot, const struct EditorMenu* editMenu,
                            const struct EditorPageButton* page) override;
    void displayParamValueImpl(int encoder, bool changed) override;
    void encoderTurned(int encoder, int ticks) override;
    void newEngineParamValue(int& refreshStatus, int timbre, int paramId, int context, float oldValue,
                             float newValue) override;
    void buttonPressed(int button) override;
    void slowTick() override;
    void refreshOscilloBG() override;
    EditorInfo getInfo() const override;

private:
    Timbre* timbre();
};

#endif
