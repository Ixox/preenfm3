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

#ifndef EDITOR_ENGINE_H
#define EDITOR_ENGINE_H

#include "Common.h"
#include "FirmwareTftDisplay.h"
#include "ParamCell.h"
#include "ScreenTypes.h"
#include "engine/pfm3/Pfm3Param.h"

class SynthState;
class ScreenEditor;

// Per-engine UI colours. Defaults reproduce the historic PFM3 look.
struct EditorTheme {
    // Buttons, header, page title and parameters. The darker shades are made from it
    TFT_COLOR buttonColor = COLOR_CYAN;
    TFT_COLOR titleTextColor = COLOR_BLUE_LIGHT;
    TFT_COLOR titleBackgroundColor = COLOR_BLUE_VERY_DARK;

    TFT_COLOR backgroundColor = COLOR_BLACK;
    uint8_t oscilloX = 0;
    uint8_t oscilloY = 160;
    uint8_t algoX = 160;
    uint8_t algoY = 160;
    // Carriers of the algorithm. The modulators are darker.
    TFT_COLOR algoColor = COLOR_BLUE_LIGHT;
    uint8_t oscilloW = 160;
    uint8_t oscilloH = 100;
    // Colour of the live audio oscilloscope trace. A shape, an envelope or a
    // LFO is drawn in buttonColor, with the trace in grey.
    TFT_COLOR oscilloTraceColor = COLOR_CYAN_LIGHT;
    // Box of the oscilloscope and of its pictures
    OscilloColors oscilloColors;
    // Level meter for the editor screen. Width 0 = no meter.
    Rect meterRect = {0, 0, 0, 0};
    MeterColors meterColors;
    bool meterVertical = false;

    // "Info" popup (credits). The title is always drawn large; the lines small.
    TFT_COLOR infoPopupBorder = COLOR_WHITE;
    TFT_COLOR infoPopupBackground = COLOR_BLACK;
    TFT_COLOR infoPopupTitle = COLOR_WHITE;
    TFT_COLOR infoPopupText = COLOR_GRAY_LIGHT;
};

// Safety cap for the info popup: the parser stops at the first nullptr line or
// when this many lines have been drawn, whichever comes first.
#define EDITOR_INFO_MAX_LINES 12

/*
 * Credits shown by the generic "Info" popup. `title` is drawn large; the lines
 * are drawn small from a nullptr-terminated array. "" draws a blank line.
 */
struct EditorInfo {
    const char* title;
    const char* const* line;
};

enum CommonPage { COMMON_PAGE_NONE = -1, COMMON_PAGE_ARP_FX = 0, COMMON_PAGE_ARP, COMMON_PAGE_COUNT };

struct EditorParamInfo {
    const char* name;
    const char* const* names;
    ParameterDisplayType displayType;
    const char* const* valueNames;
    const unsigned char* valueOrder;
    const unsigned char* valueOrderReversed;
    float min;
    float max;
    float step;
    float incValue;
    uint8_t nameCount;
};

enum class EditorSelectorKind : uint8_t {
    None = 0,
    Operator,
    MatrixRow,
};

/*
 * Common interface for editor pages.
 * ScreenEditor owns one implementation per engine plus one shared-page
 * editor, and dispatches to the active one. Calls are per page/note/block,
 * never per sample.
 */
class EditorEngine : public CanvasPainter {
public:
    // Virtual destructor: ScreenEditor deletes through this interface.
    virtual ~EditorEngine() {
    }

    // Generic slot for encoder `encoder` on the current page.
    EditorSlot slotForEncoder(int encoder) const;
    // Engine implemented by this editor.
    virtual SynthEngineType getEngineType() const = 0;
    // Display name of the engine.
    virtual const char* getTitleText() const = 0;
    // Logo of the engine, or nullptr: its name is shown instead. 100 px high at most.
    virtual const TftLogo* getLogo() const {
        return nullptr;
    }
    // Reduced version of the engine: the Mixer writes LITE over its logo.
    virtual bool isLite() const {
        return false;
    }
    // At the bottom right of a logo. `bottom` is the first row under the tag.
    static void drawLiteTag(TftDisplay* tft, int bottom);
    // Engine UI colours.
    virtual const EditorTheme& getTheme() const {
        return theme_;
    }
    // Credits for the generic "Info" popup. Editors with no info keep the
    // default (title == nullptr) and get no Info button.
    virtual EditorInfo getInfo() const {
        return EditorInfo{nullptr, nullptr};
    }
    bool hasInfo() const {
        return getInfo().title != nullptr;
    }
    // State of a page button. Engine-page ids are stored per editor so that
    // switching engines cannot reuse a stale, out-of-range state index.
    uint8_t getButtonState(uint8_t buttonId) const;
    // Same, clamped to the page's state count so a stale index from another
    // engine can never be used to index page->states[].
    uint8_t getButtonState(const struct EditorPageButton* page) const;
    // Menu for an engine-owned main page, or nullptr.
    virtual const struct EditorMenu* getEngineMenu(int page) const = 0;
    // Map an engine main page to a shared page, or COMMON_PAGE_NONE.
    virtual int getCommonPage(int page) const {
        return COMMON_PAGE_NONE;
    }
    // Page shown when leaving `page`: -1 is the engine main page.
    virtual int getParentPage(int page) const {
        (void)page;
        return -1;
    }
    // Type of bottom-row selector for `button`, if any.
    virtual EditorSelectorKind selectorKind(int button) const {
        (void)button;
        return EditorSelectorKind::None;
    }
    uint8_t editPage() const {
        return editPage_;
    }
    void setEditPage(uint8_t page) {
        editPage_ = page;
        updatePage();
    }
    uint8_t operatorNumber() const {
        return operatorNumber_;
    }
    void setOperatorNumber(uint8_t op) {
        operatorNumber_ = op;
        updatePage();
    }
    void setEditPageSelected(int mainPage, int editPage) {
        if (mainPage >= 0 && mainPage < 6) {
            editPageSelected_[mainPage] = editPage;
        }
    }
    int editPageSelected(int mainPage) const {
        if (mainPage < 0 || mainPage >= 6) {
            return 0;
        }
        return editPageSelected_[mainPage];
    }

