/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "MidiCapabilities.h"
#include "MidiControlChange.h"
#include "Pfm3ControlChange.h"
#include "Pfm3Midi.h"
#include "Pfm3Param.h"
#include "Pfm3Preset.h"
#include "PreenFMFileType.h"
#include "Preenfm3Engine.h"
#include "SynthState.h"
#include "Timbre.h"
#include "Voice.h"
#include "VoicePool.h"

extern float midiNoteScale[2][NUMBER_OF_TIMBRES][128];

// ======================================
// MIDI input / parameter application
// ======================================

// Write one flat preset value, clamp it, and propagate it as an external change.
void Preenfm3Engine::setPfm3ValueFromMidi(int index, float newValue) {
    const ParamDesc* d;
    const ParamUiDesc* ui;
    Pfm3Param engineParamId = pfm3FlatToParam((uint16_t)index);
    if ((uint16_t)engineParamId != PFM3_PARAM_NONE) {
        d = &pfm3Desc(engineParamId);
        ui = &pfm3FullDesc(engineParamId).ui;
    } else {
        CommonParamId cid = commonFlatToParam((uint16_t)index);
        if (cid == COMMON_PARAM_NONE) {
            return;
        }
        d = &commonDesc(cid);
        ui = &commonFullDesc(cid).ui;
    }
    float oldValue = ((float*)getPfm3Preset())[index];

    // Special case for Clock frequency values in LFO osc Frequency, we need to accept values > max value
    float maxValue = d->max;
    if ((uint16_t)engineParamId != PFM3_PARAM_NONE && pfm3ParamBlockOf(engineParamId) == (uint8_t)Pfm3Block::LfoOsc &&
        pfm3ParamFieldOf(engineParamId) == 1) {
        maxValue = LFO_FREQ_MAX + 0.9f;
    }

    if (newValue > maxValue) {
        // in v2, matrix target were removed so some values are > to max value but we need to accept it
        bool mustConstraint = true;
        if (ui->valueOrder != NULL) {
            for (int v = 0; v < (int)ui->values; v++) {
                if ((int)ui->valueOrder[v] == (int)(newValue + .01)) {
                    mustConstraint = false;
                }
            }
        }
        if (mustConstraint) {
            newValue = maxValue;
        }
    } else if (newValue < d->min) {
        newValue = d->min;
    }
    ((float*)getPfm3Preset())[index] = newValue;

    if (oldValue != newValue) {
        Pfm3Param pid = pfm3FlatToParam((uint16_t)index);
        if ((uint16_t)pid != PFM3_PARAM_NONE) {
            synthState_->propagateNewEngineParamValueFromExternal(timbreNumber_, (int)pid, 0, oldValue, newValue);
        } else {
            CommonParamId cid = commonFlatToParam((uint16_t)index);
            if (cid != COMMON_PARAM_NONE) {
                synthState_->propagateNewEngineParamValueFromExternal(timbreNumber_, (int)cid, CONTEXT_COMMON, oldValue, newValue);
            }
        }
    }
}

// Console/UI entry point: apply a value to a stable parameter id as an
// external change (same clamping and propagation path as MIDI).
bool Preenfm3Engine::setPfm3ValueFromExternal(uint16_t paramId, float newValue) {
    Pfm3Param id = (Pfm3Param)paramId;
    if (pfm3ParamBlockOf(id) >= (uint8_t)Pfm3Block::Count) {
        return false;
    }
    uint16_t flat = pfm3FlatIndex(id);
    if (flat == 0xFFFF) {
        return false;
    }
    setPfm3ValueFromMidi((int)flat, newValue);
    return true;
}

// Dispatch one MIDI event: matrix sources, CC table, NRPN, aftertouch, bend and MPE.
bool Preenfm3Engine::midiData(int timbre, const MidiData& data) {
    (void)timbre;
    switch (data.type) {
    case MIDI_DATA_CC:
        switch (data.cc) {
        case CC_MODWHEEL:
            setMatrixSource(MATRIX_SOURCE_MODWHEEL, INV127 * data.ccValue);
            return true;
        case CC_BREATH:
            setMatrixSource(MATRIX_SOURCE_BREATH, INV127 * data.ccValue);
            return true;
        case CC_MPE_SLIDE_CC74:
            if (!(synthState_->mixerState_.MPE_inst1_ > 0) || timbreNumber_ != 0) {
                setMatrixSource(MATRIX_SOURCE_MPESLIDE, INV127 * data.ccValue);
            }
            return true;
        default:
            return midiCcData(data.cc, data.ccValue);
        }
    case MIDI_DATA_USER_CC:
        for (int i = 0; i < 4; i++) {
            if (synthState_->mixerState_.userCC_[i] == data.cc) {
                setMatrixSource((SourceEnum)(MATRIX_SOURCE_USER_CC1 + i), INV127 * data.ccValue);
                return true;
            }
        }
        return false;
    case MIDI_DATA_NRPN:
        return midiNrpnData(data.nrpnParam, data.nrpnValue);
    case MIDI_DATA_AFTERTOUCH:
        setMatrixSource(MATRIX_SOURCE_AFTERTOUCH, data.nrpnValue * INV127);
        return true;
    case MIDI_DATA_PITCHBEND:
        setMatrixSource(MATRIX_SOURCE_PITCHBEND, ((int)data.nrpnValue - 8192) * (1.0f / 8192.0f));
        return true;
    case MIDI_DATA_MPE_AFTERTOUCH:
        setMatrixSourceMPE(data.channel, MATRIX_SOURCE_AFTERTOUCH_MPE, data.nrpnValue * INV127);
        return true;
    case MIDI_DATA_MPE_PITCHBEND:
        setMatrixSourceMPE(data.channel, MATRIX_SOURCE_PITCHBEND_MPE, ((int)data.nrpnValue - 8192) * (1.0f / 8192.0f));
        return true;
    case MIDI_DATA_MPE_SLIDE:
        setMatrixSourceMPE(data.channel, MATRIX_SOURCE_MPESLIDE, data.nrpnValue * INV127);
        return true;
    }
    return false;
}

