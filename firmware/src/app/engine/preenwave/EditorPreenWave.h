/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef EDITOR_PREENWAVE_H_
#define EDITOR_PREENWAVE_H_

#include "Canvas.h"
#include "EditorParamPage.h"
#include "PreenWaveDsp.h"
#include "PreenWaveParams.h"

class PreenWaveEngine;

/*
 * Draws the whole screen: a live picture, six knobs at the place of the
 * encoders, and six tabs at the place of the buttons. FullState::mainPage is the
 * tab, -1 for the home page. The sixth button changes the row of tabs.
 *
 * EditorParamPage edits the arpeggiator and the effect, shared by all the
 * engines. It draws nothing here: getEngineMenu() has no page.
 */
class EditorPreenWave : public EditorParamPage {
public:
    EditorPreenWave();

    void init(ScreenEditor* parent, SynthState* synthState, FirmwareTftDisplay* tft) override;
    SynthEngineType getEngineType() const override;
    const char* getTitleText() const override;
    const TftLogo* getLogo() const override;
#ifdef PREENWAVE_LITE
    bool isLite() const override {
        return true;
    }
#endif
    const struct EditorMenu* getEngineMenu(int page) const override;
    bool drawsWholeScreen() const override;
    void drawWholeScreen() override;
    bool wantsLiveOscillo() const override;
    void encoderTurned(int encoder, int ticks) override;
    void encoderTurnedWhileButtonPressed(int encoder, int ticks, int button) override;
    bool buttonHeld(int button) override;
    void buttonReleased(int button) override;
    void twoButtonsPressed(int button1, int button2) override;
    void buttonPressed(int button) override;
    void buttonLongPressed(int instrument, int button) override;
    void mainLoopTask() override;
    void refreshOscilloBG() override;

    // Standard layout, not used.
    void drawEditorButton(int, const struct EditorMenu*, const struct EditorPageButton*) override {
    }
    void readParamCell(int, ParamCell&) override {
    }
    void slowTick() override {
    }
    void newEngineParamValue(int&, int, int, int, float, float) override {
    }

private:
    // Knobs that are not parameters of the sound.
    enum {
        UI_POINT = PW_PARAM_COUNT,
        UI_SLOT,
        UI_CLEAR,
        // Shared by all the engines, see sharedIds.
        UI_SHARED,
        UI_ARP_CLOCK = UI_SHARED,
        UI_ARP_BPM,
        UI_ARP_DIRECTION,
        UI_ARP_OCTAVE,
        UI_ARP_DIVISION,
        UI_ARP_DURATION,
        UI_ARP_PATTERN,
        UI_ARP_LATCH,
        UI_FX_TYPE,
        UI_FX_PARAM1,
        UI_FX_PARAM2,
        UI_FX_MIX,
        UI_REVERB,
        // Also shared, changed by encoderTurnedForCustom().
        UI_ARP_CURSOR,
        UI_ARP_STEP,
        UI_ARP_MODE,
        UI_ARP_LENGTH, // Euclid for a factory pattern
        UI_ARP_SWING,
        UI_ARP_GROOVE,
        UI_ARP_HUMANIZE,
        UI_NONE, // no knob
        UI_COUNT
    };

    // What the pictures and the knobs show. Copied before each drawing, to
    // compare it with the next one.
    struct Shown {
        float value[UI_COUNT];
        char file[2][PW_FILE_NAME_SIZE];
        int fileState[2];
        const int16_t* table[2];
        int browser; // the list of the tables is shown
        float mod[PW_DST_COUNT];
        float position[2];
        float amount[2];
        float cutoff;
        float reso;
        float envLevel[3];
        float envFrom[3];
        float lfoPhase[3]; // -1 when it does not run
        int envStage[3];
        int playing;
        // While ENV or LFO is held.
        int heldSource; // PW_SRC_NONE when nothing is held
        int heldPages;
        int heldDest;   // of the last knob turned
        int matrixFull;
        // Steps of the arpeggiator
        uint16_t stepsOn;
        uint16_t stepsAccent;
        int stepCount;
        int stepPlayed; // -1 when it does not play
        uint8_t stepMode[16];
    };

