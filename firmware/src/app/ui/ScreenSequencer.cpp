/*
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

#include "SynthEngineFactory.h"
#include "ScreenSequencer.h"
#include "ScreenMeter.h"
#include "ScreenSequencerPositions.h"
#include "Sequencer.h"
#include "SynthState.h"
#include "TftDisplay.h"
#include "preenfm3.h"

// Sequencer colour palette (12 merged roles).
static const TFT_COLOR SEQ_COLOR_ACCENT = COLOR_YELLOW;           // highlight / active
static const TFT_COLOR SEQ_COLOR_ACCENT_DARK = COLOR_YELLOW_DARK; // chrome / inactive
static const TFT_COLOR SEQ_COLOR_TEXT = COLOR_WHITE;              // primary text / lines
static const TFT_COLOR SEQ_COLOR_TEXT_DIM = COLOR_GRAY_LIGHT;     // labels / readout
static const TFT_COLOR SEQ_COLOR_TEXT_FAINT = COLOR_GRAY;         // off / faint text
static const TFT_COLOR SEQ_COLOR_TEXT_DISABLED = COLOR_GRAY_DARK; // not editable
static const TFT_COLOR SEQ_COLOR_BG = COLOR_BLACK;                // backgrounds
static const TFT_COLOR SEQ_COLOR_BORDER = COLOR_GRAY_DARK;        // borders / beat bar bg
static const TFT_COLOR SEQ_COLOR_ALERT = COLOR_RED;               // warning / precount / playhead
static const TFT_COLOR SEQ_COLOR_ON = COLOR_GREEN;                // active layer / playing
static const TFT_COLOR SEQ_COLOR_OFF = COLOR_GRAY_DARK;           // inactive layer (pairs with ON)
static const TFT_COLOR SEQ_COLOR_STEP_NOTE = COLOR_BLUE;          // single-note block
static const TFT_COLOR SEQ_COLOR_STEP_CHORD = COLOR_CYAN_LIGHT;   // chord block / live flag
static const TFT_COLOR SEQ_COLOR_STEP_GATE = COLOR_ORANGE;        // gate underline

// Track page fields: editable in the current state vs not.
static const TFT_COLOR SEQ_COLOR_TRACK_EDITABLE = COLOR_GRAY;      // encoders act on it (off)
static const TFT_COLOR SEQ_COLOR_TRACK_IDLE = COLOR_GRAY_DARK;     // encoders don't act on it

#define SEQ_TAB_COUNT 6

const char* noteNames[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

static const char* const kPatternNames[] = {"Main", "Verse1", "Verse2", "Verse3", "Chorus1", "Chorus2", "Bridge", "Break",
                                            "Fill", "Drop",   "Alt",    "Outro",  "End",     "Var",     "Spare",  "Empty"};
static const int kPatternNameCount = sizeof(kPatternNames) / sizeof(kPatternNames[0]);
// Indexed by SeqChangeMode.
static const char* const kChangeNames[] = {"Bar", "Now", "Seq"};

static bool stepTiedToPrevious(const StepSeqValue* sequence, int s);
static int cellX(int i);

static inline int gridRowH(int bars) {
    return SEQ_GRID_H / bars;
}
static inline int gridBarH(int bars) {
    return gridRowH(bars) - SEQ_GRID_GAP;
}
static inline int gridCellW(int resolution) {
    return SEQ_GRID_W / resolution;
}

ScreenSequencer::ScreenSequencer() {
    seqPage_ = SEQ_PAGE_TRACK;
    helpPage_ = SEQ_PAGE_STEPS;
    trackState_ = 0;
    stepState_ = 0;
    editState_ = 0;
    grooveBottom_ = 0;
    editAltMode_ = 0;
    shownSequence_ = 0;
    stepSize_ = 1;
    stepCursor_ = 0;
    stepRedrawSequenceIndex_ = 0;
    playheadStep_ = -1;
    stepDelta_[0] = 0;
    stepDelta_[1] = 0;
    stepDelta_[2] = 0;
    stepDeltaInstrument_ = -1;
    stepDeltaCursor_ = -1;
    stepDeltaSize_ = 0;
    stepDeltaState_ = 0;
    stepDeltaSeq_ = -1;
    stepBaseEncoder_ = -1;
    drawnVolume_ = 0.0f;
    headerKey_ = 0xffffffff;
    beatColumn_ = -1;
    popupTicks_ = 0;
    popupText_[0] = 0;
    pendingDraw_ = 0;
    pendingFirstStep_ = 0;
    pendingLastStep_ = 0;
    drum_ = 0;
    drawnDrum_ = 0;
    drumGridKey_ = 0;
    drumDirtyLanes_ = 0;
    stepMenu_ = STEP_MENU_NONE;
    menuDrum_ = 0;
    menuStep_ = 0;
    actionAmount_ = 0;
    actionBoxes_ = false;
    actionEdit_ = false;
    heldButton_ = -1;
    heldLabels_ = 0;
    beatBlocks_ = 0;
    heldSince_ = 0;
    popupY_ = SEQ_POPUP_Y;
    helpSecondPage_ = false;
    actionSeed_ = 0;
}

// Drawing requested from an interrupt, done by mainLoopTask().
#define SEQ_PENDING_TRACK       (1u << 0) // refresh(14, 9)
#define SEQ_PENDING_BODY        (1u << 1) // refresh(16, 0)
#define SEQ_PENDING_CLOCK       (1u << 2) // refresh(17, 17)
#define SEQ_PENDING_ALL         (1u << 3) // refresh(21, 0)
#define SEQ_PENDING_REFRESH     (SEQ_PENDING_TRACK | SEQ_PENDING_BODY | SEQ_PENDING_CLOCK | SEQ_PENDING_ALL)
#define SEQ_PENDING_BEAT        (1u << 4)
#define SEQ_PENDING_STEP_TIC    (1u << 5)
#define SEQ_PENDING_PLAY_BUTTON (1u << 6)
#define SEQ_PENDING_STEPS       (1u << 7)

static inline bool inInterrupt() {
    return __get_IPSR() != 0;
}

void ScreenSequencer::refresh(int startRefreshStatus, int endRefreshStatus) {
    if (inInterrupt()) {
        uint32_t pending = SEQ_PENDING_TRACK;
        if (startRefreshStatus >= 18) {
            pending = SEQ_PENDING_ALL;
        } else if (startRefreshStatus == 17) {
            pending = SEQ_PENDING_CLOCK;
        } else if (startRefreshStatus >= 15) {
            pending = SEQ_PENDING_BODY;
        }
        __atomic_fetch_or(&pendingDraw_, pending, __ATOMIC_RELAXED);
        return;
    }
    // if we're already refreshing we keep the endRefreshStatus
    if (unlikely(*refreshStatusP_ != 0)) {
        *endRefreshStatusP_ = MIN(*endRefreshStatusP_, endRefreshStatus);
    } else {
        *endRefreshStatusP_ = endRefreshStatus;
    }
    *refreshStatusP_ = startRefreshStatus;
}

void ScreenSequencer::mainLoopTask() {
    if (unlikely(popupText_[0] != 0) && visible() && *refreshStatusP_ == 0) {
        drawPendingPopup();
    }
    // The header follows pattern, loop and swing changes, wherever they come from.
    if (visible() && seqPage_ != SEQ_PAGE_HELP && *refreshStatusP_ == 0 && tft_->getNumberOfPendingActions() < 100) {
        uint32_t key = headerKey();
        if (unlikely(key != headerKey_)) {
            headerKey_ = key;
            drawHeaderClock();
            drawHeaderPattern();
        }
        if (unlikely(beatBlocks() != beatBlocks_)) {
            displayBeat();
        }
    }
    if (likely(pendingDraw_ == 0)) {
        return;
    }
    // A refresh request waits for the one in flight to be over.
    const uint32_t wait = (*refreshStatusP_ != 0) ? SEQ_PENDING_REFRESH : 0;

    __disable_irq();
    const uint32_t pending = pendingDraw_ & ~wait;
    pendingDraw_ &= wait;
    const int firstStep = pendingFirstStep_;
    const int lastStep = pendingLastStep_;
    __enable_irq();

    if (!visible()) {
        return;
    }

    // Lowest start first: each request then includes the previous ones.
    if (pending & SEQ_PENDING_TRACK) {
        refresh(14, 9);
    }
    if (pending & SEQ_PENDING_BODY) {
        refresh(16, 0);
    }
    if (pending & SEQ_PENDING_CLOCK) {
        refresh(17, 17);
    }
    if (pending & SEQ_PENDING_ALL) {
        refresh(21, 0);
    }
    if (pending & SEQ_PENDING_PLAY_BUTTON) {
        refreshPlayButton();
    }
    if ((pending & SEQ_PENDING_STEPS) && seqPage_ == SEQ_PAGE_STEPS) {
        refreshEditedSteps(firstStep, lastStep);
    }
    if (pending & SEQ_PENDING_STEP_TIC) {
        sequencerStepTic();
    }
    if (pending & SEQ_PENDING_BEAT) {
        displayBeat();
    }
}

void ScreenSequencer::setSequencer(Sequencer* sequencer) {
    sequencer_ = sequencer;
}

bool ScreenSequencer::visible() const {
    return synthState_->fullState_.synthMode == SYNTH_MODE_SEQUENCER;
}

bool ScreenSequencer::isStepRecording() const {
    return visible() && seqPage_ == SEQ_PAGE_STEPS;
}

bool ScreenSequencer::isRecordArmed() const {
    return sequencer_->isRecording((uint8_t)synthState_->getCurrentTimbre());
}

bool ScreenSequencer::isCurrentMuted() const {
    return !sequencer_->isInstrumentAudible((uint8_t)synthState_->getCurrentTimbre());
}

void ScreenSequencer::muteChanged() {
    synthState_->updateInstrumentLeds();
}

void ScreenSequencer::newTimbre(int instrument, int& refreshStatus, int& endRefreshStatus) {
    // Exclusive recording follows the selected instrument.
    sequencer_->followRecording((uint8_t)instrument);
    shownSequence_ = sequencer_->getInstrumentStepSeq(instrument);
    if (seqPage_ == SEQ_PAGE_STEPS) {
        // A popup of the page closes: its buttons are drawn again too.
        endRefreshStatus = (stepMenu_ != STEP_MENU_NONE || refreshStatus != 0) ? 0 : 7;
        refreshStatus = 16;
        stepMenu_ = STEP_MENU_NONE;
    } else {
        refreshStatus = 21;
        endRefreshStatus = 0;
    }
}

void ScreenSequencer::refreshSequencerByStep(int instrument, int& refreshStatus, int& endRefreshStatus) {
    if (refreshStatus == 0) {
        return;
    }

    // newSynthMode() enters at 21; fold it into the header step.
    if (refreshStatus == 21) {
        refreshStatus = 20;
    }

    // Shared header (20..17)
    if (refreshStatus >= 17) {
        switch (refreshStatus) {
        case 20:
            popupTicks_ = 0;
            tft_->pauseRefresh();
            tft_->clear();
            tft_->fillArea(SEQ_SCREEN_X, SEQ_SCREEN_Y, SEQ_SCREEN_W, SEQ_HEADER_H, SEQ_COLOR_ACCENT_DARK);
            tft_->setCursorInPixel(SEQ_HEADER_TITLE_X, SEQ_HEADER_TITLE_Y);
            tft_->print("SEQ ", SEQ_COLOR_ACCENT, SEQ_COLOR_ACCENT_DARK);
            tft_->print(sequencer_->getSequenceName(), SEQ_COLOR_TEXT, SEQ_COLOR_ACCENT_DARK);
            break;
        case 19:
            drawHeaderClock();
            break;
        case 18:
            drawHeaderPattern();
            break;
        case 17:
            displayBeat();
            break;
        }
    } else if (refreshStatus <= 16 && refreshStatus >= 7) {
        // Page body.
        switch (seqPage_) {
        case SEQ_PAGE_TRACK:
            refreshTrackByStep(instrument, refreshStatus, endRefreshStatus);
            break;
        case SEQ_PAGE_STEPS:
            refreshStepSequencerByStep(instrument, refreshStatus, endRefreshStatus);
            break;
        default:
            refreshOtherPage(instrument, refreshStatus, endRefreshStatus);
            break;
        }
    } else if (refreshStatus <= 6 && refreshStatus >= 1) {
        drawBottomButton(6 - refreshStatus);
    }

    if (refreshStatus == endRefreshStatus) {
        endRefreshStatus = 0;
        refreshStatus = 0;
    }
}

void ScreenSequencer::refreshTrackByStep(int instrument, int& refreshStatus, int& endRefreshStatus) {
    switch (refreshStatus) {
    case 16:
        tft_->pauseRefresh();
        tft_->fillArea(SEQ_BODY_X, SEQ_TRACK_BODY_Y, SEQ_BODY_W, SEQ_TRACK_BODY_H, SEQ_COLOR_BG);
        break;
    case 15:
        // Cells of encoders 4 to 6. In the Solo and Mute states the encoders act
        // on the rows instead: no cells, only the name of the state.
        if (trackState_ == 0) {
            for (int i = 0; i < 3; i++) {
                tft_->fillArea(SEQ_STEP_BOX_X + i * SEQ_STEP_BOX_DX, SEQ_STEP_BOTTOM_Y, SEQ_STEP_BOX_W, SEQ_STEP_BOX_H,
                               COLOR_BLUE_VERY_DARK);
            }
        } else {
            const int length = 4;
            tft_->fillArea(SEQ_BODY_X, SEQ_STEP_BOTTOM_Y, SEQ_BODY_W, SEQ_STEP_BOX_H, SEQ_COLOR_BG);
            tft_->setCursorInPixel((SEQ_SCREEN_W - length * Font_Large.stepX) / 2,
                                   SEQ_STEP_BOTTOM_Y + (SEQ_STEP_BOX_H - Font_Large.height) / 2);
            tft_->print(trackState_ == 1 ? "SOLO" : "MUTE", SEQ_COLOR_ACCENT, SEQ_COLOR_BG);
        }
        break;
    case 14:
    case 13:
    case 12:
    case 11:
    case 10:
    case 9:
        drawTrackRow(instrument, 14 - refreshStatus);
        break;
    }
}

void ScreenSequencer::drawTrackRow(int instrument, int inst) {
    const int rowY = SEQ_TRACK_TOP + inst * SEQ_TRACK_ROW_PITCH;
    const int rowH = SEQ_TRACK_ROW_PITCH;
    bool muted = !sequencer_->isInstrumentAudible(inst);
    bool current = (inst == instrument);

    tft_->fillArea(SEQ_BODY_X, rowY, SEQ_BODY_W, rowH, SEQ_COLOR_BG);
    tft_->setCharBackgroundColor(SEQ_COLOR_BG);

    // Black number on the instrument's colour, gray on dark gray when silenced.
    const TFT_COLOR numberBackground = muted ? COLOR_GRAY_DARK : (TFT_COLOR)(COLOR_INSTRUMENT_1 + inst);
    // The last line of a row is a gap. The number and the frame of the selected
    // instrument also cover the gaps above and below them.
    const TFT_COLOR frameColor =
        sequencer_->isInstrumentAudible(instrument) ? (TFT_COLOR)(COLOR_INSTRUMENT_1 + instrument) : COLOR_GRAY;
    if (current) {
        tft_->fillArea(SEQ_TRACK_NUM_X - 3, rowY - 1, 16, rowH + 1, numberBackground);
    } else {
        tft_->fillArea(SEQ_TRACK_NUM_X - 3, rowY, 16, rowH - 1, numberBackground);
    }
    if (inst + 1 == instrument) {
        tft_->fillArea(SEQ_BODY_X, rowY + rowH - 1, SEQ_BODY_W, 1, frameColor);
    }
    tft_->setCharBackgroundColor(numberBackground);
    tft_->setCharColor(muted ? COLOR_GRAY : COLOR_BLACK);
    tft_->setCursorInPixel(SEQ_TRACK_NUM_X + 1, rowY + SEQ_TRACK_NUM_DY);
    tft_->print(inst + 1);
    tft_->setCharBackgroundColor(SEQ_COLOR_BG);

    // "S02", or the solo or mute state in those states. Blue behind it when an encoder
    // changes it from the row.
    int seqNum = sequencer_->getInstrumentStepSeq(inst) + 1;
    char seqText[4] = {'S', (char)('0' + (seqNum / 10) % 10), (char)('0' + seqNum % 10), 0};
    bool seqEditable = (trackState_ == 0 && current);
    int textY = rowY + SEQ_TRACK_SEQNUM_DY;
    if (trackState_ != 0) {
        tft_->fillArea(SEQ_TRACK_SEQNUM_X - 2, textY - 3, 4 * Font_Small.stepX + 1, Font_Small.height + 6, COLOR_BLUE_VERY_DARK);
        tft_->setCharBackgroundColor(COLOR_BLUE_VERY_DARK);
    }
    tft_->setCharColor(current ? SEQ_COLOR_ACCENT
                               : (muted ? SEQ_COLOR_TEXT_DISABLED : (seqEditable ? SEQ_COLOR_TEXT : SEQ_COLOR_TEXT_FAINT)));
    tft_->setCursorInPixel(SEQ_TRACK_SEQNUM_X, textY);
    if (trackState_ == 1) {
        const bool solo = sequencer_->isSoloed(inst);
        tft_->setCharColor(current ? SEQ_COLOR_ACCENT : (solo ? SEQ_COLOR_ON : SEQ_COLOR_TEXT));
        tft_->printSmallChars(solo ? "On" : "Off");
    } else if (trackState_ == 2) {
        const bool mute = sequencer_->isMuted(inst);
        tft_->setCharColor(current ? SEQ_COLOR_ACCENT : (mute ? SEQ_COLOR_ALERT : SEQ_COLOR_TEXT));
        tft_->printSmallChars(mute ? "On" : "Off");
    } else {
        tft_->printSmallChars(seqText);
    }
    tft_->setCharBackgroundColor(SEQ_COLOR_BG);

    drawTrackStrip(inst);

    Rect meterRect;
    if (getMeterGeometry(inst, meterRect)) {
        drawTimbreMeter(tft_, synthState_, inst, meterRect, MeterColors{}, true);
    }

    if (current) {
        // Frame of the selected instrument, closed on the left by the number.
        tft_->fillArea(SEQ_BODY_X, rowY - 1, SEQ_BODY_W, 1, frameColor);
        tft_->fillArea(SEQ_BODY_X, rowY + rowH - 1, SEQ_BODY_W, 1, frameColor);
        tft_->fillArea(SEQ_BODY_X + SEQ_BODY_W - 1, rowY, 1, rowH, frameColor);
    }

    if (current && trackState_ == 0) {
        drawTrackCells(inst);
    }
}

// Four bars of the sequence, one column per 1/8 note, bar height = velocity of
// its loudest step. Shorter sequences repeat in a darker colour.
void ScreenSequencer::drawTrackStrip(int inst) {
    StepSeqValue* sequence = sequencer_->stepGetSequence(inst);
    int stepsPerColumn = sequencer_->getInstrumentResolution(inst) / 8;
    int length = sequencer_->getInstrumentLength(inst);
    bool muted = !sequencer_->isInstrumentAudible(inst);
    const int top = SEQ_TRACK_TOP + inst * SEQ_TRACK_ROW_PITCH + SEQ_TRACK_STRIP_DY;

    const int frameW = SEQ_TRACK_STRIP_COLS * SEQ_TRACK_STRIP_COL_W + 2;
    const TFT_COLOR frameColor = SEQ_COLOR_BORDER;
    tft_->fillArea(SEQ_TRACK_STRIP_X - 1, top - 1, frameW, 1, frameColor);
    tft_->fillArea(SEQ_TRACK_STRIP_X - 1, top + SEQ_TRACK_STRIP_H, frameW, 1, frameColor);
    tft_->fillArea(SEQ_TRACK_STRIP_X - 1, top, 1, SEQ_TRACK_STRIP_H, frameColor);
    tft_->fillArea(SEQ_TRACK_STRIP_X - 2 + frameW, top, 1, SEQ_TRACK_STRIP_H, frameColor);

    // Bar lines, in the gap before bars 2 to 4.
    for (int bar = 1; bar < 4; bar++) {
        tft_->fillArea(SEQ_TRACK_STRIP_X + bar * 8 * SEQ_TRACK_STRIP_COL_W - 1, top, 1, SEQ_TRACK_STRIP_H, SEQ_COLOR_BORDER);
    }

    const bool drums = sequencer_->isDrumSequence(inst);
    for (int col = 0; col < SEQ_TRACK_STRIP_COLS; col++) {
        int step = col * stepsPerColumn;
        int velocity = -1;
        for (int k = 0; k < stepsPerColumn; k++) {
            const StepSeqValue& value = sequence[(step + k) % length];
            if (drums) {
                // The loudest drum.
                DrumHit hit;
                for (int d = 0; d < DRUM_STEP_MAX_DRUMS; d++) {
                    if (drumStepGet(value.full, d, hit) && drumLevelToVelocity(hit.level) > velocity) {
                        velocity = drumLevelToVelocity(hit.level);
                    }
                }
                continue;
            }
            if (value.values[3] != 0 && value.values[2] > velocity) {
                velocity = value.values[2];
            }
        }
        if (velocity < 0) {
            continue;
        }
        int height = 2 + velocity * (SEQ_TRACK_STRIP_H - 2) / 127;
        int next = (step + stepsPerColumn) % length;
        // A tied note has no gap before its next column.
        int width = (!drums && next != 0 && stepTiedToPrevious(sequence, next)) ? SEQ_TRACK_STRIP_COL_W : SEQ_TRACK_STRIP_COL_W - 1;
        TFT_COLOR color = muted ? SEQ_COLOR_TEXT_DISABLED : (step < length ? SEQ_COLOR_STEP_NOTE : COLOR_BLUE_DARK);
        tft_->fillArea(SEQ_TRACK_STRIP_X + col * SEQ_TRACK_STRIP_COL_W, top + SEQ_TRACK_STRIP_H - height, width, height, color);
    }
}

uint32_t ScreenSequencer::headerKey() const {
    int current = sequencer_->getCurrentPattern();
    uint32_t key = (uint32_t)current;
    key = (key << 4) | (uint32_t)sequencer_->getSelectedPattern();
    key = (key << 5) | (sequencer_->getPatternNameIndex(current) & 0x1f);
    key = (key << 4) | (uint32_t)sequencer_->getPatternNext(current);
    key = (key << 3) | (uint32_t)sequencer_->getPatternLoops(current);
    key = (key << 2) | (uint32_t)(sequencer_->getLoopCount() & 0x3);
    key = (key << 7) | sequencer_->getSwing();
    // The blue backgrounds behind tempo, swing and pattern depend on the state.
    return (key << 1) | (uint32_t)(trackState_ == 0);
}

static int textLength(const char* text) {
    int n = 0;
    while (text[n] != 0) {
        n++;
    }
    return n;
}

// One header cell: a name over a large value, which may be followed by a small
// text (tail) centred on its height. The name goes under the value when the
// value is first. Never erased first, a push between the erase and the text would
// flicker: only what surrounds the two texts is filled.
static void drawHeaderCell(TftDisplay* tft, int x, int w, const char* label, const char* value, const char* tail,
                           TFT_COLOR labelColor, TFT_COLOR valueColor, TFT_COLOR tailColor, TFT_COLOR background,
                           bool valueFirst = false) {
    const int labelW = textLength(label) * Font_Small.stepX;
    const int labelX = x + (w - labelW) / 2;
    const int largeW = textLength(value) * Font_Large.stepX;
    const int tailGap = tail[0] != 0 ? Font_Small.stepX / 2 : 0;
    const int tailW = textLength(tail) * Font_Small.stepX;
    const int valueW = largeW + tailGap + tailW;
    const int valueX = x + (w - valueW) / 2;
    const int tailX = valueX + largeW + tailGap;
    const int labelY = valueFirst ? SEQ_HEAD_LABEL_Y + Font_Large.height + 1 : SEQ_HEAD_LABEL_Y;
    const int valueY = valueFirst ? SEQ_HEAD_LABEL_Y : SEQ_HEAD_VALUE_Y;
    const int tailY = valueY + (Font_Large.height - Font_Small.height) / 2;
    const int labelEnd = labelY + Font_Small.height;
    const int valueEnd = valueY + Font_Large.height;
    const int firstY = valueFirst ? valueY : labelY;
    const int firstEnd = valueFirst ? valueEnd : labelEnd;
    const int secondY = valueFirst ? labelY : valueY;
    const int secondEnd = valueFirst ? labelEnd : valueEnd;

    tft->fillArea(x, SEQ_HEAD_Y, w, firstY - SEQ_HEAD_Y, background);
    tft->fillArea(x, labelY, labelX - x, Font_Small.height, background);
    tft->fillArea(labelX + labelW, labelY, x + w - labelX - labelW, Font_Small.height, background);
    tft->fillArea(x, firstEnd, w, secondY - firstEnd, background);
    tft->fillArea(x, valueY, valueX - x, Font_Large.height, background);
    tft->fillArea(valueX + valueW, valueY, x + w - valueX - valueW, Font_Large.height, background);
    tft->fillArea(x, secondEnd, w, SEQ_HEAD_Y + SEQ_HEAD_H - secondEnd, background);

    tft->setCharBackgroundColor(background);
    tft->setCharColor(labelColor);
    tft->setCursorInPixel(labelX, labelY);
    tft->printSmallChars(label);
    tft->setCharColor(valueColor);
    tft->setCursorInPixel(valueX, valueY);
    tft->print(value);
    if (tail[0] != 0) {
        // The gap before the small text, and above and below it.
        tft->fillArea(valueX + largeW, valueY, tailGap, Font_Large.height, background);
        tft->fillArea(tailX, valueY, tailW, tailY - valueY, background);
        tft->fillArea(tailX, tailY + Font_Small.height, tailW, valueEnd - tailY - Font_Small.height, background);
        tft->setCharColor(tailColor);
        tft->setCursorInPixel(tailX, tailY);
        tft->printSmallChars(tail);
    }
}

// Header cells 1 and 2: tempo or external clock, and swing.
void ScreenSequencer::drawHeaderClock() {
    // Blue only when the encoders edit the header.
    const bool encoders = (seqPage_ == SEQ_PAGE_TRACK && trackState_ == 0);
    const TFT_COLOR background = encoders ? COLOR_BLUE_VERY_DARK : SEQ_COLOR_BG;
    const TFT_COLOR labelColor = encoders ? SEQ_COLOR_ACCENT : SEQ_COLOR_TEXT_DIM;

    char tempoText[4] = {'E', 'x', 't', 0};
    if (!sequencer_->isExternalClockEnabled()) {
        const int tempo = sequencer_->getTempo();
        int n = 0;
        if (tempo >= 100) {
            tempoText[n++] = (char)('0' + tempo / 100);
        }
        tempoText[n++] = (char)('0' + (tempo / 10) % 10);
        tempoText[n++] = (char)('0' + tempo % 10);
        tempoText[n] = 0;
    }
    drawHeaderCell(tft_, SEQ_HEAD_BPM_X, SEQ_HEAD_SMALL_W, "BPM", tempoText, "", labelColor, SEQ_COLOR_TEXT, SEQ_COLOR_TEXT,
                   background);

    const int swing = sequencer_->getSwing();
    const char swingText[3] = {(char)('0' + (swing / 10) % 10), (char)('0' + swing % 10), 0};
    drawHeaderCell(tft_, SEQ_HEAD_SWING_X, SEQ_HEAD_SMALL_W, "Swing", swingText, "", labelColor, SEQ_COLOR_TEXT,
                   SEQ_COLOR_TEXT, background);
}

// Header cell 3: "P04 > P05" (the second part small, red while that pattern
// waits to start) over the pattern name and loop count.
void ScreenSequencer::drawHeaderPattern() {
    const int current = sequencer_->getCurrentPattern();
    const int next = sequencer_->getPatternNext(current);
    const bool chained = (next != current);
    const bool pending = sequencer_->isPatternPending();
    const uint8_t nameIndex = sequencer_->getPatternNameIndex(current);
    const char* name = (nameIndex < kPatternNameCount) ? kPatternNames[nameIndex] : "--";

    char label[16];
    int n = 0;
    while (name[n] != 0 && n < 8) {
        label[n] = name[n];
        n++;
    }
    if (chained) {
        label[n++] = ' ';
        label[n++] = '(';
        label[n++] = (char)('0' + (sequencer_->getLoopCount() + 1) % 10);
        label[n++] = '/';
        label[n++] = (char)('0' + sequencer_->getPatternLoops(current) % 10);
        label[n++] = ')';
    }
    label[n] = 0;

    const char value[4] = {'P', (char)('0' + ((current + 1) / 10) % 10), (char)('0' + (current + 1) % 10), 0};
    char tail[6] = {0};
    if (pending || chained) {
        const int slot = (pending ? sequencer_->getSelectedPattern() : next) + 1;
        tail[0] = '>';
        tail[1] = ' ';
        tail[2] = 'P';
        tail[3] = (char)('0' + (slot / 10) % 10);
        tail[4] = (char)('0' + slot % 10);
    }

    const bool encoders = (seqPage_ == SEQ_PAGE_TRACK && trackState_ == 0);
    drawHeaderCell(tft_, SEQ_HEAD_PATTERN_X, SEQ_HEAD_PATTERN_W, label, value, tail,
                   SEQ_COLOR_TEXT_DIM, COLOR_CYAN, pending ? COLOR_RED : SEQ_COLOR_TEXT_DIM,
                   encoders ? COLOR_BLUE_VERY_DARK : SEQ_COLOR_BG, true);
}

// Steps page without its grid.
void ScreenSequencer::drawStepFrame(int instrument) {
    tft_->pauseRefresh();
    tft_->fillArea(SEQ_BODY_X, SEQ_BODY_Y, SEQ_BODY_W, SEQ_BODY_H, SEQ_COLOR_BG);

    // Which instrument is edited: a strip of its colour left of the bars and a
    // frame around them, gray when muted. Same margin to the boxes above and below.
    const TFT_COLOR instrumentColor =
        !sequencer_->isInstrumentAudible(instrument) ? COLOR_GRAY : (TFT_COLOR)(COLOR_INSTRUMENT_1 + instrument);
    const int barTop = SEQ_STEP_TOP_Y + SEQ_STEP_BOX_H + 2;
    const int barHeight = SEQ_STEP_BOTTOM_Y - 2 - barTop;
    const int frameRight = SEQ_BODY_X + SEQ_BODY_W;
    tft_->fillArea(0, barTop, SEQ_STEP_BAR_W, barHeight, instrumentColor);
    tft_->fillArea(0, barTop, frameRight, 1, instrumentColor);
    tft_->fillArea(0, barTop + barHeight - 1, frameRight, 1, instrumentColor);
    tft_->fillArea(frameRight - 1, barTop, 1, barHeight, instrumentColor);
    // The boxes: drawStepPosition() and drawStepReadout() fill them.
    for (int i = 0; i < 3; i++) {
        const int x = SEQ_STEP_BOX_X + i * SEQ_STEP_BOX_DX;
        tft_->fillArea(x, SEQ_STEP_TOP_Y, SEQ_STEP_BOX_W, SEQ_STEP_BOX_H, COLOR_BLUE_VERY_DARK);
        tft_->fillArea(x, SEQ_STEP_BOTTOM_Y, SEQ_STEP_BOX_W, SEQ_STEP_BOX_H, COLOR_BLUE_VERY_DARK);
    }
}

void ScreenSequencer::refreshStepSequencerByStep(int instrument, int& refreshStatus, int& endRefreshStatus) {
    if (isDrumPage()) {
        refreshDrumsByStep(instrument, refreshStatus);
        return;
    }
    int bars = sequencer_->getNumberOfBars(instrument);

    switch (refreshStatus) {
    case 16: {
        drawStepFrame(instrument);
        for (int r = 0; r < bars; r++) {
            drawRowFrame(instrument, r);
        }
        break;
    }
    case 15: {
        stepRedrawSequenceIndex_ = 0;

        break;
    }
    case 14: {
        if (!refreshSequence(instrument)) {
            refreshStatus++;
        }
        break;
    }
    case 13: {
        drawStepPosition();
        drawStepReadout();
        break;
    }
    case 12: {
        break;
    }
    case 9: {
        // (red end line removed: each bar has its own row/baseline)
        break;
    }
    case 8: {
        // The edit cursor and the playhead share one 4 px band in the gap below
        // each row's baseline (below the beat ticks). Drawn in that order, so the
        // playhead covers the cursor when they sit on the same step.
        for (int r = 0; r < bars; r++) {
            clearStepBand(instrument, r);
        }
        playheadStep_ = (sequencer_->getPrecount() > 0) ? -1 : sequencer_->getCurrentStep(instrument);
        drawCursorColumn(stepCursor_);
        drawPlayheadColumn(playheadStep_);
        drawStepPopups();
        break;
    }
    }
}

void ScreenSequencer::refreshOtherPage(int instrument, int& refreshStatus, int& endRefreshStatus) {
    (void)endRefreshStatus;
    if (seqPage_ == SEQ_PAGE_HELP) {
        // 16 frames the popup, 15..8 fill the text.
        if (refreshStatus >= 8) {
            drawHelpPage(16 - refreshStatus);
        }
        return;
    }
    if (refreshStatus != 16 && refreshStatus != 15) {
        return;
    }
    bool bottom = (refreshStatus == 15);
    if (!bottom) {
        // Show the page in one go: the push restarts when the refresh is over.
        tft_->pauseRefresh();
        tft_->fillArea(SEQ_BODY_X, SEQ_BODY_Y, SEQ_BODY_W, SEQ_BODY_H, SEQ_COLOR_BG);
    }
    switch (seqPage_) {
    case SEQ_PAGE_GROOVE:
        drawGroovePage(instrument, bottom);
        break;
    case SEQ_PAGE_SEQ:
        drawSeqPage(instrument, bottom);
        break;
    case SEQ_PAGE_PATTERN:
        drawPatternPage(bottom);
        break;
    default:
        break;
    }
}

// --- Edit page blocks -------------------------------------------------------
// A block is a header plus two rows of cells. A cell is a label and its value,
// SEQ_EDIT_ROW_PARAM_VALUE_DY below the label.

static int cellX(int i) {
    return SEQ_EDIT_ROW_X + i * SEQ_EDIT_COLUMN_DX;
}

// True when step `s` is a tie continuation of step `s-1`: both hold a note, the
// continuation bit is set and the notes are the same.
static bool stepTiedToPrevious(const StepSeqValue* sequence, int s) {
    if (s <= 0) {
        return false;
    }
    if ((sequence[s].full & 0xffffff00) == 0l || (sequence[s - 1].full & 0xffffff00) == 0l) {
        return false;
    }
    if ((sequence[s].values[0] & STEP_TIE_BIT) == 0) {
        return false;
    }
    return sequence[s].values[3] == sequence[s - 1].values[3] && sequence[s].values[4] == sequence[s - 1].values[4] &&
           sequence[s].values[5] == sequence[s - 1].values[5];
}

// Gate length of a run: stored on the last step as a percentage of one step
// (0 means full, left over from data written before the release was trimmed).
static int runGateLength(const StepSeqValue* sequence, int end) {
    int gate = sequence[end].values[0] & ~STEP_TIE_BIT;
    if (gate < 1) {
        return 100;
    }
    return gate > 100 ? 100 : gate;
}

// Gate line rectangle: it starts at the note start (micro-timing offset) and
// ends `gate` percent of a step later. A tie run keeps its release in the last
// step, so the line starts at the attack's micro offset and ends in that step.
static void gateLineRect(const StepSeqValue* sequence, int start, int run, int x, int width, int cellW, int& lineX,
                         int& lineW) {
    int micro = sequence[start].values[6];
    if (micro > 99) {
        micro = 99;
    }
    lineX = x + (micro * cellW) / 100;
    if (lineX >= x + width) {
        lineX = x + width - 1; // stay on the block
    }

    int end = x + (run - 1) * cellW + (runGateLength(sequence, start + run - 1) * cellW) / 100;
    if (end > x + width || (sequence[start + run - 1].values[7] & STEP_SLIDE_BIT)) {
        end = x + width;
    }
    if (end <= lineX) {
        end = lineX + 1;
    }
    lineW = end - lineX;
}

// A slide shows as a magenta gate line.
static void drawSlideLine(TftDisplay* tft, const StepSeqValue* sequence, int end, int lineX, int lineY, int lineW) {
    if (sequence[end].values[7] & STEP_SLIDE_BIT) {
        tft->fillArea(lineX, lineY, lineW, 1, COLOR_MAGENTA);
    }
}

// The focused block is shown by its backgrounds, not by borders.
static TFT_COLOR cellBackground(bool active) {
    return active ? COLOR_BLUE_VERY_DARK : SEQ_COLOR_BORDER;
}

static void printCell(TftDisplay* tft, const char* text, int x, int y, TFT_COLOR color, bool active) {
    tft->setCharColor(color);
    tft->setCharBackgroundColor(cellBackground(active));
    tft->setCursorInPixel(x, y);
    // Cut to the cell width.
    tft->printSmallChars(text, SEQ_EDIT_CELL_CHARS);
}

// Title bar and the six cells, one per encoder.
static void drawBlock(TftDisplay* tft, int headerY, const char* title, bool active, TFT_COLOR titleColor = COLOR_NONE) {
    if (titleColor == COLOR_NONE) {
        titleColor = active ? SEQ_COLOR_TEXT : SEQ_COLOR_TEXT_DIM;
    }
    int len = 0;
    while (title[len] != 0) {
        len++;
    }
    TFT_COLOR titleBg = active ? SEQ_COLOR_ACCENT_DARK : SEQ_COLOR_BORDER;
    tft->fillArea(SEQ_EDIT_TITLE_X, headerY + SEQ_EDIT_TITLE_DY, SEQ_EDIT_TITLE_W, SEQ_EDIT_TITLE_H, titleBg);
    tft->setCursorInPixel((240 - len * Font_Large.stepX) / 2, headerY);
    tft->print(title, titleColor, titleBg);
    for (int i = 0; i < 6; i++) {
        int y = headerY + SEQ_EDIT_ROW_HEADER_ROW1_DY + (i / 3) * SEQ_EDIT_ROW_ROW1_ROW2_DY;
        tft->fillArea(cellX(i % 3) + SEQ_EDIT_BOX_DX, y + SEQ_EDIT_BOX_DY, SEQ_EDIT_BOX_W, SEQ_EDIT_BOX_H, cellBackground(active));
    }
}

static int centeredX(int x, const char* text) {
    int len = 0;
    while (text[len] != 0 && len < SEQ_EDIT_CELL_CHARS) {
        len++;
    }
    return x + (SEQ_EDIT_VALUE_W - len * Font_Small.stepX) / 2;
}

static void drawCellLabel(TftDisplay* tft, int x, int rowY, const char* label, bool active) {
    printCell(tft, label, centeredX(x, label), rowY, active ? SEQ_COLOR_ACCENT : SEQ_COLOR_TEXT_DIM, active);
}

static void drawCellValue(TftDisplay* tft, int x, int rowY, const char* value, bool active) {
    printCell(tft, value, centeredX(x, value), rowY + SEQ_EDIT_ROW_PARAM_VALUE_DY, active ? SEQ_COLOR_TEXT : SEQ_COLOR_TEXT_DIM, active);
}

// Redraw only one value line of an edit page (direct draw). The label above it
// is left untouched. Encoders only reach the active block, hence the default.
static void redrawCellValue(TftDisplay* tft, int x, int rowY, const char* value, bool active = true) {
    tft->fillArea(x, rowY + SEQ_EDIT_ROW_PARAM_VALUE_DY, SEQ_EDIT_VALUE_W, Font_Small.height, cellBackground(active));
    drawCellValue(tft, x, rowY, value, active);
}

// "<value><suffix>", value 0..999.
static void formatSuffix(char* buf, int value, const char* suffix) {
    int n = 0;
    if (value >= 100) {
        buf[n++] = (char)('0' + (value / 100) % 10);
    }
    if (value >= 10) {
        buf[n++] = (char)('0' + (value / 10) % 10);
    }
    buf[n++] = (char)('0' + value % 10);
    while (*suffix != 0) {
        buf[n++] = *suffix++;
    }
    buf[n] = 0;
}

static void redrawCellInt(TftDisplay* tft, int x, int rowY, int value) {
    char buf[8];
    formatSuffix(buf, value, "");
    redrawCellValue(tft, x, rowY, buf);
}

// "<instrument number>-<engine>", e.g. "1-PFM3". buf holds 12 characters.
static void formatInstrument(char* buf, SynthState* synthState, int inst) {
    const char* engine =
        SynthEngineFactory::getEngineDisplayName((SynthEngineType)synthState->mixerState_.instrumentState_[inst].engine);
    int n = 0;
    buf[n++] = (char)('1' + inst);
    buf[n++] = '-';
    while (*engine != 0 && n < 11) {
        buf[n++] = *engine++;
    }
    buf[n] = 0;
}

// Same notation as the step readout: "C-2", "F#-2".
void formatNote(char* buf, int midiNote) {
    int octave = (midiNote / 12) - 1;
    const char* name = noteNames[midiNote % 12];
    int n = 0;
    buf[n++] = name[0];
    if (name[1] != 0) {
        buf[n++] = name[1];
    }
    buf[n++] = '-';
    buf[n++] = (char)('0' + (octave < 0 ? -octave : octave));
    buf[n] = 0;
}

// Format a 0..999 int, padded with trailing spaces to `width` (left aligned).
static void formatIntPadded(char* buf, int value, int width) {
    int n = 0;
    char tmp[4];
    int t = 0;
    if (value <= 0) {
        tmp[t++] = '0';
    } else {
        while (value > 0 && t < 4) {
            tmp[t++] = (char)('0' + value % 10);
            value /= 10;
        }
    }
    while (t > 0) {
        buf[n++] = tmp[--t];
    }
    while (n < width) {
        buf[n++] = ' ';
    }
    buf[n] = 0;
}

// "100%" fits the 4-character value fields of the readout.
static void formatPercent4(char* buf, int value) {
    int n = 0;
    if (value >= 100) {
        buf[n++] = '1';
        buf[n++] = '0';
        buf[n++] = '0';
    } else if (value >= 10) {
        buf[n++] = (char)('0' + value / 10);
        buf[n++] = (char)('0' + value % 10);
    } else {
        buf[n++] = (char)('0' + value);
    }
    buf[n++] = '%';
    while (n < 4) {
        buf[n++] = ' ';
    }
    buf[n] = 0;
}

// Signed relative value padded to the 4-character value fields: "+24 ",
// "-100", "0   ", and "+50%", "-50%", "0%  " for percentages.
static void formatSigned4(char* buf, int value, bool percent) {
    int n = 0;
    if (value < 0) {
        buf[n++] = '-';
        value = -value;
    } else if (value > 0) {
        buf[n++] = '+';
    }
    char tmp[4];
    int t = 0;
    if (value == 0) {
        tmp[t++] = '0';
    } else {
        while (value > 0 && t < 4) {
            tmp[t++] = (char)('0' + value % 10);
            value /= 10;
        }
    }
    while (t > 0) {
        buf[n++] = tmp[--t];
    }
    if (percent) {
        buf[n++] = '%';
    }
    while (n < 4) {
        buf[n++] = ' ';
    }
    buf[n] = 0;
}

// Direct redraw of the value changed by `encoder` on the Groove page (the
// focused block only).
void ScreenSequencer::drawGrooveValue(int instrument, int encoder) {
    int topRow1Y = SEQ_EDIT_TOP_HEADER_Y + SEQ_EDIT_ROW_HEADER_ROW1_DY;
    int topRow2Y = topRow1Y + SEQ_EDIT_ROW_ROW1_ROW2_DY;
    int botRow1Y = SEQ_EDIT_BOT_HEADER_Y + SEQ_EDIT_ROW_HEADER_ROW1_DY;
    int botRow2Y = botRow1Y + SEQ_EDIT_ROW_ROW1_ROW2_DY;

    char buf[12];
    if (grooveBottom_ == 0) {
        switch (encoder) {
        case 0:
            redrawCellValue(tft_, cellX(0), topRow1Y, sequencer_->isExternalClockEnabled() ? "Ext" : "Int");
            break;
        case 1:
            redrawCellInt(tft_, cellX(1), topRow1Y, sequencer_->getTempo());
            break;
        case 2:
            formatSuffix(buf, sequencer_->getSwing(), "%");
            redrawCellValue(tft_, cellX(2), topRow1Y, buf);
            break;
        case 3: {
            int precount = sequencer_->getPrecountBars();
            formatSuffix(buf, precount, " bar");
            redrawCellValue(tft_, cellX(0), topRow2Y, precount == 0 ? "off" : buf);
            break;
        }
        case 4:
            redrawCellValue(tft_, cellX(1), topRow2Y, sequencer_->getInstrumentResolution(instrument) == 32 ? "32/bar" : "16/bar");
            break;
        case 5:
            redrawCellValue(tft_, cellX(2), topRow2Y, kChangeNames[sequencer_->getChangeMode()]);
            break;
        default:
            break;
        }
        return;
    }

    SeqMetronome& metro = sequencer_->metronome();
    switch (encoder) {
    case 0:
        redrawCellValue(tft_, cellX(0), botRow1Y, metro.on ? "On" : "Off");
        break;
    case 1:
        redrawCellInt(tft_, cellX(1), botRow1Y, metro.volume);
        break;
    case 2:
        formatInstrument(buf, synthState_, metro.instrument);
        redrawCellValue(tft_, cellX(2), botRow1Y, buf);
        break;
    case 3:
        formatNote(buf, metro.noteBar);
        redrawCellValue(tft_, cellX(0), botRow2Y, buf);
        break;
    case 4:
        formatNote(buf, metro.noteBeat);
        redrawCellValue(tft_, cellX(1), botRow2Y, buf);
        break;
    default:
        break;
    }
}

// Direct redraw of the value changed by `encoder` on the Seq page.
void ScreenSequencer::drawSeqValue(int instrument, int encoder) {
    if (editAltMode_) {
        drawSeqDefaultsValue(encoder);
        return;
    }
    int topRow1Y = SEQ_EDIT_TOP_HEADER_Y + SEQ_EDIT_ROW_HEADER_ROW1_DY;
    int seq = shownSequence_;

    switch (encoder) {
    case 0:
        redrawCellInt(tft_, cellX(0), topRow1Y, seq + 1);
        break;
    case 1: {
        char buf[10];
        formatSuffix(buf, sequencer_->getSequenceBars(seq), " bars");
        redrawCellValue(tft_, cellX(1), topRow1Y, buf);
        break;
    }
    case 2:
        redrawCellValue(tft_, cellX(2), topRow1Y, sequencer_->getSequenceResolution(seq) == 32 ? "32/bar" : "16/bar");
        break;
    case 3:
        redrawCellValue(tft_, cellX(0), topRow1Y + SEQ_EDIT_ROW_ROW1_ROW2_DY, sequencer_->isDrumSequence(instrument, seq) ? "Drums" : "Notes");
        break;
    default:
        break;
    }
}

// Direct redraw of one instrument->sequence cell of the Pattern page.
void ScreenSequencer::drawPatternMappingValue(int inst) {
    int botRow1Y = SEQ_EDIT_BOT_HEADER_Y + SEQ_EDIT_ROW_HEADER_ROW1_DY;
    int botRow2Y = botRow1Y + SEQ_EDIT_ROW_ROW1_ROW2_DY;
    int x = cellX(inst % 3);
    int y = (inst < 3) ? botRow1Y : botRow2Y;

    int seq = sequencer_->getInstrumentStepSeq(inst) + 1;
    char seqBuf[3];
    seqBuf[0] = (char)('0' + (seq / 10) % 10);
    seqBuf[1] = (char)('0' + seq % 10);
    seqBuf[2] = 0;
    redrawCellValue(tft_, x, y, seqBuf, editAltMode_ != 0);
}

// Direct redraw of the Pattern page name cell.
void ScreenSequencer::drawPatternNameValue() {
    int topRow1Y = SEQ_EDIT_TOP_HEADER_Y + SEQ_EDIT_ROW_HEADER_ROW1_DY;
    uint8_t nameIndex = sequencer_->getCurrentPatternNameIndex();
    redrawCellValue(tft_, cellX(1), topRow1Y, (nameIndex < kPatternNameCount) ? kPatternNames[nameIndex] : "--");
}

void ScreenSequencer::drawGroovePage(int instrument, bool bottom) {
    // Two blocks on one page: clock/groove on top, metronome below. Btn5 picks
    // which one the encoders edit; the other one is greyed.
    bool active = (grooveBottom_ != 0) == bottom;

    int headerY = bottom ? SEQ_EDIT_BOT_HEADER_Y : SEQ_EDIT_TOP_HEADER_Y;
    int row1Y = headerY + SEQ_EDIT_ROW_HEADER_ROW1_DY;
    int row2Y = row1Y + SEQ_EDIT_ROW_ROW1_ROW2_DY;
    char buf[12];

    if (!bottom) {
        drawBlock(tft_, headerY, "Clock & Groove", active);
        drawCellLabel(tft_, cellX(0), row1Y, "Clock", active);
        drawCellLabel(tft_, cellX(1), row1Y, "Tempo", active);
        drawCellLabel(tft_, cellX(2), row1Y, "Swing", active);
        drawCellLabel(tft_, cellX(0), row2Y, "Precount", active);
        drawCellLabel(tft_, cellX(1), row2Y, "Resol", active);
        drawCellLabel(tft_, cellX(2), row2Y, "Change", active);

        drawCellValue(tft_, cellX(0), row1Y, sequencer_->isExternalClockEnabled() ? "Ext" : "Int", active);
        formatSuffix(buf, sequencer_->getTempo(), "");
        drawCellValue(tft_, cellX(1), row1Y, buf, active);
        formatSuffix(buf, sequencer_->getSwing(), "%");
        drawCellValue(tft_, cellX(2), row1Y, buf, active);
        int precount = sequencer_->getPrecountBars();
        formatSuffix(buf, precount, " bar");
        drawCellValue(tft_, cellX(0), row2Y, precount == 0 ? "off" : buf, active);
        drawCellValue(tft_, cellX(1), row2Y, sequencer_->getInstrumentResolution(instrument) == 32 ? "32/bar" : "16/bar", active);
        drawCellValue(tft_, cellX(2), row2Y, kChangeNames[sequencer_->getChangeMode()], active);
        return;
    }

    SeqMetronome& metro = sequencer_->metronome();
    drawBlock(tft_, headerY, "Metronome", active);
    drawCellLabel(tft_, cellX(0), row1Y, "Metro", active);
    drawCellLabel(tft_, cellX(1), row1Y, "Volume", active);
    drawCellLabel(tft_, cellX(2), row1Y, "Instr", active);
    drawCellLabel(tft_, cellX(0), row2Y, "Note bar", active);
    drawCellLabel(tft_, cellX(1), row2Y, "Note beat", active);

    drawCellValue(tft_, cellX(0), row1Y, metro.on ? "On" : "Off", active);
    formatSuffix(buf, metro.volume, "");
    drawCellValue(tft_, cellX(1), row1Y, buf, active);
    formatInstrument(buf, synthState_, metro.instrument);
    drawCellValue(tft_, cellX(2), row1Y, buf, active);
    formatNote(buf, metro.noteBar);
    drawCellValue(tft_, cellX(0), row2Y, buf, active);
    formatNote(buf, metro.noteBeat);
    drawCellValue(tft_, cellX(1), row2Y, buf, active);
}

void ScreenSequencer::drawSeqPage(int instrument, bool bottom) {
    // Button 5 focuses the sequence block or the default-values block.
    bool active = (editAltMode_ != 0) == bottom;

    int headerY = bottom ? SEQ_EDIT_BOT_HEADER_Y : SEQ_EDIT_TOP_HEADER_Y;
    int row1Y = headerY + SEQ_EDIT_ROW_HEADER_ROW1_DY;
    int row2Y = row1Y + SEQ_EDIT_ROW_ROW1_ROW2_DY;

    if (!bottom) {
        int seq = shownSequence_;
        char buf[12];
        drawBlock(tft_, headerY, "Sequence", active);
        drawCellLabel(tft_, cellX(0), row1Y, "Sequence", active);
        drawCellLabel(tft_, cellX(1), row1Y, "Length", active);
        drawCellLabel(tft_, cellX(2), row1Y, "Resol", active);
        drawCellLabel(tft_, cellX(0), row2Y, "Type", active);

        formatSuffix(buf, seq + 1, "");
        drawCellValue(tft_, cellX(0), row1Y, buf, active);
        formatSuffix(buf, sequencer_->getSequenceBars(seq), " bars");
        drawCellValue(tft_, cellX(1), row1Y, buf, active);
        drawCellValue(tft_, cellX(2), row1Y, sequencer_->getSequenceResolution(seq) == 32 ? "32/bar" : "16/bar", active);
        drawCellValue(tft_, cellX(0), row2Y, sequencer_->isDrumSequence(instrument, seq) ? "Drums" : "Notes", active);
        return;
    }

    drawBlock(tft_, headerY, "Default values", active);
    drawCellLabel(tft_, cellX(0), row1Y, "Velo M", active);
    drawCellLabel(tft_, cellX(1), row1Y, "Velo K", active);
    drawCellLabel(tft_, cellX(2), row1Y, "Ratchet", active);
    drawCellLabel(tft_, cellX(0), row2Y, "Start>", active);
    drawCellLabel(tft_, cellX(1), row2Y, "<end", active);
    drawCellLabel(tft_, cellX(2), row2Y, "Proba", active);
    for (int i = 0; i < 6; i++) {
        drawSeqDefaultsValue(i);
    }
}

// One value of the Default values block (E1..E6). Clears the cell first so the
// "Keyb" text and the numbers can replace each other.
void ScreenSequencer::drawSeqDefaultsValue(int encoder) {
    const SeqNoteDefaults& d = sequencer_->noteDefaults();
    int row1Y = SEQ_EDIT_BOT_HEADER_Y + SEQ_EDIT_ROW_HEADER_ROW1_DY;
    int row2Y = row1Y + SEQ_EDIT_ROW_ROW1_ROW2_DY;

    char buf[8];
    switch (encoder) {
    case 0:
        formatIntPadded(buf, d.velocity, 3);
        redrawCellValue(tft_, cellX(0), row1Y, buf, editAltMode_ != 0);
        break;
    case 1:
        if (d.velocityKey == 0) {
            redrawCellValue(tft_, cellX(1), row1Y, "Keyb", editAltMode_ != 0);
        } else {
            formatIntPadded(buf, d.velocityKey, 3);
            redrawCellValue(tft_, cellX(1), row1Y, buf, editAltMode_ != 0);
        }
        break;
    case 2:
        formatIntPadded(buf, d.ratchet, 3);
        redrawCellValue(tft_, cellX(2), row1Y, buf, editAltMode_ != 0);
        break;
    case 3:
        formatPercent4(buf, d.start);
        redrawCellValue(tft_, cellX(0), row2Y, buf, editAltMode_ != 0);
        break;
    case 4:
        formatPercent4(buf, d.end);
        redrawCellValue(tft_, cellX(1), row2Y, buf, editAltMode_ != 0);
        break;
    case 5:
        formatPercent4(buf, d.proba);
        redrawCellValue(tft_, cellX(2), row2Y, buf, editAltMode_ != 0);
        break;
    default:
        break;
    }
}

void ScreenSequencer::drawPatternPage(bool bottom) {
    // In association mode (Btn5) the Inst:Seq block is the active one.
    bool active = (editAltMode_ != 0) == bottom;

    int headerY = bottom ? SEQ_EDIT_BOT_HEADER_Y : SEQ_EDIT_TOP_HEADER_Y;
    int row1Y = headerY + SEQ_EDIT_ROW_HEADER_ROW1_DY;
    int row2Y = row1Y + SEQ_EDIT_ROW_ROW1_ROW2_DY;

    if (!bottom) {
        int pattern = sequencer_->getSelectedPattern();
        uint8_t nameIndex = sequencer_->getCurrentPatternNameIndex();
        char buf[12];
        char title[12] = "Pattern ";
        formatSuffix(title + 8, pattern + 1, "");
        // Red, like the Number cell, while the pattern waits to start.
        drawBlock(tft_, headerY, title, active, sequencer_->isPatternPending() ? COLOR_RED : COLOR_NONE);
        drawCellLabel(tft_, cellX(0), row1Y, "Pattern", active);
        drawCellLabel(tft_, cellX(1), row1Y, "Name", active);
        drawCellLabel(tft_, cellX(2), row1Y, "Loop", active);
        drawCellLabel(tft_, cellX(2), row2Y, "Next", active);

        formatSuffix(buf, pattern + 1, "");
        if (sequencer_->isPatternPending()) {
            // A pattern waiting to start is shown in red.
            printCell(tft_, buf, centeredX(cellX(0), buf), row1Y + SEQ_EDIT_ROW_PARAM_VALUE_DY, COLOR_RED, active);
        } else {
            drawCellValue(tft_, cellX(0), row1Y, buf, active);
        }
        drawCellValue(tft_, cellX(1), row1Y, (nameIndex < kPatternNameCount) ? kPatternNames[nameIndex] : "--", active);
        formatSuffix(buf, sequencer_->getPatternLoops(pattern), "");
        drawCellValue(tft_, cellX(2), row1Y, buf, active);
        formatSuffix(buf, sequencer_->getPatternNext(pattern) + 1, "");
        drawCellValue(tft_, cellX(2), row2Y, buf, active);
        return;
    }

    // Instrument -> sequence mapping of the current pattern, 3 per line.
    drawBlock(tft_, headerY, "Played sequences", active);
    for (int inst = 0; inst < NUMBER_OF_TIMBRES; inst++) {
        char buf[12];
        formatInstrument(buf, synthState_, inst);
        drawCellLabel(tft_, cellX(inst % 3), (inst < 3) ? row1Y : row2Y, buf, active);
        drawPatternMappingValue(inst);
    }
}

// Info popup, drawn over the whole page down to the button bar. One call per
// refresh step: the TFT action ring is too small for all the text at once.
void ScreenSequencer::drawHelpPage(int step) {
    static const char* const kButtons = "BUTTONS";
    static const char* const kEncoders = "ENCODERS";
    static const char* const kHoldSteps = "HOLD STEPS AND";
    static const char* const kHoldEdit = "HOLD EDIT AND";
    // Drawn as the button 5 arrow and its action.
    static const char* const kSwitch = "Edit other block";
    static const char* const trackMainLines[] = {kButtons,
                                                 "Pattern     Next state",
                                                 "- / +       Instrument",
                                                 "Hold - / +  Copy/Paste notes",
                                                 "Rec         Arm instrument",
                                                 "Hold Play   Rewind",
                                                 "",
                                                 kEncoders,
                                                 "E1     Tempo",
                                                 "E2     Swing",
                                                 "E3     Pattern",
                                                 "E4     Sequence",
                                                 "E5     Solo",
                                                 "E6     Mute"};
    static const char* const trackSoloLines[] = {kButtons,
                                                "Pattern     Next state",
                                                "- / +       Instrument",
                                                "Hold - / +  Copy/Paste notes",
                                                "Rec         Arm instrument",
                                                "Hold Play   Rewind",
                                                "",
                                                kEncoders,
                                                "E1-E6  Solo Inst 1-6",
                                                "Pattern+E3  Pattern"};
    static const char* const trackMuteLines[] = {kButtons,
                                                 "Pattern     Next state",
                                                 "- / +       Instrument",
                                                 "Hold - / +  Copy/Paste notes",
                                                 "Rec         Arm instrument",
                                                 "Hold Play   Rewind",
                                                 "",
                                                 kEncoders,
                                                 "E1-E6  Mute Inst 1-6",
                                                 "Pattern+E3  Pattern"};
    static const char* const seqNoteLines[] = {kButtons,
                                               "Steps       Next state",
                                               "Del         Clear/Next step",
                                               "Hold Del    Clear sequence",
                                               "Hold - / +  Copy/Paste notes",
                                               "",
                                               kEncoders,
                                               "E1 Position     E2 Size",
                                               "E3 Sequence     E4 Note",
                                               "E5 Velocity     E6 Ratchet"};
    static const char* const seqGateLines[] = {kButtons,
                                               "Steps       Next state",
                                               "Del         Clear/Next step",
                                               "Hold Del    Clear sequence",
                                               "Hold - / +  Copy/Paste notes",
                                               "",
                                               kEncoders,
                                               "E1 Position     E2 Size",
                                               "E3 Sequence     E4 Start",
                                               "E5 End          E6 Proba"};
    // Not static: the last line follows the state of the page.
    const char* const seqDrumLines[] = {kButtons,
                                        "Steps       Next state",
                                        "Del         Clear/Next step",
                                        "Hold Del    Clear this drum",
                                        "Hold - / +  Copy/Paste steps",
                                        "",
                                        kEncoders,
                                        "E1 Position     E2 Size",
                                        "E3 Sequence     E4 Drum",
                                        stepState_ == 0 ? "E5 Level        E6 Proba" : "E5 Level        E6 Ratchet"};
    static const char* const stepsNoteLines2[] = {kHoldSteps,
                                                  "Pattern/Edit  Bar -/+",
                                                  "Play          Rec on/off",
                                                  "Del           Undo/Redo",
                                                  "E1 / E2       Scrub",
                                                  "E3 Vary       E4 Shift",
                                                  "E5 Human      E6 Fill",
                                                  "",
                                                  kHoldEdit,
                                                  "E1            Length x2",
                                                  "E3 to E6      Same as Steps"};
    static const char* const stepsDrumLines2[] = {kHoldSteps,
                                                  "Pattern/Edit  Bar -/+",
                                                  "Play          Rec on/off",
                                                  "Del           Undo/Redo",
                                                  "E1 / E2       Scrub",
                                                  "E3 Vary       E4 Shift",
                                                  "E5 Human      E6 Fill",
                                                  "",
                                                  kHoldEdit,
                                                  "E1            Length x2",
                                                  "E3 to E5      All drums",
                                                  "E6            Fill a beat"};
    // Name on one line, sentence below. No room for blank lines: 14 lines max.
    static const char* const clockLines[] = {"Clock",      "  Internal or external MIDI",
                                             "Tempo",      "  Speed in BPM (Int only)",
                                             "Swing",      "  Delays every other step",
                                             "Precount",   "  Count-in bars before play",
                                             "Resolution", "  Steps per bar, this seq",
                                             "Change",     "  Pattern starts Now/Bar/Seq",
                                             "",           kSwitch};
    static const char* const metroLines[] = {"Metro",     "  Turns the click on or off",
                                             "Volume",    "  Click loudness",
                                             "Instr",     "  Instrument that clicks",
                                             "Note bar",  "  Note on the first beat",
                                             "Note beat", "  Note on the other beats",
                                             "",          kSwitch};
    static const char* const patternLines[] = {"Pattern", "  Select the pattern to",   "  play and edit",
                                               "Name",    "  Label shown for this",    "  pattern",
                                               "Loop",    "  Times it plays before",   "  going to Next",
                                               "Next",    "  Pattern played after",    "  this one.",
                                               "",        kSwitch};
    static const char* const playedLines[] = {"Inst 1 to 6", "  Sequence each instrument", "  plays in this pattern", "", kSwitch};
    static const char* const seqLines[] = {"Sequence",   "  Shown here, any of the 32",
                                           "Length",     "  1, 2 or 4 bars",
                                           "Resolution", "  16 or 32 steps per bar",
                                           "Type",       "  Notes or drums (converts)",
                                           "",           kSwitch};
    static const char* const defaultLines[] = {"Values for new notes:",
                                               "Velo M",  "  Velocity set by encoder",
                                               "Velo K",  "  Fixed, or Keyb: as played",
                                               "Ratchet", "  Repeats inside one step",
                                               "Start",   "  Note start, % of step",
                                               "End",     "  Note length, % of step",
                                               "Proba",   "  Chance the note plays",
                                               kSwitch};
    static const char* const helpLines[] = {"Btn1 Pattern", "Btn2 Steps",        "Btn3 Edit",     "Btn4 Play/Stop",
                                            "Btn6 Help",  "Steps+Pattern/Edit Bar", "Steps+Play Rec", "Steps+E1/E2 Scr", "Prev/Next Track"};

#define HELP_PAGE(t, l)                                                                                                                    \
    title = t;                                                                                                                             \
    lines = l;                                                                                                                             \
    count = (int)(sizeof(l) / sizeof(l[0]))

    const char* const* lines;
    const char* title;
    int count;
    switch (helpPage_) {
    case SEQ_PAGE_TRACK:
        if (trackState_ == 1) {
            HELP_PAGE("PATTERN SOLO", trackSoloLines);
        } else if (trackState_ == 2) {
            HELP_PAGE("PATTERN MUTE", trackMuteLines);
        } else {
            HELP_PAGE("PATTERN MAIN", trackMainLines);
        }
        break;
    case SEQ_PAGE_GROOVE:
        if (grooveBottom_) {
            HELP_PAGE("METRONOME", metroLines);
        } else {
            HELP_PAGE("CLOCK & GROOVE", clockLines);
        }
        break;
    case SEQ_PAGE_SEQ:
        if (editAltMode_) {
            HELP_PAGE("DEFAULT VALUES", defaultLines);
        } else {
            HELP_PAGE("SEQUENCE", seqLines);
        }
        break;
    case SEQ_PAGE_PATTERN:
        if (editAltMode_) {
            HELP_PAGE("PLAYED SEQUENCES", playedLines);
        } else {
            HELP_PAGE("PATTERN", patternLines);
        }
        break;
    case SEQ_PAGE_HELP:
        HELP_PAGE("Help", helpLines);
        break;
    default:
        if (sequencer_->isDrumSequence(synthState_->getCurrentTimbre())) {
            if (helpSecondPage_) {
                HELP_PAGE("STEPS DRUMS 2/2", stepsDrumLines2);
            } else {
                HELP_PAGE("STEPS DRUMS 1/2", seqDrumLines);
            }
        } else if (helpSecondPage_) {
            HELP_PAGE("STEPS 2/2", stepsNoteLines2);
        } else if (stepState_ == 0) {
            HELP_PAGE("STEPS 1/2", seqNoteLines);
        } else {
            HELP_PAGE("STEPS 1/2", seqGateLines);
        }
        break;
    }
#undef HELP_PAGE

    tft_->setCharBackgroundColor(SEQ_COLOR_BG);

    if (step == 0) {
        tft_->fillArea(SEQ_SCREEN_X, SEQ_SCREEN_Y, SEQ_SCREEN_W, SEQ_HELP_H, SEQ_COLOR_ACCENT);
        tft_->fillArea(SEQ_SCREEN_X + SEQ_HELP_BORDER, SEQ_SCREEN_Y + SEQ_HELP_BORDER, SEQ_SCREEN_W - 2 * SEQ_HELP_BORDER,
                       SEQ_HELP_H - 2 * SEQ_HELP_BORDER, SEQ_COLOR_BG);
        int length = 0;
        while (title[length] != 0) {
            length++;
        }
        tft_->setCharColor(SEQ_COLOR_ACCENT);
        tft_->setCursorInPixel((SEQ_SCREEN_W - length * Font_Small.stepX) / 2, SEQ_HELP_TITLE_Y);
        tft_->printSmallChars(title);
        return;
    }

    int blockH = (count - 1) * SEQ_HELP_LINE_STEP + Font_Small.height;
    int top = SEQ_HELP_TEXT_TOP + (SEQ_HELP_TEXT_BOTTOM - SEQ_HELP_TEXT_TOP - blockH) / 2;
    int first = (step - 1) * SEQ_HELP_LINES_PER_STEP;
    for (int i = first; i < first + SEQ_HELP_LINES_PER_STEP && i < count; i++) {
        // On the parameter pages the names, not indented, are highlighted like
        // the headers.
        bool named = (lines == clockLines || lines == metroLines || lines == patternLines || lines == playedLines ||
                      lines == seqLines || lines == defaultLines);
        bool header = (lines[i] == kButtons || lines[i] == kEncoders || lines[i] == kHoldSteps || lines[i] == kHoldEdit) || (named && lines[i][0] != ' ' && lines[i] != kSwitch);
        tft_->setCharColor(header ? SEQ_COLOR_ACCENT : SEQ_COLOR_TEXT);
        int x = SEQ_HELP_LINE_X;
        int y = top + i * SEQ_HELP_LINE_STEP;
        if (lines[i] == kSwitch) {
            // The arrow only exists in the large font, 4 px taller.
            char arrow[2] = {(char)132, 0};
            tft_->setCursorInPixel(x, y - 2);
            tft_->print(arrow, SEQ_COLOR_ACCENT, SEQ_COLOR_BG);
            x += Font_Large.stepX + Font_Small.stepX;
        }
        tft_->setCursorInPixel(x, y);
        tft_->printSmallChars(lines[i]);
    }
}

bool ScreenSequencer::isEditPage() const {
    return seqPage_ == SEQ_PAGE_GROOVE || seqPage_ == SEQ_PAGE_SEQ || seqPage_ == SEQ_PAGE_PATTERN;
}

SeqPage ScreenSequencer::editPageForState(uint8_t state) const {
    switch (state % 3) {
    case 0:
        return SEQ_PAGE_GROOVE;
    case 1:
        return SEQ_PAGE_PATTERN;
    default:
        return SEQ_PAGE_SEQ;
    }
}

bool ScreenSequencer::editPageHasAltMode(SeqPage page) const {
    return page == SEQ_PAGE_PATTERN;
}

void ScreenSequencer::drawPlayButton() {
    // While the current instrument is armed the button shows the play symbol
    // plus the record symbol, 4 px apart. Playing turns the play symbol green;
    // the record symbol is red only while actually recording (armed + playing).
    bool running = sequencer_->isRunning();
    bool rec = sequencer_->isRecording((uint8_t)synthState_->getCurrentTimbre());

    // Frame first (empty label), then the icons on top so each one can have its
    // own colour.
    tft_->drawSimpleBorderButton(nullptr, SEQ_TABS_Y, SEQ_TABS_DY, 3, SEQ_COLOR_TEXT, SEQ_COLOR_BORDER);

    int y = SEQ_TABS_Y + SEQ_TABS_DY + 3;
    char playIcon[2] = {(char)129, 0};
    char recIcon[2] = {(char)130, 0};

    if (rec) {
        // Two icons + 4 px gap: 10 + 4 + 10 = 24 px, centred.
        int x = 40 - (Font_Large.stepX + 2);
        tft_->setCharColor(running ? SEQ_COLOR_ON : SEQ_COLOR_OFF);
        tft_->setCursorInPixel(x, y);
        tft_->print(playIcon);

        tft_->setCharColor(SEQ_COLOR_ALERT);
        tft_->setCursorInPixel(x + Font_Large.stepX + 4, y);
        tft_->print(recIcon);
        return;
    }

    tft_->setCharColor(running ? SEQ_COLOR_ON : SEQ_COLOR_OFF);
    tft_->setCursorInPixel(40 - Font_Large.stepX / 2, y);
    tft_->print(playIcon);
}

// Steps or Edit held: what each button does then, empty when it does nothing.
void ScreenSequencer::drawHeldButton(int index, uint8_t labels) {
    static const char recIcon[2] = {(char)130, 0};
    const char* label = nullptr;
    TFT_COLOR text = SEQ_COLOR_TEXT;
    TFT_COLOR border = SEQ_COLOR_BORDER;

    if (labels & HELD_LABEL_EDIT) {
        if (index == 2) {
            label = "Edit";
            border = SEQ_COLOR_ACCENT;
        }
    } else if (index == 0) {
        label = "Bar -";
    } else if (index == 1) {
        label = "Steps";
        border = SEQ_COLOR_ACCENT;
    } else if (index == 2) {
        label = "Bar +";
    } else if (index == 3) {
        // Red starts recording, gray stops it.
        label = recIcon;
        text = (labels & HELD_LABEL_ARMED) ? SEQ_COLOR_OFF : SEQ_COLOR_ALERT;
    } else if (index == 4) {
        label = (labels & HELD_LABEL_REDO) ? "Redo" : "Undo";
        text = (labels & HELD_LABEL_SAVED) ? SEQ_COLOR_TEXT : SEQ_COLOR_TEXT_FAINT;
    }
    // "Pattern" is wider than its button.
    tft_->fillArea((index % 3) * 80, SEQ_TABS_Y + (index > 2 ? SEQ_TABS_DY : 0), 80, 21, SEQ_COLOR_BG);
    tft_->drawSimpleBorderButton(label, SEQ_TABS_Y, SEQ_TABS_DY, (uint8_t)index, text, border);
}

void ScreenSequencer::drawBottomButton(int index) {
    if (index < 0 || index >= SEQ_TAB_COUNT) {
        return;
    }

    if (isStepMenuOpen()) {
        drawCopyMenuButton(index);
        return;
    }
    const uint8_t labels = heldLabels();
    if (labels != 0) {
        drawHeldButton(index, labels);
        return;
    }

    // Multi-state tabs: yellow when active, dark yellow when not. The state
    // indicator segments are yellow (active) / dark yellow (inactive).
    TFT_COLOR bg = SEQ_COLOR_ACCENT_DARK;
    TFT_COLOR text = SEQ_COLOR_TEXT;

    switch (index) {
    case 0: { // Track (3 states: INST / SOLO / MUTE)
        bool active = (seqPage_ == SEQ_PAGE_TRACK);
        bg = active ? SEQ_COLOR_ACCENT : SEQ_COLOR_ACCENT_DARK;
        text = active ? SEQ_COLOR_ACCENT_DARK : SEQ_COLOR_TEXT;
        tft_->drawButton("Pattern", SEQ_TABS_Y, SEQ_TABS_DY, 0, 3, active ? (uint8_t)(trackState_ + 1) : 0, bg, text, text, SEQ_COLOR_ACCENT,
                         SEQ_COLOR_ACCENT_DARK);
        break;
    }
    case 1: { // SEQ (sequence editor, 2 states N/V/G <-> P/M/R)
        bool active = (seqPage_ == SEQ_PAGE_STEPS);
        bg = active ? SEQ_COLOR_ACCENT : SEQ_COLOR_ACCENT_DARK;
        text = active ? SEQ_COLOR_ACCENT_DARK : SEQ_COLOR_TEXT;
        tft_->drawButton("Steps", SEQ_TABS_Y, SEQ_TABS_DY, 1, 2, active ? (uint8_t)(stepState_ + 1) : 0, bg, text, text, SEQ_COLOR_ACCENT,
                         SEQ_COLOR_ACCENT_DARK);
        break;
    }
    case 2: { // Edit (Groove / Seq / Patt)
        bool active = isEditPage();
        bg = active ? SEQ_COLOR_ACCENT : SEQ_COLOR_ACCENT_DARK;
        text = active ? SEQ_COLOR_ACCENT_DARK : SEQ_COLOR_TEXT;
        tft_->drawButton("Edit", SEQ_TABS_Y, SEQ_TABS_DY, 2, 3, active ? (uint8_t)(editState_ + 1) : 0, bg, text, text, SEQ_COLOR_ACCENT,
                         SEQ_COLOR_ACCENT_DARK);
        break;
    }
    case 3: // Play
        drawPlayButton();
        break;
    case 4: { // dynamic: REC toggle on Track page, delete on SEQ page, else empty
        if (seqPage_ == SEQ_PAGE_TRACK) {
            bool rec = sequencer_->isRecording((uint8_t)synthState_->getCurrentTimbre());
            char label[2] = {(char)130, 0};
            tft_->drawSimpleBorderButton(label, SEQ_TABS_Y, SEQ_TABS_DY, 4, rec ? SEQ_COLOR_ALERT : SEQ_COLOR_OFF, SEQ_COLOR_BORDER);
        } else if (seqPage_ == SEQ_PAGE_STEPS) {
            char label[2] = {(char)131, 0};
            tft_->drawSimpleBorderButton(label, SEQ_TABS_Y, SEQ_TABS_DY, 4, SEQ_COLOR_ALERT, SEQ_COLOR_BORDER);
        } else if (seqPage_ == SEQ_PAGE_PATTERN) {
            char label[2] = {(char)132, 0};
            tft_->drawSimpleBorderButton(label, SEQ_TABS_Y, SEQ_TABS_DY, 4, editAltMode_ ? SEQ_COLOR_ACCENT : SEQ_COLOR_TEXT, SEQ_COLOR_BORDER);
        } else if (seqPage_ == SEQ_PAGE_GROOVE) {
            char label[2] = {(char)132, 0};
            tft_->drawSimpleBorderButton(label, SEQ_TABS_Y, SEQ_TABS_DY, 4, grooveBottom_ ? SEQ_COLOR_ACCENT : SEQ_COLOR_TEXT, SEQ_COLOR_BORDER);
        } else if (seqPage_ == SEQ_PAGE_SEQ) {
            char label[2] = {(char)132, 0};
            tft_->drawSimpleBorderButton(label, SEQ_TABS_Y, SEQ_TABS_DY, 4, editAltMode_ ? SEQ_COLOR_ACCENT : SEQ_COLOR_TEXT, SEQ_COLOR_BORDER);
        } else {
            tft_->drawSimpleBorderButton(nullptr, SEQ_TABS_Y, SEQ_TABS_DY, 4, SEQ_COLOR_TEXT, SEQ_COLOR_BORDER);
        }
        break;
    }
    case 5: { // Help
        bool active = (seqPage_ == SEQ_PAGE_HELP);
        tft_->drawSimpleBorderButton("?", SEQ_TABS_Y, SEQ_TABS_DY, 5, active ? SEQ_COLOR_ACCENT : SEQ_COLOR_TEXT, SEQ_COLOR_BORDER);
        break;
    }
    }
}

bool ScreenSequencer::refreshSequence(int instrument) {
    StepSeqValue* sequence = sequencer_->stepGetSequence(instrument);
    int bars = sequencer_->getNumberOfBars(instrument);
    int resolution = sequencer_->getInstrumentResolution(instrument);
    int length = sequencer_->getInstrumentLength(instrument);
    int rowH = gridRowH(bars);
    int barH = gridBarH(bars);
    int cellW = gridCellW(resolution);
    int numberOfBlocks = 0;

    while (stepRedrawSequenceIndex_ < length && numberOfBlocks < 10) {
        int index = stepRedrawSequenceIndex_;
        if ((sequence[index].full & 0xffffff00) == 0l) {
            stepRedrawSequenceIndex_++;
            continue;
        }

        int row = index / resolution;
        int startCol = index % resolution;
        int run = 1;
        stepRedrawSequenceIndex_++;
        // A tied run continues only through non-empty steps that continue the
        // same note; an empty step always ends the run.
        while (stepRedrawSequenceIndex_ < length && (stepRedrawSequenceIndex_ / resolution) == row &&
               stepTiedToPrevious(sequence, stepRedrawSequenceIndex_)) {
            run++;
            stepRedrawSequenceIndex_++;
        }

        int x = SEQ_GRID_X + startCol * cellW;
        int baseline = SEQ_GRID_TOP + row * rowH + barH;
        int blockH = stepBlockHeight(barH, sequence[index].values[2]);
        int width = run * cellW - (cellW > 2 ? 2 : 1);
        bool chord = sequence[index].values[4] > 0;
        uint8_t probability = sequence[index].values[1];
        bool mayDrop = probability != 0 && probability < 100;

        int gateLineX, gateLineW;
        gateLineRect(sequence, index, run, x, width, cellW, gateLineX, gateLineW);
        drawStepBlock(x, baseline, width, blockH, chord, mayDrop, gateLineX, gateLineW);
        drawSlideLine(tft_, sequence, index + run - 1, gateLineX, baseline - blockH - 3, gateLineW);
        numberOfBlocks++;
    }

    return stepRedrawSequenceIndex_ >= length;
}

int ScreenSequencer::stepBlockHeight(int barH, int velocity) {
    // Reserve 3 px above the block for the gate line (1 px) + its 2 px gap.
    int maxH = barH - 3;
    if (maxH < 1) {
        maxH = 1;
    }
    // Never smaller than a quarter of the max height, even at velocity 1.
    int minH = maxH / 4;
    if (minH < 1) {
        minH = 1;
    }
    return minH + ((maxH - minH) * velocity) / 127;
}

void ScreenSequencer::drawStepBlock(int x, int baseline, int width, int blockH, bool chord, bool mayDrop, int gateLineX,
                                   int gateLineW) {
    TFT_COLOR color = mayDrop ? COLOR_GRAY : (chord ? COLOR_CYAN : SEQ_COLOR_STEP_NOTE);
    // The block sits on the baseline (its last row is baseline - 1).
    tft_->fillArea(x, baseline - blockH, width, blockH, color);

    // Gate marker: a 1 px orange line 3 px above the top of the block, from the
    // note start (micro offset) to the release.
    tft_->fillArea(gateLineX, baseline - blockH - 3, gateLineW, 1, SEQ_COLOR_STEP_GATE);
}

// Geometry of the tie run containing `step`. Returns false when the page is not
// the STEPS page, the step is out of range or the step is empty.
bool ScreenSequencer::stepRunGeometry(int step, StepRunGeometry& g) {
    if (seqPage_ != SEQ_PAGE_STEPS) {
        return false;
    }
    int instrument = synthState_->getCurrentTimbre();
    g.sequence = sequencer_->stepGetSequence(instrument);
    int bars = sequencer_->getNumberOfBars(instrument);
    g.resolution = sequencer_->getInstrumentResolution(instrument);
    if (step < 0 || step >= bars * g.resolution) {
        return false;
    }
    if ((g.sequence[step].full & 0xffffff00) == 0l) {
        return false;
    }

    int row = step / g.resolution;
    int rowStart = row * g.resolution;
    int rowEnd = rowStart + g.resolution;
    g.start = step;
    while (g.start > rowStart && stepTiedToPrevious(g.sequence, g.start)) {
        g.start--;
    }
    g.end = step;
    while (g.end + 1 < rowEnd && stepTiedToPrevious(g.sequence, g.end + 1)) {
        g.end++;
    }

    int rowH = gridRowH(bars);
    g.barH = gridBarH(bars);
    g.cellW = gridCellW(g.resolution);
    g.rowTop = SEQ_GRID_TOP + row * rowH;
    g.baseline = g.rowTop + g.barH;
    g.x = SEQ_GRID_X + (g.start % g.resolution) * g.cellW;
    g.width = (g.end - g.start + 1) * g.cellW - (g.cellW > 2 ? 2 : 1);
    return true;
}

// Number of tie runs (blocks) that overlap [first, last). A run that starts
// before `first` is counted once.
int ScreenSequencer::stepWindowRunCount(int first, int last) {
    int instrument = synthState_->getCurrentTimbre();
    StepSeqValue* sequence = sequencer_->stepGetSequence(instrument);
    int resolution = sequencer_->getInstrumentResolution(instrument);
    int length = sequencer_->getInstrumentLength(instrument);
    if (last > length) {
        last = length;
    }

    int count = 0;
    int s = first < 0 ? 0 : first;
    while (s < last) {
        if ((sequence[s].full & 0xffffff00) == 0l) {
            s++;
            continue;
        }
        int rowStart = (s / resolution) * resolution;
        int rowEnd = rowStart + resolution;
        int start = s;
        while (start > rowStart && stepTiedToPrevious(sequence, start)) {
            start--;
        }
        int end = s;
        while (end + 1 < rowEnd && stepTiedToPrevious(sequence, end + 1)) {
            end++;
        }
        count++;
        s = end + 1;
    }
    return count;
}

// The relative mode is used as soon as the cursor covers several blocks, or a
// single block that does not start on the cursor step. A single block starting
// on the cursor keeps the absolute edit, and an empty window does nothing.
bool ScreenSequencer::stepWindowIsRelative() {
    if (seqPage_ != SEQ_PAGE_STEPS) {
        return false;
    }
    int runs = stepWindowRunCount(stepCursor_, stepCursor_ + stepSize_);
    if (runs == 0) {
        return false;
    }
    if (runs > 1) {
        return true;
    }
    StepRunGeometry run;
    return !(stepRunGeometry(stepCursor_, run) && run.start == stepCursor_);
}

// Largest pending relative change of each encoder: notes ±24, velocity ±100,
// the three percentages ±50.
int ScreenSequencer::relativeMaxDelta(int encoder) const {
    if (stepState_ != 0) {
        return 50;
    }
    return (encoder == 3) ? 24 : 100;
}

void ScreenSequencer::resetStepDeltas() {
    int instrument = synthState_->getCurrentTimbre();
    stepDelta_[0] = 0;
    stepDelta_[1] = 0;
    stepDelta_[2] = 0;
    stepDeltaInstrument_ = (int8_t)instrument;
    stepDeltaCursor_ = stepCursor_;
    stepDeltaSize_ = stepSize_;
    stepDeltaState_ = stepState_;
    stepDeltaSeq_ = sequencer_->getInstrumentStepSeq(instrument);
    stepBaseEncoder_ = -1;
}

// The accumulators only make sense for one cursor window: any change of
// instrument, sequence, cursor position, cursor size or state clears them.
void ScreenSequencer::checkStepDeltas() {
    int instrument = synthState_->getCurrentTimbre();
    if (stepDeltaInstrument_ != (int8_t)instrument || stepDeltaCursor_ != stepCursor_ || stepDeltaSize_ != stepSize_ ||
        stepDeltaState_ != stepState_ || stepDeltaSeq_ != sequencer_->getInstrumentStepSeq(instrument)) {
        resetStepDeltas();
    }
}

// One encoder tick in relative mode: the pending delta moves by `ticks`, the
// blocks under the cursor move with it, and the delta stops at its range end.
void ScreenSequencer::applyRelativeStepEdit(int encoder, int ticks) {
    if (stepState_ == 0 && encoder == 5) {
        // Ratchet has no multi-block meaning.
        return;
    }

    int instrument = synthState_->getCurrentTimbre();
    checkStepDeltas();
    if (stepBaseEncoder_ != encoder) {
        // One parameter at a time: the previous edit is accepted as it is.
        resetStepDeltas();
        stepBaseEncoder_ = (int8_t)encoder;
        // Byte of the step edited by this encoder. Notes need no copy.
        const int byte = (encoder == 4) ? (stepState_ == 0 ? 2 : 0) : (encoder == 3 ? 6 : 1);
        const StepSeqValue* sequence = sequencer_->stepGetSequence(instrument);
        const int resolution = sequencer_->getInstrumentResolution(instrument);
        const int barStart = stepCursor_ - stepCursor_ % resolution;
        for (int i = 0; i < resolution; i++) {
            stepBase_[i] = sequence[barStart + i].values[byte];
        }
    }
    int8_t& delta = stepDelta_[encoder - 3];
    int maxDelta = relativeMaxDelta(encoder);
    int target = delta + ticks;
    if (target > maxDelta) {
        target = maxDelta;
    } else if (target < -maxDelta) {
        target = -maxDelta;
    }
    if (target == delta) {
        return;
    }
    const int last = stepCursor_ + stepSize_;
    saveStepUndo(instrument, encoder);

    bool changed;
    if (stepState_ == 0 && encoder == 3) {
        // Notes move all together or not at all, so they are moved by one step.
        changed = sequencer_->changeWindowNotes(instrument, stepCursor_, last, target - delta);
    } else if (encoder == 3) {
        changed = sequencer_->changeWindowMicroTiming(instrument, stepCursor_, last, target, stepBase_);
    } else if (encoder == 4) {
        changed = (stepState_ == 0) ? sequencer_->changeWindowVelocity(instrument, stepCursor_, last, target, stepBase_)
                                    : sequencer_->changeWindowGate(instrument, stepCursor_, last, target, stepBase_);
    } else {
        changed = sequencer_->changeWindowProbability(instrument, stepCursor_, last, target, stepBase_);
    }
    if (!changed) {
        return;
    }
    delta = (int8_t)target;
    refreshStepBlock(stepCursor_, stepCursor_ + stepSize_);
}

// Direct draws bypass the state machine, so they are only safe when no refresh
// is in flight and the TFT action ring is not busy (it has no overflow check;
// interleaving can corrupt a fillArea's size). Otherwise fall back to a full
// body refresh.
bool ScreenSequencer::canDirectDraw() {
    return *refreshStatusP_ == 0 && tft_->getNumberOfPendingActions() <= 100;
}

// Redraw only the block (velocity/chord/probability) that contains `step`,
// instead of the whole row band. Beat lines inside the block are repainted.
void ScreenSequencer::drawStepBlockAt(int step) {
    StepRunGeometry g;
    if (!stepRunGeometry(step, g)) {
        return;
    }

    // Clear only this run's block + gate area (above the baseline), leaving the
    // cursor/playhead zone untouched.
    tft_->fillArea(g.x, g.rowTop - 1, g.width, g.barH + 1, SEQ_COLOR_BG);

    // Repaint the beat lines that fall inside this range.
    for (int b = 0; b <= 4; b++) {
        int tx = SEQ_GRID_X + (b * g.resolution / 4) * g.cellW - 1;
        if (tx >= g.x && tx < g.x + g.width) {
            tft_->fillArea(tx, g.baseline - g.barH, 1, g.barH, SEQ_COLOR_BORDER);
        }
    }

    int blockH = stepBlockHeight(g.barH, g.sequence[g.start].values[2]);
    bool chord = g.sequence[g.start].values[4] > 0;
    uint8_t probability = g.sequence[g.start].values[1];
    bool mayDrop = probability != 0 && probability < 100;
    int gateLineX, gateLineW;
    gateLineRect(g.sequence, g.start, g.end - g.start + 1, g.x, g.width, g.cellW, gateLineX, gateLineW);
    drawStepBlock(g.x, g.baseline, g.width, blockH, chord, mayDrop, gateLineX, gateLineW);
    drawSlideLine(tft_, g.sequence, g.end, gateLineX, g.baseline - blockH - 3, gateLineW);
}

void ScreenSequencer::refreshStepBlock(int firstStep, int lastStep) {
    if (seqPage_ != SEQ_PAGE_STEPS) {
        return;
    }
    if (!canDirectDraw()) {
        refresh(16, 7);
        return;
    }
    int length = sequencer_->getInstrumentLength(synthState_->getCurrentTimbre());
    for (int s = firstStep; s < lastStep && s < length; s++) {
        drawStepBlockAt(s);
    }
    drawStepReadout();
}

void ScreenSequencer::refreshStepReadout() {
    if (seqPage_ != SEQ_PAGE_STEPS) {
        return;
    }
    if (!canDirectDraw()) {
        refresh(16, 7);
        return;
    }
    drawStepReadout();
}

// Transient confirmation popup (like the pfm3 editor's displayPopup).
void ScreenSequencer::showPopup(const char* text, int y) {
    popupY_ = (uint8_t)y;
    int n = 0;
    while (text[n] != 0 && n < (int)sizeof(popupText_) - 1) {
        popupText_[n] = text[n];
        n++;
    }
    popupText_[n] = 0;
}

void ScreenSequencer::drawPendingPopup() {
    uint8_t length = 0;
    while (popupText_[length] != 0) {
        length++;
    }
    drawPopupBox(SEQ_COLOR_ON, popupText_, length, popupY_);
    popupText_[0] = 0;
    popupTicks_ = 4;
}

void ScreenSequencer::undo() {
    bool redone = false;
    int sequence = sequencer_->undo(redone);
    if (sequence < 0) {
        showPopup("No undo");
        return;
    }
    stepBaseEncoder_ = -1;
    char text[9] = "Undo S00";
    if (redone) {
        text[0] = 'R';
        text[1] = 'e';
    }
    text[6] = (char)('0' + ((sequence + 1) / 10) % 10);
    text[7] = (char)('0' + (sequence + 1) % 10);
    // Without the bars added by Bars.
    if (stepCursor_ >= sequencer_->getInstrumentLength(synthState_->getCurrentTimbre())) {
        stepCursor_ = 0;
    }
    refresh(16, 0);
    showPopup(text);
}

void ScreenSequencer::drawPopupBox(int color, const char* text, uint8_t length, int y) {
    tft_->fillArea(60, y, 120, 36, (TFT_COLOR)color);
    tft_->fillArea(62, y + 2, 116, 32, SEQ_COLOR_BG);
    tft_->setCharBackgroundColor(SEQ_COLOR_BG);
    tft_->setCharColor((TFT_COLOR)color);
    tft_->setCursorInPixel(120 - (length * Font_Small.stepX) / 2, y + 12);
    tft_->printSmallChars(text);
}

void ScreenSequencer::displayPopup(int color, const char* text, uint8_t length) {
    drawPopupBox(color, text, length, 66);
    tft_->waitCycle(500);
    refresh(21, 0);
}

// One box of the Steps page: "label value" on one line, 9 characters at most.
static void drawStepCell(TftDisplay* tft, int cell, int y, const char* label, const char* value, TFT_COLOR color,
                         TFT_COLOR labelColor = SEQ_COLOR_ACCENT) {
    char text[SEQ_EDIT_CELL_CHARS + 1];
    int valueLength = 0;
    while (value[valueLength] != 0) {
        valueLength++;
    }
    while (valueLength > 0 && value[valueLength - 1] == ' ') {
        valueLength--;
    }
    int labelLength = 0;
    while (label[labelLength] != 0) {
        labelLength++;
    }
    int length = 0;
    while (length < valueLength && labelLength + 1 + length < SEQ_EDIT_CELL_CHARS) {
        text[length] = value[length];
        length++;
    }
    text[length] = 0;

    const int left = SEQ_STEP_BOX_X + cell * SEQ_STEP_BOX_DX;
    const int width = (labelLength + 1 + length) * Font_Small.stepX;
    const int x = left + (SEQ_STEP_BOX_W - width) / 2;
    const int textY = y + SEQ_STEP_TEXT_DY;
    const int valueX = x + (labelLength + 1) * Font_Small.stepX;

    // Around the text and between its two parts, so it can change without
    // erasing first.
    tft->fillArea(left, y, SEQ_STEP_BOX_W, SEQ_STEP_TEXT_DY, COLOR_BLUE_VERY_DARK);
    tft->fillArea(left, textY + Font_Small.height, SEQ_STEP_BOX_W, SEQ_STEP_BOX_H - SEQ_STEP_TEXT_DY - Font_Small.height,
                  COLOR_BLUE_VERY_DARK);
    tft->fillArea(left, textY, x - left, Font_Small.height, COLOR_BLUE_VERY_DARK);
    tft->fillArea(valueX - Font_Small.stepX, textY, Font_Small.stepX, Font_Small.height, COLOR_BLUE_VERY_DARK);
    tft->fillArea(x + width, textY, left + SEQ_STEP_BOX_W - x - width, Font_Small.height, COLOR_BLUE_VERY_DARK);
    printCell(tft, label, x, textY, labelColor, true);
    printCell(tft, text, valueX, textY, color, true);
}

void ScreenSequencer::drawStepBox(int cell, int y, const char* label, const char* value, int color) {
    drawStepCell(tft_, cell, y, label, value, (TFT_COLOR)color, actionBoxes_ ? (actionEdit_ ? COLOR_CYAN : SEQ_COLOR_ON) : SEQ_COLOR_ACCENT);
}

// Cursor size as a note value: a step is 1/16 or 1/32 of a bar.
void ScreenSequencer::formatStepSize(char* size, int resolution) const {
    int numerator = stepSize_;
    int denominator = resolution;
    while (numerator % 2 == 0 && denominator % 2 == 0) {
        numerator /= 2;
        denominator /= 2;
    }
    formatIntPadded(size, numerator, 1);
    int length = 0;
    while (size[length] != 0) {
        length++;
    }
    size[length++] = '/';
    formatIntPadded(size + length, denominator, 1);
}

// Cursor position, cursor size and sequence: encoders 1 to 3.
void ScreenSequencer::drawStepPosition() {
    if (actionBoxes_) {
        drawActionBoxes(false);
        return;
    }
    int instrument = synthState_->getCurrentTimbre();
    // Cursor as bar.beat.step, counted from 1, with 4 beats to a bar.
    const int resolution = sequencer_->getInstrumentResolution(instrument);
    const int stepsPerBeat = resolution / 4;
    const char position[6] = {(char)('1' + stepCursor_ / resolution), '.',
                              (char)('1' + (stepCursor_ % resolution) / stepsPerBeat), '.',
                              (char)('1' + stepCursor_ % stepsPerBeat), 0};
    drawStepCell(tft_, 0, SEQ_STEP_TOP_Y, "Pos", position, SEQ_COLOR_TEXT);
    char size[8];
    formatStepSize(size, resolution);
    drawStepCell(tft_, 1, SEQ_STEP_TOP_Y, "Size", size, SEQ_COLOR_TEXT);
    int seq = sequencer_->getInstrumentStepSeq(instrument) + 1;
    char seqText[4] = {'S', (char)('0' + (seq / 10) % 10), (char)('0' + seq % 10), 0};
    const char instrumentText[3] = {'I', (char)('1' + instrument), 0};
    drawStepCell(tft_, 2, SEQ_STEP_TOP_Y, instrumentText, seqText, SEQ_COLOR_TEXT);
}

// Sequence, solo and mute of the instrument: encoders 4 to 6.
void ScreenSequencer::drawTrackCells(int instrument) {
    int seq = sequencer_->getInstrumentStepSeq(instrument) + 1;
    char seqText[4] = {'S', (char)('0' + (seq / 10) % 10), (char)('0' + seq % 10), 0};
    const char instrumentText[3] = {'I', (char)('1' + instrument), 0};
    drawStepCell(tft_, 0, SEQ_STEP_BOTTOM_Y, instrumentText, seqText, SEQ_COLOR_TEXT);
    drawStepCell(tft_, 1, SEQ_STEP_BOTTOM_Y, "Solo", sequencer_->isSoloed(instrument) ? "On" : "Off", SEQ_COLOR_TEXT);
    drawStepCell(tft_, 2, SEQ_STEP_BOTTOM_Y, "Mute", sequencer_->isMuted(instrument) ? "On" : "Off", SEQ_COLOR_TEXT);
}

void ScreenSequencer::drawStepReadout() {
    if (actionBoxes_) {
        drawActionBoxes(true);
        return;
    }
    // Relative changes only belong to one cursor window.
    checkStepDeltas();

    // Three boxes: parameter name (yellow) and value (white), one per encoder
    // E4 to E6. The Steps tab has two states; names and values change with it.
    static const char* const names1[] = {"Note", "Vel", "Rat"};
    static const char* const names2[] = {"Strt", "End", "Prob"};

    const bool state1 = (stepState_ == 0);
    const char* const* names = state1 ? names1 : names2;

    // Several blocks under the cursor: the encoders apply relative changes to
    // all of them, so the readout shows the pending change in green. Ratchet has
    // no multi-block meaning.
    if (stepWindowIsRelative()) {
        char rel[8];
        for (int i = 0; i < 3; i++) {
            if (state1 && i == 2) {
                continue;
            }
            formatSigned4(rel, stepDelta_[i], !state1);
            drawStepCell(tft_, i, SEQ_STEP_BOTTOM_Y, names[i], rel, SEQ_COLOR_ON);
        }
        if (state1) {
            drawStepCell(tft_, 2, SEQ_STEP_BOTTOM_Y, names[2], "-", SEQ_COLOR_TEXT_FAINT);
        }
        return;
    }

    // Note parameters belong to the run that starts on this step. A tie step or
    // an empty step has none, so the fields show no value.
    StepRunGeometry run;
    if (!stepRunGeometry(stepCursor_, run) || run.start != stepCursor_) {
        for (int i = 0; i < 3; i++) {
            drawStepCell(tft_, i, SEQ_STEP_BOTTOM_Y, names[i], "-", SEQ_COLOR_TEXT_FAINT);
        }
        return;
    }

    char buf[8];

    if (state1) {
        // Note, velocity, ratchet.
        int midiNote = run.sequence[run.start].values[3];
        int n = 0;
        if (midiNote > 0) {
            int octave = (midiNote / 12) - 1;
            const char* nn = noteNames[midiNote % 12];
            buf[n++] = nn[0];
            if (nn[1] != 0) {
                buf[n++] = nn[1];
            }
            buf[n++] = '-';
            buf[n++] = (char)('0' + (octave < 0 ? -octave : octave));
        }
        while (n < 4) {
            buf[n++] = ' ';
        }
        buf[n] = 0;
        drawStepCell(tft_, 0, SEQ_STEP_BOTTOM_Y, names[0], buf, SEQ_COLOR_TEXT);

        formatIntPadded(buf, run.sequence[run.start].values[2], 4);
        drawStepCell(tft_, 1, SEQ_STEP_BOTTOM_Y, names[1], buf, SEQ_COLOR_TEXT);

        int rat = run.sequence[run.start].values[7] & ~STEP_SLIDE_BIT;
        formatIntPadded(buf, rat < 1 ? 1 : rat, 4);
        drawStepCell(tft_, 2, SEQ_STEP_BOTTOM_Y, names[2], buf, SEQ_COLOR_TEXT);
    } else {
        // Micro-timing start offset, gate length, probability.
        formatPercent4(buf, run.sequence[run.start].values[6]);
        drawStepCell(tft_, 0, SEQ_STEP_BOTTOM_Y, names[0], buf, SEQ_COLOR_TEXT);

        if (run.sequence[run.end].values[7] & STEP_SLIDE_BIT) {
            strcpy(buf, "Sld ");
        } else {
            formatPercent4(buf, runGateLength(run.sequence, run.end));
        }
        drawStepCell(tft_, 1, SEQ_STEP_BOTTOM_Y, names[1], buf, SEQ_COLOR_TEXT);

        int prob = run.sequence[run.start].values[1];
        formatPercent4(buf, (prob == 0) ? 100 : prob);
        drawStepCell(tft_, 2, SEQ_STEP_BOTTOM_Y, names[2], buf, SEQ_COLOR_TEXT);
    }
}

void ScreenSequencer::redrawRowBlocks(int row) {
    int instrument = synthState_->getCurrentTimbre();
    StepSeqValue* sequence = sequencer_->stepGetSequence(instrument);
    int bars = sequencer_->getNumberOfBars(instrument);
    int resolution = sequencer_->getInstrumentResolution(instrument);
    int rowH = gridRowH(bars);
    int barH = gridBarH(bars);
    int cellW = gridCellW(resolution);
    int rowStart = row * resolution;
    int rowEnd = rowStart + resolution;
    int baseline = SEQ_GRID_TOP + row * rowH + barH;

    int i = rowStart;
    while (i < rowEnd) {
        if ((sequence[i].full & 0xffffff00) == 0l) {
            i++;
            continue;
        }
        int start = i;
        i++;
        while (i < rowEnd && stepTiedToPrevious(sequence, i)) {
            i++;
        }
        int run = i - start;
        int x = SEQ_GRID_X + (start % resolution) * cellW;
        int blockH = stepBlockHeight(barH, sequence[start].values[2]);
        int width = run * cellW - (cellW > 2 ? 2 : 1);
        bool chord = sequence[start].values[4] > 0;
        uint8_t probability = sequence[start].values[1];
        bool mayDrop = probability != 0 && probability < 100;
        int gateLineX, gateLineW;
        gateLineRect(sequence, start, run, x, width, cellW, gateLineX, gateLineW);
        drawStepBlock(x, baseline, width, blockH, chord, mayDrop, gateLineX, gateLineW);
        drawSlideLine(tft_, sequence, start + run - 1, gateLineX, baseline - blockH - 3, gateLineW);
    }
}

void ScreenSequencer::drawRowFrame(int instrument, int row) {
    int bars = sequencer_->getNumberOfBars(instrument);
    int resolution = sequencer_->getInstrumentResolution(instrument);
    int rowH = gridRowH(bars);
    int barH = gridBarH(bars);
    int cellW = gridCellW(resolution);
    int baseline = SEQ_GRID_TOP + row * rowH + barH;

    // Baseline, then the beat and bar end lines, in the gap before the step so a
    // note does not hide them. They run through all the rows.
    tft_->fillArea(SEQ_GRID_X - 1, baseline, resolution * cellW + 1, 1, COLOR_GRAY);
    int top = baseline - barH;
    int height = (row < bars - 1) ? rowH : barH;
    for (int b = 0; b <= 4; b++) {
        int x2 = SEQ_GRID_X + (b * resolution / 4) * cellW - 1;
        tft_->fillArea(x2, top, 1, height, SEQ_COLOR_BORDER);
    }
}

void ScreenSequencer::redrawRow(int row) {
    int instrument = synthState_->getCurrentTimbre();
    int bars = sequencer_->getNumberOfBars(instrument);
    int rowH = gridRowH(bars);
    int rowTop = SEQ_GRID_TOP + row * rowH;

    // Clear this row's whole band (blocks reach one px above rowTop; both
    // markers live low in the gap below the baseline). Stop above the frame.
    tft_->fillArea(SEQ_GRID_X, rowTop - 1, SEQ_GRID_W, rowH - 1, SEQ_COLOR_BG);

    drawRowFrame(instrument, row);
    redrawRowBlocks(row);
    redrawStepBand(row);
}

void ScreenSequencer::refreshEditedSteps(int firstStep, int lastStep) {
    if (inInterrupt()) {
        __disable_irq();
        if ((pendingDraw_ & SEQ_PENDING_STEPS) == 0) {
            pendingFirstStep_ = firstStep;
            pendingLastStep_ = lastStep;
        } else {
            pendingFirstStep_ = MIN(pendingFirstStep_, firstStep);
            pendingLastStep_ = (lastStep > pendingLastStep_) ? lastStep : pendingLastStep_;
        }
        pendingDraw_ |= SEQ_PENDING_STEPS;
        __enable_irq();
        return;
    }
    if (isDrumPage()) {
        refresh(13, 8);
        return;
    }
    // Direct draw only when no state-machine refresh is in flight and the
    // action ring is not busy; otherwise fall back to a full body refresh.
    if (*refreshStatusP_ != 0 || tft_->getNumberOfPendingActions() > 100) {
        refresh(16, 7);
        return;
    }

    int instrument = synthState_->getCurrentTimbre();
    int bars = sequencer_->getNumberOfBars(instrument);
    int resolution = sequencer_->getInstrumentResolution(instrument);

    int firstRow = firstStep / resolution;
    int lastRow = (lastStep - 1) / resolution;
    if (firstRow < 0) {
        firstRow = 0;
    }
    if (lastRow > bars - 1) {
        lastRow = bars - 1;
    }
    for (int row = firstRow; row <= lastRow; row++) {
        redrawRow(row);
    }

    drawStepReadout();
}

// Drums show one bar of the sequence, notes all of them.
uint8_t ScreenSequencer::beatBlocks() const {
    if (seqPage_ != SEQ_PAGE_STEPS) {
        return 0;
    }
    const int instrument = synthState_->getCurrentTimbre();
    const int bars = sequencer_->getNumberOfBars(instrument);
    const bool drums = isDrumPage();
    const int drumBar = stepCursor_ / sequencer_->getInstrumentResolution(instrument);
    int blocks = 0;
    for (int b = 0; b < 4; b++) {
        const int bar = b % bars;
        if (!drums) {
            blocks |= (bar > 0 ? 0x11 : 0x01) << b;
        } else if (bar == drumBar) {
            blocks |= 0x01 << b;
        }
    }
    return (uint8_t)blocks;
}

// A green border around each pass of what the grid shows, 2 px from the bar marks.
void ScreenSequencer::drawBeatBlocks(uint8_t blocks) {
    int first = 0;
    while (first < 4) {
        if (!(blocks & (0x01 << first))) {
            first++;
            continue;
        }
        int last = first + 1;
        while (last < 4 && (blocks & (0x10 << last))) {
            last++;
        }
        const int x = SEQ_BEATBAR_X + first * SEQ_BEATBAR_BAR_W + SEQ_BEATBAR_TICK_W;
        const int w = (last - first) * SEQ_BEATBAR_BAR_W - SEQ_BEATBAR_TICK_W;
        tft_->fillArea(x, SEQ_BEATBAR_Y - 2, w, SEQ_BEATBAR_H + 4, SEQ_COLOR_BG);
        tft_->fillArea(x + 2, SEQ_BEATBAR_Y - 2, w - 4, SEQ_BEATBAR_H + 4, SEQ_COLOR_ON);
        tft_->fillArea(x + 3, SEQ_BEATBAR_Y - 1, w - 6, SEQ_BEATBAR_H + 2, SEQ_COLOR_BORDER);
        first = last;
    }
}

void ScreenSequencer::displayBeat() {
    if (inInterrupt()) {
        __atomic_fetch_or(&pendingDraw_, SEQ_PENDING_BEAT, __ATOMIC_RELAXED);
        return;
    }
    // The info popup covers the beat bar.
    if (unlikely(synthState_->fullState_.synthMode == SYNTH_MODE_SEQUENCER && seqPage_ != SEQ_PAGE_HELP)) {
        float precount = sequencer_->getPrecount();
        // On the Track page the bar sits above the strips: same width, and the
        // cursor covers one 1/8 column.
        const bool track = (seqPage_ == SEQ_PAGE_TRACK);
        const int barX = track ? SEQ_TRACK_STRIP_X : SEQ_BEATBAR_X;
        const int barW = track ? SEQ_TRACK_STRIP_COLS * SEQ_TRACK_STRIP_COL_W : SEQ_BEATBAR_W;
        // Track page: 1 px marks on the strips' bar lines.
        const int tickX = track ? barX - 1 : barX;
        const int tickW = track ? 1 : SEQ_BEATBAR_TICK_W;
        // Steps page: 1 px higher on each side, inside the borders of the blocks.
        beatBlocks_ = beatBlocks();
        const int barY = SEQ_BEATBAR_Y - (beatBlocks_ != 0 ? 1 : 0);
        const int barH = SEQ_BEATBAR_H + (beatBlocks_ != 0 ? 2 : 0);
        if (beatBlocks_ != 0) {
            tft_->fillArea(barX, barY - 1, barW, barH + 2, SEQ_COLOR_BG);
        }
        if (precount > 0) {
            // Count in bar by bar, ending on bar 4. A 1-bar precount shows
            // "bar 4 beat 1..4" then playback starts.
            int countInBars = sequencer_->getPrecountBars();
            int totalTicks = countInBars * 1024;
            float elapsed = (float)totalTicks - precount;
            if (elapsed < 0.0f) {
                elapsed = 0.0f;
            }
            int beatsElapsed = (int)(elapsed / 256.0f);
            int countInBarIndex = beatsElapsed / 4;
            if (countInBarIndex >= countInBars) {
                countInBarIndex = countInBars - 1;
            }
            if (countInBarIndex < 0) {
                countInBarIndex = 0;
            }
            int visualBar = 4 - countInBars + 1 + countInBarIndex; // 1..4
            int beatInBar = beatsElapsed % 4;                      // 0..3
            tft_->fillArea(barX, barY, barW, barH, SEQ_COLOR_BORDER);
            for (int b = 0; b < 4; b++) {
                tft_->fillArea(tickX + b * barW / 4, barY, tickW, barH, SEQ_COLOR_STEP_CHORD);
            }
            int cell = (visualBar - 1) * 4 + beatInBar;
            tft_->fillArea(barX + cell * barW / 16, barY, barW / 16, barH, SEQ_COLOR_ALERT);
        } else {
            int cell = sequencer_->getMeasure() * 4 + (sequencer_->getBeat() - 1);
            int cellW = barW / 16;
            int cellX = barX + cell * cellW;
            if (track) {
                beatColumn_ = (sequencer_->getTimerPosition() & 0xfff) >> 7;
                cellW = SEQ_TRACK_STRIP_COL_W;
                cellX = barX + beatColumn_ * cellW;
            }

            tft_->fillArea(barX, barY, barW, barH, SEQ_COLOR_BORDER);
            drawBeatBlocks(beatBlocks_);
            for (int b = 0; b < 4; b++) {
                // A bar line inside a block is not the start of a repeat.
                const bool inside = (beatBlocks_ & (0x10 << b)) != 0;
                tft_->fillArea(tickX + b * barW / 4, barY, tickW, barH, inside ? COLOR_GREEN_DARK : SEQ_COLOR_STEP_CHORD);
            }
            tft_->fillArea(cellX, barY, cellW, barH, SEQ_COLOR_ACCENT);
        }

    }
}

void ScreenSequencer::applyTrackAction(int encoder, int ticks) {
    if (encoder < 0 || encoder >= NUMBER_OF_ENCODERS) {
        return;
    }
    bool on = ticks > 0;
    uint8_t cur = (uint8_t)synthState_->getCurrentTimbre();

    switch (trackState_) {
    case 0: // Inst: the encoders act on the current instrument
        switch (encoder) {
        case 2: { // E3: pattern (reassigns every instrument's sequence)
            int slot = sequencer_->getSelectedPattern() + (ticks > 0 ? 1 : -1);
            if (slot < 0) {
                slot = NUMBER_OF_PATTERNS - 1;
            } else if (slot >= NUMBER_OF_PATTERNS) {
                slot = 0;
            }
            sequencer_->selectPattern(slot);
            refresh(15, 9);
            return;
        }
        case 0: // E1: tempo, internal clock only
            if (!sequencer_->isExternalClockEnabled()) {
                int tempo = sequencer_->getTempo() + ticks;
                tempo = tempo < 10 ? 10 : (tempo > 255 ? 255 : tempo);
                sequencer_->setTempo((float)tempo);
                refresh(19, 19); // header clock indicator
            }
            return;
        case 1: { // E2: swing
            int swing = sequencer_->getSwing() + ticks;
            swing = swing < 0 ? 0 : (swing > 66 ? 66 : swing);
            sequencer_->setSwing((uint8_t)swing);
            return;
        }
        case 3: { // E4: sequence of the current timbre
            int seq = (int)sequencer_->getInstrumentStepSeq(cur) + (ticks > 0 ? 1 : -1);
            if (seq < 0) {
                seq = 0;
            } else if (seq >= NUMBER_OF_STEP_SEQUENCES) {
                seq = NUMBER_OF_STEP_SEQUENCES - 1;
            }
            if (seq != sequencer_->getInstrumentStepSeq(cur)) {
                sequencer_->setInstrumentStepSeq(cur, seq);
            }
            refreshInstrument(cur);
            return;
        }
        case 4: // E5: solo, greys the other rows
            sequencer_->setSolo(cur, on);
            refresh(14, 9);
            return;
        case 5: // E6: mute
            sequencer_->setMuted(cur, on);
            refreshInstrument(cur);
            return;
        default:
            return;
        }
    case 1: // Solo: solo of each track
        if (encoder >= NUMBER_OF_TIMBRES) {
            return;
        }
        sequencer_->setSolo((uint8_t)encoder, on);
        refresh(14, 9);
        return;
    case 2: // Mute: mute of each track
        if (encoder >= NUMBER_OF_TIMBRES) {
            return;
        }
        sequencer_->setMuted((uint8_t)encoder, on);
        refreshInstrument(encoder);
        return;
    default:
        return;
    }
}

void ScreenSequencer::saveStepUndo(int instrument, int encoder) {
    uint32_t key = 0x40000000u | ((uint32_t)stepState_ << 24) | ((uint32_t)encoder << 16) | ((uint32_t)stepSize_ << 8) |
                   (uint32_t)stepCursor_;
    sequencer_->saveUndo(sequencer_->getInstrumentStepSeq(instrument), key);
}

void ScreenSequencer::encoderTurned(int instrument, int encoder, int ticks) {
    if (isStepMenuOpen()) {
        closeStepMenu();
        return;
    }
    switch (seqPage_) {
    case SEQ_PAGE_TRACK:
        applyTrackAction(encoder, ticks);
        return;
    case SEQ_PAGE_GROOVE:
        if (grooveBottom_ == 1) {
            SeqMetronome& metro = sequencer_->metronome();
            switch (encoder) {
            case 0:
                metro.on = (ticks > 0);
                break;
            case 1:
                metro.setVolume(metro.volume + ticks);
                break;
            case 2:
                metro.setInstrument(metro.instrument + ticks);
                break;
            case 3:
                metro.setNoteBar(metro.noteBar + ticks);
                break;
            case 4:
                metro.setNoteBeat(metro.noteBeat + ticks);
                break;
            default:
                break;
            }
            if (canDirectDraw()) {
                drawGrooveValue(instrument, encoder);
            } else {
                refresh(16, 7);
            }
            return;
        }
        switch (encoder) {
        case 0: {
            bool newExt = ticks < 0;
            if (newExt != sequencer_->isExternalClockEnabled()) {
                sequencer_->setExternalClock(newExt);
            }
            if (canDirectDraw()) {
                drawGrooveValue(instrument, 0);
                refresh(19, 19); // header clock indicator
            } else {
                refresh(19, 7);
            }
            break;
        }
        case 1:
            if (!sequencer_->isExternalClockEnabled()) {
                int tempo = sequencer_->getTempo() + ticks;
                tempo = tempo < 10 ? 10 : (tempo > 255 ? 255 : tempo);
                sequencer_->setTempo((float)tempo);
            }
            if (canDirectDraw()) {
                drawGrooveValue(instrument, 1);
                refresh(19, 19); // header clock indicator
            } else {
                refresh(19, 7);
            }
            break;
        case 2: {
            int swing = sequencer_->getSwing() + ticks;
            swing = swing < 0 ? 0 : (swing > 66 ? 66 : swing);
            sequencer_->setSwing((uint8_t)swing);
            if (canDirectDraw()) {
                drawGrooveValue(instrument, 2);
            } else {
                refresh(16, 7);
            }
            break;
        }
        case 3: {
            int bars = sequencer_->getPrecountBars();
            int next;
            if (ticks > 0) {
                next = bars == 0 ? 1 : (bars == 1 ? 2 : (bars == 2 ? 4 : 0));
            } else {
                next = bars == 0 ? 4 : (bars == 4 ? 2 : (bars == 2 ? 1 : 0));
            }
            sequencer_->setPrecountBars((uint8_t)next);
            if (canDirectDraw()) {
                drawGrooveValue(instrument, 3);
            } else {
                refresh(16, 7);
            }
            break;
        }
        case 4: {
            int seq = sequencer_->getInstrumentStepSeq(instrument);
            sequencer_->setSequenceResolution(seq, sequencer_->getSequenceResolution(seq) == 16 ? 32 : 16);
            if (canDirectDraw()) {
                drawGrooveValue(instrument, 4);
            } else {
                refresh(16, 7);
            }
            break;
        }
        case 5: {
            // Encoder order is Now, Bar, Seq; the saved values start at Bar.
            static const SeqChangeMode order[] = {SEQ_CHANGE_NOW, SEQ_CHANGE_BAR, SEQ_CHANGE_SEQ};
            int pos = 0;
            while (pos < SEQ_CHANGE_COUNT - 1 && order[pos] != sequencer_->getChangeMode()) {
                pos++;
            }
            pos += ticks > 0 ? 1 : -1;
            pos = pos < 0 ? 0 : (pos >= SEQ_CHANGE_COUNT ? SEQ_CHANGE_COUNT - 1 : pos);
            sequencer_->setChangeMode(order[pos]);
            if (canDirectDraw()) {
                drawGrooveValue(instrument, 5);
            } else {
                refresh(16, 7);
            }
            break;
        }
        default:
            break;
        }
        return;
    case SEQ_PAGE_PATTERN:
        if (editAltMode_) {
            // Association mode: E1..E6 set the sequence of instruments 1..6.
            if (encoder >= 0 && encoder < NUMBER_OF_TIMBRES) {
                int seq = (int)sequencer_->getInstrumentStepSeq(encoder) + (ticks > 0 ? 1 : -1);
                if (seq < 0) {
                    seq = 0;
                } else if (seq >= NUMBER_OF_STEP_SEQUENCES) {
                    seq = NUMBER_OF_STEP_SEQUENCES - 1;
                }
                if (seq != sequencer_->getInstrumentStepSeq(encoder)) {
                    sequencer_->setInstrumentStepSeq(encoder, seq);
                    if (canDirectDraw()) {
                        drawPatternMappingValue(encoder);
                    } else {
                        refresh(16, 7);
                    }
                }
            }
            return;
        }
        switch (encoder) {
        case 0: {
            int slot = sequencer_->getSelectedPattern() + (ticks > 0 ? 1 : -1);
            if (slot < 0) {
                slot = NUMBER_OF_PATTERNS - 1;
            } else if (slot >= NUMBER_OF_PATTERNS) {
                slot = 0;
            }
            sequencer_->selectPattern(slot);
            refresh(16, 7);
            break;
        }
        case 1: {
            int idx = sequencer_->getCurrentPatternNameIndex();
            if (idx >= kPatternNameCount) {
                idx = 0;
            }
            idx = (idx + (ticks > 0 ? 1 : -1) + kPatternNameCount) % kPatternNameCount;
            sequencer_->setCurrentPatternNameIndex((uint8_t)idx);
            if (canDirectDraw()) {
                drawPatternNameValue();
            } else {
                refresh(16, 7);
            }
            break;
        }
        case 2: {
            int slot = sequencer_->getSelectedPattern();
            sequencer_->setPatternLoops(slot, sequencer_->getPatternLoops(slot) + (ticks > 0 ? 1 : -1));
            refresh(16, 7);
            break;
        }
        case 5: {
            int slot = sequencer_->getSelectedPattern();
            int next = (sequencer_->getPatternNext(slot) + (ticks > 0 ? 1 : -1) + NUMBER_OF_PATTERNS) % NUMBER_OF_PATTERNS;
            sequencer_->setPatternNext(slot, next);
            refresh(16, 7);
            break;
        }
        default:
            break;
        }
        return;
    case SEQ_PAGE_SEQ:
        if (editAltMode_) {
            // Default values block: E1 Velo M, E2 Velo K, E3 Ratchet,
            // E4 start>, E5 <end, E6 proba.
            SeqNoteDefaults& d = sequencer_->noteDefaults();
            switch (encoder) {
            case 0:
                d.setVelocity(d.velocity + ticks);
                break;
            case 1:
                d.setVelocityKey(d.velocityKey + ticks);
                break;
            case 2:
                d.setRatchet(d.ratchet + ticks);
                break;
            case 3:
                d.setStart(d.start + ticks);
                break;
            case 4:
                d.setEnd(d.end + ticks);
                break;
            case 5:
                d.setProba(d.proba + ticks);
                break;
            default:
                return;
            }
            if (canDirectDraw()) {
                drawSeqDefaultsValue(encoder);
            } else {
                refresh(16, 7);
            }
            return;
        }
        switch (encoder) {
        case 0: {
            // Only browses: the instrument keeps its sequence.
            int index = shownSequence_ + (ticks > 0 ? 1 : -1);
            index = index < 0 ? 0 : (index >= NUMBER_OF_STEP_SEQUENCES ? NUMBER_OF_STEP_SEQUENCES - 1 : index);
            if (index != shownSequence_) {
                shownSequence_ = (uint8_t)index;
                if (canDirectDraw()) {
                    for (int i = 0; i < 4; i++) {
                        drawSeqValue(instrument, i);
                    }
                } else {
                    refresh(16, 7);
                }
            }
            break;
        }
        case 1: {
            int seq = shownSequence_;
            int bars = sequencer_->getSequenceBars(seq);
            int next = ticks > 0 ? (bars == 1 ? 2 : (bars == 2 ? 4 : 1)) : (bars == 1 ? 4 : (bars == 2 ? 1 : 2));
            sequencer_->setSequenceBars(seq, next);
            if (canDirectDraw()) {
                drawSeqValue(instrument, 1);
            } else {
                refresh(16, 7);
            }
            break;
        }
        case 2: {
            int seq = shownSequence_;
            sequencer_->setSequenceResolution(seq, sequencer_->getSequenceResolution(seq) == 16 ? 32 : 16);
            if (canDirectDraw()) {
                drawSeqValue(instrument, 2);
            } else {
                refresh(16, 7);
            }
            break;
        }
        case 3:
            sequencer_->setDrumSequence(instrument, ticks > 0, shownSequence_);
            if (canDirectDraw()) {
                drawSeqValue(instrument, 3);
            } else {
                refresh(16, 7);
            }
            break;
        default:
            break;
        }
        return;
    case SEQ_PAGE_STEPS:
        // The page stays editable while the transport runs: the green cursor is
        // independent from the yellow playhead, and live recording keeps
        // writing at the playhead.
        if (isDrumPage() && encoder > 2) {
            drumEncoderTurned(instrument, encoder, ticks);
            return;
        }
        break;
    default:
        return;
    }

    int resolution = sequencer_->getInstrumentResolution(instrument);
    int length = sequencer_->getInstrumentLength(instrument);

    // Note parameters belong to the run that starts on the cursor step: on a
    // tie step the readout shows no value and E4/E5/E6 do nothing. An empty
    // step has no run either, but E4 still creates a note there. Several blocks
    // under the cursor use the relative edit instead.
    StepRunGeometry run;
    bool runStart = stepRunGeometry(stepCursor_, run) && run.start == stepCursor_;
    bool emptyStep = (sequencer_->getStepData(instrument, stepCursor_) & 0xffffff00) == 0;
    checkStepDeltas();
    bool relative = stepWindowIsRelative();

    switch (encoder) {
    case 0: {
        stepCursor_ += stepSize_ * ticks;
        while (stepCursor_ < 0) {
            stepCursor_ += length;
        }
        while (stepCursor_ >= length) {
            stepCursor_ -= length;
        }
        refreshStepCursor();
        break;
    }
    case 1:
        // Grow/shrink the cursor. A block never crosses a bar, so growing snaps
        // the cursor into the block that contains it.
        if (ticks > 0) {
            if (stepSize_ < resolution) {
                stepSize_ *= 2;
                if (stepSize_ > resolution) {
                    stepSize_ = resolution;
                }
                stepCursor_ -= (stepCursor_ % resolution) % stepSize_;
                refreshStepCursor();
            }
        } else {
            if (stepSize_ > 1) {
                stepSize_ /= 2;
                if (stepSize_ < 1) {
                    stepSize_ = 1;
                }
                refreshStepCursor();
            }
        }
        break;
    case 2: {
        int index = sequencer_->getInstrumentStepSeq(instrument) + (ticks > 0 ? 1 : -1);
        if (index < 0) {
            index = 0;
        } else if (index >= NUMBER_OF_STEP_SEQUENCES) {
            index = NUMBER_OF_STEP_SEQUENCES - 1;
        }
        if (index != sequencer_->getInstrumentStepSeq(instrument)) {
            sequencer_->setInstrumentStepSeq(instrument, index);
            stepCursor_ = 0;
            stepSize_ = 1;
            tft_->pauseRefresh();
            refresh(16, 0);
        }
        break;
    }
    case 3: // E4: note (state 1) / micro-timing (state 2)
        if (relative) {
            applyRelativeStepEdit(3, ticks);
            break;
        }
        // An empty step can take a new note; everything else needs a run.
        if (!runStart && !(emptyStep && stepState_ == 0)) {
            break;
        }
        saveStepUndo(instrument, 3);
        if (stepState_ == 0) {
            if (sequencer_->changeCurrentNote(instrument, stepCursor_, stepSize_, ticks)) {
                // The tie structure changed: the whole body must be redrawn.
                refreshStepSeq();
            } else {
                refreshStepBlock(stepCursor_, stepCursor_ + stepSize_);
            }
        } else {
            // Micro-timing moves the start of the gate line.
            sequencer_->changeCurrentMicroTiming(instrument, run.start, run.end, ticks);
            refreshStepBlock(run.start, run.end + 1);
        }
        break;
    case 4: // E5: velocity (state 1) / gate (state 2)
        if (relative) {
            applyRelativeStepEdit(4, ticks);
            break;
        }
        if (!runStart) {
            break;
        }
        saveStepUndo(instrument, 4);
        if (stepState_ == 0) {
            if (sequencer_->changeCurrentVelocity(instrument, stepCursor_, stepSize_, ticks)) {
                refreshStepSeq();
            } else {
                refreshStepBlock(stepCursor_, stepCursor_ + stepSize_);
            }
        } else {
            sequencer_->changeCurrentGate(instrument, run.start, run.end, ticks);
            refreshStepBlock(run.start, run.end + 1);
        }
        break;
    case 5: // E6: ratchet (state 1) / probability (state 2)
        if (relative) {
            applyRelativeStepEdit(5, ticks);
            break;
        }
        if (!runStart) {
            break;
        }
        saveStepUndo(instrument, 5);
        if (stepState_ == 0) {
            sequencer_->changeCurrentRatchet(instrument, stepCursor_, stepSize_, ticks);
            refreshStepReadout();
        } else {
            sequencer_->changeCurrentProbability(instrument, stepCursor_, stepSize_, ticks);
            refreshStepBlock(stepCursor_, stepCursor_ + stepSize_);
        }
        break;
    default:
        break;
    }
}

void ScreenSequencer::buttonPressed(int instrument, int button) {
    stepBaseEncoder_ = -1;
    if (isStepMenuOpen()) {
        if (button >= BUTTON_SWITCH_1 && button <= BUTTON_SWITCH_6) {
            copyMenuButton(instrument, button - BUTTON_SWITCH_1);
            return;
        }
        closeStepMenu();
    }
    // Released after its encoder actions were shown: not a click.
    if (actionBoxes_ && button == (actionEdit_ ? BUTTON_SWITCH_3 : BUTTON_SWITCH_2)) {
        return;
    }
    // The SEQ key no longer toggles play/stop; use the Play button (4).
    if (button == BUTTON_SWITCH_SEQUENCER) {
        return;
    }

    // MENU is handled by SynthState (goes to the synth menu); nothing to do here.

    if (button >= BUTTON_SWITCH_1 && button <= BUTTON_SWITCH_6) {
        int index = button - BUTTON_SWITCH_1;

        switch (index) {
        case 0: // Track
            if (seqPage_ == SEQ_PAGE_TRACK) {
                trackState_ = (uint8_t)((trackState_ + 1) % 3);
                // 15 redraws the cells and the rows.
                refresh(15, 6);
            } else {
                editAltMode_ = 0;
                seqPage_ = SEQ_PAGE_TRACK;
                sequencer_->cleanCurrentState();
                refresh(21, 0);
            }
            return;
        case 1: // Steps
            if (seqPage_ == SEQ_PAGE_STEPS) {
                stepState_ = (uint8_t)((stepState_ + 1) % 2);
                refresh(13, 5);
            } else {
                editAltMode_ = 0;
                seqPage_ = SEQ_PAGE_STEPS;
                sequencer_->cleanCurrentState();
                refresh(21, 0);
            }
            return;
        case 2: // Edit: cycle Groove / Patt / Seq
            if (isEditPage()) {
                editState_ = (uint8_t)((editState_ + 1) % 3);
            }
            editAltMode_ = 0;
            seqPage_ = editPageForState(editState_);
            shownSequence_ = sequencer_->getInstrumentStepSeq(instrument);
            sequencer_->cleanCurrentState();
            refresh(21, 0);
            return;
        case 3: // Play / stop
            if (sequencer_->isRunning()) {
                sequencer_->stop();
            } else {
                sequencer_->start();
                // The transport only moves the playhead; the edit cursor and
                // its size are left alone.
                syncPlayhead();
            }
            refreshPlayButton();
            refresh(17, 17);
            return;
        case 4: // dynamic: REC toggle (Track) / delete (SEQ) / focus (Groove)
            if (seqPage_ == SEQ_PAGE_TRACK) {
                int cur = synthState_->getCurrentTimbre();
                sequencer_->toggleRecording((uint8_t)cur);
                synthState_->updateInstrumentLeds();
                // The arm is exclusive: every row can change.
                refresh(14, 1);
            } else if (isDrumPage()) {
                deleteDrumOrMove(instrument);
            } else if (seqPage_ == SEQ_PAGE_STEPS) {
                // Nothing under the cursor: use the press to move forward one
                // block instead, like E1 turned right.
                int length = sequencer_->getInstrumentLength(instrument);
                bool anyNote = false;
                for (int s = stepCursor_; s < stepCursor_ + stepSize_ && s < length; s++) {
                    if ((sequencer_->getStepData(instrument, s) & 0xffffff00) != 0) {
                        anyNote = true;
                        break;
                    }
                }
                if (!anyNote) {
                    stepCursor_ += stepSize_;
                    if (stepCursor_ >= length) {
                        stepCursor_ = 0;
                    }
                    refreshStepCursor();
                    return;
                }
                sequencer_->stepClearPart(instrument, stepCursor_, stepSize_);
                // Full body refresh: it redraws the grid, readout and cursor.
                refreshStepSeq();
            } else if (seqPage_ == SEQ_PAGE_PATTERN) {
                editAltMode_ ^= 1;
                refresh(16, 0);
            } else if (seqPage_ == SEQ_PAGE_GROOVE) {
                grooveBottom_ ^= 1;
                // Step 2 repaints this button, 16..7 the body.
                refresh(16, 2);
            } else if (seqPage_ == SEQ_PAGE_SEQ) {
                editAltMode_ ^= 1;
                refresh(16, 2);
            }
            return;
        case 5: // Help
            if (seqPage_ != SEQ_PAGE_HELP) {
                helpPage_ = seqPage_;
                helpSecondPage_ = false;
                seqPage_ = SEQ_PAGE_HELP;
                sequencer_->cleanCurrentState();
                refresh(21, 0);
            } else if (helpPage_ == SEQ_PAGE_STEPS && !helpSecondPage_) {
                helpSecondPage_ = true;
                refresh(21, 0);
            } else {
                // The last page closes the popup.
                seqPage_ = helpPage_;
                refresh(21, 0);
            }
            return;
        }
    }
}

// Stop + rewind to the start of the sequence. On the STEPS page the cursor is
// the position marker, so it goes back to the first step too.
void ScreenSequencer::rewindToStart() {
    sequencer_->stop();
    sequencer_->rewind();
    // Rewind moves the transport, so the playhead goes back to step 1; the edit
    // cursor is independent and stays where it is.
    if (seqPage_ == SEQ_PAGE_STEPS) {
        refresh(17, 8);
    } else {
        refresh(17, 17);
    }
    refreshPlayButton();
}

void ScreenSequencer::buttonLongPressed(int instrument, int button) {
    stepBaseEncoder_ = -1;
    if (isStepMenuOpen()) {
        if (button >= BUTTON_SWITCH_1 && button <= BUTTON_SWITCH_6) {
            buttonPressed(instrument, button);
            return;
        }
        closeStepMenu();
    }
    if (button == BUTTON_SWITCH_SEQUENCER) {
        rewindToStart();
        return;
    }

    if (button == BUTTON_PREVIOUS_INSTRUMENT) {
        // "-" button: copy the pattern, or the notes under the cursor (or the
        // whole sequence) on the other pages.
        if (seqPage_ == SEQ_PAGE_PATTERN) {
            sequencer_->copyPattern();
            displayPopup(SEQ_COLOR_ON, "Copy Patt", 9);
            return;
        }
        if (isDrumPage()) {
            openStepMenu(STEP_MENU_COPY);
            return;
        }
        int copyStart = 0;
        int copyCount = 0;
        const int sequence = (seqPage_ == SEQ_PAGE_SEQ) ? shownSequence_ : sequencer_->getInstrumentStepSeq(instrument);
        int length = sequencer_->getSequenceBars(sequence) * sequencer_->getSequenceResolution(sequence);
        if (seqPage_ == SEQ_PAGE_STEPS) {
            copyStart = stepCursor_;
            copyCount = stepSize_;
        } else {
            copyCount = length;
        }
        sequencer_->copySequence(instrument, copyStart, copyCount, sequence);
        displayPopup(SEQ_COLOR_ON, "Notes copied", 12);
        return;
    }
    if (button == BUTTON_NEXT_INSTRUMENT) {
        // "+" button: paste the pattern, or the copied notes at the cursor,
        // leaving the rest.
        if (seqPage_ == SEQ_PAGE_PATTERN) {
            if (sequencer_->hasCopiedPattern()) {
                sequencer_->pastePattern();
                displayPopup(SEQ_COLOR_ON, "Paste Patt", 10);
            } else {
                displayPopup(SEQ_COLOR_ALERT, "Cannot", 6);
            }
            return;
        }
        int pasteStep = (seqPage_ == SEQ_PAGE_STEPS) ? stepCursor_ : 0;
        bool full = false;
        if (!sequencer_->pasteSequence(instrument, pasteStep, seqPage_ == SEQ_PAGE_SEQ ? shownSequence_ : -1,
                                       isDrumPage() ? selectedDrum() : -1, &full)) {
            // Notes into drums, or drums into notes.
            displayPopup(SEQ_COLOR_ALERT, "Cannot", 6);
            return;
        }
        refresh(16, 7);
        if (full) {
            showPopup("6 max");
        }
        return;
    }

    if (button >= BUTTON_SWITCH_1 && button <= BUTTON_SWITCH_6) {
        int index = button - BUTTON_SWITCH_1;
        // Long press is context-dependent on the current page.
        if (index == 3) {
            // Play button long press: stop + rewind.
            rewindToStart();
        } else if (index == 4 && seqPage_ == SEQ_PAGE_STEPS) {
            // Delete button long press: clear the whole sequence, or one drum.
            if (isDrumPage()) {
                sequencer_->clearDrum(instrument, selectedDrum());
            } else {
                sequencer_->stepClearAll(instrument);
            }
            refreshStepSeq();
        }
    }
}

void ScreenSequencer::encoderTurnedWhileButtonPressed(int encoder, int ticks, int button) {
    if (isStepMenuOpen()) {
        closeStepMenu();
        return;
    }
    if (button == BUTTON_SWITCH_1 && seqPage_ == SEQ_PAGE_TRACK && encoder == 2) {
        // Track + E3: change the current pattern (wrap 1..NUMBER_OF_PATTERNS).
        int slot = sequencer_->getSelectedPattern() + (ticks > 0 ? 1 : -1);
        if (slot < 0) {
            slot = NUMBER_OF_PATTERNS - 1;
        } else if (slot >= NUMBER_OF_PATTERNS) {
            slot = 0;
        }
        sequencer_->selectPattern(slot);
        refresh(16, 0);
        return;
    }

    if (button == BUTTON_SWITCH_2 && seqPage_ == SEQ_PAGE_STEPS) {
        showActionBoxes(true, false);
        if (encoder >= 2) {
            actionEncoderTurned(synthState_->getCurrentTimbre(), encoder, ticks);
            return;
        }
        if (encoder == 0) {
            // SEQ + E1: scrub the playhead one beat (1/16 bar).
            sequencer_->movePosition(synthState_->getCurrentTimbre(), ticks * 64);
        } else if (encoder == 1) {
            // SEQ + E2: scrub the playhead 1/4 bar.
            sequencer_->movePosition(synthState_->getCurrentTimbre(), ticks * 256);
        }
        syncPlayhead();
        displayBeat();
        return;
    }

    if (button == BUTTON_SWITCH_3 && seqPage_ == SEQ_PAGE_STEPS) {
        showActionBoxes(true, true);
        if (encoder == 0) {
            changeBars(synthState_->getCurrentTimbre(), ticks);
        } else if (encoder >= 2) {
            actionEncoderTurned(synthState_->getCurrentTimbre(), encoder, ticks);
        }
    }
}

// Combos with the SEQ button (button 2) held first.
void ScreenSequencer::twoButtonsPressed(int button1, int button2) {
    if (isStepMenuOpen()) {
        closeStepMenu();
        return;
    }
    if (button2 == BUTTON_SWITCH_5) {
        // SynthState only forwards SEQ, MENU and BACK as first button.
        undo();
        return;
    }
    if (button1 != BUTTON_SWITCH_2) {
        return;
    }
    if (button2 == BUTTON_SWITCH_1 || button2 == BUTTON_SWITCH_3) {
        // One bar back / forward, wrapping in the sequence length.
        int ticks = (button2 == BUTTON_SWITCH_1) ? -1024 : 1024;
        sequencer_->movePosition(synthState_->getCurrentTimbre(), ticks);
        syncPlayhead();
        displayBeat();
    } else if (button2 == BUTTON_SWITCH_4) {
        sequencer_->toggleRecording((uint8_t)synthState_->getCurrentTimbre());
        synthState_->updateInstrumentLeds();
        refreshPlayButton();
        if (seqPage_ == SEQ_PAGE_TRACK) {
            refresh(14, 1);
        }
    }
}

// Two independent position markers share the band under each row's baseline:
// the grey edit cursor (E1/E2 move it) and the yellow playhead (it follows the
// transport and the beat bar). They use the same rect, so the playhead covers
// the cursor when both are on the same step.
void ScreenSequencer::drawCursorColumn(int step) {
    int instrument = synthState_->getCurrentTimbre();
    int bars = sequencer_->getNumberOfBars(instrument);
    int resolution = sequencer_->getInstrumentResolution(instrument);
    if (step < 0 || step >= bars * resolution) {
        return;
    }
    int rowH = gridRowH(bars);
    int barH = gridBarH(bars);
    int cellW = gridCellW(resolution);
    int row = step / resolution;
    int col = step % resolution;
    int baseline = SEQ_GRID_TOP + row * rowH + barH;
    // Same footprint as the note block, so the cursor sits exactly under it.
    int inset = (cellW > 2) ? 2 : 1;
    int width = stepSize_ * cellW - inset;
    int maxWidth = (resolution - col) * cellW - inset;
    if (width > maxWidth) {
        width = maxWidth;
    }
    tft_->fillArea(SEQ_GRID_X + col * cellW, baseline + SEQ_CURSOR_Y_OFF, width, SEQ_CURSOR_H, COLOR_GREEN);
}

void ScreenSequencer::drawPlayheadColumn(int step) {
    int instrument = synthState_->getCurrentTimbre();
    int bars = sequencer_->getNumberOfBars(instrument);
    int resolution = sequencer_->getInstrumentResolution(instrument);
    if (step < 0 || step >= bars * resolution) {
        return;
    }
    int rowH = gridRowH(bars);
    int barH = gridBarH(bars);
    int cellW = gridCellW(resolution);
    int row = step / resolution;
    int col = step % resolution;
    int baseline = SEQ_GRID_TOP + row * rowH + barH;
    int inset = (cellW > 2) ? 2 : 1;
    tft_->fillArea(SEQ_GRID_X + col * cellW, baseline + SEQ_CURSOR_Y_OFF, cellW - inset, SEQ_CURSOR_H, SEQ_COLOR_ACCENT);
}

// Erase the marker band of one row, keeping the beat lines that cross it.
void ScreenSequencer::clearStepBand(int instrument, int row) {
    int bars = sequencer_->getNumberOfBars(instrument);
    int resolution = sequencer_->getInstrumentResolution(instrument);
    int cellW = gridCellW(resolution);
    int y = SEQ_GRID_TOP + row * gridRowH(bars) + gridBarH(bars) + SEQ_CURSOR_Y_OFF;

    tft_->fillArea(SEQ_GRID_X, y, SEQ_GRID_W, SEQ_CURSOR_H, SEQ_COLOR_BG);
    if (row < bars - 1) {
        for (int b = 0; b <= 4; b++) {
            tft_->fillArea(SEQ_GRID_X + (b * resolution / 4) * cellW - 1, y, 1, SEQ_CURSOR_H, SEQ_COLOR_BORDER);
        }
    }
}

// Repaint the marker band of one row. The cursor and the playhead share the
// same band, so the whole band is cleared first and both are drawn again: when
// they collide (same step) the playhead covers the cursor, and the cursor comes
// back as soon as one of them moves.
void ScreenSequencer::redrawStepBand(int row) {
    int instrument = synthState_->getCurrentTimbre();
    int resolution = sequencer_->getInstrumentResolution(instrument);
    clearStepBand(instrument, row);
    if ((stepCursor_ / resolution) == row) {
        drawCursorColumn(stepCursor_);
    }
    if (playheadStep_ >= 0 && (playheadStep_ / resolution) == row) {
        drawPlayheadColumn(playheadStep_);
    }
}

// Move the playhead to the transport position. The edit cursor is untouched.
void ScreenSequencer::syncPlayhead() {
    if (seqPage_ != SEQ_PAGE_STEPS || sequencer_->getPrecount() > 0) {
        return;
    }
    int instrument = synthState_->getCurrentTimbre();
    int step = sequencer_->getCurrentStep(instrument);
    if (step == playheadStep_) {
        return;
    }
    int oldStep = playheadStep_;
    playheadStep_ = step;
    if (isDrumPage()) {
        drawDrumMarkers();
        return;
    }
    int resolution = sequencer_->getInstrumentResolution(instrument);
    if (oldStep >= 0) {
        int oldRow = oldStep / resolution;
        int newRow = step / resolution;
        // Same row: a single repaint is enough and it redraws both markers.
        if (oldRow != newRow) {
            redrawStepBand(oldRow);
        }
    }
    redrawStepBand(step / resolution);
    // The bands of the lower bars go through the popup.
    if (isStepMenuOpen()) {
        drawStepPopups();
    }
}

void ScreenSequencer::sequencerStepTic() {
    if (inInterrupt()) {
        __atomic_fetch_or(&pendingDraw_, SEQ_PENDING_STEP_TIC, __ATOMIC_RELAXED);
        return;
    }
    if ((seqPage_ != SEQ_PAGE_STEPS && seqPage_ != SEQ_PAGE_TRACK) || synthState_->fullState_.synthMode != SYNTH_MODE_SEQUENCER) {
        return;
    }
    if (*refreshStatusP_ != 0 || tft_->getNumberOfPendingActions() > 0) {
        return;
    }
    if (seqPage_ == SEQ_PAGE_STEPS) {
        syncPlayhead();
    } else if (sequencer_->getPrecount() <= 0 && beatColumn_ != ((sequencer_->getTimerPosition() & 0xfff) >> 7)) {
        displayBeat();
    }
}

void ScreenSequencer::newNoteEntered() {
    if (!isStepRecording()) {
        return;
    }
    // The drums are already in the step: only move on.
    const bool drums = isDrumPage();
    if (!drums) {
        sequencer_->stepRecordNotes(synthState_->getCurrentTimbre(), stepCursor_, stepSize_);
    }

    int length = sequencer_->getInstrumentLength(synthState_->getCurrentTimbre());
    stepCursor_ += stepSize_;
    if (stepCursor_ >= length) {
        stepCursor_ = 0;
    }
    if (drums) {
        refreshEditedSteps(stepCursor_, stepCursor_ + 1);
    } else {
        refreshStepSeq();
    }
}

const char* ScreenSequencer::getSequenceName() {
    return sequencer_->getSequenceName();
}

bool ScreenSequencer::getMeterGeometry(int timbre, Rect& rect) {
    if (seqPage_ != SEQ_PAGE_TRACK || !sequencer_->isInstrumentAudible(timbre)) {
        return false;
    }

    // Small vertical meter on the far right of the row.
    rect.x = SEQ_TRACK_METER_X;
    rect.y = SEQ_TRACK_TOP + timbre * SEQ_TRACK_ROW_PITCH + SEQ_TRACK_METER_DY;
    rect.w = SEQ_TRACK_METER_W;
    rect.h = SEQ_TRACK_METER_H;
    return true;
}

void ScreenSequencer::slowTick() {
    if (popupTicks_ > 0 && --popupTicks_ == 0) {
        refresh(16, 0);
    }
}

void ScreenSequencer::cleanCurrentState() {
    seqPage_ = SEQ_PAGE_TRACK;
    editAltMode_ = 0;
    grooveBottom_ = 0;
    stepMenu_ = STEP_MENU_NONE;
    sequencer_->cleanCurrentState();
}

void ScreenSequencer::sequencerWasUpdated(uint8_t timbre, uint8_t seqValue, uint8_t newValue) {
    (void)newValue;
    if (this->synthState_->fullState_.synthMode != SYNTH_MODE_SEQUENCER) {
        return;
    }

    switch (seqValue) {
    case SEQ_VALUE_PLAY_ALL:
        refreshPlayButton();
        refresh(17, 17);
        break;
    case SEQ_VALUE_PLAY_INST:
    case SEQ_VALUE_RECORD_INST:
        refreshAllInstruments();
        // The play button also shows the record icon when the instrument is armed.
        refreshPlayButton();
        break;
    case SEQ_VALUE_SEQUENCE_NUMBER:
        if (seqPage_ == SEQ_PAGE_STEPS) {
            if (!inInterrupt()) {
                tft_->pauseRefresh();
            }
            refresh(16, 0);
        } else {
            refreshAllInstruments();
        }
        break;
    case SEQ_VALUE_TRANSPOSE:
        break;
    };
}

void ScreenSequencer::refreshStepCursor() {
    refresh(13, 8);
}

void ScreenSequencer::refreshPlayButton() {
    if (inInterrupt()) {
        __atomic_fetch_or(&pendingDraw_, SEQ_PENDING_PLAY_BUTTON, __ATOMIC_RELAXED);
        return;
    }
    if (this->synthState_->fullState_.synthMode != SYNTH_MODE_SEQUENCER || isStepMenuOpen()) {
        return;
    }
    drawBottomButton(3);
}