// Apply one CC through the Pfm3 CC table, including the all-envelope shortcuts.
bool Preenfm3Engine::midiCcData(uint8_t cc, uint8_t value) {
    const CcEntry* entry = pfm3CcEntry(cc);
    if (entry == nullptr) {
        return false;
    }
    const float transformed = pfm3ApplyMidiTransform(entry->transform, value);

    switch (entry->kind) {
    case CcKind::Engine: {
        Pfm3Param id = (Pfm3Param)entry->id;
        uint16_t flat = pfm3FlatIndex(id);
        setPfm3ValueFromMidi(flat, transformed);
        return true;
    }
    case CcKind::Shared: {
        CommonParamId id = (CommonParamId)entry->id;
        uint16_t flat = commonFlatIndex(id);
        if (flat != 0xFFFF) {
            setPfm3ValueFromMidi(flat, transformed);
            return true;
        }
        return false;
    }
    case CcKind::EnvAllAttackModulator:
    case CcKind::EnvAllAttackCarrier:
    case CcKind::EnvAllReleaseModulator:
    case CcKind::EnvAllReleaseCarrier: {
        int currentAlgo = (int)getPfm3Preset()->engine1.algo;
        int type = (entry->kind == CcKind::EnvAllAttackCarrier || entry->kind == CcKind::EnvAllReleaseCarrier) ? OPERATOR_CARRIER
                                                                                                               : OPERATOR_MODULATOR;
        bool isAttack = entry->kind == CcKind::EnvAllAttackModulator || entry->kind == CcKind::EnvAllAttackCarrier;
        for (int e = 0; e < NUMBER_OF_OPERATORS; e++) {
            if (algoOpInformation[currentAlgo][e] == type) {
                setPfm3ValueFromMidi(pfm3FlatIndex(pfm3Param(Pfm3Block::EnvTime, e, isAttack ? 0 : 3)), transformed);
            }
        }
        return true;
    }
    }
    return false;
}

// Write one step-sequencer step (0..15) and propagate it.
void Preenfm3Engine::setStepValueFromMidi(int whichStepSeq, int step, int newValue) {
    if (!timbre_->supportsStepSequencer()) {
        return;
    }
    if (whichStepSeq < 0 || whichStepSeq > 1 || step < 0 || step > 15 || newValue < 0 || newValue > 15) {
        return;
    }

    int oldValue = getSeqStepValue(whichStepSeq, step);
    if (oldValue != newValue) {
        int oldStep = stepSelect_[whichStepSeq];
        stepSelect_[whichStepSeq] = step;
        if (oldStep != step) {
            synthState_->propagateNewEngineParamValueFromExternal(timbreNumber_, (int)pfm3Param(Pfm3Block::StepSeq, whichStepSeq, 0), 0,
                                                                  oldStep, step);
        }
        setSeqStepValue(whichStepSeq, step, newValue);
        int newNewValue = getSeqStepValue(whichStepSeq, step);
        if (oldValue != newNewValue) {
            synthState_->propagateNewEngineParamValueFromExternal(timbreNumber_, (int)pfm3Param(Pfm3Block::StepSeq, whichStepSeq, 0), 0,
                                                                  oldValue, newValue);
        }
    }
}

// Apply an engine parameter: StepSeq direct, otherwise through the flat preset.
bool Preenfm3Engine::applyEngineParam(Pfm3Param id, float value) {
    if (pfm3ParamBlockOf(id) == (uint8_t)Pfm3Block::StepSeq) {
        setStepValueFromMidi(pfm3ParamElementOf(id), pfm3ParamFieldOf(id), (int)value);
        return true;
    }
    uint16_t flat = pfm3FlatIndex(id);
    if (flat == 0xFFFF) {
        return false;
    }
    setPfm3ValueFromMidi(flat, value);
    return true;
}

