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

#include "EditorParamPage.h"
#include "ScreenEditor.h"
#include "ScreenTypes.h"
#include "SynthEngineFactory.h"
#include "SynthState.h"
#include "Timbre.h"
#include "preenfm3.h"
#include <FirmwareTftDisplay.h>
#include <string.h>

const char* lfoOscMidiClock[] = {"C/16", "Ck/8", "Ck/4", "Ck/2", "Ck  ", "Ck*2", "Ck*3", "Ck*4", "Ck*8"};

const char* lfoSeqMidiClock[] = {"Ck/4", "Ck/2", "Ck  ", "Ck*2", "Ck*4"};

struct FilterRowDisplay fx1RowDisplay[FILTER_LAST] = {
    {NULL, NULL, "Gain"},     {"Pan ", NULL, "Gain"},   {"Freq", "Res ", "Gain"}, {"Freq", "Res ", "Gain"}, {"LoFr", "Boos", "Gain"},
    {"Freq", "Q   ", "Gain"}, {"Samp", "Bits", "Gain"}, {"Freq", "Res ", "Gain"}, {"Freq", "Res ", "Gain"}, {"Freq", "Q   ", "Gain"},
    {"Freq", "Res ", "Gain"}, {"Freq", "Res ", "Gain"}, {"Freq", "Res ", "Gain"}, {"Freq", "Res ", "Gain"}, {"Freq", "Res ", "Gain"},
    {"Freq", "Amp ", "Gain"}, {"Freq", "Amp ", "Gain"}, {"Freq", "Amp ", "Gain"}, {"Freq", "Res ", "Gain"}, {"Freq", "Res ", "Gain"},
    {"Freq", "Mix ", "Gain"}, {"Freq", "Mod ", "Gain"}, {"Pos ", "Sprd", "Gain"}, {"Thrs", "Tone", "Gain"}, {"Driv", "Tone", "Gain"},
    {"Driv", "Tone", "Gain"}, {"Driv", "Tone", "Gain"}, {"Thrs", "Tone", "Gain"}, {"Freq", "Res ", "Gain"}, {"Freq", "Res ", "Gain"},
    {"Freq", "Fold", "Gain"}, {"Freq", "Fold", "Gain"}, {"Pos ", "Freq", "Gain"}, {"Pos ", "Freq", "Gain"}, {"Freq", "Sprd", "Gain"},
    {"Freq", "Sprd", "Gain"}, {"Freq", "Sprd", "Gain"}, {"Freq", "Sprd", "Gain"}, {"Vowl", "Tone", "Gain"}, {"Vowl", "Tone", "Gain"},
    {"Vowl", "Tone", "Gain"}, {"Freq", "Res ", "Gain"}, {"Freq", "Res ", "Gain"}, {"Freq", "Res ", "Gain"}, {"Freq", "Res ", "Gain"},
    {"Freq", "Res ", "Gain"}, {"Freq", "Res ", "Gain"}, {"Freq", "Res ", "Gain"}, {"Smp1", "Smp2", "Gain"}

};
struct FilterRowDisplay fx2RowDisplay[FILTER2_LAST] = {
    {NULL, NULL, "Gain"},     {"Rate", "Feed", "Mix "}, {"Rate", "M/S ", "Mix "}, {"Rate", "Vibr", "Mix "}, {"Detu", "Freq", "Mix "},
    {"Ptch", "Feed", "Mix "}, {"Ptc1", "Ptc2", "Mix "}, {"Freq", "Feed", "Mix "}, {"Time", "Feed", "Mix "}, {"Time", "Feed", "Mix "},
    {"Time", "Feed", "Mix "}, {"Size", "Sprd", "Mix "}, {"Tune", "Sprd", "Mix "}, {"Freq", "Reso", "Mix "}};

// Arp pattern index: Arp/Fx are engine-neutral, so the owner is the source of
// truth, not the PFM3 preset mirror.
int EditorParamPage::arpPatternIndex() const {
    return (int)synthState_->getTimbre(currentTimbre())->sharedParams().engineArp2.pattern;
}

// Arp/Fx owner for the current timbre.
const TimbreSharedParams& EditorParamPage::sharedParams() const {
    return synthState_->getTimbre(currentTimbre())->sharedParams();
}

