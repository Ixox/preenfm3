/*
 * Copyright 2026 Xavier Hosxe
 *
 * Author: Xavier Hosxe (xavier . hosxe (at) gmail . com)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "EditorEngine.h"

#include <string.h>

#include "ScreenEditor.h"
#include "SynthState.h"


void EditorEngine::displayEditorTitle() {
    const char* title = getTitleText();
    const int length = (int)strlen(title);
    const int textX = 120 - (length * Font_Large.stepX) / 2;
    tft_->fillArea(20, 40, 200, 80, getTheme().titleBackgroundColor);
    tft_->setCursorInPixel(textX, 70);
    tft_->print(title, getTheme().titleTextColor, getTheme().titleBackgroundColor);
}

void EditorEngine::drawLiteTag(TftDisplay* tft, int bottom) {
    const int w = 4 * Font_Small.stepX + 8;
    const int h = Font_Small.height + 2;
    const int x = TFT_WIDTH - 5 - w;
    const int y = bottom - h;
    // Round corners.
    tft->fillArea(x + 2, y, w - 4, h, COLOR_ORANGE);
    tft->fillArea(x + 1, y + 1, 1, h - 2, COLOR_ORANGE);
    tft->fillArea(x + w - 2, y + 1, 1, h - 2, COLOR_ORANGE);
    tft->fillArea(x, y + 2, 1, h - 4, COLOR_ORANGE);
    tft->fillArea(x + w - 1, y + 2, 1, h - 4, COLOR_ORANGE);
    tft->setCharColor(COLOR_BLACK);
    tft->setCharBackgroundColor(COLOR_ORANGE);
    tft->setCursorInPixel(x + 4, y + 1);
    tft->printSmallChars("LITE");
    tft->setCharBackgroundColor(COLOR_BLACK);
}

void EditorEngine::requestParamCell(int encoder) {
    if (slotForEncoder(encoder).kind == EditorSlotKind::Empty) {
        return;
    }
    // The first row has the lines of the matrix under it.
    tft_->drawCanvas(this, (uint8_t)encoder, (uint16_t)(ParamCell::top(encoder) - ParamCell::TILE_MARGIN),
                     encoder < 3 ? ParamCell::PITCH_Y + ParamCell::TILE_MARGIN : ParamCell::TILE_HEIGHT);
}

void EditorEngine::drawPageInfo() {
    tft_->drawCanvas(this, ZONE_PAGE_INFO, PAGE_MARK_Y, PAGE_MARK_H);
}

void EditorEngine::paintCanvas(int zone, Canvas& canvas) {
    if (zone == ZONE_PAGE_INFO) {
        const EditorTheme& theme = getTheme();
        char text[16];
        if (getPageInfo(text)) {
            canvas.fill(Canvas::WIDTH - 124, PAGE_MARK_Y, 124, PAGE_MARK_H - 1, canvasShade(theme.backgroundColor, 100));
            canvas.textRight(text, Canvas::WIDTH - 4, PAGE_TITLE_Y + 3, canvasShade(COLOR_GRAY_LIGHT, 100));
        }
        canvas.fill(PAGE_MARK_X + PAGE_MARK_W, PAGE_MARK_Y + PAGE_MARK_H - 1, Canvas::WIDTH, 1, canvasShade(theme.buttonColor, 50));
        return;
    }
    if (zone >= NUMBER_OF_ENCODERS) {
        return;
    }
    ParamCell cell;
    readParamCell(zone, cell);
    if (!cell.isEmpty()) {
        paintParamCell(canvas, zone, cell);
    }
}

void EditorEngine::paintParamCell(Canvas& canvas, int encoder, const ParamCell& cell) {
    const EditorTheme& theme = getTheme();
    cell.paint(canvas, encoder, theme.buttonColor, theme.backgroundColor, cellChangedColor(encoder));
}

uint8_t EditorEngine::getButtonState(uint8_t buttonId) const {
    if (buttonId >= BUTTONID_ENGINE_PAGE_1 && buttonId <= BUTTONID_ENGINE_PAGE_16) {
        return enginePageState_[buttonId - BUTTONID_ENGINE_PAGE_1];
    }
    return synthState_->fullState_.buttonState[buttonId];
}

uint8_t EditorEngine::getButtonState(const struct EditorPageButton* page) const {
    uint8_t state = getButtonState(page->buttonId);
    if (state >= (uint8_t)page->stateCount) {
        state = 0;
    }
    return state;
}

uint8_t& EditorEngine::buttonStateRef(uint8_t buttonId) {
    if (buttonId >= BUTTONID_ENGINE_PAGE_1 && buttonId <= BUTTONID_ENGINE_PAGE_16) {
        return enginePageState_[buttonId - BUTTONID_ENGINE_PAGE_1];
    }
    return synthState_->fullState_.buttonState[buttonId];
}

const struct EditorMenu* EditorEngine::currentEditMenu() const {
    return parent_->getMainMenu(synthState_->fullState_.mainPage);
}

const struct EditorPageButton* EditorEngine::currentPage() const {
    const struct EditorMenu* editMenu = currentEditMenu();
    if (editMenu == nullptr) {
        return nullptr;
    }
    int editPage = editPage_;
    if (editPage >= editMenu->buttonCount) {
        editPage = 0;
    }
    return editMenu->buttons[editPage];
}

EditorSlot EditorEngine::slotForEncoder(int encoder) const {
    const struct EditorPageButton* page = currentPage();
    if (page == nullptr) {
        EditorSlot none = {EditorSlotKind::Empty, 0, 0};
        return none;
    }
    return page->states[getButtonState(page)]->slots[encoder];
}

int EditorEngine::currentTimbre() const {
    return synthState_->getCurrentTimbre();
}

void EditorEngine::drawOperatorSelector(int button, int maxOperator) {
    tft_->drawButtonPair(button, (button - 3) * 2, maxOperator, operatorNumber_,
                         synthState_->fullState_.buttonState[BUTTONID_OPERATOR_1_2 + button - 3], getTheme().buttonColor);
}

void EditorEngine::drawMatrixSelector(int button, uint8_t pageButtonId, int maxRow) {
    const FullState& fs = synthState_->fullState_;
    tft_->drawButtonPair(button, button * 2, maxRow, editPage_ * 2 + fs.buttonState[pageButtonId],
                         fs.buttonState[BUTTONID_MATRIX_1_2 + button], getTheme().buttonColor);
}

void EditorEngine::selectOperator(int button, int maxOperator) {
    FullState& fs = synthState_->fullState_;
    uint8_t buttonSelected = button - BUTTON_SWITCH_4;
    uint8_t currentButton = operatorNumber_ >> 1;
    uint8_t buttonId = BUTTONID_OPERATOR_1_2 + buttonSelected;
    uint8_t newButtonState = fs.buttonState[buttonId];
    if (buttonSelected == currentButton) {
        newButtonState = (newButtonState + 1) & 0x1;
    }
    uint8_t newOperatorSelect = buttonSelected * 2 + newButtonState;
    if (newOperatorSelect <= maxOperator) {
        operatorNumber_ = newOperatorSelect;
        fs.buttonState[buttonId] = newButtonState;
        updatePage();
    }
}

void EditorEngine::drawEditorButtonDefault(int button, const struct EditorMenu* editMenu, const struct EditorPageButton* page) {
    const TFT_COLOR color = getTheme().buttonColor;
    if (button < editMenu->buttonCount) {
        const struct EditorPageButton* buttonPage = editMenu->buttons[button];
        tft_->drawButton(button, editPage_ == button ? BUTTON_TYPE_TAB_SELECTED : BUTTON_TYPE_TAB, buttonPage->buttonLabel, color,
                         buttonPage->stateCount, getButtonState(buttonPage));
    } else {
        tft_->drawButton(button, BUTTON_TYPE_EMPTY, "", color);
    }
}