// Apply a common parameter: flat preset when available, else the live shared field.
bool Preenfm3Engine::applyCommonParam(CommonParamId id, float value) {
    uint16_t flat = commonFlatIndex(id);
    if (flat != 0xFFFF) {
        setPfm3ValueFromMidi(flat, value);
        return true;
    }
    // ArpPattern has no flat mirror: write the live shared field directly.
    TimbreSharedParams& shared = timbre_->sharedParams();
    float oldValue = commonGetParam(shared, id);
    commonSetParam(shared, id, value);
    float newValue = commonGetParam(shared, id);
    if (oldValue != newValue) {
        syncSharedParams(shared);
        synthState_->propagateNewEngineParamValueFromExternal(timbreNumber_, (int)id, CONTEXT_COMMON, oldValue, newValue);
    }
    return true;
}

// Write one preset-name character; index 11 also propagates the completed name.
bool Preenfm3Engine::applyPresetNameChar(uint8_t index, float value) {
    if (index >= 12) {
        return false;
    }
    int character = (int)(value + 0.5f);
    if (character < 32) {
        character = 32;
    }
    if (character > 126) {
        character = 126;
    }
    timbre_->setPresetNameChar(index, (char)character);
    if (index == 12 - 1) {
        synthState_->propagateNewPresetName(timbreNumber_);
    }
    return true;
}

// ======================================
// NRPN data and responses
// ======================================

/*
 * Apply one incoming NRPN to the PFM3 engine.
 *
 * param is the 14-bit NRPN address (paramMSB << 7 | paramLSB);
 * value is the 14-bit data. Returns true when the NRPN was recognised.
 *
 * Routing cases, in order:
 * - paramMSB < 2: legacy PreenFM2 NRPN map via pfm3NrpnToParam().
 *   Engine params use setPfm3ValueFromMidi(); common params may write a
 *   preset-name character or an arp user pattern instead.
 * - paramMSB == 2, paramLSB 44..67: operator envelope curves (NRPN 300..323),
 *   mapped to EnvCurve[(lsb - 44) / 4] field (lsb - 44) % 4.
 * - paramMSB == 2 or 3, paramLSB < 16: step-sequencer step values; only
 *   valueLSB (0..15) is used.
 * - paramMSB == 5 or 6: step-sequencer modes/loop length; unsupported here.
 * - otherwise: generic editor row through Pfm3Midi::getMemoryIndexFromMidi(),
 *   including rows whose legacy NRPN index is >= 256.
 *
 * Float100 and float display types are converted with value * 0.01 + min.
 */