EditorParamPage::EditorParamPage() {
    patternSelect_ = 0;
    arpPatternBuffer_ = 0;
    arpPatternLengthBuffer_ = 16;
    arpPatternBufferValid_ = false;
    for (int k = 0; k < 16; k++) {
        arpStepModesBuffer_[k] = ARP_STEP_MODE_NORM;
    }
}

int EditorParamPage::getStepSelection(int which) const {
    return synthState_->getTimbre(currentTimbre())->getStepSelection(which);
}

bool EditorParamPage::isInArpPatternPage() const {
    const struct EditorPageButton* page = currentPage();
    return page != nullptr && page->buttonId == BUTTONID_EDIT_ARPEGIATOR && synthState_->fullState_.buttonState[page->buttonId] == 1;
}

bool EditorParamPage::copyArpUserPattern() {
    const int pattern = arpPatternIndex();
    if (pattern < 0 || pattern >= ARPEGGIATOR_PATTERN_COUNT) {
        parent_->displayPopup(COLOR_RED, "Cannot", 6);
        return false;
    }
    const bool factory = pattern < ARPEGGIATOR_PRESET_PATTERN_COUNT;
    uint16_t mask = 0;
    uint16_t accent = 0;
    int length = 16;
    int modes[16];
    getArpStepDisplay(pattern, factory, mask, accent, length, modes);

    arpPatternBuffer_ = ARP_PATTERN_ACCENT(mask, accent);
    for (int k = 0; k < 16; k++) {
        arpStepModesBuffer_[k] = (uint8_t)modes[k];
    }
    arpPatternLengthBuffer_ = (uint8_t)length;
    arpPatternBufferValid_ = true;
    if (factory) {
        parent_->displayPopup(COLOR_GREEN, "Copy Fct", 8);
    } else {
        parent_->displayPopup(COLOR_GREEN, "Copy Usr", 8);
    }
    return true;
}

void EditorParamPage::notifyCommonChanged(CommonParamId cid, float oldValue) {
    float newValue = commonGetParam(synthState_->getTimbre(currentTimbre())->sharedParams(), cid);
    if (oldValue != newValue) {
        synthState_->propagateNewEngineParamValue(currentTimbre(), (int)cid, CONTEXT_COMMON, oldValue, newValue);
    }
}

bool EditorParamPage::pasteArpUserPattern() {
    const int pattern = arpPatternIndex();
    if (pattern < ARPEGGIATOR_PRESET_PATTERN_COUNT || !arpPatternBufferValid_) {
        parent_->displayPopup(COLOR_RED, "Cannot", 6);
        return false;
    }
    const int userIndex = pattern - ARPEGGIATOR_PRESET_PATTERN_COUNT;
    if (userIndex < 0 || userIndex >= ARPEGGIATOR_USER_PATTERN_COUNT) {
        parent_->displayPopup(COLOR_RED, "Cannot", 6);
        return false;
    }
    Timbre* timbre = synthState_->getTimbre(currentTimbre());

    const TimbreSharedParams& shared = timbre->sharedParams();
    arp_pattern_t oldWord = shared.engineArpUserPatterns.patterns[userIndex];
    ArpAdvancedParams oldAdv = shared.arpAdvanced;

    timbre->setArpUserPattern(userIndex, arpPatternBuffer_);

    ArpAdvancedParams adv = timbre->sharedParams().arpAdvanced;
    for (int k = 0; k < 16; k++) {
        arpAdvancedSetStepMode(adv, userIndex, k, arpStepModesBuffer_[k]);
    }
    arpAdvancedSetUserLength(adv, userIndex, arpPatternLengthBuffer_);
    timbre->setArpAdvanced(adv);

    uint16_t oldMask = ARP_PATTERN_GETMASK(oldWord);
    uint16_t oldAccent = ARP_PATTERN_GETACCENT(oldWord);
    for (int k = 0; k < 16; k++) {
        const bool on = ((oldMask >> k) & 0x1u) != 0;
        const bool acc = ((oldAccent >> k) & 0x1u) != 0;
        float oldState = (float)(on ? (acc ? 2 : 1) : 0);
        notifyCommonChanged(commonParam(CommonBlock::ArpPattern, (uint8_t)userIndex, (uint8_t)(k * 2)), oldState);
        float oldMode = (float)arpAdvancedGetStepMode(oldAdv, userIndex, k);
        notifyCommonChanged(commonParam(CommonBlock::ArpPattern, (uint8_t)userIndex, (uint8_t)(k * 2 + 1)), oldMode);
    }
    float oldLength = (float)arpAdvancedGetUserLength(oldAdv, userIndex);
    notifyCommonChanged(commonParam(CommonBlock::Arp2, 0, (uint8_t)(4 + userIndex)), oldLength);

    for (int e = 2; e < NUMBER_OF_ENCODERS; e++) {
        displayParamValue(e);
    }
    parent_->displayPopup(COLOR_GREEN, "Paste Usr", 9);
    return true;
}