    // Bind the editor to its owner, shared state and display.
    virtual void init(ScreenEditor* parent, SynthState* synthState, FirmwareTftDisplay* tft) = 0;
    // Draw the timbre's algorithm (editors without one do nothing).
    virtual void drawAlgorithm() {
    }
    // Draw the engine title on the editor main page.
    virtual void displayEditorTitle();
    // Page header prefix ("Op N" on operator pages, ...).
    virtual void printPageHeader() {
    }
    // Small text at the right of the page title, 15 characters at most. False without text.
    virtual bool getPageInfo(char* text) const {
        (void)text;
        return false;
    }
    // Line under the page title, and the text at its right.
    void drawPageInfo();
    // Draw one page button.
    virtual void drawEditorButton(int button, const struct EditorMenu* editMenu, const struct EditorPageButton* page) = 0;
    // Fill `cell` with the name, the value and the bar of encoder `encoder`.
    // Called when the cell is drawn. Without a name, nothing is drawn.
    virtual void readParamCell(int encoder, ParamCell& cell) = 0;
    // Extra work after the page header (operator highlight, hidden params, ...).
    virtual void preparePage() {
    }
    // Ask for the name and the value of encoder `encoder` (normal colour).
    void displayParamValue(int encoder) {
        changedCells_ &= (uint8_t)~(1u << encoder);
        requestParamCell(encoder);
    }
    // Same, with the transient "changed" colour.
    void displayParamValueChanged(int encoder) {
        changedCells_ |= (uint8_t)(1u << encoder);
        requestParamCell(encoder);
    }
    // Draws the cells asked by displayParamValue().
    void paintCanvas(int zone, Canvas& canvas) override;
    // An engine-specific parameter changed (engine-defined paramId); update UI feedback.
    virtual void newEngineParamValue(int& refreshStatus, int timbre, int paramId, int context, float oldValue, float newValue) {
        (void)refreshStatus;
        (void)timbre;
        (void)paramId;
        (void)context;
        (void)oldValue;
        (void)newValue;
    }
    // Slow UI tick, every 250 ms from the main loop: countdowns for value /
    // highlight flashes, and status repaints. Not a hard real-time deadline,
    // but it still must not block (it runs between TFT drains).
    virtual void slowTick() = 0;
    // Main-loop (thread mode) work. Runs outside the ISR, so it may do SD I/O.
    virtual void mainLoopTask() {
    }
    // Level-meter rectangle for `timbre` on this page (false = no meter).
    virtual bool getMeterGeometry(int timbre, Rect& rect) {
        (void)timbre;
        if (theme_.meterRect.w == 0) {
            return false;
        }
        rect = theme_.meterRect;
        return true;
    }
    void getMeterColors(MeterColors& colors) const {
        colors = theme_.meterColors;
    }
    bool getMeterVertical() const {
        return theme_.meterVertical;
    }
    // Encoder `encoder` moved by `ticks`.
    virtual void encoderTurned(int encoder, int ticks) = 0;
    // Encoder moved while `button` is held (fine edit / page change).
    virtual void encoderTurnedWhileButtonPressed(int encoder, int ticks, int button) {
    }
    // Button pressed.
    virtual void buttonPressed(int button) = 0;
    // Button down for BUTTON_HELD_MS. Returns true if the editor shows what the
    // encoders do with it: its release is then not a click.
    virtual bool buttonHeld(int button) {
        return false;
    }
    // Button released, after a short press too: hide what buttonHeld() or
    // encoderTurnedWhileButtonPressed() has shown.
    virtual void buttonReleased(int button) {
    }
    // button2 pressed while button1, one of the six page buttons, is down.
    virtual void twoButtonsPressed(int button1, int button2) {
    }
    // Button held: copy/paste and other long-press actions.
    virtual void buttonLongPressed(int instrument, int button) {
    }
    // Redraw the oscilloscope background for the current page.
    virtual void refreshOscilloBG() = 0;
    // An engine can draw everything under the header itself, with
    // FirmwareTftDisplay::drawCanvas(). ScreenEditor then skips the standard
    // layout, and also sends the buttons and the encoders on the main page.
    virtual bool drawsWholeScreen() const {
        return false;
    }
    // Ask for the rows 21 to 319. Animations go in mainLoopTask().
    virtual void drawWholeScreen() {
    }
    // Whether the live audio oscilloscope should be shown. Engines that draw
    // their own visualisation (e.g. ROM waveform) return false.
    virtual bool wantsLiveOscillo() const {
        return true;
    }
    // Called when the UI switches to another timbre.
    virtual void newTimbre() {
    }