bool Preenfm3Engine::midiNrpnData(uint16_t param, uint16_t value) {
    uint8_t paramMSB = param >> 7;
    uint8_t paramLSB = param & 0x7f;
    uint8_t valueMSB = value >> 7;
    uint8_t valueLSB = value & 0x7f;

    // Appended legacy range for the per-step arp pattern parameters (MSB 7).
    if (paramMSB == 7) {
        if (paramLSB >= 128) {
            return false;
        }
        uint8_t pattern = (uint8_t)(paramLSB / 32);
        uint8_t field = (uint8_t)(paramLSB % 32);
        return applyCommonParam(commonParam(CommonBlock::ArpPattern, pattern, field), (float)(value & 0xFF));
    }

    // Legacy 16-bit arp pattern mask (NRPN 36..39) maps to the live pattern word.
    if (paramMSB == 0 && paramLSB >= 36 && paramLSB <= 39) {
        uint8_t pattern = (uint8_t)(paramLSB - 36);
        TimbreSharedParams& shared = timbre_->sharedParams();
        arp_pattern_t oldWord = shared.engineArpUserPatterns.patterns[pattern];
        arp_pattern_t newWord = ARP_PATTERN_ACCENT((uint16_t)(value & 0xFFFF), ARP_PATTERN_GETACCENT(oldWord));
        if (oldWord != newWord) {
            shared.engineArpUserPatterns.patterns[pattern] = newWord;
            syncSharedParams(shared);
            synthState_->propagateNewEngineParamValueFromExternal(timbreNumber_, (int)commonParam(CommonBlock::ArpPattern, pattern, 0),
                                                                  CONTEXT_COMMON, (float)ARP_PATTERN_GETMASK(oldWord),
                                                                  (float)ARP_PATTERN_GETMASK(newWord));
        }
        return true;
    }

    if (paramMSB < 2) {
        const ParamRef& ref = pfm3NrpnToParam(param);
        if (ref.id == PFM3_PARAM_NONE) {
            return false;
        }

        float floatValue = (float)((valueMSB << 7) + valueLSB);
        if (ref.store == (uint8_t)ParamStore::Engine) {
            Pfm3Param id = (Pfm3Param)ref.id;
            const ParamDesc& d = pfm3Desc(id);
            if (ref.transform == MidiTransform::Float100) {
                floatValue = floatValue * .01f + d.min;
            }
            uint16_t flat = pfm3FlatIndex(id);
            setPfm3ValueFromMidi(flat, floatValue);
        } else {
            CommonParamId id = (CommonParamId)ref.id;
            const ParamDesc& d = commonDesc(id);
            if (ref.transform == MidiTransform::Float100) {
                floatValue = floatValue * .01f + d.min;
            }
            uint16_t flat = commonFlatIndex(id);
            if (flat != 0xFFFF) {
                setPfm3ValueFromMidi(flat, floatValue);
            } else if (commonBlockOf(id) == (uint8_t)CommonBlock::PresetName) {
                timbre_->setPresetNameChar(commonFieldOf(id), (char)floatValue);
                if (commonFieldOf(id) == 11) {
                    synthState_->propagateNewPresetName(timbreNumber_);
                }
            } else if (commonBlockOf(id) == (uint8_t)CommonBlock::Arp2) {
                return applyCommonParam(id, floatValue);
            } else {
                return false;
            }
        }
        return true;
    }

    // Operator envelope curves: [2,44..67] (NRPN 300..323).
    // Kept out of nrpnToParam because their flat NRPN (220..243) overlaps the preset name.
    if (paramMSB == 2 && paramLSB >= 44 && paramLSB < 68) {
        uint8_t idx = paramLSB - 44;
        Pfm3Param id = pfm3Param(Pfm3Block::EnvCurve, (uint8_t)(idx / 4), (uint8_t)(idx % 4));
        setPfm3ValueFromMidi(pfm3FlatIndex(id), (float)value);
        return true;
    }

    if ((paramMSB == 2 || paramMSB == 3) && paramLSB < 16) {
        setStepValueFromMidi(paramMSB - 2, paramLSB, valueLSB);
        return true;
    }

    // Step-sequencer modes/loop length are not supported here.
    if (paramMSB == 5 || paramMSB == 6) {
        return false;
    }

    // All editor rows, including rows whose legacy NRPN index is >= 256.
    int memoryIndex = Pfm3Midi::getMemoryIndexFromMidi(param);
    float floatValue = (float)value;
    Pfm3Param pid = pfm3FlatToParam((uint16_t)memoryIndex);
    if ((uint16_t)pid != PFM3_PARAM_NONE) {
        const ParamFullDescription& full = pfm3FullDesc(pid);
        if (full.ui.displayType == DISPLAY_TYPE_FLOAT || full.ui.displayType == DISPLAY_TYPE_FLOAT_OSC_FREQUENCY ||
            full.ui.displayType == DISPLAY_TYPE_FLOAT_LFO_FREQUENCY || full.ui.displayType == DISPLAY_TYPE_LFO_KSYN) {
            floatValue = floatValue * .01f + full.desc.min;
        }
        setPfm3ValueFromMidi((uint16_t)memoryIndex, floatValue);
        return true;
    }
    CommonParamId cid = commonFlatToParam((uint16_t)memoryIndex);
    if (cid != COMMON_PARAM_NONE) {
        const ParamFullDescription& full = commonFullDesc(cid);
        if (full.ui.displayType == DISPLAY_TYPE_FLOAT || full.ui.displayType == DISPLAY_TYPE_FLOAT_OSC_FREQUENCY ||
            full.ui.displayType == DISPLAY_TYPE_FLOAT_LFO_FREQUENCY || full.ui.displayType == DISPLAY_TYPE_LFO_KSYN) {
            floatValue = floatValue * .01f + full.desc.min;
        }
        setPfm3ValueFromMidi((uint16_t)memoryIndex, floatValue);
        return true;
    }
    return false;
}

// Convert one flat preset index and value to the legacy NRPN address/value.
// Shared by live parameter feedback and the full patch dump.
static bool buildNrpnFromFlat(uint16_t flat, float value, struct MidiParamMessage& out) {
    if (flat == 0xFFFF) {
        return false;
    }

    Pfm3Param pid = pfm3FlatToParam(flat);
    const ParamFullDescription* full;
    if ((uint16_t)pid != PFM3_PARAM_NONE) {
        full = &pfm3FullDesc(pid);
    } else {
        CommonParamId cid = commonFlatToParam(flat);
        if (cid == COMMON_PARAM_NONE) {
            return false;
        }
        full = &commonFullDesc(cid);
    }

    int valueToSend;
    if (full->ui.displayType == DISPLAY_TYPE_FLOAT || full->ui.displayType == DISPLAY_TYPE_FLOAT_OSC_FREQUENCY ||
        full->ui.displayType == DISPLAY_TYPE_FLOAT_LFO_FREQUENCY || full->ui.displayType == DISPLAY_TYPE_LFO_KSYN) {
        valueToSend = (value - full->desc.min) * 100.0f + .1f;
    } else {
        valueToSend = value + .1f;
    }

    out.isNrpn = true;
    out.nrpn = Pfm3Midi::getMidiIndexFromMemory(flat);
    out.nrpnValue = valueToSend;
    return true;
}