void EditorParamPage::buttonLongPressed(int instrument, int button) {
    (void)instrument;
    if (!isInArpPatternPage()) {
        return;
    }
    if (button == BUTTON_PREVIOUS_INSTRUMENT) {
        copyArpUserPattern();
    } else if (button == BUTTON_NEXT_INSTRUMENT) {
        pasteArpUserPattern();
    }
}

static const char* arpStepModeName(int mode) {
    static const char* names[ARP_STEP_MODE_COUNT] = {"Norm", "Tie ", "Oct+", "Rt*2", "Chrd", "Slap", "Dyad", "Oct-"};
    if (mode < 0 || mode >= ARP_STEP_MODE_COUNT) {
        mode = 0;
    }
    return names[mode];
}

void EditorParamPage::getArpStepDisplay(int index, bool factory, uint16_t& mask, uint16_t& accent, int& length, int modes[16]) const {
    const TimbreSharedParams& shared = sharedParams();
    for (int k = 0; k < 16; k++) {
        modes[k] = ARP_STEP_MODE_NORM;
    }
    if (factory) {
        if (index < 0 || index >= ARPEGGIATOR_PRESET_PATTERN_COUNT) {
            index = 0;
        }
        uint16_t tie = 0, oct = 0, rt = 0, octDown = 0, dyad = 0, chord = 0, slap = 0;
        const int seed = arpAdvancedGetEuclideanSeed(shared.arpAdvanced);
        arpComputePresetMasks(ARP_PATTERN_GETMASK(lut_res_arpeggiator_patterns[index]),
                              ARP_PATTERN_GETACCENT(lut_res_arpeggiator_patterns[index]), lut_res_arpeggiator_ties[index], seed, &accent,
                              &tie, &oct, &rt, &octDown, &dyad, &chord, &slap);
        mask = ARP_PATTERN_GETMASK(lut_res_arpeggiator_patterns[index]);
        length = arpPresetLength(seed);
        for (int k = 0; k < 16; k++) {
            const uint16_t bit = (uint16_t)(1u << k);
            if (tie & bit) {
                modes[k] = ARP_STEP_MODE_TIE;
            } else if (oct & bit) {
                modes[k] = ARP_STEP_MODE_OCT_UP;
            } else if (rt & bit) {
                modes[k] = ARP_STEP_MODE_RATCHET2;
            } else if (octDown & bit) {
                modes[k] = ARP_STEP_MODE_OCT_DOWN;
            } else if (dyad & bit) {
                modes[k] = ARP_STEP_MODE_DYAD;
            } else if (chord & bit) {
                modes[k] = ARP_STEP_MODE_CHORD;
            } else if (slap & bit) {
                modes[k] = ARP_STEP_MODE_SLAP;
            }
        }
        return;
    }

    const int user = index - ARPEGGIATOR_PRESET_PATTERN_COUNT;
    const arp_pattern_t word = shared.engineArpUserPatterns.patterns[user];
    mask = ARP_PATTERN_GETMASK(word);
    accent = ARP_PATTERN_GETACCENT(word);
    length = arpAdvancedGetUserLength(shared.arpAdvanced, user);
    for (int k = 0; k < 16; k++) {
        modes[k] = arpAdvancedGetStepMode(shared.arpAdvanced, user, k);
    }
}

