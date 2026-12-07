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
static const TFT_COLOR SEQ_COLOR_BG = COLOR_BLACK;                // backgrounds
static const TFT_COLOR SEQ_COLOR_BORDER = COLOR_GRAY_DARK;        // borders / beat bar bg
static const TFT_COLOR SEQ_COLOR_ALERT = COLOR_RED;               // warning / precount / playhead
static const TFT_COLOR SEQ_COLOR_ON = COLOR_GREEN;                // active layer / playing
static const TFT_COLOR SEQ_COLOR_OFF = COLOR_GRAY_DARK;           // inactive layer (pairs with ON)
static const TFT_COLOR SEQ_COLOR_STEP_NOTE = COLOR_BLUE;          // single-note block
static const TFT_COLOR SEQ_COLOR_STEP_CHORD = COLOR_CYAN_LIGHT;   // chord block / live flag
static const TFT_COLOR SEQ_COLOR_STEP_GATE = COLOR_ORANGE;        // gate underline

#define SEQ_TAB_COUNT 6

const char* noteNames[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

static const char* const kPatternNames[] = {"Main", "Verse1", "Verse2", "Verse3", "Chorus1", "Chorus2", "Bridge", "Break",
                                            "Fill", "Drop",   "Alt",    "Outro",  "End",     "Var",     "Spare",  "Empty"};
static const int kPatternNameCount = sizeof(kPatternNames) / sizeof(kPatternNames[0]);

static void printSmallInt(TftDisplay* tft, int value, int x, int y);
static void printSmallLabel(TftDisplay* tft, const char* label, int x, int y, TFT_COLOR color = SEQ_COLOR_ACCENT);
static void printSmallValue(TftDisplay* tft, const char* value, int x, int y);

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
    stepSize_ = 1;
    stepCursor_ = 0;
    stepRedrawSequenceIndex_ = 0;
    playheadStep_ = -1;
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

void ScreenSequencer::newTimbre(int instrument, int& refreshStatus, int& endRefreshStatus) {
    // Exclusive recording follows the selected instrument.
    sequencer_->followRecording((uint8_t)instrument);
    if (seqPage_ == SEQ_PAGE_STEPS) {
        refreshStatus = 16;
        endRefreshStatus = 7;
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
            tft_->pauseRefresh();
            tft_->clear();
            tft_->fillArea(SEQ_SCREEN_X, SEQ_SCREEN_Y, SEQ_SCREEN_W, SEQ_HEADER_H, SEQ_COLOR_ACCENT_DARK);
            tft_->setCursorInPixel(SEQ_HEADER_TITLE_X, SEQ_HEADER_TITLE_Y);
            tft_->print("SEQ ", SEQ_COLOR_ACCENT, SEQ_COLOR_ACCENT_DARK);
            tft_->print(sequencer_->getSequenceName(), SEQ_COLOR_TEXT, SEQ_COLOR_ACCENT_DARK);

            tft_->fillArea(SEQ_SCREEN_X, SEQ_FRAME_TOP, SEQ_SCREEN_W, SEQ_FRAME_THICK, SEQ_COLOR_ACCENT_DARK);
            tft_->fillArea(SEQ_SCREEN_X, SEQ_FRAME_BOTTOM, SEQ_SCREEN_W, SEQ_FRAME_THICK, SEQ_COLOR_ACCENT_DARK);
            tft_->fillArea(SEQ_SCREEN_X, SEQ_FRAME_TOP + SEQ_FRAME_THICK, SEQ_FRAME_THICK,
                           SEQ_FRAME_BOTTOM - SEQ_FRAME_TOP - SEQ_FRAME_THICK, SEQ_COLOR_ACCENT_DARK);
            tft_->fillArea(SEQ_FRAME_RIGHT, SEQ_FRAME_TOP + SEQ_FRAME_THICK, SEQ_FRAME_THICK,
                           SEQ_FRAME_BOTTOM - SEQ_FRAME_TOP - SEQ_FRAME_THICK, SEQ_COLOR_ACCENT_DARK);
            break;
        case 19:
            // Clock/tempo sits just above the beat bar, right aligned.
            tft_->setCharBackgroundColor(SEQ_COLOR_BG);
            tft_->setCharColor(SEQ_COLOR_TEXT);
            if (sequencer_->isExternalClockEnabled()) {
                tft_->setCursorInPixel(SEQ_CLOCK_RIGHT - 3 * Font_Small.stepX, SEQ_CLOCK_Y);
                tft_->printSmallChars("Ext");
            } else {
                int tempo = sequencer_->getTempo();
                char buf[8];
                int n = 0;
                buf[n++] = 'I';
                buf[n++] = 'n';
                buf[n++] = 't';
                buf[n++] = ' ';
                if (tempo >= 100) {
                    buf[n++] = (char)('0' + tempo / 100);
                }
                buf[n++] = (char)('0' + (tempo / 10) % 10);
                buf[n++] = (char)('0' + tempo % 10);
                buf[n] = 0;
                tft_->setCursorInPixel(SEQ_CLOCK_RIGHT - n * Font_Small.stepX, SEQ_CLOCK_Y);
                tft_->printSmallChars(buf);
            }
            break;
        case 18: {
            int mem = sequencer_->getMemory();
            tft_->setCharBackgroundColor(SEQ_COLOR_BG);
            tft_->setCharColor(mem < 90 ? SEQ_COLOR_TEXT_FAINT : SEQ_COLOR_ALERT);
            tft_->setCursorInPixel(SEQ_MEMORY_X, SEQ_MEMORY_Y);
            char buf[4];
            buf[0] = (char)('0' + mem / 100);
            buf[1] = (char)('0' + (mem / 10) % 10);
            buf[2] = '%';
            buf[3] = 0;
            tft_->printSmallChars(mem < 10 ? buf + 2 : (mem < 100 ? buf + 1 : buf));
            break;
        }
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
        tft_->fillArea(SEQ_BODY_X, SEQ_BODY_Y, SEQ_BODY_W, SEQ_BODY_H, SEQ_COLOR_BG);
        break;
    case 15: {
        // Current pattern indicator, left-aligned, all in small chars:
        // "pattern: <nn> <name>".
        int patt = sequencer_->getCurrentPattern() + 1;
        uint8_t pattNameIndex = sequencer_->getCurrentPatternNameIndex();
        const char* pattName = (pattNameIndex < kPatternNameCount) ? kPatternNames[pattNameIndex] : "--";

        char line[32];
        int n = 0;
        line[n++] = 'P';
        line[n++] = '-';
        line[n++] = (char)('0' + (patt / 10) % 10);
        line[n++] = (char)('0' + patt % 10);
        line[n++] = ' ';
        for (int i = 0; pattName[i] != 0 && n < 31; i++) {
            line[n++] = pattName[i];
        }
        line[n] = 0;

        tft_->setCharColor(SEQ_COLOR_TEXT);
        tft_->setCharBackgroundColor(SEQ_COLOR_BG);
        tft_->setCursorInPixel(SEQ_TRACK_PATT_X, SEQ_TRACK_PATT_Y);
        tft_->printSmallChars(line);

        // Column headers above the first instrument, aligned with their fields.
        tft_->setCharColor(SEQ_COLOR_TEXT_DIM);
        tft_->setCursorInPixel(SEQ_TRACK_SEQNUM_X, SEQ_TRACK_HEADER_Y);
        tft_->printSmallChars("Seq");
        tft_->setCursorInPixel(SEQ_TRACK_FLAGS_X, SEQ_TRACK_HEADER_Y);
        tft_->printSmallChars("Live");
        tft_->setCursorInPixel(SEQ_TRACK_LLEN_X, SEQ_TRACK_HEADER_Y);
        tft_->printSmallChars("Mix");
        break;
    }
    case 14:
    case 13:
    case 12:
    case 11:
    case 10:
    case 9: {
        int inst = 14 - refreshStatus;
        uint16_t rowY = SEQ_TRACK_TOP + inst * SEQ_TRACK_ROW_PITCH;

        tft_->fillArea(SEQ_BODY_X, SEQ_TRACK_TOP + SEQ_TRACK_ROW_CLEAR_DY + inst * SEQ_TRACK_ROW_PITCH, SEQ_BODY_W, SEQ_TRACK_ROW_H,
                       SEQ_COLOR_BG);
        tft_->setCharBackgroundColor(SEQ_COLOR_BG);

        tft_->setCharColor(inst == instrument ? SEQ_COLOR_ACCENT : SEQ_COLOR_TEXT_DIM);
        tft_->setCursorInPixel(SEQ_TRACK_NUM_X, rowY);
        tft_->print(inst + 1);

        tft_->setCharColor(inst == instrument ? SEQ_COLOR_ACCENT : SEQ_COLOR_TEXT_DIM);
        tft_->setCursorInPixel(SEQ_TRACK_NAME_X, rowY + SEQ_TRACK_NAME_DY);
        {
            const char* timbreName = synthState_->getTimbreName(inst);
            int nameLen = 0;
            while (timbreName[nameLen] != 0) {
                nameLen++;
            }
            tft_->printSmallChars(timbreName, 5);
            if (nameLen > 5) {
                char ellipsis[2] = {(char)126, 0};
                tft_->printSmallChars(ellipsis);
            }
        }

        // Sequence number, then its step length, e.g. "01" + "-4".
        int seqIdx = sequencer_->getInstrumentStepSeq(inst);
        int seqNum = seqIdx + 1;
        char seqNumBuf[3];
        seqNumBuf[0] = (char)('0' + (seqNum / 10) % 10);
        seqNumBuf[1] = (char)('0' + seqNum % 10);
        seqNumBuf[2] = 0;
        // Active (SEQ mode) uses the same colour as an active M/S flag;
        // dark gray otherwise. The "-<bars>" part below stays gray.
        tft_->setCharColor(trackState_ == 0 ? SEQ_COLOR_TEXT : SEQ_COLOR_BORDER);
        tft_->setCursorInPixel(SEQ_TRACK_SEQNUM_X, rowY + SEQ_TRACK_NAME_DY);
        tft_->printSmallChars(seqNumBuf);

        char seqLenBuf[3];
        seqLenBuf[0] = '-';
        seqLenBuf[1] = (char)('0' + sequencer_->getSequenceBars(seqIdx));
        seqLenBuf[2] = 0;
        tft_->setCharColor(SEQ_COLOR_BORDER);
        tft_->setCursorInPixel(SEQ_TRACK_SEQNUM_X + 2 * Font_Small.stepX, rowY + SEQ_TRACK_NAME_DY);
        tft_->printSmallChars(seqLenBuf);

        bool record = sequencer_->isRecording(inst);
        bool muted = sequencer_->isMuted(inst);
        bool soloed = sequencer_->isSoloed(inst);

        // Record glyph, then live-take length, e.g. "R" + "-4".
        // The glyph is red when armed; the "-4" length highlights (white) in
        // LIVE mode (where the encoders edit it), otherwise follows the glyph.
        char recGlyph[2] = {(char)127, 0};
        tft_->setCharColor(record ? SEQ_COLOR_ALERT : SEQ_COLOR_BORDER);
        tft_->setCursorInPixel(SEQ_TRACK_FLAGS_X, rowY + SEQ_TRACK_NAME_DY);
        tft_->printSmallChars(recGlyph);

        char liveLenBuf[3];
        liveLenBuf[0] = '-';
        liveLenBuf[1] = (char)('0' + sequencer_->getActionsBars(inst));
        liveLenBuf[2] = 0;
        tft_->setCharColor(trackState_ == 1 ? SEQ_COLOR_TEXT : (record ? SEQ_COLOR_ALERT : SEQ_COLOR_BORDER));
        tft_->setCursorInPixel(SEQ_TRACK_FLAGS_X + Font_Small.stepX, rowY + SEQ_TRACK_NAME_DY);
        tft_->printSmallChars(liveLenBuf);

        // Mute / Solo flags (moved to the old L4 slot). On = vivid, off = dark
        // gray, except the currently-selected action which is highlighted.
        const bool msOn[2] = {muted, soloed};
        const TFT_COLOR msOnColor[2] = {SEQ_COLOR_TEXT, SEQ_COLOR_ACCENT};
        const char msChars[2] = {'M', 'S'};
        for (int f = 0; f < 2; f++) {
            TFT_COLOR color;
            if (msOn[f]) {
                color = msOnColor[f];
            } else if ((f + 2) == (int)trackState_) {
                // M/S map to states MUTE/SOLO (2/3).
                color = SEQ_COLOR_TEXT_FAINT;
            } else {
                color = SEQ_COLOR_BORDER;
            }
            char letter[2] = {msChars[f], 0};
            tft_->setCharColor(color);
            tft_->setCursorInPixel(SEQ_TRACK_LLEN_X + f * SEQ_TRACK_FLAG_STEP, rowY + SEQ_TRACK_NAME_DY);
            tft_->printSmallChars(letter);
        }

        Rect meterRect;
        if (getMeterGeometry(inst, meterRect)) {
            drawTimbreMeter(tft_, synthState_, inst, meterRect, MeterColors{}, true);
        }
        break;
    }
    }
}

void ScreenSequencer::refreshStepSequencerByStep(int instrument, int& refreshStatus, int& endRefreshStatus) {
    int bars = sequencer_->getNumberOfBars(instrument);
    int resolution = sequencer_->getInstrumentResolution(instrument);
    int rowH = gridRowH(bars);
    int barH = gridBarH(bars);
    int cellW = gridCellW(resolution);

    switch (refreshStatus) {
    case 16: {
        tft_->pauseRefresh();
        tft_->fillArea(SEQ_BODY_X, SEQ_BODY_Y, SEQ_BODY_W, SEQ_BODY_H, SEQ_COLOR_BG);
        // The body fill erased any playhead; step 7 draws it again.
        playheadStep_ = -1;

        for (int r = 0; r < bars; r++) {
            drawRowFrame(instrument, r);
        }
        break;
    }
    case 15: {
        stepRedrawSequenceIndex_ = 0;

        tft_->setCharColor(SEQ_COLOR_ACCENT);
        tft_->setCharBackgroundColor(SEQ_COLOR_BG);
        char instBuf[3];
        instBuf[0] = (char)('0' + (instrument + 1));
        instBuf[1] = 0;
        tft_->setCursorInPixel(SEQ_STEPS_INST_X, SEQ_STEPS_HEADER_Y);
        tft_->printSmallChars(instBuf);

        tft_->setCursorInPixel(SEQ_STEPS_NAME_X, SEQ_STEPS_HEADER_Y);
        tft_->printSmallChars(synthState_->getTimbreName(instrument), 12);

        // "seq" label in small white, then the number (always 2 digits) in the
        // big font so the label position stays fixed.
        tft_->setCharColor(SEQ_COLOR_TEXT);
        tft_->setCharBackgroundColor(SEQ_COLOR_BG);
        tft_->setCursorInPixel(SEQ_STEPS_SEQLABEL_X, SEQ_STEPS_SEQLABEL_Y);
        tft_->printSmallChars("seq");

        tft_->setCharColor(SEQ_COLOR_STEP_CHORD);
        int displaySeq = sequencer_->getInstrumentStepSeq(instrument) + 1;
        char seqBuf[3];
        seqBuf[0] = (char)('0' + (displaySeq / 10) % 10);
        seqBuf[1] = (char)('0' + displaySeq % 10);
        seqBuf[2] = 0;
        tft_->setCursorInPixel(SEQ_STEPS_SEQNUM_X, SEQ_STEPS_SEQNUM_Y);
        tft_->print(seqBuf);
        break;
    }
    case 14: {
        if (!refreshSequence(instrument)) {
            refreshStatus++;
        }
        break;
    }
    case 13: {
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
        // Cursor sits low in the gap below each row's baseline (below the beat
        // ticks) so it never overlaps blocks or ticks.
        for (int r = 0; r < bars; r++) {
            int baseline = SEQ_GRID_TOP + r * rowH + barH;
            tft_->fillArea(SEQ_GRID_X, baseline + SEQ_CURSOR_Y_OFF, SEQ_GRID_W, SEQ_CURSOR_H, SEQ_COLOR_BG);
        }
        int row = stepCursor_ / resolution;
        int col = stepCursor_ % resolution;
        if (row < bars) {
            int width = stepSize_ * cellW - 1;
            int maxWidth = (resolution - col) * cellW - 1;
            if (width > maxWidth) {
                width = maxWidth;
            }
            int baseline = SEQ_GRID_TOP + row * rowH + barH;
            tft_->fillArea(SEQ_GRID_X + col * cellW + 1, baseline + SEQ_CURSOR_Y_OFF, width, SEQ_CURSOR_H, SEQ_COLOR_ACCENT);
        }
        break;
    }
    case 7: {
        int step = sequencer_->getCurrentStep(instrument);
        playheadStep_ = step;
        drawPlayheadColumn(step);
        break;
    }
    }
}

void ScreenSequencer::refreshOtherPage(int instrument, int& refreshStatus, int& endRefreshStatus) {
    (void)endRefreshStatus;
    if (refreshStatus != 16) {
        return;
    }
    tft_->fillArea(SEQ_BODY_X, SEQ_BODY_Y, SEQ_BODY_W, SEQ_BODY_H, SEQ_COLOR_BG);
    switch (seqPage_) {
    case SEQ_PAGE_GROOVE:
        drawGroovePage(instrument);
        break;
    case SEQ_PAGE_SEQ:
        drawSeqPage(instrument);
        break;
    case SEQ_PAGE_PATTERN:
        drawPatternPage(instrument);
        break;
    case SEQ_PAGE_HELP:
        drawHelpPage();
        break;
    default:
        break;
    }
}

static void printSmallInt(TftDisplay* tft, int value, int x, int y) {
    char buf[6];
    int n = 0;
    if (value == 0) {
        buf[n++] = '0';
    } else {
        int v = value;
        char tmp[6];
        int t = 0;
        while (v > 0 && t < 5) {
            tmp[t++] = (char)('0' + v % 10);
            v /= 10;
        }
        while (t > 0) {
            buf[n++] = tmp[--t];
        }
    }
    buf[n] = 0;
    tft->setCharColor(SEQ_COLOR_TEXT);
    tft->setCharBackgroundColor(SEQ_COLOR_BG);
    tft->setCursorInPixel(x, y);
    tft->printSmallChars(buf);
}

static void printSmallLabel(TftDisplay* tft, const char* label, int x, int y, TFT_COLOR color) {
    tft->setCharColor(color);
    tft->setCharBackgroundColor(SEQ_COLOR_BG);
    tft->setCursorInPixel(x, y);
    tft->printSmallChars(label);
}

static void printSmallValue(TftDisplay* tft, const char* value, int x, int y) {
    tft->setCharColor(SEQ_COLOR_TEXT);
    tft->setCharBackgroundColor(SEQ_COLOR_BG);
    tft->setCursorInPixel(x, y);
    tft->printSmallChars(value);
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

static void drawBlockHeader(TftDisplay* tft, int y, const char* text, TFT_COLOR color) {
    int len = 0;
    while (text[len] != 0) {
        len++;
    }
    printSmallLabel(tft, text, (240 - len * Font_Small.stepX) / 2, y, color);
}

static void drawCellLabel(TftDisplay* tft, int x, int rowY, const char* label, TFT_COLOR color) {
    printSmallLabel(tft, label, x, rowY, color);
}

static void drawCellValue(TftDisplay* tft, int x, int rowY, const char* value) {
    printSmallValue(tft, value, x, rowY + SEQ_EDIT_ROW_PARAM_VALUE_DY);
}

static void drawCellInt(TftDisplay* tft, int x, int rowY, int value) {
    printSmallInt(tft, value, x, rowY + SEQ_EDIT_ROW_PARAM_VALUE_DY);
}

void ScreenSequencer::drawGroovePage(int instrument) {
    int topHeaderY = SEQ_EDIT_TOP_HEADER_Y;
    int topRow1Y = topHeaderY + SEQ_EDIT_ROW_HEADER_ROW1_DY;
    int topRow2Y = topRow1Y + SEQ_EDIT_ROW_ROW1_ROW2_DY;
    int botHeaderY = SEQ_EDIT_BOT_HEADER_Y;
    int botRow1Y = botHeaderY + SEQ_EDIT_ROW_HEADER_ROW1_DY;
    int botRow2Y = botRow1Y + SEQ_EDIT_ROW_ROW1_ROW2_DY;

    // Two blocks on one page: clock/groove on top, metronome below. Btn5 picks
    // which one the encoders edit; the other one's labels are dimmed.
    TFT_COLOR topColor = grooveBottom_ ? SEQ_COLOR_TEXT_DIM : SEQ_COLOR_ACCENT;
    TFT_COLOR botColor = grooveBottom_ ? SEQ_COLOR_ACCENT : SEQ_COLOR_TEXT_DIM;

    drawBlockHeader(tft_, topHeaderY, "Clock & Groove", topColor);
    drawCellLabel(tft_, cellX(0), topRow1Y, "Clock", topColor);
    drawCellLabel(tft_, cellX(1), topRow1Y, "Tempo", topColor);
    drawCellLabel(tft_, cellX(2), topRow1Y, "Swing", topColor);

    drawCellValue(tft_, cellX(0), topRow1Y, sequencer_->isExternalClockEnabled() ? "Ext" : "Int");
    drawCellInt(tft_, cellX(1), topRow1Y, sequencer_->getTempo());
    drawCellInt(tft_, cellX(2), topRow1Y, sequencer_->getSwing());
    drawCellValue(tft_, cellX(2) + Font_Small.stepX * (sequencer_->getSwing() < 10 ? 1 : (sequencer_->getSwing() < 100 ? 2 : 3)), topRow1Y, "%");

    drawCellLabel(tft_, cellX(0), topRow2Y, "Precount", topColor);
    drawCellLabel(tft_, cellX(1), topRow2Y, "Resolution", topColor);

    int precount = sequencer_->getPrecountBars();
    if (precount == 0) {
        drawCellValue(tft_, cellX(0), topRow2Y, "off");
    } else {
        drawCellInt(tft_, cellX(0), topRow2Y, precount);
        drawCellValue(tft_, cellX(0) + Font_Small.stepX, topRow2Y, " bar");
    }
    drawCellValue(tft_, cellX(1), topRow2Y, sequencer_->getInstrumentResolution(instrument) == 32 ? "32/bar" : "16/bar");

    SeqMetronome& metro = sequencer_->metronome();
    drawBlockHeader(tft_, botHeaderY, "Metronome", botColor);
    drawCellLabel(tft_, cellX(0), botRow1Y, "Metro", botColor);
    drawCellLabel(tft_, cellX(1), botRow1Y, "Volume", botColor);
    drawCellLabel(tft_, cellX(2), botRow1Y, "Instr", botColor);

    drawCellValue(tft_, cellX(0), botRow1Y, metro.on ? "On" : "Off");
    drawCellInt(tft_, cellX(1), botRow1Y, metro.volume);
    drawCellInt(tft_, cellX(2), botRow1Y, metro.instrument + 1);

    drawCellLabel(tft_, cellX(0), botRow2Y, "Note bar", botColor);
    drawCellLabel(tft_, cellX(1), botRow2Y, "Note beat", botColor);
    drawCellInt(tft_, cellX(0), botRow2Y, metro.noteBar);
    drawCellInt(tft_, cellX(1), botRow2Y, metro.noteBeat);
}

void ScreenSequencer::drawSeqPage(int instrument) {
    int topHeaderY = SEQ_EDIT_TOP_HEADER_Y + 4;
    int topRow1Y = topHeaderY + SEQ_EDIT_ROW_HEADER_ROW1_DY + 4;
    int topRow2Y = topRow1Y + SEQ_EDIT_ROW_ROW1_ROW2_DY + 4;

    drawBlockHeader(tft_, topHeaderY, "Sequence", SEQ_COLOR_TEXT_DIM);

    int seq = sequencer_->getInstrumentStepSeq(instrument);
    drawCellLabel(tft_, cellX(0), topRow1Y, "Number", SEQ_COLOR_ACCENT);
    drawCellLabel(tft_, cellX(1), topRow1Y, "Length", SEQ_COLOR_ACCENT);
    drawCellLabel(tft_, cellX(2), topRow1Y, "Resol", SEQ_COLOR_ACCENT);
    drawCellInt(tft_, cellX(0), topRow1Y, seq + 1);
    drawCellInt(tft_, cellX(1), topRow1Y, sequencer_->getSequenceBars(seq));
    drawCellValue(tft_, cellX(1) + Font_Small.stepX, topRow1Y, " bars");
    drawCellValue(tft_, cellX(2), topRow1Y, sequencer_->getSequenceResolution(seq) == 32 ? "32/bar" : "16/bar");

    drawCellLabel(tft_, cellX(0), topRow2Y, "Copy", SEQ_COLOR_ACCENT);
    drawCellLabel(tft_, cellX(1), topRow2Y, "Paste", SEQ_COLOR_ACCENT);
    drawCellValue(tft_, cellX(0), topRow2Y, "Turn");
    drawCellValue(tft_, cellX(1), topRow2Y, "Turn");
}

void ScreenSequencer::drawPatternPage(int instrument) {
    (void)instrument;

    int topHeaderY = SEQ_EDIT_TOP_HEADER_Y;
    int topRow1Y = topHeaderY + SEQ_EDIT_ROW_HEADER_ROW1_DY;
    int topRow2Y = topRow1Y + SEQ_EDIT_ROW_ROW1_ROW2_DY;
    int botHeaderY = SEQ_EDIT_BOT_HEADER_Y;
    int botRow1Y = botHeaderY + SEQ_EDIT_ROW_HEADER_ROW1_DY;
    int botRow2Y = botRow1Y + SEQ_EDIT_ROW_ROW1_ROW2_DY;

    // In association mode the pattern/name/copy/paste controls are inactive
    // (gray) and the Inst:Seq block becomes the active one.
    TFT_COLOR controlColor = editAltMode_ ? SEQ_COLOR_TEXT_DIM : SEQ_COLOR_ACCENT;
    TFT_COLOR instPrefixColor = editAltMode_ ? SEQ_COLOR_ACCENT : SEQ_COLOR_TEXT_DIM;

    drawBlockHeader(tft_, topHeaderY, "Pattern", controlColor);
    drawCellLabel(tft_, cellX(0), topRow1Y, "Number", controlColor);
    drawCellLabel(tft_, cellX(1), topRow1Y, "Name", controlColor);

    drawCellInt(tft_, cellX(0), topRow1Y, sequencer_->getCurrentPattern() + 1);
    uint8_t nameIndex = sequencer_->getCurrentPatternNameIndex();
    drawCellValue(tft_, cellX(1), topRow1Y, (nameIndex < kPatternNameCount) ? kPatternNames[nameIndex] : "--");

    drawCellLabel(tft_, cellX(0), topRow2Y, "Copy", controlColor);
    drawCellLabel(tft_, cellX(1), topRow2Y, "Paste", controlColor);
    drawCellValue(tft_, cellX(0), topRow2Y, "Turn");
    drawCellValue(tft_, cellX(1), topRow2Y, "Turn");

    // Instrument -> sequence mapping of the current pattern, 3 per line.
    drawBlockHeader(tft_, botHeaderY, "Inst:Seq", instPrefixColor);
    for (int inst = 0; inst < NUMBER_OF_TIMBRES; inst++) {
        int x = cellX(inst % 3);
        int y = (inst < 3) ? botRow1Y : botRow2Y;

        char prefix[3];
        prefix[0] = 'I';
        prefix[1] = (char)('0' + (inst + 1));
        prefix[2] = 0;
        drawCellLabel(tft_, x, y, prefix, instPrefixColor);

        int seq = sequencer_->getInstrumentStepSeq(inst) + 1;
        char seqBuf[4];
        seqBuf[0] = 'S';
        seqBuf[1] = (char)('0' + (seq / 10) % 10);
        seqBuf[2] = (char)('0' + seq % 10);
        seqBuf[3] = 0;
        drawCellValue(tft_, x, y, seqBuf);
    }
}

void ScreenSequencer::drawHelpPage() {
    static const char* const trackLines[] = {"Tab: Seq/Live/M/S", "Track+SEQ: back",  "E1-E6 per track", "Seq: set 1-20",
                                             "Live: len 1/2/4",   "Btn5: Rec toggle", "Hold Prev Copy",  "Hold Next Paste"};
    static const char* const stepsLines[] = {"Tab: toggle S1/S2", "S1: N   V   Gate", "S2: Prob Micr Ratc", "E1 Cursor E2 Size",
                                             "E3 Seq number",     "SEQ+E1/E2 Scrub",  "Btn5: Del/hold all", "SEQ Play/Stop"};
    static const char* const grooveLines[] = {"E1-E5: top block", "Clock Tempo Swing", "Precount Resolut", "Btn5: bottom block",
                                              "E1-E5: bottom",    "Metro Vol Instr",   "Note bar / beat", "GM 36 BD 42 HH"};
    static const char* const seqLines[] = {"E1 Seq number", "E2 Length",      "E3 Resolution", "E4 Copy",
                                           "E5 Paste",      "Hold Prev Copy", "Hold Next Paste", "E6 unused"};
    static const char* const patternLines[] = {"E1 Select pattern", "E2 Name",        "E4 Copy",      "E5 Paste",
                                               "Btn5 Association",  "E1-E6 = Inst",  "Hold Prev Copy", "Hold Next Paste"};
    static const char* const helpLines[] = {"Btn1 Track", "Btn2 SEQ",         "Btn3 Edit",     "Btn4 Play/Stop",
                                            "Btn6 Help",  "SEQ+1-4 Bar jump", "SEQ+E1/E2 Scr", "Prev/Next Track"};

    const char* const* lines = stepsLines;
    const char* title = "SEQ";
    switch (helpPage_) {
    case SEQ_PAGE_TRACK:
        lines = trackLines;
        title = "Track";
        break;
    case SEQ_PAGE_GROOVE:
        lines = grooveLines;
        title = "Groove";
        break;
    case SEQ_PAGE_SEQ:
        lines = seqLines;
        title = "Seq";
        break;
    case SEQ_PAGE_PATTERN:
        lines = patternLines;
        title = "Pattern";
        break;
    case SEQ_PAGE_HELP:
        lines = helpLines;
        title = "Help";
        break;
    default:
        break;
    }

    tft_->setCharColor(SEQ_COLOR_ACCENT);
    tft_->setCharBackgroundColor(SEQ_COLOR_BG);
    tft_->setCursorInPixel(SEQ_HELP_TITLE_X, SEQ_HELP_TITLE_Y);
    tft_->printSmallChars(title);

    tft_->setCharColor(SEQ_COLOR_TEXT);
    for (int i = 0; i < 8; i++) {
        tft_->setCursorInPixel(SEQ_HELP_LINE_X, SEQ_HELP_LINE_Y + i * SEQ_HELP_LINE_STEP);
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
    TFT_COLOR icon = sequencer_->isRunning() ? SEQ_COLOR_ON : SEQ_COLOR_OFF;
    char label[2] = {(char)129, 0}; // big-font play symbol
    tft_->drawSimpleBorderButton(label, SEQ_TABS_Y, SEQ_TABS_DY, 3, icon, SEQ_COLOR_BORDER);
}

void ScreenSequencer::drawBottomButton(int index) {
    if (index < 0 || index >= SEQ_TAB_COUNT) {
        return;
    }

    // Multi-state tabs: yellow when active, dark yellow when not. The state
    // indicator segments are yellow (active) / dark yellow (inactive).
    TFT_COLOR bg = SEQ_COLOR_ACCENT_DARK;
    TFT_COLOR text = SEQ_COLOR_TEXT;

    switch (index) {
    case 0: { // Track (4 states: SEQ / LIVE / MUTE / SOLO)
        bool active = (seqPage_ == SEQ_PAGE_TRACK);
        bg = active ? SEQ_COLOR_ACCENT : SEQ_COLOR_ACCENT_DARK;
        text = active ? SEQ_COLOR_ACCENT_DARK : SEQ_COLOR_TEXT;
        tft_->drawButton("Track", SEQ_TABS_Y, SEQ_TABS_DY, 0, 4, active ? (uint8_t)(trackState_ + 1) : 0, bg, text, text, SEQ_COLOR_ACCENT,
                         SEQ_COLOR_ACCENT_DARK);
        break;
    }
    case 1: { // SEQ (sequence editor, 2 states N/V/G <-> P/M/R)
        bool active = (seqPage_ == SEQ_PAGE_STEPS);
        bg = active ? SEQ_COLOR_ACCENT : SEQ_COLOR_ACCENT_DARK;
        text = active ? SEQ_COLOR_ACCENT_DARK : SEQ_COLOR_TEXT;
        tft_->drawButton("SEQ", SEQ_TABS_Y, SEQ_TABS_DY, 1, 2, active ? (uint8_t)(stepState_ + 1) : 0, bg, text, text, SEQ_COLOR_ACCENT,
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
        } else {
            tft_->drawSimpleBorderButton("", SEQ_TABS_Y, SEQ_TABS_DY, 4, SEQ_COLOR_TEXT, SEQ_COLOR_BORDER);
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

        drawStepBlock(x, baseline, width, blockH, chord, mayDrop, sequence[index].values[0] & ~STEP_TIE_BIT, cellW);
        numberOfBlocks++;
    }

    return stepRedrawSequenceIndex_ >= length;
}

int ScreenSequencer::stepBlockHeight(int barH, int velocity) {
    // Reserve 4 px above the block for the gate line (1 px) + its 2 px gap.
    int range = barH - 5;
    if (range < 1) {
        range = 1;
    }
    return 1 + (velocity * range) / 127;
}

void ScreenSequencer::drawStepBlock(int x, int baseline, int width, int blockH, bool chord, bool mayDrop, int gate, int cellW) {
    (void)cellW;
    TFT_COLOR color = mayDrop ? SEQ_COLOR_TEXT_DIM : (chord ? SEQ_COLOR_STEP_CHORD : SEQ_COLOR_STEP_NOTE);
    // The block sits one pixel above the baseline so it never covers it.
    tft_->fillArea(x, baseline - blockH - 1, width, blockH, color);

    // Gate marker: a 1 px orange line 2 px above the top of the block, whose
    // width is the sounding length. gate 0 = full step, 100 = shortest.
    if (gate > 100) {
        gate = 100;
    }
    int gateW = width - (gate * width) / 100;
    if (gateW < 1) {
        gateW = 1;
    }
    tft_->fillArea(x, baseline - blockH - 4, gateW, 1, SEQ_COLOR_STEP_GATE);
}

void ScreenSequencer::drawStepGate(int step) {
    if (seqPage_ != SEQ_PAGE_STEPS) {
        return;
    }
    int instrument = synthState_->getCurrentTimbre();
    StepSeqValue* sequence = sequencer_->stepGetSequence(instrument);
    int bars = sequencer_->getNumberOfBars(instrument);
    int resolution = sequencer_->getInstrumentResolution(instrument);
    if (step < 0 || step >= bars * resolution) {
        return;
    }
    if ((sequence[step].full & 0xffffff00) == 0l) {
        return;
    }

    int row = step / resolution;
    int rowStart = row * resolution;
    int rowEnd = rowStart + resolution;
    int start = step;
    while (start > rowStart && stepTiedToPrevious(sequence, start)) {
        start--;
    }
    int end = step;
    while (end + 1 < rowEnd && stepTiedToPrevious(sequence, end + 1)) {
        end++;
    }

    int rowH = gridRowH(bars);
    int barH = gridBarH(bars);
    int cellW = gridCellW(resolution);
    int baseline = SEQ_GRID_TOP + row * rowH + barH;
    int x = SEQ_GRID_X + (start % resolution) * cellW;
    int width = (end - start + 1) * cellW - (cellW > 2 ? 2 : 1);

    int gate = sequence[start].values[0] & ~STEP_TIE_BIT;
    if (gate > 100) {
        gate = 100;
    }
    int gateW = width - (gate * width) / 100;
    if (gateW < 1) {
        gateW = 1;
    }

    // Gate line sits 2 px above the top of the block (same as drawStepBlock).
    int blockH = stepBlockHeight(barH, sequence[start].values[2]);
    int gateY = baseline - blockH - 4;

    // Only the 1 px gate line is touched: clear it, then draw the new length.
    tft_->fillArea(x, gateY, width, 1, SEQ_COLOR_BG);
    tft_->fillArea(x, gateY, gateW, 1, SEQ_COLOR_STEP_GATE);
}

// Direct draws bypass the state machine, so they are only safe when no refresh
// is in flight and the TFT action ring is not busy (it has no overflow check;
// interleaving can corrupt a fillArea's size). Otherwise fall back to a full
// body refresh.
bool ScreenSequencer::canDirectDraw() {
    return *refreshStatusP_ == 0 && tft_->getNumberOfPendingActions() <= 100;
}

void ScreenSequencer::refreshStepGate(int firstStep, int lastStep) {
    if (seqPage_ != SEQ_PAGE_STEPS) {
        return;
    }
    if (!canDirectDraw()) {
        refresh(16, 7);
        return;
    }
    int length = sequencer_->getInstrumentLength(synthState_->getCurrentTimbre());
    for (int s = firstStep; s < lastStep && s < length; s++) {
        drawStepGate(s);
    }
    drawStepReadout();
}

// Redraw only the block (velocity/chord/probability) that contains `step`,
// instead of the whole row band. Beat ticks inside the block are repainted.
void ScreenSequencer::drawStepBlockAt(int step) {
    if (seqPage_ != SEQ_PAGE_STEPS) {
        return;
    }
    int instrument = synthState_->getCurrentTimbre();
    StepSeqValue* sequence = sequencer_->stepGetSequence(instrument);
    int bars = sequencer_->getNumberOfBars(instrument);
    int resolution = sequencer_->getInstrumentResolution(instrument);
    if (step < 0 || step >= bars * resolution) {
        return;
    }
    if ((sequence[step].full & 0xffffff00) == 0l) {
        return;
    }

    int row = step / resolution;
    int rowStart = row * resolution;
    int rowEnd = rowStart + resolution;
    int start = step;
    while (start > rowStart && stepTiedToPrevious(sequence, start)) {
        start--;
    }
    int end = step;
    while (end + 1 < rowEnd && stepTiedToPrevious(sequence, end + 1)) {
        end++;
    }

    int rowH = gridRowH(bars);
    int barH = gridBarH(bars);
    int cellW = gridCellW(resolution);
    int rowTop = SEQ_GRID_TOP + row * rowH;
    int baseline = rowTop + barH;
    int x = SEQ_GRID_X + (start % resolution) * cellW;
    int width = (end - start + 1) * cellW - (cellW > 2 ? 2 : 1);

    // Clear only this run's block + gate area (above the baseline), leaving the
    // cursor/playhead zone untouched.
    tft_->fillArea(x, rowTop - 1, width, barH + 1, SEQ_COLOR_BG);

    // Repaint the beat ticks that fall inside this range.
    for (int b = 0; b < 4; b++) {
        int tx = SEQ_GRID_X + (b * resolution / 4) * cellW;
        if (tx >= x && tx < x + width) {
            tft_->fillArea(tx, baseline - SEQ_TICK_H, 1, SEQ_TICK_H, SEQ_COLOR_TEXT);
        }
    }

    int blockH = stepBlockHeight(barH, sequence[start].values[2]);
    bool chord = sequence[start].values[4] > 0;
    uint8_t probability = sequence[start].values[1];
    bool mayDrop = probability != 0 && probability < 100;
    drawStepBlock(x, baseline, width, blockH, chord, mayDrop, sequence[start].values[0] & ~STEP_TIE_BIT, cellW);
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
void ScreenSequencer::displayPopup(int color, const char* text, uint8_t length) {
    tft_->fillArea(60, 66, 120, 36, (TFT_COLOR)color);
    tft_->fillArea(62, 68, 116, 32, SEQ_COLOR_BG);
    tft_->setCharBackgroundColor(SEQ_COLOR_BG);
    tft_->setCharColor((TFT_COLOR)color);
    tft_->setCursorInPixel(120 - (length * Font_Small.stepX) / 2, 78);
    tft_->printSmallChars(text);
    tft_->waitCycle(500);
    refresh(21, 0);
}

// Format a 0..999 int right-aligned, padded with trailing spaces to `width`.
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

void ScreenSequencer::drawStepReadout() {
    // One row, three fields. Labels differ per Steps state.
    const int x1 = SEQ_READOUT_F1_X, v1 = SEQ_READOUT_F1_VX; // field 1 (width 4)
    const int x2 = SEQ_READOUT_F2_X, v2 = SEQ_READOUT_F2_VX; // field 2 (width 3)
    const int x3 = SEQ_READOUT_F3_X, v3 = SEQ_READOUT_F3_VX; // field 3 (width 4)

    uint64_t stepData = sequencer_->getStepData(synthState_->getCurrentTimbre(), stepCursor_);

    tft_->setCharColor(SEQ_COLOR_TEXT_DIM);
    tft_->setCharBackgroundColor(SEQ_COLOR_BG);

    char buf[8];

    if (stepState_ == 0) {
        // N: note
        tft_->setCursorInPixel(x1, SEQ_READOUT_Y);
        tft_->printSmallChars("N:");
        int midiNote = (int)((char*)&stepData)[3];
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
        tft_->setCursorInPixel(v1, SEQ_READOUT_Y);
        tft_->printSmallChars(buf);

        // V: velocity
        tft_->setCursorInPixel(x2, SEQ_READOUT_Y);
        tft_->printSmallChars("V:");
        formatIntPadded(buf, (int)((char*)&stepData)[2], 3);
        tft_->setCursorInPixel(v2, SEQ_READOUT_Y);
        tft_->printSmallChars(buf);

        // G: gate
        tft_->setCursorInPixel(x3, SEQ_READOUT_Y);
        tft_->printSmallChars("G:");
        int gate = (int)(((char*)&stepData)[0] & 0x7F);
        n = 0;
        if (gate == 0) {
            buf[n++] = 't';
            buf[n++] = 'i';
            buf[n++] = 'e';
        } else {
            int percent = gate > 100 ? 100 : gate;
            if (percent >= 100) {
                buf[n++] = '1';
                buf[n++] = '0';
                buf[n++] = '0';
            } else if (percent >= 10) {
                buf[n++] = (char)('0' + percent / 10);
                buf[n++] = (char)('0' + percent % 10);
            } else {
                buf[n++] = (char)('0' + percent);
            }
            buf[n++] = '%';
        }
        while (n < 4) {
            buf[n++] = ' ';
        }
        buf[n] = 0;
        tft_->setCursorInPixel(v3, SEQ_READOUT_Y);
        tft_->printSmallChars(buf);
    } else {
        // P: probability (stored 0..100, 0 means 100%)
        tft_->setCursorInPixel(x1, SEQ_READOUT_Y);
        tft_->printSmallChars("P:");
        int prob = (int)((char*)&stepData)[1];
        int p = (prob == 0) ? 100 : prob;
        int n = 0;
        if (p >= 100) {
            buf[n++] = '1';
            buf[n++] = '0';
            buf[n++] = '0';
        } else if (p >= 10) {
            buf[n++] = (char)('0' + p / 10);
            buf[n++] = (char)('0' + p % 10);
        } else {
            buf[n++] = (char)('0' + p);
        }
        buf[n++] = '%';
        while (n < 4) {
            buf[n++] = ' ';
        }
        buf[n] = 0;
        tft_->setCursorInPixel(v1, SEQ_READOUT_Y);
        tft_->printSmallChars(buf);

        // M: micro-timing
        tft_->setCursorInPixel(x2, SEQ_READOUT_Y);
        tft_->printSmallChars("M:");
        formatIntPadded(buf, (int)((char*)&stepData)[6], 3);
        tft_->setCursorInPixel(v2, SEQ_READOUT_Y);
        tft_->printSmallChars(buf);

        // R: ratchet
        tft_->setCursorInPixel(x3, SEQ_READOUT_Y);
        tft_->printSmallChars("R:");
        int rat = (int)((char*)&stepData)[7];
        if (rat < 1) {
            rat = 1;
        }
        formatIntPadded(buf, rat, 4);
        tft_->setCursorInPixel(v3, SEQ_READOUT_Y);
        tft_->printSmallChars(buf);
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
        drawStepBlock(x, baseline, width, blockH, chord, mayDrop, sequence[start].values[0] & ~STEP_TIE_BIT, cellW);
    }
}

void ScreenSequencer::drawRowFrame(int instrument, int row) {
    int bars = sequencer_->getNumberOfBars(instrument);
    int resolution = sequencer_->getInstrumentResolution(instrument);
    int rowH = gridRowH(bars);
    int barH = gridBarH(bars);
    int cellW = gridCellW(resolution);
    int baseline = SEQ_GRID_TOP + row * rowH + barH;

    // Baseline, then one small tick above it at each beat.
    tft_->fillArea(SEQ_GRID_X, baseline, SEQ_GRID_W, 1, SEQ_COLOR_TEXT);
    for (int b = 0; b < 4; b++) {
        int x2 = SEQ_GRID_X + (b * resolution / 4) * cellW;
        tft_->fillArea(x2, baseline - SEQ_TICK_H, 1, SEQ_TICK_H, SEQ_COLOR_TEXT);
    }
}

void ScreenSequencer::redrawRow(int row) {
    int instrument = synthState_->getCurrentTimbre();
    int bars = sequencer_->getNumberOfBars(instrument);
    int resolution = sequencer_->getInstrumentResolution(instrument);
    int rowH = gridRowH(bars);
    int barH = gridBarH(bars);
    int cellW = gridCellW(resolution);
    int rowTop = SEQ_GRID_TOP + row * rowH;
    int baseline = rowTop + barH;

    // Clear this row's whole band (blocks reach one px above rowTop; the
    // cursor lives low in the gap below the baseline).
    tft_->fillArea(SEQ_GRID_X, rowTop - 1, SEQ_GRID_W, rowH + 1, SEQ_COLOR_BG);

    drawRowFrame(instrument, row);
    redrawRowBlocks(row);

    // Cursor, if it is on this row.
    if ((stepCursor_ / resolution) == row) {
        int col = stepCursor_ % resolution;
        int width = stepSize_ * cellW - 1;
        int maxWidth = (resolution - col) * cellW - 1;
        if (width > maxWidth) {
            width = maxWidth;
        }
        tft_->fillArea(SEQ_GRID_X + col * cellW + 1, baseline + SEQ_CURSOR_Y_OFF, width, SEQ_CURSOR_H, SEQ_COLOR_ACCENT);
    }

    // Playhead, if it is on this row (thin marker on the baseline strip).
    if (playheadStep_ >= 0 && (playheadStep_ / resolution) == row) {
        int col = playheadStep_ % resolution;
        tft_->fillArea(SEQ_GRID_X + col * cellW, baseline, SEQ_PLAYHEAD_W, SEQ_TICK_H, SEQ_COLOR_ALERT);
    }
}

void ScreenSequencer::refreshEditedSteps(int firstStep, int lastStep) {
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

void ScreenSequencer::noteOn(int instrument, bool show) {
    (void)instrument;
    (void)show;
}

void ScreenSequencer::displayBeat() {
    if (unlikely(synthState_->fullState_.synthMode == SYNTH_MODE_SEQUENCER)) {
        float precount = sequencer_->getPrecount();
        uint8_t measure;
        uint8_t beat;
        tft_->setCharBackgroundColor(SEQ_COLOR_BG);
        if (precount > 0) {
            // Count in bar by bar, ending on bar 4. A 1-bar precount shows
            // "bar 4 beat 1..4" then playback starts.
            tft_->setCharColor(SEQ_COLOR_ALERT);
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
            measure = visualBar - 1;
            beat = beatInBar + 1;

            tft_->fillArea(SEQ_BEATBAR_X, SEQ_BEATBAR_Y, SEQ_BEATBAR_W, SEQ_BEATBAR_H, SEQ_COLOR_BORDER);
            for (int b = 0; b < 4; b++) {
                tft_->fillArea(b * SEQ_BEATBAR_BAR_W, SEQ_BEATBAR_Y, SEQ_BEATBAR_TICK_W, SEQ_BEATBAR_H, SEQ_COLOR_STEP_CHORD);
            }
            int cell = measure * 4 + beatInBar;
            tft_->fillArea(cell * SEQ_BEATBAR_BEAT_W, SEQ_BEATBAR_Y, SEQ_BEATBAR_BEAT_W, SEQ_BEATBAR_H, SEQ_COLOR_ALERT);
        } else {
            measure = sequencer_->getMeasure();
            beat = sequencer_->getBeat();

            tft_->fillArea(SEQ_BEATBAR_X, SEQ_BEATBAR_Y, SEQ_BEATBAR_W, SEQ_BEATBAR_H, SEQ_COLOR_BORDER);
            for (int b = 0; b < 4; b++) {
                tft_->fillArea(b * SEQ_BEATBAR_BAR_W, SEQ_BEATBAR_Y, SEQ_BEATBAR_TICK_W, SEQ_BEATBAR_H, SEQ_COLOR_STEP_CHORD);
            }
            int cell = measure * 4 + (beat - 1);
            tft_->fillArea(cell * SEQ_BEATBAR_BEAT_W, SEQ_BEATBAR_Y, SEQ_BEATBAR_BEAT_W, SEQ_BEATBAR_H, SEQ_COLOR_ACCENT);

            tft_->setCharBackgroundColor(SEQ_COLOR_BG);
            tft_->setCharColor(sequencer_->isRunning() ? SEQ_COLOR_TEXT : SEQ_COLOR_TEXT_FAINT);
        }

        // Bar:beat readout, left aligned just above the beat bar.
        tft_->setCharColor(precount > 0 ? SEQ_COLOR_ALERT : SEQ_COLOR_TEXT_DIM);
        tft_->setCharBackgroundColor(SEQ_COLOR_BG);
        tft_->setCursorInPixel(SEQ_BEAT_TEXT_X, SEQ_BEAT_TEXT_Y);
        char buf[8];
        buf[0] = (char)('0' + ((measure + 1) / 10));
        buf[1] = (char)('0' + ((measure + 1) % 10));
        buf[2] = ':';
        buf[3] = (char)('0' + beat);
        buf[4] = 0;
        tft_->printSmallChars((measure + 1) < 10 ? buf + 1 : buf);
    }
}

void ScreenSequencer::applyTrackAction(int track, int ticks) {
    if (track < 0 || track >= NUMBER_OF_TIMBRES) {
        return;
    }
    bool on = ticks > 0;
    switch (trackState_) {
    case 0: { // Seq: assign the instrument's sequence (1..20), write through to the current pattern
        int seq = (int)sequencer_->getInstrumentStepSeq(track) + (ticks > 0 ? 1 : -1);
        if (seq < 0) {
            seq = 0;
        } else if (seq >= NUMBER_OF_STEP_SEQUENCES) {
            seq = NUMBER_OF_STEP_SEQUENCES - 1;
        }
        if (seq != sequencer_->getInstrumentStepSeq(track)) {
            sequencer_->setInstrumentStepSeq(track, seq);
        }
        break;
    }
    case 1: { // Live: cycle the live-take length 1 -> 2 -> 4 -> 1
        int bars = sequencer_->getActionsBars(track);
        int next = bars == 1 ? 2 : (bars == 2 ? 4 : 1);
        sequencer_->setActionsBars(track, next);
        break;
    }
    case 2: // Mute
        sequencer_->setMuted(track, on);
        break;
    case 3: // Solo
        sequencer_->setSoloed(track, on);
        break;
    default:
        break;
    }
    refreshInstrument(track);
}

void ScreenSequencer::encoderTurned(int instrument, int encoder, int ticks) {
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
            refresh(16, 7);
            return;
        }
        switch (encoder) {
        case 0: {
            bool newExt = ticks < 0;
            if (newExt != sequencer_->isExternalClockEnabled()) {
                sequencer_->setExternalClock(newExt);
            }
            // Redraw from the header clock indicator (status 19) down.
            refresh(19, 7);
            break;
        }
        case 1:
            if (!sequencer_->isExternalClockEnabled()) {
                int tempo = sequencer_->getTempo() + ticks;
                tempo = tempo < 10 ? 10 : (tempo > 255 ? 255 : tempo);
                sequencer_->setTempo((float)tempo);
            }
            refresh(19, 7);
            break;
        case 2: {
            int swing = sequencer_->getSwing() + ticks;
            swing = swing < 0 ? 0 : (swing > 66 ? 66 : swing);
            sequencer_->setSwing((uint8_t)swing);
            refresh(16, 7);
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
            refresh(16, 7);
            break;
        }
        case 4: {
            int seq = sequencer_->getInstrumentStepSeq(instrument);
            sequencer_->setSequenceResolution(seq, sequencer_->getSequenceResolution(seq) == 16 ? 32 : 16);
            refresh(16, 7);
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
                }
                refresh(16, 7);
            }
            return;
        }
        switch (encoder) {
        case 0: {
            int slot = sequencer_->getCurrentPattern() + (ticks > 0 ? 1 : -1);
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
            refresh(16, 7);
            break;
        }
        case 3:
            sequencer_->copyPattern();
            refresh(16, 7);
            break;
        case 4:
            sequencer_->pastePattern();
            refresh(16, 7);
            break;
        default:
            break;
        }
        return;
    case SEQ_PAGE_SEQ:
        switch (encoder) {
        case 0: {
            int index = sequencer_->getInstrumentStepSeq(instrument) + (ticks > 0 ? 1 : -1);
            index = index < 0 ? 0 : (index >= NUMBER_OF_STEP_SEQUENCES ? NUMBER_OF_STEP_SEQUENCES - 1 : index);
            if (index != sequencer_->getInstrumentStepSeq(instrument)) {
                sequencer_->setInstrumentStepSeq(instrument, index);
            }
            refresh(16, 7);
            break;
        }
        case 1: {
            int seq = sequencer_->getInstrumentStepSeq(instrument);
            int bars = sequencer_->getSequenceBars(seq);
            int next = ticks > 0 ? (bars == 1 ? 2 : (bars == 2 ? 4 : 1)) : (bars == 1 ? 4 : (bars == 2 ? 1 : 2));
            sequencer_->setSequenceBars(seq, next);
            refresh(16, 7);
            break;
        }
        case 2: {
            int seq = sequencer_->getInstrumentStepSeq(instrument);
            sequencer_->setSequenceResolution(seq, sequencer_->getSequenceResolution(seq) == 16 ? 32 : 16);
            refresh(16, 7);
            break;
        }
        case 3: {
            // Edit>Seq page has no cursor: copy the whole sequence.
            sequencer_->copySequence(instrument, 0, sequencer_->getInstrumentLength(instrument));
            refresh(16, 7);
            break;
        }
        case 4:
            sequencer_->pasteSequence(instrument, 0);
            refresh(16, 7);
            break;
        default:
            break;
        }
        return;
    case SEQ_PAGE_STEPS:
        break;
    default:
        return;
    }

    int resolution = sequencer_->getInstrumentResolution(instrument);
    int length = sequencer_->getInstrumentLength(instrument);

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
        // Grow/shrink the cursor forward from its start (never realign back).
        if (ticks > 0) {
            if (stepSize_ < resolution) {
                stepSize_ *= 2;
                if (stepSize_ > resolution) {
                    stepSize_ = resolution;
                }
                if (stepCursor_ + stepSize_ > length) {
                    stepCursor_ = length - stepSize_;
                    if (stepCursor_ < 0) {
                        stepCursor_ = 0;
                    }
                }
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
    case 3:
        if (stepState_ == 0) {
            if (sequencer_->changeCurrentNote(instrument, stepCursor_, stepSize_, ticks)) {
                // The tie structure changed: the whole body must be redrawn.
                refreshStepSeq();
            } else {
                refreshStepBlock(stepCursor_, stepCursor_ + stepSize_);
            }
        } else {
            sequencer_->changeCurrentProbability(instrument, stepCursor_, stepSize_, ticks);
            refreshStepBlock(stepCursor_, stepCursor_ + stepSize_);
        }
        break;
    case 4:
        if (stepState_ == 0) {
            if (sequencer_->changeCurrentVelocity(instrument, stepCursor_, stepSize_, ticks)) {
                refreshStepSeq();
            } else {
                refreshStepBlock(stepCursor_, stepCursor_ + stepSize_);
            }
        } else {
            sequencer_->changeCurrentMicroTiming(instrument, stepCursor_, stepSize_, ticks);
            refreshStepReadout();
        }
        break;
    case 5:
        if (stepState_ == 0) {
            sequencer_->changeCurrentGate(instrument, stepCursor_, stepSize_, ticks);
            refreshStepGate(stepCursor_, stepCursor_ + stepSize_);
        } else {
            sequencer_->changeCurrentRatchet(instrument, stepCursor_, stepSize_, ticks);
            refreshStepReadout();
        }
        break;
    default:
        break;
    }
}

void ScreenSequencer::buttonPressed(int instrument, int button) {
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
                trackState_ = (uint8_t)((trackState_ + 1) % 4);
                refresh(14, 6);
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
            sequencer_->cleanCurrentState();
            refresh(21, 0);
            return;
        case 3: // Play / stop
            if (sequencer_->isRunning()) {
                sequencer_->stop();
            } else {
                sequencer_->start();
            }
            refreshPlayButton();
            refresh(17, 17);
            return;
        case 4: // dynamic: REC toggle (Track) / delete (SEQ) / focus (Groove)
            if (seqPage_ == SEQ_PAGE_TRACK) {
                int cur = synthState_->getCurrentTimbre();
                sequencer_->toggleRecording((uint8_t)cur);
                refresh(14 - cur, 1);
            } else if (seqPage_ == SEQ_PAGE_STEPS) {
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
            }
            return;
        case 5: // Help
            if (seqPage_ != SEQ_PAGE_HELP) {
                editAltMode_ = 0;
                helpPage_ = seqPage_;
                seqPage_ = SEQ_PAGE_HELP;
                sequencer_->cleanCurrentState();
                refresh(21, 0);
            }
            return;
        }
    }
}

void ScreenSequencer::buttonLongPressed(int instrument, int button) {
    if (button == BUTTON_SWITCH_SEQUENCER) {
        sequencer_->stop();
        sequencer_->rewind();
        refresh(17, 17);
        refreshPlayButton();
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
        int copyStart = 0;
        int copyCount = 0;
        int length = sequencer_->getInstrumentLength(instrument);
        if (seqPage_ == SEQ_PAGE_STEPS) {
            copyStart = stepCursor_;
            copyCount = stepSize_;
        } else {
            copyCount = length;
        }
        sequencer_->copySequence(instrument, copyStart, copyCount);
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
        sequencer_->pasteSequence(instrument, pasteStep);
        refresh(16, 7);
        return;
    }

    if (button >= BUTTON_SWITCH_1 && button <= BUTTON_SWITCH_6) {
        int index = button - BUTTON_SWITCH_1;
        // Long press is context-dependent on the current page.
        if (index == 3) {
            // Play button long press: stop + rewind.
            sequencer_->stop();
            sequencer_->rewind();
            refresh(17, 17);
            refreshPlayButton();
        } else if (index == 4 && seqPage_ == SEQ_PAGE_STEPS) {
            // Delete button long press: clear the whole sequence.
            sequencer_->stepClearAll(instrument);
            refreshStepSeq();
        }
    }
}

void ScreenSequencer::encoderTurnedWhileButtonPressed(int encoder, int ticks, int button) {
    if (button == BUTTON_SWITCH_1 && seqPage_ == SEQ_PAGE_TRACK && encoder == 0) {
        // Track + E1: change the current pattern (wrap 1..NUMBER_OF_PATTERNS).
        int slot = sequencer_->getCurrentPattern() + (ticks > 0 ? 1 : -1);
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
        if (encoder == 0) {
            // SEQ + E1: scrub the playhead one beat (1/16 bar).
            sequencer_->movePosition(synthState_->getCurrentTimbre(), ticks * 64);
        } else if (encoder == 1) {
            // SEQ + E2: scrub the playhead 1/4 bar.
            sequencer_->movePosition(synthState_->getCurrentTimbre(), ticks * 256);
        }
        refreshPlayhead();
        displayBeat();
    }
}

void ScreenSequencer::twoButtonsPressed(int button1, int button2) {
    // Track held first, then SEQ: cycle the Track state backward.
    if (button1 == BUTTON_SWITCH_1 && button2 == BUTTON_SWITCH_SEQUENCER && seqPage_ == SEQ_PAGE_TRACK) {
        trackState_ = (uint8_t)((trackState_ + 3) % 4);
        refresh(14, 6);
        return;
    }

    int barButton = -1;
    if (button1 == BUTTON_SWITCH_SEQUENCER) {
        barButton = button2;
    } else if (button2 == BUTTON_SWITCH_SEQUENCER) {
        barButton = button1;
    }
    if (barButton >= BUTTON_SWITCH_1 && barButton <= BUTTON_SWITCH_4) {
        sequencer_->goToBar(barButton - BUTTON_SWITCH_1 + 1);
        refreshPlayhead();
        displayBeat();
    }
}

void ScreenSequencer::drawPlayheadColumn(int step) {
    if (seqPage_ != SEQ_PAGE_STEPS) {
        return;
    }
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
    // Thin marker on the baseline / tick zone only, so erasing behind it is a
    // simple baseline+tick repaint (no block area to restore).
    tft_->fillArea(SEQ_GRID_X + col * cellW, baseline, SEQ_PLAYHEAD_W, SEQ_TICK_H, SEQ_COLOR_ALERT);
}

void ScreenSequencer::restorePlayheadColumn(int step) {
    if (seqPage_ != SEQ_PAGE_STEPS) {
        return;
    }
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
    int lineX = SEQ_GRID_X + col * cellW;

    // Clear the thin marker strip, then repaint baseline and (if any) tick.
    tft_->fillArea(lineX, baseline, SEQ_PLAYHEAD_W, SEQ_TICK_H, SEQ_COLOR_BG);
    tft_->fillArea(lineX, baseline, 2, 1, SEQ_COLOR_TEXT);
    if ((col % (resolution / 4)) == 0) {
        tft_->fillArea(lineX, baseline - SEQ_TICK_H, 1, SEQ_TICK_H, SEQ_COLOR_TEXT);
    }
}

void ScreenSequencer::refreshPlayhead() {
    if (seqPage_ != SEQ_PAGE_STEPS || synthState_->fullState_.synthMode != SYNTH_MODE_SEQUENCER) {
        return;
    }
    int inst = synthState_->getCurrentTimbre();
    int step = sequencer_->getCurrentStep(inst);
    if (step == playheadStep_) {
        return;
    }

    if (playheadStep_ >= 0) {
        restorePlayheadColumn(playheadStep_);
    }
    drawPlayheadColumn(step);
    playheadStep_ = step;
}

void ScreenSequencer::sequencerStepTic() {
    if (seqPage_ != SEQ_PAGE_STEPS || synthState_->fullState_.synthMode != SYNTH_MODE_SEQUENCER) {
        return;
    }
    if (*refreshStatusP_ != 0 || tft_->getNumberOfPendingActions() > 0) {
        return;
    }
    refreshPlayhead();
}

void ScreenSequencer::newNoteEntered() {
    if (!isStepRecording()) {
        return;
    }
    sequencer_->stepRecordNotes(synthState_->getCurrentTimbre(), stepCursor_, stepSize_);

    int length = sequencer_->getInstrumentLength(synthState_->getCurrentTimbre());
    stepCursor_ += stepSize_;
    if (stepCursor_ >= length) {
        stepCursor_ = 0;
    }
    refreshStepSeq();
}

const char* ScreenSequencer::getSequenceName() {
    return sequencer_->getSequenceName();
}

bool ScreenSequencer::getMeterGeometry(int timbre, Rect& rect) {
    if (seqPage_ != SEQ_PAGE_TRACK) {
        return false;
    }

    // Small vertical meter on the far right of the row.
    rect.x = SEQ_TRACK_METER_X;
    rect.y = SEQ_TRACK_TOP + timbre * SEQ_TRACK_ROW_PITCH + SEQ_TRACK_METER_Y_OFF;
    rect.w = SEQ_TRACK_METER_W;
    rect.h = SEQ_TRACK_METER_H;
    return true;
}

void ScreenSequencer::slowTick() {
}

void ScreenSequencer::cleanCurrentState() {
    seqPage_ = SEQ_PAGE_TRACK;
    editAltMode_ = 0;
    grooveBottom_ = 0;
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
        break;
    case SEQ_VALUE_SEQUENCE_NUMBER:
        if (seqPage_ == SEQ_PAGE_STEPS) {
            tft_->pauseRefresh();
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
    if (this->synthState_->fullState_.synthMode != SYNTH_MODE_SEQUENCER) {
        return;
    }
    drawPlayButton();
}