bool Preenfm3Engine::midiParamFeedback(int paramId, int context, float newValue, struct MidiParamMessage& out) const {
    int sendCCOrNRPN = synthState_->fullState_.midiConfigValue[MIDICONFIG_SENDS];

    if (sendCCOrNRPN == 2) {
        uint16_t flat = (context == 0) ? pfm3FlatIndex((Pfm3Param)paramId) : commonFlatIndex((CommonParamId)paramId);
        return buildNrpnFromFlat(flat, newValue, out);
    }

    if (sendCCOrNRPN != 1) {
        return false;
    }

    out.isNrpn = false;
    out.cc = 0;
    out.ccValue = 0;

    if (context == 0) {
        Pfm3Param id = (Pfm3Param)paramId;
        uint8_t block = pfm3ParamBlockOf(id);
        uint8_t element = pfm3ParamElementOf(id);
        uint8_t field = pfm3ParamFieldOf(id);

        switch ((Pfm3Block)block) {
        case Pfm3Block::Engine1:
            if (field == 0) { // algo
                out.ccValue = newValue;
                out.cc = CC_ALGO;
            } else if (field == 2) { // play mode
                out.cc = CC_PLAY_MODE;
                out.ccValue = newValue * (127.0f / 2.0f) + .1f;
            } else if (field == 3) { // glide speed
                out.cc = CC_GLIDE;
                out.ccValue = newValue * (127.0f / 12.0f) + .1f;
            }
            break;
        case Pfm3Block::Mod:
            if (field == 0) { // modulation element
                out.ccValue = newValue * 10 + .001f;
                out.cc = CC_IM1 + element;
            }
            break;
        case Pfm3Block::OscMix:
            if (element < 4) {
                out.cc = CC_MIX1 + element * 2 + field;
                if (field == 0) { // mix
                    out.ccValue = newValue * 100.0f + .1f;
                } else {
                    out.ccValue = (newValue + 1.0f) * 50.0f + .1f;
                }
            } else if (element == 4) {
                out.cc = (field == 0) ? CC_MIX5 : CC_PAN5;
                out.ccValue = (field == 0) ? (newValue * 100.0f + .1f) : ((newValue + 1.0f) * 50.0f + .1f);
            } else if (element == 5) {
                out.cc = (field == 0) ? CC_MIX6 : CC_PAN6;
                out.ccValue = (field == 0) ? (newValue * 100.0f + .1f) : ((newValue + 1.0f) * 50.0f + .1f);
            }
            break;
        case Pfm3Block::Osc:
            if (field == 2) { // frequency
                out.cc = CC_OSC1_FREQ + element;
                out.ccValue = newValue * 12.0f + .1f;
            }
            break;
        case Pfm3Block::Matrix:
            if (element < 4 && field == 1) { // multiplier
                out.cc = CC_MATRIXROW1_MUL + element;
                out.ccValue = newValue * 5.0f + 50.1f;
            }
            break;
        case Pfm3Block::LfoOsc:
            switch (field) {
            case 0: // shape
                out.cc = CC_LFO1_SHAPE + element;
                out.ccValue = newValue + .1f;
                break;
            case 1: // frequency
                out.cc = CC_LFO1_FREQ + element;
                out.ccValue = newValue * 5.0f + .1f;
                break;
            case 2: // bias
                out.cc = CC_LFO1_BIAS + element;
                out.ccValue = newValue * 100.0f + .1f;
                break;
            }
            break;
        case Pfm3Block::LfoPhase:
            // LfoPhase uses element 0, field = LFO number.
            out.cc = CC_LFO1_PHASE + field;
            out.ccValue = newValue * 100.0f + .1f;
            break;
        case Pfm3Block::LfoEnv2:
            if (field == 0) { // silence
                out.cc = CC_LFO_ENV2_SILENCE;
                out.ccValue = newValue * 8.0f + .1f;
            }
            break;
        case Pfm3Block::LfoSeq:
            if (field == 1) { // gate
                out.cc = CC_STEPSEQ5_GATE + element;
                out.ccValue = newValue * 100.0f + .1f;
            }
            break;
        case Pfm3Block::EnvTime:
            if (field == 0) { // attack
                out.cc = (element == 0) ? CC_ENV_ATK_OP1 : (CC_ENV_ATK_OP2 + element - 1);
                out.ccValue = newValue * 64.0f + .1f;
            } else if (field == 3) { // release
                out.cc = (element == 0) ? CC_ENV_REL_OP1 : (CC_ENV_REL_OP2 + element - 1);
                out.ccValue = newValue * 32.0f + .1f;
            }
            break;
        default:
            break;
        }
    } else {
        CommonBlock block = (CommonBlock)commonBlockOf((CommonParamId)paramId);
        uint8_t field = commonFieldOf((CommonParamId)paramId);

        switch (block) {
        case CommonBlock::Arp1:
            switch (field) {
            case 0:
                out.cc = CC_ARP_CLOCK;
                break;
            case 2:
                out.cc = CC_ARP_DIRECTION;
                break;
            case 3:
                out.cc = CC_ARP_OCTAVE;
                break;
            default:
                break;
            }
            if (out.cc != 0) {
                out.ccValue = newValue + .1f;
            }
            break;
        case CommonBlock::Arp2:
            switch (field) {
            case 0:
                out.cc = CC_ARP_PATTERN;
                break;
            case 1:
                out.cc = CC_ARP_DIVISION;
                break;
            case 2:
                out.cc = CC_ARP_DURATION;
                break;
            default:
                break;
            }
            if (out.cc != 0) {
                out.ccValue = newValue + .1f;
            }
            break;
        case CommonBlock::Effect1:
        case CommonBlock::Effect2:
            if (field == 0) { // type
                out.cc = (block == CommonBlock::Effect1) ? CC_FILTER_TYPE : CC_FILTER2_TYPE;
                out.ccValue = newValue + .1f;
            } else {
                out.cc = (block == CommonBlock::Effect1) ? (CC_FILTER_PARAM1 + field - 1) : (CC_FILTER2_PARAM1 + field - 1);
                if (field == 3) { // gain
                    out.ccValue = newValue * 100.0f + .1f;
                } else {
                    out.ccValue = newValue * 128.0f + .1f;
                }
            }
            break;
        default:
            break;
        }
    }

    if (out.cc == 0) {
        return false;
    }
    // CC limited to 127
    if (out.ccValue > 127) {
        out.ccValue = 127;
    }
    return true;
}