void EditorParamPage::readCustomCell(const EditorSlot& slot, ParamCell& cell) const {
    const int index = arpPatternIndex();
    const bool factory = index < ARPEGGIATOR_PRESET_PATTERN_COUNT;
    const int sel = (int)patternSelect_;

    if (slot.context == (uint8_t)EditorCustomContext::ArpAdvanced) {
        const ArpAdvancedParams& adv = sharedParams().arpAdvanced;
        static const char* const names[3] = {"Swing", "Groove", "Humanize"};
        static const uint8_t max[3] = {50, 9, 100};
        const int id = slot.id < 3 ? slot.id : 0;
        const int value = id == 0 ? arpAdvancedGetSwing(adv) : (id == 1 ? arpAdvancedGetGroove(adv) : arpAdvancedGetHumanize(adv));
        cell.setName(names[id]);
        cell.setInt(value);
        cell.setRange(value, 0, max[id]);
        return;
    }

    uint16_t mask = 0;
    uint16_t accent = 0;
    int length = 16;
    int modes[16];
    getArpStepDisplay(index, factory, mask, accent, length, modes);

    switch (slot.id) {
    case 0:
        // Selected step, 1..16. EditorCommon draws the steps themselves.
        cell.setName("Cursor");
        cell.setInt(sel + 1);
        cell.setChoice(sel, 16);
        break;
    case 1: {
        static const char* const states[3] = {"Off", "On", "Acc"};
        const bool on = ((mask >> sel) & 0x1u) != 0;
        const bool acc = ((accent >> sel) & 0x1u) != 0;
        const int state = on ? (acc ? 2 : 1) : 0;
        cell.setName("Step");
        cell.setText(states[state]);
        cell.setChoice(state, 3);
        break;
    }
    case 2:
        cell.setName("Mode");
        cell.setText(arpStepModeName(modes[sel]));
        cell.setChoice(modes[sel], ARP_STEP_MODE_COUNT);
        break;
    default:
        if (factory) {
            const int seed = arpAdvancedGetEuclideanSeed(sharedParams().arpAdvanced);
            cell.setName("Euclid");
            cell.setInt(seed);
            cell.setRange(seed, 0, 15);
        } else {
            cell.setName("Length");
            cell.setInt(length);
            cell.setRange(length, 1, 16);
        }
        break;
    }
    if (factory && (slot.id == 1 || slot.id == 2)) {
        // Only the user patterns can be edited.
        cell.setReadOnly();
    }
}