    // A connection drawn on a knob.
    struct Mod {
        uint8_t source;
        int8_t amount; // in %
    };
    // Connections shown on a knob: lines under the bar, then dots.
    static const int kModLines = 3;
    static const int kMaxMods = kModLines + 5;
    struct DrawnKnob {
        const char* name;
        float value;
        int8_t marker;
        bool lit;
        bool locked; // step of a factory pattern
        uint8_t held;
        Mod mods[kMaxMods];
        // Of the Table knob.
        char file[PW_FILE_NAME_SIZE];
        uint8_t fileState;
    };

    PreenWaveEngine* engine() const;
    int tab() const;
    int viewOf(int t) const;
    int view() const;
    int paramOf(int encoder) const;
    static const PreenWaveParamInfo& infoOf(int param);
    static CanvasColor colorOf(int param);
    bool isFactoryPattern() const;
    static void formatValue(int param, float value, char* out);
    int sourceOfButton(int button) const;
    static int heldPageOf(int heldButton, int button);
    void openTab(int t);
    void setParam(int param, float value);
    int tableIndex(int osc) const;
    void turnTable(int osc, int ticks);
    const char* tableName(int osc) const;
    int slotOf(int source, int dest) const;
    void clearSlot(int slot);
    void connect(int source, int param, int ticks);
    void readKnob(int encoder, uint32_t now, DrawnKnob& knob) const;
    const char* macroName(int macro) const;
    void readShown(Shown& shown) const;
    void readShared(Shown& shown) const;
    bool isLit(int encoder, uint32_t now) const;

    void drawKnob(int encoder);
    bool valuesMoved(const Shown& before, int first, int count) const;
    bool oscMoved(const Shown& before, int osc) const;
    bool filterMoved(const Shown& before) const;
    bool envMoved(const Shown& before, int env) const;
    bool lfoMoved(const Shown& before, int lfo) const;
    bool boxMoved(const Shown& before, int box) const;
    bool pictureMoved(const Shown& before) const;
    bool heldMoved(const Shown& before) const;

    void paintCanvas(int zone, Canvas& canvas) override;
    void paintPicture(Canvas& canvas);
    static int boxY(int box);
    void paintBox(Canvas& canvas, int box);
    void paintWaves(Canvas& canvas, int osc, int x, int y, int w, int h, int frames);
    void paintBrowser(Canvas& canvas, int osc);
    void paintUnison(Canvas& canvas, int osc);
    void paintFilter(Canvas& canvas, int x, int y, int w, int h, bool big);
    void paintMix(Canvas& canvas);
    void paintVoice(Canvas& canvas);
    void paintEnvelope(Canvas& canvas, int env, int x, int y, int w, int h, bool big);
    void paintLfo(Canvas& canvas, int lfo, int x, int y, int w, int h, bool big);
    void paintMatrix(Canvas& canvas);
    void paintHeld(Canvas& canvas);
    void paintArp(Canvas& canvas);
    void paintFx(Canvas& canvas);
    void paintKnob(Canvas& canvas, int encoder, int x, int y);
    void paintTabs(Canvas& canvas);
    void paintTab(Canvas& canvas, int t, int x, int y);
    void paintRowButton(Canvas& canvas, int x, int y);

    Shown shown_;
    uint32_t pictureMillis_;
    float unisonDrift_; // of the last copy, in periods
    uint32_t markerMillis_;
    uint32_t changedMillis_[NUMBER_OF_ENCODERS];
    bool changed_[NUMBER_OF_ENCODERS];
    DrawnKnob drawn_[NUMBER_OF_ENCODERS];

    int point_[3]; // chosen on the LFO pages
    int slot_;     // chosen on the MATRIX page
    bool more_;    // second row of tabs
    bool browser_;
    uint32_t browserMillis_;
    int heldSource_;
    bool heldPages_; // the buttons choose the page, not the number of the source
    int heldDest_;
    bool matrixFull_;
    uint16_t heldSlots_; // connections changed since the button is held
};

#endif