bool Preenfm3Engine::midiPatchParam(int timbre, int index, struct MidiParamMessage& out) const {
    const int nameCount = 12;
    const int paramCount = Pfm3PresetLayout::presetNameStart;
    const int stepCount = 2 * 16;

    out.isNrpn = true;

    // Capability block, so a patch dump is self-describing.
    if (index < MIDI_CAPABILITY_NRPN_COUNT) {
        out.nrpn = (127 << 7) | (126 - index);
        switch (index) {
        case 0:
            out.nrpnValue = MIDI_SUPPORTED_FEATURES;
            break;
        case 1:
            out.nrpnValue = MIDI_MAX_LFO_SHAPE;
            break;
        default:
            out.nrpnValue = MIDI_CAPABILITY_PROTOCOL_VERSION;
            break;
        }
        return true;
    }
    index -= MIDI_CAPABILITY_NRPN_COUNT;

    // Preset name.
    if (index < nameCount) {
        out.nrpn = (1 << 7) | (100 + index);
        out.nrpnValue = getPfm3Preset()->presetName[index];
        return true;
    }
    index -= nameCount;

    // Flat parameters.
    if (index < paramCount) {
        float floatValue = ((float*)getPfm3Preset())[index];
        if (!buildNrpnFromFlat((uint16_t)index, floatValue, out)) {
            // Unused flat slot: skip it without ending the patch dump.
            out.isNrpn = false;
        }
        return true;
    }
    index -= paramCount;

    // Step sequencer.
    if (index < stepCount) {
        int whichStepSeq = index / 16;
        int step = index % 16;
        out.nrpn = ((whichStepSeq + 2) << 7) | step;
        out.nrpnValue = getSeqStepValue(whichStepSeq, step);
        return true;
    }
    index -= stepCount;

    // Timbre & master FX: [4,0..3].
    if (index < 4) {
        const MixerInstrumentState& inst = synthState_->mixerState_.instrumentState_[timbre];
        int valueToSend = 0;
        switch (index) {
        case 0:
            valueToSend = (int)(inst.send * 100.0f + 0.5f);
            break;
        case 1:
            valueToSend = (int)inst.compressorType;
            break;
        case 2:
            valueToSend = (int)(synthState_->mixerState_.reverbLevel_ * 100.0f + 0.5f);
            break;
        case 3:
            valueToSend = (int)synthState_->mixerState_.reverbPreset_;
            break;
        }
        out.nrpn = (4 << 7) | index;
        out.nrpnValue = valueToSend;
        return true;
    }

    return false;
}

// ======================================
// Async NRPN responses
// ======================================

enum {
    NRPN_RESPONSE_NONE = 0,
    NRPN_RESPONSE_CAPABILITIES,
    NRPN_RESPONSE_DUMP,
};