void EditorParamPage::encoderTurnedForCustom(int encoder, const EditorSlot& slot, int ticks) {
    Timbre* timbre = synthState_->getTimbre(currentTimbre());
    const int index = arpPatternIndex();
    const bool factory = index < ARPEGGIATOR_PRESET_PATTERN_COUNT;
    const int dir = (ticks > 0) ? 1 : -1;

    if (slot.context == (uint8_t)EditorCustomContext::ArpAdvanced) {
        ArpAdvancedParams adv = timbre->sharedParams().arpAdvanced;
        CommonParamId cid;
        switch (slot.id) {
        case 0:
            cid = commonParam(CommonBlock::Arp2, 0, 9);
            arpAdvancedSetSwing(adv, arpAdvancedGetSwing(adv) + dir);
            break;
        case 1:
            cid = commonParam(CommonBlock::Arp2, 0, 10);
            arpAdvancedSetGroove(adv, arpAdvancedGetGroove(adv) + dir);
            break;
        case 2:
            cid = commonParam(CommonBlock::Arp2, 0, 11);
            arpAdvancedSetHumanize(adv, arpAdvancedGetHumanize(adv) + dir);
            break;
        default:
            return;
        }
        float oldValue = commonGetParam(timbre->sharedParams(), cid);
        timbre->setArpAdvanced(adv);
        notifyCommonChanged(cid, oldValue);
        displayParamValueChanged(encoder);
        return;
    }

    switch (slot.id) {
    case 0: {
        int pos = (int)patternSelect_ + dir;
        if (pos < 0) {
            pos = 15;
        } else if (pos > 15) {
            pos = 0;
        }
        patternSelect_ = (char)pos;
        displayParamValue(2);
        displayParamValue(3);
        displayParamValue(4);
        break;
    }
    case 1: {
        if (factory) {
            return;
        }
        const int user = index - ARPEGGIATOR_PRESET_PATTERN_COUNT;
        arp_pattern_t word = sharedParams().engineArpUserPatterns.patterns[user];
        uint16_t mask = ARP_PATTERN_GETMASK(word);
        uint16_t accent = ARP_PATTERN_GETACCENT(word);
        const int sel = (int)patternSelect_;
        const bool on = ((mask >> sel) & 0x1u) != 0;
        const bool acc = ((accent >> sel) & 0x1u) != 0;
        int state = on ? (acc ? 2 : 1) : 0;
        const int oldState = state;
        state += dir;
        if (state < 0) {
            state = 0;
        } else if (state > 2) {
            state = 2;
        }
        if (state == 0) {
            mask &= (uint16_t)~(1u << sel);
            accent &= (uint16_t)~(1u << sel);
        } else if (state == 1) {
            mask |= (uint16_t)(1u << sel);
            accent &= (uint16_t)~(1u << sel);
        } else {
            mask |= (uint16_t)(1u << sel);
            accent |= (uint16_t)(1u << sel);
        }
        ARP_PATTERN_SETMASK(word, mask);
        ARP_PATTERN_SETACCENT(word, accent);
        timbre->setArpUserPattern(user, word);
        notifyCommonChanged(commonParam(CommonBlock::ArpPattern, (uint8_t)user, (uint8_t)(sel * 2)), (float)oldState);
        displayParamValue(2);
        displayParamValueChanged(3);
        break;
    }
    case 2: {
        if (factory) {
            return;
        }
        const int user = index - ARPEGGIATOR_PRESET_PATTERN_COUNT;
        ArpAdvancedParams adv = timbre->sharedParams().arpAdvanced;
        const int oldMode = arpAdvancedGetStepMode(adv, user, (int)patternSelect_);
        int mode = oldMode + dir;
        if (mode < 0) {
            mode = 0;
        } else if (mode >= ARP_STEP_MODE_COUNT) {
            mode = ARP_STEP_MODE_COUNT - 1;
        }
        arpAdvancedSetStepMode(adv, user, (int)patternSelect_, mode);
        timbre->setArpAdvanced(adv);
        notifyCommonChanged(commonParam(CommonBlock::ArpPattern, (uint8_t)user, (uint8_t)((int)patternSelect_ * 2 + 1)), (float)oldMode);
        displayParamValue(2);
        displayParamValue(3);
        displayParamValueChanged(4);
        break;
    }
    case 3: {
        ArpAdvancedParams adv = timbre->sharedParams().arpAdvanced;
        if (factory) {
            const int oldSeed = arpAdvancedGetEuclideanSeed(adv);
            int seed = oldSeed + dir;
            if (seed < 0) {
                seed = 0;
            } else if (seed > 15) {
                seed = 15;
            }
            arpAdvancedSetEuclideanSeed(adv, seed);
            timbre->setArpAdvanced(adv);
            notifyCommonChanged(commonParam(CommonBlock::Arp2, 0, 8), (float)oldSeed);
            displayParamValue(2);
            displayParamValue(3);
            displayParamValue(4);
        } else {
            const int user = index - ARPEGGIATOR_PRESET_PATTERN_COUNT;
            const int oldLength = arpAdvancedGetUserLength(adv, user);
            int length = oldLength + dir;
            if (length < 1) {
                length = 1;
            } else if (length > 16) {
                length = 16;
            }
            arpAdvancedSetUserLength(adv, user, length);
            timbre->setArpAdvanced(adv);
            notifyCommonChanged(commonParam(CommonBlock::Arp2, 0, (uint8_t)(4 + user)), (float)oldLength);
            displayParamValue(2);
        }
        displayParamValueChanged(5);
        break;
    }
    default:
        break;
    }
}

void EditorParamPage::drawEditorButton(int button, const struct EditorMenu* editMenu, const struct EditorPageButton* page) {
    drawEditorButtonDefault(button, editMenu, page);
}

// The names of the tables have four characters, and the console reads them.
const char* EditorParamPage::longName(const char* name) {
    static const char* const names[][2] = {
        {"Shap", "Shape"},   {"FTyp", "F Type"},  {"FTun", "Fine"},      {"Attk", "Attack"},   {"Deca", "Decay"},   {"Dec", "Decay"},
        {"Sust", "Sustain"}, {"Rel", "Release"},  {"Rele", "Release"},   {"Sile", "Silence"},  {"Srce", "Source"},  {"Mult", "Amount"},
        {"Dest1", "Dest 1"}, {"Dest2", "Dest 2"}, {"KSyn", "KeySync"},   {"Befo", "Before"},   {"Brk", "Break"},    {"Afte", "After"},
        {"Velo", "Velocity"}, {"Dire", "Direction"}, {"Octav", "Octave"}, {"Ptrn", "Pattern"}, {"Divi", "Division"}, {"Dura", "Duration"},
        {"Latc", "Latch"},   {"Sprd", "Spread"},  {"Driv", "Drive"},     {"Thrs", "Threshold"}, {"Vowl", "Vowel"},  {"Feed", "Feedback"},
        {"Vibr", "Vibrato"}, {"Detu", "Detune"},  {"Ptch", "Pitch"},     {"Ptc1", "Pitch 1"},  {"Ptc2", "Pitch 2"}, {"Boos", "Boost"},
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (strcmp(names[i][0], name) == 0) {
            return names[i][1];
        }
    }
    return name;
}