    // Step-sequencer / arp-pattern cursor positions (PFM3/shared Arp page).
    virtual int getStepSelection(int which) const {
        return 0;
    }
    virtual int getPatternSelection() const {
        return 0;
    }

    // Generic page model (engine-neutral). Older editors may leave these unused.
    virtual const struct EditorMenu* getMenu(int page) const {
        (void)page;
        return nullptr;
    }
    // Update the current page's slots before they are read.
    virtual void updatePage() const {
    }
    virtual EditorParamInfo getParamInfo(EditorParamRef ref) const {
        (void)ref;
        EditorParamInfo info = {};
        return info;
    }
    virtual float getParamValue(EditorParamRef ref) const {
        (void)ref;
        return 0.0f;
    }
    virtual void setParamValue(EditorParamRef ref, float value, ParamSource src) {
        (void)ref;
        (void)value;
        (void)src;
    }
    virtual bool adjustParam(EditorParamRef ref, int ticks, ParamSource src) {
        (void)ref;
        (void)ticks;
        (void)src;
        return false;
    }
    virtual void drawRegion(uint16_t regionId, const Rect& rect) {
        (void)regionId;
        (void)rect;
    }
    virtual void customEncoderTurned(EditorSlot slot, int encoder, int ticks) {
        (void)slot;
        (void)encoder;
        (void)ticks;
    }
    virtual void paramChanged(EditorParamRef ref, float oldValue, float newValue, ParamSource src) {
        (void)ref;
        (void)oldValue;
        (void)newValue;
        (void)src;
    }

    // Linked list of registered editors (owned by ScreenEditor).
    EditorEngine* nextEditor_ = nullptr;

    // Title of a page: a mark at the left, and a line down to the right border.
    static const int PAGE_TITLE_X = 13, PAGE_TITLE_Y = 30, PAGE_MARK_X = 4, PAGE_MARK_Y = 27, PAGE_MARK_W = 4, PAGE_MARK_H = 23;

protected:
    // Zones of paintCanvas(). The first ones are the parameters.
    enum { ZONE_PAGE_INFO = NUMBER_OF_ENCODERS, ZONE_EDITOR };

    // Draw the cell of `encoder` again, with the same colour.
    void requestParamCell(int encoder);
    virtual void paintParamCell(Canvas& canvas, int encoder, const ParamCell& cell);
    // Colour of a value that has just changed.
    virtual TFT_COLOR changedColor() const {
        return COLOR_YELLOW;
    }
    // COLOR_NONE when the value of `encoder` has not just changed.
    TFT_COLOR cellChangedColor(int encoder) const {
        return ((changedCells_ >> encoder) & 1u) != 0 ? changedColor() : COLOR_NONE;
    }

    // Helpers for the current page; defined in EditorEngine.cpp.
    const struct EditorMenu* currentEditMenu() const;
    const struct EditorPageButton* currentPage() const;
    int currentTimbre() const;

    void drawOperatorSelector(int button, int maxOperator);
    void drawMatrixSelector(int button, uint8_t pageButtonId, int maxRow);
    void selectOperator(int button, int maxOperator);
    void drawEditorButtonDefault(int button, const struct EditorMenu* editMenu, const struct EditorPageButton* page);

    uint8_t& buttonStateRef(uint8_t buttonId);

    ScreenEditor* parent_ = nullptr;
    SynthState* synthState_ = nullptr;
    FirmwareTftDisplay* tft_ = nullptr;

    uint8_t changedCells_ = 0;
    uint8_t editPage_ = 0;
    uint8_t operatorNumber_ = 0;
    uint8_t editPageSelected_[6] = {0, 0, 0, 0, 0, 0};
    uint8_t enginePageState_[16] = {0, 0, 0, 0, 0, 0, 0, 0,
                                    0, 0, 0, 0, 0, 0, 0, 0};
    EditorTheme theme_;
};

#endif