void Preenfm3Engine::startNrpnResponse(uint8_t channel, uint16_t address, uint16_t value) {
    (void)channel;
    (void)value;
    nrpnResponseKind_ = NRPN_RESPONSE_NONE;
    nrpnResponseIndex_ = 0;

    if ((address >> 7) == 127) {
        uint8_t lsb = address & 0x7f;
        if (lsb == 127) {
            nrpnResponseKind_ = NRPN_RESPONSE_DUMP;
        } else if (lsb == 126) {
            nrpnResponseKind_ = NRPN_RESPONSE_CAPABILITIES;
        }
    }
}

const MidiParamMessage* Preenfm3Engine::getNextNrpn() {
    if (nrpnResponseKind_ == NRPN_RESPONSE_CAPABILITIES) {
        if (nrpnResponseIndex_ >= MIDI_CAPABILITY_NRPN_COUNT) {
            nrpnResponseKind_ = NRPN_RESPONSE_NONE;
            return nullptr;
        }
        if (!midiPatchParam(timbreNumber_, nrpnResponseIndex_++, nrpnResponseMessage_)) {
            nrpnResponseKind_ = NRPN_RESPONSE_NONE;
            return nullptr;
        }
        return &nrpnResponseMessage_;
    }

    if (nrpnResponseKind_ == NRPN_RESPONSE_DUMP) {
        while (midiPatchParam(timbreNumber_, nrpnResponseIndex_++, nrpnResponseMessage_)) {
            if (nrpnResponseMessage_.isNrpn) {
                return &nrpnResponseMessage_;
            }
        }
        nrpnResponseKind_ = NRPN_RESPONSE_NONE;
    }
    return nullptr;
}

// ======================================
// MIDI clock
// ======================================

// Send a MIDI song-position step to the LFOs used by one voice.
void Preenfm3Engine::midiClockSongPositionStepOnVoice(Voice* voice, int songPosition, bool recomputeNext) {
    Pfm3VoiceState& state = pfm3State(voice);
    if (likely(timbre_->isLfoUsed(0)))
        state.lfoOsc[0].midiClock(songPosition, recomputeNext);
    if (likely(timbre_->isLfoUsed(1)))
        state.lfoOsc[1].midiClock(songPosition, recomputeNext);
    if (likely(timbre_->isLfoUsed(2)))
        state.lfoOsc[2].midiClock(songPosition, recomputeNext);
    if (likely(timbre_->isLfoUsed(3)))
        state.lfoEnv[0].midiClock(songPosition, recomputeNext);
    if (likely(timbre_->isLfoUsed(4)))
        state.lfoEnv2[0].midiClock(songPosition, recomputeNext);
    if (likely(timbre_->isLfoUsed(5)))
        state.lfoStepSeq[0].midiClock(songPosition, recomputeNext);
    if (likely(timbre_->isLfoUsed(6)))
        state.lfoStepSeq[1].midiClock(songPosition, recomputeNext);
}

// Continue the LFOs used by one voice at the given song position.
void Preenfm3Engine::midiClockContinueOnVoice(Voice* voice, int songPosition) {
    Pfm3VoiceState& state = pfm3State(voice);
    if (likely(timbre_->isLfoUsed(0)))
        state.lfoOsc[0].midiClock(songPosition, false);
    if (likely(timbre_->isLfoUsed(1)))
        state.lfoOsc[1].midiClock(songPosition, false);
    if (likely(timbre_->isLfoUsed(2)))
        state.lfoOsc[2].midiClock(songPosition, false);
    if (likely(timbre_->isLfoUsed(3)))
        state.lfoEnv[0].midiClock(songPosition, false);
    if (likely(timbre_->isLfoUsed(4)))
        state.lfoEnv2[0].midiClock(songPosition, false);
    if (likely(timbre_->isLfoUsed(5)))
        state.lfoStepSeq[0].midiClock(songPosition, false);
    if (likely(timbre_->isLfoUsed(6)))
        state.lfoStepSeq[1].midiClock(songPosition, false);
}

// Restart the LFOs used by one voice on MIDI start.
void Preenfm3Engine::midiClockStartOnVoice(Voice* voice) {
    Pfm3VoiceState& state = pfm3State(voice);
    if (likely(timbre_->isLfoUsed(0)))
        state.lfoOsc[0].midiContinue();
    if (likely(timbre_->isLfoUsed(1)))
        state.lfoOsc[1].midiContinue();
    if (likely(timbre_->isLfoUsed(2)))
        state.lfoOsc[2].midiContinue();
    if (likely(timbre_->isLfoUsed(3)))
        state.lfoEnv[0].midiContinue();
    if (likely(timbre_->isLfoUsed(4)))
        state.lfoEnv2[0].midiContinue();
    if (likely(timbre_->isLfoUsed(5)))
        state.lfoStepSeq[0].midiContinue();
    if (likely(timbre_->isLfoUsed(6)))
        state.lfoStepSeq[1].midiContinue();
}