void EditorParamPage::readParamCell(int encoder, ParamCell& cell) {
    const EditorSlot slot = slotForEncoder(encoder);
    if (slot.kind == EditorSlotKind::Custom) {
        readCustomCell(slot, cell);
        return;
    }
    // Engine parameters belong to the engine editor.
    if (slot.kind != EditorSlotKind::Param || slot.context != (uint8_t)CONTEXT_COMMON) {
        return;
    }
    const CommonParamId cid = (CommonParamId)slot.id;
    const CommonBlock block = (CommonBlock)commonBlockOf(cid);
    const uint8_t field = commonFieldOf(cid);
    const EditorParamInfo info = paramInfoFor(encoder);
    const char* name = info.name;
    if ((block == CommonBlock::Effect1 || block == CommonBlock::Effect2) && field > 0) {
        const int effect = (int)commonGetParam(sharedParams(), commonParam(block, 0, 0));
        name = (block == CommonBlock::Effect1) ? fx1RowDisplay[effect].paramName[field - 1] : fx2RowDisplay[effect].paramName[field - 1];
        if (name == nullptr) {
            cell.setName("None");
            cell.setUnavailable();
            return;
        }
    }
    cell.setName(longName(name));
    // Read the owner (TimbreSharedParams), not the PFM3 mirror: this page is
    // shared by every engine.
    readValue(info, commonGetParam(sharedParams(), cid), cell);
}

void EditorParamPage::newEngineParamValue(int& refreshStatus, int timbre, int paramId, int context, float oldValue, float newValue) {
    (void)refreshStatus;
    (void)timbre;
    (void)oldValue;

    if (context != CONTEXT_COMMON) {
        // Engine parameters are handled by the engine editor.
        return;
    }
    if (commonBlockOf((CommonParamId)paramId) == (uint8_t)CommonBlock::ArpPattern) {
        const EditorSlot gridSlot = slotForEncoder(2);
        if (gridSlot.kind == EditorSlotKind::Custom && gridSlot.context == (uint8_t)EditorCustomContext::ArpPattern) {
            for (int e = 2; e < NUMBER_OF_ENCODERS; e++) {
                displayParamValue(e);
            }
        }
        return;
    }
    if (commonBlockOf((CommonParamId)paramId) == (uint8_t)CommonBlock::Arp2) {
        // Arp2 custom fields (user lengths, seed, swing, groove, humanize) are
        // edited through Custom slots, not Param slots. Redraw the slot that
        // shows the changed field, e.g. after a console/MIDI set.
        const uint8_t field = commonFieldOf((CommonParamId)paramId);
        if (field >= 4) {
            for (int enc = 0; enc < NUMBER_OF_ENCODERS; enc++) {
                const EditorSlot slot = slotForEncoder(enc);
                if (slot.kind != EditorSlotKind::Custom) {
                    continue;
                }
                bool matches = false;
                if (slot.context == (uint8_t)EditorCustomContext::ArpAdvanced) {
                    // Fields 9..11 = swing, groove, humanize -> slot ids 0..2.
                    matches = (field == (uint8_t)(9 + slot.id));
                } else if (slot.context == (uint8_t)EditorCustomContext::ArpPattern && slot.id == 3) {
                    // Slot 3 shows seed (fields 8, factory) or user length (4..7).
                    matches = (field >= 4 && field <= 8);
                }
                if (matches) {
                    displayParamValue(enc);
                }
            }
            return;
        }
    }
    // Shared Arp/Fx page special cases.
    CommonBlock block = (CommonBlock)commonBlockOf((CommonParamId)paramId);
    uint8_t field = commonFieldOf((CommonParamId)paramId);
    if (block == CommonBlock::Arp2 && field == 0) {
        const EditorSlot gridSlot = slotForEncoder(2);
        if (gridSlot.kind == EditorSlotKind::Custom && gridSlot.context == (uint8_t)EditorCustomContext::ArpPattern) {
            for (int e = 2; e < NUMBER_OF_ENCODERS; e++) {
                displayParamValue(e);
            }
        }
    } else if ((block == CommonBlock::Effect1 || block == CommonBlock::Effect2) && field == 0) {
        // Each effect has its own parameters.
        for (int e = 1; e < NUMBER_OF_ENCODERS; e++) {
            displayParamValue(e);
        }
    }
}

