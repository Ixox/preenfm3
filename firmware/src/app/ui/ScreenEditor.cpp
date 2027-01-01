/*
 * Copyright 2020 Xavier Hosxe
 *
 * Author: Xavier Hosxe (xavier <dot> hosxe (at) g m a i l <dot> com)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "ScreenEditor.h"
#include "EditorCommon.h"
#include "ScreenMeter.h"
#include "ScreenTypes.h"
#include "SynthEngineFactory.h"
#include "SynthState.h"
#include "Timbre.h"
#include "engine/EngineDescriptor.h"
#include "engine/pfm3/Preenfm3Engine.h"
#include "preenfm3.h"
#include <FirmwareTftDisplay.h>
#include <string.h>

static EditorCommon commonEditorInstance;

ScreenEditor::ScreenEditor() {
    firstEditor_ = nullptr;
    cachedEngineType_ = SYNTH_ENGINE_INVALID;
    cachedEditor_ = nullptr;
    currentTimbre_ = 0;
    for (int k = 0; k < NUMBER_OF_TIMBRES; k++) {
        presetModifed_[k] = false;
    }
    for (int e = 0; e < NUMBER_OF_ENCODERS; e++) {
        valueChangedCounter_[e] = 0;
        changedParamId_[e] = 0;
        changedContext_[e] = 0;
    }
}

void ScreenEditor::init(SynthState* synthState, FirmwareTftDisplay* tft) {
    synthState_ = synthState;
    tft_ = tft;
    firstEditor_ = nullptr;
    cachedEngineType_ = SYNTH_ENGINE_INVALID;
    cachedEditor_ = nullptr;
    commonEditorInstance.init(this, synthState, tft);
    for (int i = 0; i < SynthEngineFactory::count(); ++i) {
        const EngineDescriptor* descriptor = SynthEngineFactory::at(i);
        EditorEngine* editor = descriptor->editor != nullptr ? descriptor->editor() : nullptr;
        if (editor != nullptr) {
            editor->init(this, synthState, tft);
        }
    }
}

void ScreenEditor::insertEditor(EditorEngine* editor) {
    editor->nextEditor_ = firstEditor_;
    firstEditor_ = editor;
    cachedEngineType_ = SYNTH_ENGINE_INVALID;
    cachedEditor_ = nullptr;
}

EditorEngine* ScreenEditor::activeEditor() const {
    EditorEngine* engine = editorForEngine();
    if (engine == nullptr) {
        return nullptr;
    }
    if (engine->drawsWholeScreen()) {
        return engine;
    }
    int page = synthState_->fullState_.mainPage;
    if (engine->getEngineMenu(page) != nullptr) {
        return engine;
    }
    if (engine->getCommonPage(page) != COMMON_PAGE_NONE) {
        return &commonEditorInstance;
    }
    return nullptr;
}

bool ScreenEditor::isWholeScreen() const {
    const EditorEngine* editor = editorForEngine();
    return editor != nullptr && editor->drawsWholeScreen();
}

SynthEngineType ScreenEditor::currentEngineType() const {
    return (SynthEngineType)synthState_->mixerState_.instrumentState_[currentTimbre_].engine;
}

EditorEngine* ScreenEditor::editorForEngine() const {
    SynthEngineType type = currentEngineType();
    if (cachedEditor_ != nullptr && cachedEngineType_ == type) {
        return cachedEditor_;
    }
    for (EditorEngine* editor = firstEditor_; editor != nullptr; editor = editor->nextEditor_) {
        if (editor->getEngineType() == type) {
            cachedEngineType_ = type;
            cachedEditor_ = editor;
            return editor;
        }
    }
    cachedEngineType_ = type;
    cachedEditor_ = nullptr;
    return nullptr;
}

const struct EditorMenu* ScreenEditor::getMainMenu(int page) const {
    EditorEngine* engine = editorForEngine();
    if (engine == nullptr) {
        return nullptr;
    }
    const struct EditorMenu* menu = engine->getEngineMenu(page);
    if (menu != nullptr) {
        return menu;
    }
    int commonPage = engine->getCommonPage(page);
    if (commonPage != COMMON_PAGE_NONE) {
        return commonEditorInstance.getCommonMenu(commonPage);
    }
    return nullptr;
}

const struct EditorMenu* ScreenEditor::currentEditMenu() const {
    return getMainMenu(synthState_->fullState_.mainPage);
}

const char* ScreenEditor::mainMenuName(int button) const {
    const struct EditorMenu* menu = getMainMenu(button);
    return menu != nullptr ? menu->mainMenuName : "";
}

void ScreenEditor::markPresetModified(int timbre) {
    presetModifed_[timbre] = true;
    if (timbre == currentTimbre_) {
        displayPreset();
    }
}

void ScreenEditor::drawAlgorithm() {
    EditorEngine* editor = editorForEngine();
    if (editor != nullptr) {
        editor->drawAlgorithm();
        drawMeter();
    }
}

void ScreenEditor::drawMeter() {
    Rect rect;
    MeterColors colors;
    if (getMeterGeometry(currentTimbre_, rect)) {
        getMeterColors(currentTimbre_, colors);
        drawTimbreMeter(tft_, synthState_, currentTimbre_, rect, colors, getMeterVertical(currentTimbre_), true);
    }
}

void ScreenEditor::newTimbre(int timbre) {
    infoPopupVisible_ = false;
    currentTimbre_ = timbre;
    for (int e = 0; e < NUMBER_OF_ENCODERS; e++) {
        valueChangedCounter_[e] = 0;
    }
    EditorEngine* editor = editorForEngine();
    if (editor != nullptr) {
        const EditorTheme& theme = editor->getTheme();
        tft_->setOscilloPosition(theme.oscilloX, theme.oscilloY);
        tft_->setOscilloSize(theme.oscilloW, theme.oscilloH);
        tft_->setOscilloTraceColor(theme.oscilloTraceColor);
        tft_->setOscilloPictureColor(theme.buttonColor);
        tft_->setOscilloColors(theme.oscilloColors, theme.backgroundColor);
        tft_->setAlgoPosition(theme.algoX, theme.algoY);
        tft_->setAlgoColor(theme.algoColor);
        editor->newTimbre();
    }
}

void ScreenEditor::refreshWholeScreen(int& refreshStatus, int& endRefreshStatus) {
    if (refreshStatus >= 20) {
        tft_->pauseRefresh();
        // From one page to another, the header does not change.
        if (refreshStatus > 20 || synthState_->fullState_.mainPage == -1 || !wholeScreenShown_) {
            tft_->clear(editorForEngine()->getTheme().backgroundColor);
            displayPreset();
        }
        refreshOscilloBG();
        editorForEngine()->drawWholeScreen();
        wholeScreenShown_ = true;
    }
    refreshStatus = 0;
    endRefreshStatus = 0;
}

void ScreenEditor::refreshEditorByStep(int& refreshStatus, int& endRefreshStatus) {
    EditorEngine* engineEditor = editorForEngine();
    if (engineEditor == nullptr) {
        return;
    }

    if (engineEditor->drawsWholeScreen()) {
        refreshWholeScreen(refreshStatus, endRefreshStatus);
        return;
    }

    // The info popup covers the screen: drop partial refreshes, but let a full
    // redraw (status >= 20) through, which also clears the flag.
    if (infoPopupVisible_) {
        if (refreshStatus < 20) {
            refreshStatus = 0;
            endRefreshStatus = 0;
            return;
        }
        infoPopupVisible_ = false;
    }

    tft_->setOscilloPosition(engineEditor->getTheme().oscilloX, engineEditor->getTheme().oscilloY);
    tft_->setOscilloSize(engineEditor->getTheme().oscilloW, engineEditor->getTheme().oscilloH);
    tft_->setOscilloTraceColor(engineEditor->getTheme().oscilloTraceColor);
    tft_->setOscilloPictureColor(engineEditor->getTheme().buttonColor);
    tft_->setOscilloColors(engineEditor->getTheme().oscilloColors, engineEditor->getTheme().backgroundColor);
    tft_->setAlgoPosition(engineEditor->getTheme().algoX, engineEditor->getTheme().algoY);
    tft_->setAlgoColor(engineEditor->getTheme().algoColor);

    if (wholeScreenShown_) {
        wholeScreenShown_ = false;
        tft_->releaseCanvas();
        refreshStatus = synthState_->fullState_.mainPage == -1 ? 20 : 21;
        endRefreshStatus = 0;
    }

    // The selected page may not exist for the current engine (e.g. after an
    // engine switch): fall back to the main menu instead of drawing nothing.
    if (synthState_->fullState_.mainPage >= 0 && activeEditor() == nullptr) {
        synthState_->fullState_.mainPage = -1;
        refreshStatus = 20;
        endRefreshStatus = 0;
    }

    if (synthState_->fullState_.mainPage == -1) {
        switch (refreshStatus) {
        case 20:
            tft_->pauseRefresh();
            tft_->clear(engineEditor->getTheme().backgroundColor);
            refreshOscilloBG();
            displayPreset();
            tft_->oscilloForceNextDisplay();
            break;
        case 19:
        case 18:
        case 17:
        case 16:
        case 15:
        case 14: {
            int button = 19 - refreshStatus;
            const EditorTheme& theme = engineEditor->getTheme();
            if (button == 5 && getMainMenu(5) == nullptr && engineEditor->hasInfo()) {
                tft_->drawButton(5, BUTTON_TYPE_ACTION, "Info", theme.buttonColor);
            } else {
                const char* name = mainMenuName(button);
                tft_->drawButton(button, name[0] != 0 ? BUTTON_TYPE_TAB : BUTTON_TYPE_EMPTY, name, theme.buttonColor);
            }
            break;
        }
        case 13:
            engineEditor->displayEditorTitle();
            break;
        case 11:
            break;
        case 10:
            engineEditor->drawAlgorithm();
            drawMeter();
            break;
        }
    } else {
        EditorEngine* editor = activeEditor();
        const struct EditorMenu* editMenu = currentEditMenu();
        if (editor == nullptr || editMenu == nullptr) {
            return;
        }
        if (editor->editPage() >= editMenu->buttonCount) {
            editor->setEditPage(0);
        }
        const struct EditorPageButton* page = editMenu->buttons[editor->editPage()];

        switch (refreshStatus) {
        case 21:
            tft_->pauseRefresh();
            tft_->clear(engineEditor->getTheme().backgroundColor);
            refreshOscilloBG();
            displayPreset();
            tft_->oscilloForceNextDisplay();
            engineEditor->drawAlgorithm();
            drawMeter();
            break;
        case 20: {
            const EditorTheme& theme = editor->getTheme();
            const EditorTheme& engineTheme = engineEditor->getTheme();
            const TFT_COLOR background = engineTheme.backgroundColor;
            const TFT_COLOR labelBackground = engineTheme.pageLabelBackground;
            const int pageLabelY = engineTheme.paramY;
            const TFT_COLOR labelColor = labelBackground != COLOR_NONE ? labelBackground : background;
            tft_->pauseRefresh();
            tft_->fillArea(0, 40, 240, ParamCell::top(3) + ParamCell::HEIGHT - 40, background);
            tft_->fillArea(0, pageLabelY - 1, 240, Font_Large.height + 1, labelColor);
            tft_->setCursorInPixel(engineTheme.paramX, pageLabelY);
            tft_->setCharBackgroundColor(labelColor);
            tft_->setCharColor(theme.pageLabelColor);
            editor->printPageHeader();
            tft_->print(page->states[editor->getButtonState(page)]->stateLabel);
            editor->preparePage();
            break;
        }
        case 18:
        case 17:
        case 16:
        case 15:
        case 14:
        case 13: {
            int button = 18 - refreshStatus;
            editor->drawEditorButton(button, editMenu, page);
            break;
        }
        case 6:
        case 5:
        case 4:
        case 3:
        case 2:
        case 1:
            editor->displayParamValue(6 - refreshStatus);
            break;
        }
    }

    if (refreshStatus == endRefreshStatus) {
        endRefreshStatus = 0;
        refreshStatus = 0;
    }
}

void ScreenEditor::slowTick() {
    if (infoPopupVisible_) {
        return;
    }
    EditorEngine* editor = activeEditor();
    EditorEngine* engineEditor = editorForEngine();
    if (editor != nullptr) {
        editor->slowTick();
    }
    // Also tick the engine editor when a shared page (e.g. Arp/Fx) is active,
    // or on the engine main page (mainPage == -1) where no page editor exists.
    if (engineEditor != nullptr && engineEditor != editor) {
        engineEditor->slowTick();
    }

    // Revert the generic value-changed flash.
    if (editor != nullptr) {
        for (int e = 0; e < NUMBER_OF_ENCODERS; e++) {
            if (valueChangedCounter_[e] == 0) {
                continue;
            }
            valueChangedCounter_[e]--;
            if (valueChangedCounter_[e] != 0) {
                continue;
            }
            if (synthState_->fullState_.mainPage == -1) {
                continue;
            }
            // Only repaint if the slot still holds the same parameter (guards
            // against a page change between the change and the revert).
            const EditorSlot slot = editor->slotForEncoder(e);
            if (slot.kind == EditorSlotKind::Param && slot.id == changedParamId_[e] && slot.context == changedContext_[e]) {
                editor->displayParamValue(e);
            }
        }
    }
}

void ScreenEditor::mainLoopTask() {
    if (infoPopupVisible_) {
        return;
    }
    EditorEngine* editor = activeEditor();
    EditorEngine* engineEditor = editorForEngine();
    if (editor != nullptr) {
        editor->mainLoopTask();
    }
    if (engineEditor != nullptr && engineEditor != editor) {
        engineEditor->mainLoopTask();
    }
}

bool ScreenEditor::getMeterGeometry(int timbre, Rect& rect) {
    if (infoPopupVisible_ || timbre != currentTimbre_) {
        return false;
    }
    EditorEngine* editor = activeEditor();
    if (editor != nullptr && editor->getMeterGeometry(timbre, rect)) {
        return true;
    }
    EditorEngine* engineEditor = editorForEngine();
    if (engineEditor != nullptr && engineEditor != editor) {
        return engineEditor->getMeterGeometry(timbre, rect);
    }
    return false;
}

void ScreenEditor::getMeterColors(int timbre, MeterColors& colors) {
    if (timbre != currentTimbre_) {
        return;
    }
    EditorEngine* engineEditor = editorForEngine();
    if (engineEditor != nullptr) {
        engineEditor->getMeterColors(colors);
    }
}

bool ScreenEditor::getMeterVertical(int timbre) {
    if (timbre != currentTimbre_) {
        return false;
    }
    EditorEngine* engineEditor = editorForEngine();
    return engineEditor != nullptr && engineEditor->getMeterVertical();
}

struct Pfm3Preset* ScreenEditor::pfm3Preset() const {
    Preenfm3Engine* engine = SynthEngineFactory::getPfm3(currentTimbre_);
    return engine != nullptr ? engine->getPfm3Preset() : nullptr;
}

void ScreenEditor::displayPreset() {
    const EditorTheme& theme = editorForEngine()->getTheme();

    tft_->drawHeader(theme.buttonColor);

    // Only the number has the colour of the instrument.
    const TFT_COLOR instrumentBackground = (TFT_COLOR)(COLOR_INSTRUMENT_1 + currentTimbre_);
    tft_->fillArea(0, 0, 16, TFT_HEADER_BAR_HEIGHT, instrumentBackground);
    tft_->setCharBackgroundColor(instrumentBackground);
    tft_->setCharColor(COLOR_BLACK);
    tft_->setCursorInPixel(3, 2);
    tft_->print((char)('0' + currentTimbre_ + 1));

    tft_->setCharBackgroundColor(COLOR_BUTTON);
    tft_->setCharColor(COLOR_WHITE);
    tft_->setCursorInPixel(22, 2);
    tft_->print(synthState_->getTimbre(currentTimbre_)->getPresetName());
    tft_->setCharColor(COLOR_YELLOW);
    if (presetModifed_[currentTimbre_]) {
        tft_->print('*');
    }
    tft_->setCharBackgroundColor(theme.backgroundColor);
}

void ScreenEditor::resetAllPresetModified() {
    for (int k = 0; k < NUMBER_OF_TIMBRES; k++) {
        presetModifed_[k] = false;
    }
}

void ScreenEditor::setPresetModified(int timbre, bool state) {
    presetModifed_[timbre] = state;
}

void ScreenEditor::encoderTurned(int encoder, int ticks) {
    struct FullState* fullState = &(synthState_->fullState_);

    if (unlikely(fullState->mainPage == -1 && !isWholeScreen())) {
        return;
    }

    EditorEngine* editor = activeEditor();
    if (editor != nullptr) {
        editor->encoderTurned(encoder, ticks);
    }
}

void ScreenEditor::newEngineParamValue(int& refreshStatus, int timbre, int paramId, int context, float oldValue, float newValue) {
    EditorEngine* editor = activeEditor();
    if (editor == nullptr) {
        return;
    }
    editor->newEngineParamValue(refreshStatus, timbre, paramId, context, oldValue, newValue);
    // Generic transient "value changed" flash.
    if (synthState_->fullState_.mainPage == -1) {
        return;
    }
    for (int e = 0; e < NUMBER_OF_ENCODERS; e++) {
        const EditorSlot slot = editor->slotForEncoder(e);
        if (slot.kind == EditorSlotKind::Param && slot.id == (uint16_t)paramId && slot.context == (uint8_t)context) {
            valueChangedCounter_[e] = 4;
            changedParamId_[e] = (uint16_t)paramId;
            changedContext_[e] = (uint8_t)context;
            editor->displayParamValueChanged(e);
        }
    }
}

// Main loop only: repaint every parameter value of the current page from the
// model. Used when a MIDI-driven change was recorded while the editor was up.
void ScreenEditor::refreshParamValues() {
    EditorEngine* editor = activeEditor();
    if (editor == nullptr || synthState_->fullState_.mainPage == -1) {
        return;
    }
    for (int e = 0; e < NUMBER_OF_ENCODERS; e++) {
        editor->displayParamValue(e);
    }
}

void ScreenEditor::encoderTurnedWhileButtonPressed(int encoder, int ticks, int button) {

    EditorEngine* editor = activeEditor();
    if (editor != nullptr) {
        editor->encoderTurnedWhileButtonPressed(encoder, ticks, button);
    }
}

bool ScreenEditor::buttonHeld(int button) {
    EditorEngine* editor = activeEditor();
    return editor != nullptr && editor->buttonHeld(button);
}

void ScreenEditor::twoButtonsPressed(int button1, int button2) {
    EditorEngine* editor = activeEditor();
    if (editor != nullptr) {
        editor->twoButtonsPressed(button1, button2);
    }
}

// The page can change while the button is held.
void ScreenEditor::buttonReleased(int button) {
    EditorEngine* active = activeEditor();
    EditorEngine* engine = editorForEngine();
    if (active != nullptr) {
        active->buttonReleased(button);
    }
    if (engine != nullptr && engine != active) {
        engine->buttonReleased(button);
    }
}

void ScreenEditor::buttonPressed(int button) {
    if (infoPopupVisible_) {
        hideInfoPopup();
        return;
    }
    if (isWholeScreen()) {
        EditorEngine* engineEditor = editorForEngine();
        // The editor can open a common page only after some presses.
        engineEditor->buttonPressed(button);
        if (engineEditor->getCommonPage(button) != COMMON_PAGE_NONE) {
            buttonPressedMenuPage(button);
        }
        synthState_->propagateNewScreenPage();
        return;
    }
    if (button == BUTTON_BACK) {
        if (synthState_->fullState_.mainPage == -1) {
            return;
        }
        // The editors leave their page on MENU
        button = BUTTON_SWITCH_MENU;
    }
    if (synthState_->fullState_.mainPage == -1) {
        if (button == 5) {
            EditorEngine* engineEditor = editorForEngine();
            if (engineEditor != nullptr && engineEditor->hasInfo()) {
                showInfoPopup();
                return;
            }
        }
        buttonPressedMenuPage(button);
    } else {
        EditorEngine* editor = activeEditor();
        if (editor != nullptr) {
            const int page = synthState_->fullState_.mainPage;
            editor->buttonPressed(button);
            EditorEngine* engineEditor = editorForEngine();
            if (synthState_->fullState_.mainPage == -1 && engineEditor != nullptr) {
                const int parentPage = engineEditor->getParentPage(page);
                if (parentPage != -1) {
                    synthState_->fullState_.mainPage = parentPage;
                    engineEditor->setEditPage(engineEditor->editPageSelected(parentPage));
                }
            }
        } else {
            // No editor for this page (e.g. engine switched while on a page
            // that the new engine does not provide): go back to the menu.
            synthState_->fullState_.mainPage = -1;
        }
    }

    synthState_->propagateNewScreenPage();
}

void ScreenEditor::buttonPressedMenuPage(int button) {
    if (button >= BUTTON_SWITCH_1 && button <= BUTTON_SWITCH_6 && getMainMenu(button) != nullptr) {
        synthState_->fullState_.mainPage = button;
        EditorEngine* editor = activeEditor();
        int editPage = editor != nullptr ? editor->editPageSelected(button) : 0;
        const struct EditorMenu* editMenu = currentEditMenu();
        if (editMenu != nullptr && editPage >= editMenu->buttonCount) {
            editPage = 0;
        }
        if (editor != nullptr) {
            editor->setEditPage(editPage);
        }
    }
}

void ScreenEditor::displayPopup(TFT_COLOR color, const char* text, uint8_t length) {
    const EditorTheme& theme = editorForEngine()->getTheme();
    tft_->fillArea(60, 66, 120, 36, color);
    tft_->fillArea(62, 68, 116, 32, theme.backgroundColor);
    tft_->setCharBackgroundColor(theme.backgroundColor);
    tft_->setCharColor(color);
    tft_->setCursorInPixel(119 - ((length * 11) / 2), 75);
    tft_->print(text);
    tft_->waitCycle(500);
    synthState_->propagateNewScreenPage();
}

void ScreenEditor::showInfoPopup() {
    EditorEngine* engineEditor = editorForEngine();
    if (engineEditor == nullptr) {
        return;
    }
    const EditorInfo info = engineEditor->getInfo();
    const EditorTheme& theme = engineEditor->getTheme();

    // The popup covers the oscilloscope: stop the live trace from being drawn
    // over it. hideInfoPopup() -> newScreenPage() re-enables it.
    tft_->setOscilloEnabled(false);

    // Full-height popup: from (4,4) down to 4 px above the button area.
    const uint8_t x = 4;
    const uint16_t y = 4;
    const uint8_t w = 232;
    const uint16_t h = 260;
    tft_->fillArea(x, y, w, h, theme.infoPopupBorder);
    tft_->fillArea(x + 2, y + 2, w - 4, h - 4, theme.infoPopupBackground);
    tft_->setCharBackgroundColor(theme.infoPopupBackground);

    if (info.title != nullptr) {
        int length = getLength(info.title);
        tft_->setCharColor(theme.infoPopupTitle);
        tft_->setCursorInPixel(x + (w - length * Font_Large.stepX) / 2, y + 16);
        tft_->print(info.title);
    }

    tft_->setCharColor(theme.infoPopupText);
    if (info.line != nullptr) {
        for (int k = 0; k < EDITOR_INFO_MAX_LINES && info.line[k] != nullptr; k++) {
            if (info.line[k][0] == 0) {
                continue;
            }
            int length = getLength(info.line[k]);
            tft_->setCursorInPixel(x + (w - length * Font_Small.stepX) / 2, y + 52 + k * (Font_Small.stepY + 2));
            tft_->printSmallChars(info.line[k]);
        }
    }

    infoPopupVisible_ = true;
}

void ScreenEditor::hideInfoPopup() {
    if (!infoPopupVisible_) {
        return;
    }
    infoPopupVisible_ = false;
    // The popup covers the whole editor area: redraw everything.
    synthState_->propagateNewScreenPage();
}

void ScreenEditor::buttonLongPressed(int instrument, int button) {
    if (infoPopupVisible_) {
        hideInfoPopup();
        return;
    }
    EditorEngine* editor = activeEditor();
    if (editor != nullptr) {
        editor->buttonLongPressed(instrument, button);
    }
}

void ScreenEditor::refreshOscilloBG() {
    EditorEngine* editor = activeEditor();
    if (editor == nullptr) {
        // Main-page menu (mainPage == -1) or invalid page: still clear/redraw
        // the oscilloscope background for the current engine.
        editor = editorForEngine();
    }
    if (editor != nullptr) {
        editor->refreshOscilloBG();
    }

    // Engines that draw their own visualisation (ROM waveform) disable the
    // live audio oscilloscope; the trace is then dropped by the TFT.
    EditorEngine* engineEditor = editorForEngine();
    // The shared pages always draw their picture there.
    bool liveOscillo = (synthState_->fullState_.synthMode == SYNTH_MODE_EDITOR) &&
                       (engineEditor == nullptr || engineEditor->wantsLiveOscillo() || editor == &commonEditorInstance);
    tft_->setOscilloEnabled(liveOscillo);
}