// Apply MIDI continue to all voices of this timbre.
void Preenfm3Engine::midiClockContinue(int songPosition) {
    for (int k = 0; k < (int)timbre_->numberOfVoices_; k++) {
        midiClockContinueOnVoice(timbre_->voices_[timbre_->voiceNumber_[k]], songPosition);
    }

    recomputeNext_ = ((songPosition & 0x1) == 0);
    timbre_->OnMidiContinue();
}

// Apply MIDI start to all voices of this timbre.
void Preenfm3Engine::midiClockStart() {
    for (int k = 0; k < (int)timbre_->numberOfVoices_; k++) {
        midiClockStartOnVoice(timbre_->voices_[timbre_->voiceNumber_[k]]);
    }

    recomputeNext_ = true;
    timbre_->OnMidiStart();
}

// Apply a MIDI song-position step to all voices of this timbre.
void Preenfm3Engine::midiClockSongPositionStep(int songPosition) {
    for (int k = 0; k < (int)timbre_->numberOfVoices_; k++) {
        midiClockSongPositionStepOnVoice(timbre_->voices_[timbre_->voiceNumber_[k]], songPosition, recomputeNext_);
    }

    if ((songPosition & 0x1) == 0) {
        recomputeNext_ = true;
    }
}

// ======================================
// MIDI note scale
// ======================================

// Rebuild midiNoteScale[scale] from the MIDI note curve parameters.
void Preenfm3Engine::updateMidiNoteScale(int scale) {
    int intBreakNote;
    int curveBefore;
    int curveAfter;
    if (scale == 0) {
        intBreakNote = pfm3Params().midiNote1Curve.breakNote;
        curveBefore = pfm3Params().midiNote1Curve.curveBefore;
        curveAfter = pfm3Params().midiNote1Curve.curveAfter;
    } else {
        intBreakNote = pfm3Params().midiNote2Curve.breakNote;
        curveBefore = pfm3Params().midiNote2Curve.curveBefore;
        curveAfter = pfm3Params().midiNote2Curve.curveAfter;
    }
    float floatBreakNote = intBreakNote;
    float multiplier = 1.0f;

    switch (curveBefore) {
    case MIDI_NOTE_CURVE_FLAT:
        for (int n = 0; n < intBreakNote; n++) {
            midiNoteScale[scale][timbre_->timbreNumber_][n] = 0;
        }
        break;
    case MIDI_NOTE_CURVE_M_LINEAR:
        multiplier = -1.0f;
        goto linearBefore;
    case MIDI_NOTE_CURVE_M_LINEAR2:
        multiplier = -8.0f;
        goto linearBefore;
    case MIDI_NOTE_CURVE_LINEAR2:
        multiplier = 8.0f;
        goto linearBefore;
    case MIDI_NOTE_CURVE_LINEAR:
    linearBefore:
        for (int n = 0; n < intBreakNote; n++) {
            float fn = (floatBreakNote - n);
            midiNoteScale[scale][timbre_->timbreNumber_][n] = fn * INV127 * multiplier;
        }
        break;
    case MIDI_NOTE_CURVE_M_EXP:
        multiplier = -1.0f;
    case MIDI_NOTE_CURVE_EXP:
        if (floatBreakNote == 0) {
            floatBreakNote = 1;
        }
        for (int n = 0; n < intBreakNote; n++) {
            float fn = (floatBreakNote - n);
            fn = fn * fn / floatBreakNote;
            midiNoteScale[scale][timbre_->timbreNumber_][n] = fn * INV16 * multiplier;
        }
        break;
    }

    midiNoteScale[scale][timbre_->timbreNumber_][intBreakNote] = 0;

    switch (curveAfter) {
    case MIDI_NOTE_CURVE_FLAT:
        for (int n = intBreakNote + 1; n < 128; n++) {
            midiNoteScale[scale][timbre_->timbreNumber_][n] = 0;
        }
        break;
    case MIDI_NOTE_CURVE_M_LINEAR:
        multiplier = -1.0f;
        goto linearAfter;
    case MIDI_NOTE_CURVE_M_LINEAR2:
        multiplier = -8.0f;
        goto linearAfter;
    case MIDI_NOTE_CURVE_LINEAR2:
        multiplier = 8.0f;
        goto linearAfter;
    case MIDI_NOTE_CURVE_LINEAR:
    linearAfter:
        for (int n = intBreakNote + 1; n < 128; n++) {
            float fn = n - floatBreakNote;
            midiNoteScale[scale][timbre_->timbreNumber_][n] = fn * INV127 * multiplier;
        }
        break;
    case MIDI_NOTE_CURVE_M_EXP:
        multiplier = -1.0f;
    case MIDI_NOTE_CURVE_EXP:
        if (floatBreakNote == 0) {
            floatBreakNote = 1;
        }
        for (int n = intBreakNote + 1; n < 128; n++) {
            float fn = n - floatBreakNote;
            fn = fn * fn / floatBreakNote;
            midiNoteScale[scale][timbre_->timbreNumber_][n] = fn * INV16 * multiplier;
        }
        break;
    }
}