void EditorParamPage::slowTick() {
}

void EditorParamPage::encoderTurned(int encoder, int ticks) {
    EditorSlot slot = slotForEncoder(encoder);
    if (slot.kind == EditorSlotKind::Custom) {
        encoderTurnedForCustom(encoder, slot, ticks);
        return;
    }
    if (slot.kind == EditorSlotKind::Param && slot.context == (uint8_t)CONTEXT_COMMON) {
        applyCommonTicks((CommonParamId)slot.id, ticks);
    }
}

void EditorParamPage::applyCommonTicks(CommonParamId cid, int ticks) {
    const ParamFullDescription* full = &commonFullDesc(cid);
    Timbre* timbre = synthState_->getTimbre(synthState_->getCurrentTimbre());
    float value = commonGetParam(timbre->sharedParams(), cid);
    float newValue;
    if (!computeTicks(full->desc, full->ui, full->desc.max, value, ticks, newValue)) {
        return;
    }
    // The propagation is the write: Synth -> Timbre::engineParamChanged ->
    // setCommonParamValue(), so the side effects run exactly once.
    synthState_->propagateNewEngineParamValue(synthState_->getCurrentTimbre(), (int)cid, CONTEXT_COMMON, value, newValue);
}

bool EditorParamPage::computeTicks(const ParamDesc& desc, const ParamUiDesc& ui, float maxValue, float value, int& ticks,
                                   float& newValue) {
    float inc = desc.step;
    float oldValue;

    if (ui.displayType == DISPLAY_TYPE_STRINGS) {
        // Do not use encoder acceleration
        ticks = ticks > 0 ? 1 : -1;
    }

    if (ui.valueOrder == NULL) {
        // Not string parameters

        // floating point test to be sure numberOfValues is different from 1.
        // for voices when number of voices forced to 0
        if (ui.values < 1.5f) {
            return false;
        }

        oldValue = value;

        // Slow down LFO frequency
        if (unlikely(ui.displayType == DISPLAY_TYPE_FLOAT_LFO_FREQUENCY)) {
            if (oldValue < 1.0f) {
                inc = inc * .1f;
            }
        }

        int tickIndex = (value - desc.min) / inc + .0005f + ticks;
        newValue = desc.min + tickIndex * inc;

        if (newValue > maxValue) {
            newValue = maxValue;
        }
        if (newValue < desc.min) {
            newValue = desc.min;
        }
    } else {
        newValue = oldValue = value;

        // Must use newValue (int) so that the minValue comparaison works
        // Is there any other order than the default one
        int pos = ui.valueOrderReversed[(int)value];

        if (ticks > 0 && pos < maxValue) {
            newValue = ui.valueOrder[pos + 1];
        }
        if (ticks < 0 && pos > desc.min) {
            newValue = ui.valueOrder[pos - 1];
        }
        newValue = (float)newValue;
    }

    return newValue != oldValue;
}

void EditorParamPage::buttonPressed(int button) {
    switch (button) {
    case BUTTON_SWITCH_EDIT:
    case BUTTON_SWITCH_MENU:
        synthState_->fullState_.mainPage = -1;
        break;
    case BUTTON_SWITCH_1:
    case BUTTON_SWITCH_2:
    case BUTTON_SWITCH_3:
    case BUTTON_SWITCH_4:
    case BUTTON_SWITCH_5:
    case BUTTON_SWITCH_6: {
        const struct EditorMenu* editMenu = currentEditMenu();
        if (editMenu == nullptr) {
            break;
        }
        const struct EditorPageButton* page = currentPage();
        if (button >= editMenu->buttonCount) {
            break;
        }
        if (editPage_ == button) {
            if (page->stateCount > 0) {
                uint8_t& state = buttonStateRef(page->buttonId);
                state = (state + 1) % page->stateCount;
                updatePage();
            }
        } else {
            // If new page has no state.. then we don't activate it
            if (editMenu->buttons[button]->stateCount > 0) {
                // save what editPage is selected in current mainPage
                setEditPageSelected(synthState_->fullState_.mainPage, button);

                setEditPage(button);
            }
        }
        refreshOscilloBG();
        break;
    }
    }
}

void EditorParamPage::preparePage() {
}

void EditorParamPage::refreshOscilloBG() {
    tft_->oscilloBgActionClear();
}

void EditorParamPage::readValue(const EditorParamInfo& info, float value, ParamCell& cell) const {
    const int intValue = (int)value;

    switch (info.displayType) {
    case DISPLAY_TYPE_STRINGS:
        cell.setText(info.valueNames[intValue]);
        cell.setChoice(info.valueOrderReversed != nullptr ? info.valueOrderReversed[intValue] : intValue, info.nameCount);
        if (info.valueNames == polyMonoNames) {
            readPlayMode(intValue, cell);
        }
        break;
    case DISPLAY_TYPE_FLOAT_LFO_FREQUENCY:
        if (value * 10.0f > LFO_FREQ_MAX_TIMES_10) {
            const int index = (int)(value * 10.0f + .005f) - LFO_FREQ_MAX_TIMES_10 - 1;
            cell.setText(lfoOscMidiClock[index]);
            cell.setChoice(index, sizeof(lfoOscMidiClock) / sizeof(lfoOscMidiClock[0]));
        } else {
            cell.setFloat(value);
            cell.setRange(value, info.min, LFO_FREQ_MAX);
        }
        break;
    case DISPLAY_TYPE_STEP_SEQ_BPM:
        if (intValue > 240) {
            cell.setText(lfoSeqMidiClock[intValue - 241]);
            cell.setChoice(intValue - 241, sizeof(lfoSeqMidiClock) / sizeof(lfoSeqMidiClock[0]));
        } else {
            cell.setInt(intValue);
            cell.setRange(intValue, info.min, 240);
        }
        break;
    case DISPLAY_TYPE_LFO_KSYN:
        if (value < 0.0f) {
            cell.setText("Off");
        } else {
            cell.setFloat(value);
        }
        cell.setRange(value, 0.0f, info.max);
        break;
    case DISPLAY_TYPE_FLOAT:
    case DISPLAY_TYPE_FLOAT_OSC_FREQUENCY:
        cell.setFloat(value);
        cell.setRange(value, info.min, info.max);
        break;
    case DISPLAY_TYPE_INT:
        cell.setInt(intValue);
        cell.setRange(value, info.min, info.max);
        break;
    case DISPLAY_TYPE_PERCENT:
        cell.setPercent(value);
        cell.setRange(value, info.min, info.max);
        break;
    default:
        break;
    }
}

// Poly, mono or unison with its number of voices, in red when they do not match.
void EditorParamPage::readPlayMode(int mode, ParamCell& cell) const {
    const int numberOfVoices = synthState_->mixerState_.instrumentState_[currentTimbre()].numberOfVoices;
    if ((synthState_->mixerState_.MPE_inst1_ > 0 && mode != 1) || numberOfVoices == 0 || (mode == 1 && numberOfVoices == 1) ||
        (mode == 0 && numberOfVoices > 1) || (mode == 2 && numberOfVoices == 1)) {
        cell.setWrong();
    }
    const int shown = mode == PLAY_MODE_UNISON && numberOfVoices > MAX_UNISON_VOICES ? MAX_UNISON_VOICES : numberOfVoices;
    char text[16];
    int n = 0;
    for (const char* c = polyMonoNames[mode]; *c != 0 && *c != ' ' && n < 5; c++) {
        text[n++] = *c;
    }
    text[n++] = '(';
    if (shown > 9) {
        text[n++] = (char)('0' + shown / 10);
    }
    text[n++] = (char)('0' + shown % 10);
    text[n++] = ')';
    text[n] = 0;
    cell.setText(text);
}

EditorParamInfo EditorParamPage::paramInfoFor(int encoder) const {
    EditorSlot slot = slotForEncoder(encoder);
    EditorParamInfo info = {};
    if (slot.kind != EditorSlotKind::Param) {
        return info;
    }
    if (slot.context != (uint8_t)CONTEXT_COMMON) {
        // Engine parameters are described by the engine editor.
        return info;
    }

    const ParamFullDescription* full = &commonFullDesc((CommonParamId)slot.id);

    const ParamDesc& desc = full->desc;
    const ParamUiDesc& ui = full->ui;
    info.name = ui.name;
    info.displayType = ui.displayType;
    info.valueNames = ui.valueNames;
    info.valueOrder = ui.valueOrder;
    info.valueOrderReversed = ui.valueOrderReversed;
    info.min = desc.min;
    info.max = desc.max;
    info.nameCount = (uint8_t)ui.values;
    info.incValue = desc.step;
    info.step = desc.step;
    return info;
}
