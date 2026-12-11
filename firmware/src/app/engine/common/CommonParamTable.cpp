/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "CommonParam.h"

#include <math.h>
#include <stddef.h>

#include "Common.h"
#include "ParamTableMacros.h"
#include "SynthState.h"
#include "TimbreParams.h"

/*
 * Engine-neutral half of the parameter model: the Arp/Fx/preset-name blocks
 * that belong to Timbre, plus the NRPN table shared with the engine tables.
 * Compiled even when no engine is listed in EngineList.def.
 */

/*
 * Editor name tables. The first three are mutated by the framework (the USB
 * console can rename a built-in waveform or an envelope curve), so they live
 * here rather than in an engine folder.
 */
const char* polyMonoNames[] = {"Mono", "Poly", "Unis"};

const char* envCurveNames[] = {"Exp ", "Lin ", "Log ", "Usr1", "Usr2", "Usr3", "Usr4"};

const char* clockName[] = {"Off ", "Int ", "Ext "};
const char* dirName[] = {"Up  ", "Down", "U&D ", "Play", "Rand", "Chrd", "RtUp", "RtDn", "RtUD", "ShUp", "ShDn",
                         "ShUD", "D&U ", "U&Di", "Conv", "Div ", "Thmb", "Pnky", "Walk", "Strd", "Leap", "OctN"};

const char* divNames[] = {"2/1 ", "3/2 ", "1/1 ", "3/4 ", "2/3 ", "1/2 ", "3/8 ", "1/3 ", "1/4 ",
                          "1/6 ", "1/8 ", "1/12", "1/16", "1/24", "1/32", "1/48", "1/96"};
const char* activeName[] = {"Off ", "On  "};

const char* patternName[] = {"1   ", "2   ", "3   ", "4   ", "5   ", "6   ", "7   ",  "8   ", "9   ", "10   ", "11  ", "12  ", "13  ",
                             "14  ", "15  ", "16  ", "17  ", "18  ", "19  ", "20   ", "21  ", "22  ", "Usr1",  "Usr2", "Usr3", "Usr4"};

const unsigned char filtersOrder[] = {0,  1,  2,  3,  4,  5,  6,  38, 39, 40, 46, 47, 22, 7,  8,  10, 11, 12, 13, 14,
                                      15, 16, 17, 18, 19, 20, 21, 23, 24, 25, 26, 32, 33, 34, 35, 36, 37, 41, 42, 9,
                                      43, 44, 45, 27, 28, 29, 30, 31, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58};

const unsigned char filtersPosition[] = {0,  1,  2,  3,  4,  5,  6,  13, 14, 39, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24,
                                         25, 26, 12, 27, 28, 29, 30, 43, 44, 45, 46, 47, 31, 32, 33, 34, 35, 36, 7,  8,
                                         9,  37, 38, 40, 41, 42, 10, 11, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58};

const char* fxName[] = {
    "Off ", /*  0   */
    "Mix ", /*  1   */
    "LP  ", /*  2   */
    "HP  ", /*  3   */
    "Bass", /*  4   */
    "BP  ", /*  5   */
    "Crsh", /*  6   */
    "LP2 ", /*  7   */
    "HP2 ", /*  8   */
    "BP2 ", /*  9   */
    "Lp3 ", /*  10  */
    "Hp3 ", /*  11  */
    "Bp3 ", /*  12  */
    "Peak", /*  13  */
    "Notc", /*  14  */
    "Bell", /*  15  */
    "LowS", /*  16  */
    "HigS", /*  17  */
    "LpHp", /*  18  */
    "BpDs", /*  19  */
    "LPws", /*  20  */
    "Tilt", /*  21  */
    "Pann", /*  22  */
    "Sat ", /*  23  */
    "Sigm", /*  24  */
    "Fold", /*  25  */
    "Wrap", /*  26  */
    "Xor ", /*  27  */
    "Txr1", /*  28  */
    "Txr2", /*  29  */
    "LPx1", /*  30  */
    "LPx2", /*  31  */
    "LpSn", /*  32  */
    "HpSn", /*  33  */
    "Not4", /*  34  */
    "Ap4 ", /*  35  */
    "Ap4b", /*  36  */
    "Ap4D", /*  37  */
    "Oryx", /*  38  */
    "Orx2", /*  39  */
    "Orx3", /*  40  */
    "18db", /*  41  */
    "La+d", /*  42  */
    "Lad+", /*  43  */
    "Diod", /*  44  */
    "L+d+", /*  45  */
    "h3o+", /*  46  */
    "Svh3", /*  47  */
    "Alkx", /*  48  */
};

const char* fx2Name[] = {
    "Off ", /* 0 */
    "Flng", /* 1  */
    "Dim ", /* 2  */
    "Chor", /* 3  */
    "Wide", /* 4  */
    "Dblr", /* 5  */
    "3Voi", /* 6  */
    "Bode", /* 7  */
    "Delc", /* 8  */
    "Ping", /* 9  */
    "Diff", /* 10 */
    "Gra1", /* 11 */
    "Gra2", /* 12 */
    "StBp", /* 13 */
};

// Mutable so the USB console can rename a built-in waveform when pushing it.
// Normal initialised global: a reboot restores the original names.
char builtinShapeNames[8][5] = {"sin ", "saw ", "squa", "s^2 ", "szer", "spos", "rand", "off "};

const char* oscShapeNames[] = {builtinShapeNames[0], builtinShapeNames[1], builtinShapeNames[2], builtinShapeNames[3],
                               builtinShapeNames[4], builtinShapeNames[5], builtinShapeNames[6], builtinShapeNames[7],
                               "Usr1",              "Usr2",              "Usr3",              "Usr4",
                               "Usr5",              "Usr6"};
const unsigned char oscShapeNamesOrder[] = {7, 0, 1, 2, 3, 4, 5, 6, 8, 9, 10, 11, 12, 13};
const unsigned char oscShapeNamesPosition[] = {1, 2, 3, 4, 5, 6, 7, 0, 8, 9, 10, 11, 12, 13};

const char* oscTypeNames[] = {"keyb", "fixe", "kehz"};
const unsigned char oscTypeNamesOrder[] = {0, 2, 1};
const unsigned char oscTypeNamesPosition[] = {0, 2, 1};

void setBuiltinShapeName(int index, const char name[4]) {
    if (index < 0 || index > 7) {
        return;
    }
    for (int i = 0; i < 4; ++i) {
        uint8_t c = (uint8_t)name[i];
        builtinShapeNames[index][i] = (c < 32 || c > 126) ? '#' : (char)c;
    }
    builtinShapeNames[index][4] = 0;
    oscShapeNames[index] = builtinShapeNames[index];
}

const char* lofEnv2Loop[] = {"No  ", "Sile", "Attk"};

const char* lfoShapeNames[] = {"Sin ", "Saw ", "Tria", "Squa", "Rand", "Brwn", "Wndr", "Flow"};

const char* midiNoteCurves[] = {"Flat", "+Lin", "+Ln8", "+Exp", "-Lin", "-Ln8", "-Exp"};

const ParamFullDescription pfm3CommonParams[69] __attribute__((section(".rodata"))) = {
    /* Arp1 */
    PARAM_ENUM("Clock", 2, offsetof(EngineArp1, clock), 3, clockName),
    PARAM_INTEGER("BPM", 10, 240, 1.0f, offsetof(EngineArp1, BPM), 231),
    PARAM_ENUM("Dire", 21, offsetof(EngineArp1, direction), 22, dirName),
    PARAM_INTEGER("Octav", 1, 3, 1.0f, offsetof(EngineArp1, octave), 3),
    /* Arp2 */
    PARAM_ENUM("Ptrn", ARPEGGIATOR_PATTERN_COUNT - 1, offsetof(EngineArp2, pattern), ARPEGGIATOR_PATTERN_COUNT, patternName),
    PARAM_ENUM("Divi", 16, offsetof(EngineArp2, division), 17, divNames),
    PARAM_ENUM("Dura", 16, offsetof(EngineArp2, duration), 17, divNames),
    PARAM_ENUM("Latc", 1, offsetof(EngineArp2, latche), 2, activeName),
    PARAM_CUSTOM("Usr1", 1, 16),
    PARAM_CUSTOM("Usr2", 1, 16),
    PARAM_CUSTOM("Usr3", 1, 16),
    PARAM_CUSTOM("Usr4", 1, 16),
    PARAM_CUSTOM("Seed", 0, 15),
    PARAM_CUSTOM("Swng", 0, 50),
    PARAM_CUSTOM("Grve", 0, 9),
    PARAM_CUSTOM("Humn", 0, 100),
    /* ArpPattern: 4 x (16 steps x state/action) */
    PARAM_ARP_STATE("S0"),
    PARAM_ARP_ACTION("A0"),
    PARAM_ARP_STATE("S1"),
    PARAM_ARP_ACTION("A1"),
    PARAM_ARP_STATE("S2"),
    PARAM_ARP_ACTION("A2"),
    PARAM_ARP_STATE("S3"),
    PARAM_ARP_ACTION("A3"),
    PARAM_ARP_STATE("S4"),
    PARAM_ARP_ACTION("A4"),
    PARAM_ARP_STATE("S5"),
    PARAM_ARP_ACTION("A5"),
    PARAM_ARP_STATE("S6"),
    PARAM_ARP_ACTION("A6"),
    PARAM_ARP_STATE("S7"),
    PARAM_ARP_ACTION("A7"),
    PARAM_ARP_STATE("S8"),
    PARAM_ARP_ACTION("A8"),
    PARAM_ARP_STATE("S9"),
    PARAM_ARP_ACTION("A9"),
    PARAM_ARP_STATE("SA"),
    PARAM_ARP_ACTION("AA"),
    PARAM_ARP_STATE("SB"),
    PARAM_ARP_ACTION("AB"),
    PARAM_ARP_STATE("SC"),
    PARAM_ARP_ACTION("AC"),
    PARAM_ARP_STATE("SD"),
    PARAM_ARP_ACTION("AD"),
    PARAM_ARP_STATE("SE"),
    PARAM_ARP_ACTION("AE"),
    PARAM_ARP_STATE("SF"),
    PARAM_ARP_ACTION("AF"),
    /* Effect1 */
    PARAM_ENUM_ORDERED("Type", FILTER_LAST - 1, offsetof(EffectRowParams, type), FILTER_LAST, fxName, filtersOrder, filtersPosition),
    PARAM_FLOAT("", 0, 1, 0.01f, offsetof(EffectRowParams, param1), DISPLAY_TYPE_FLOAT, 101),
    PARAM_FLOAT("", 0, 1, 0.01f, offsetof(EffectRowParams, param2), DISPLAY_TYPE_FLOAT, 101),
    PARAM_FLOAT("Gain", 0, 2, 0.01f, offsetof(EffectRowParams, param3), DISPLAY_TYPE_FLOAT, 201),
    /* Effect2 */
    PARAM_ENUM("Type", FILTER2_LAST - 1, offsetof(EffectRowParams, type), FILTER2_LAST, fx2Name),
    PARAM_FLOAT("", 0, 1, 0.01f, offsetof(EffectRowParams, param1), DISPLAY_TYPE_FLOAT, 101),
    PARAM_FLOAT("", 0, 1, 0.01f, offsetof(EffectRowParams, param2), DISPLAY_TYPE_FLOAT, 101),
    PARAM_FLOAT("Gain", 0, 2, 0.01f, offsetof(EffectRowParams, param3), DISPLAY_TYPE_FLOAT, 201),
    /* PresetName: 12 chars */
    PARAM_CHAR("", 0),
    PARAM_CHAR("", 1),
    PARAM_CHAR("", 2),
    PARAM_CHAR("", 3),
    PARAM_CHAR("", 4),
    PARAM_CHAR("", 5),
    PARAM_CHAR("", 6),
    PARAM_CHAR("", 7),
    PARAM_CHAR("", 8),
    PARAM_CHAR("", 9),
    PARAM_CHAR("", 10),
    PARAM_CHAR("", 11),
    /* Reverb: the send into the global reverb. The block's liveBase is
       already offsetof(reverbSend), so this field offset is 0 (see
       commonOffset(): liveBase + element*stride + fieldOffset). */
    PARAM_FLOAT("Reverb", 0, 1, 0.01f, 0, DISPLAY_TYPE_PERCENT, 101),
};

static const ParamBlock commonBlocks[(int)CommonBlock::Count] = {
    {0, offsetof(TimbreSharedParams, engineArp1), 28, 1, 4, 0, 0, (uint8_t)ParamStore::Shared},
    {4, offsetof(TimbreSharedParams, engineArp2), 32, 1, 12, 0, 0, (uint8_t)ParamStore::Shared},
    {16, offsetof(TimbreSharedParams, engineArpUserPatterns), 0xFFFF, 4, 32, 4, 0, (uint8_t)ParamStore::Shared},
    {48, offsetof(TimbreSharedParams, effect1), 40, 1, 4, 0, 0, (uint8_t)ParamStore::Shared},
    {52, offsetof(TimbreSharedParams, effect2), 244, 1, 4, 0, 0, (uint8_t)ParamStore::Shared},
    {56, offsetof(TimbreSharedParams, presetName), 0xFFFF, 1, 12, 0, 0, (uint8_t)ParamStore::Shared},
    // One element, one field. No flat Pfm3Preset mirror (0xFFFF): the live
    // store is the owner and the preset codec carries the field itself.
    {68, offsetof(TimbreSharedParams, reverbSend), 0xFFFF, 1, 1, 0, 0, (uint8_t)ParamStore::Shared},
};

static uint16_t flatToCommonParam[260];

static ParamRef nrpnToParam[256];

static uint16_t commonOrdinalBase[(int)CommonBlock::Count];
static uint16_t commonParamTotal = 0;

static bool tablesReady = false;

const ParamBlock& commonBlock(CommonParamId id) {
    return commonBlocks[commonBlockOf(id)];
}

const ParamFullDescription& commonFullDesc(CommonParamId id) {
    const ParamBlock& b = commonBlock(id);
    return pfm3CommonParams[b.descBase + commonFieldOf(id)];
}

const ParamDesc& commonDesc(CommonParamId id) {
    return commonFullDesc(id).desc;
}

uint16_t commonDescIndex(CommonParamId id) {
    const ParamBlock& b = commonBlock(id);
    return (uint16_t)(b.descBase + commonFieldOf(id));
}

uint16_t commonOffset(CommonParamId id) {
    const ParamBlock& b = commonBlock(id);
    return (uint16_t)(b.liveBase + commonElementOf(id) * b.liveStride + commonDesc(id).fieldOffset);
}

uint16_t commonFlatIndex(CommonParamId id) {
    const ParamBlock& b = commonBlock(id);
    if (b.flatBase == 0xFFFF) {
        return 0xFFFF;
    }
    if (commonBlockOf(id) == (uint8_t)CommonBlock::Arp2 && commonFieldOf(id) >= 4) {
        // The Arp2 lengths/seed/swing/groove/humanize live in arpAdvanced.
        return 0xFFFF;
    }
    return (uint16_t)(b.flatBase + commonElementOf(id) * b.flatStride + commonFieldOf(id));
}

/*
 * Legacy v1 NRPN indices for shared parameters. The flat layout changed after
 * the arpeggiator rework, so these are kept explicit instead of derived.
 */
uint16_t commonNrpn(CommonParamId id) {
    uint8_t block = commonBlockOf(id);
    uint8_t element = commonElementOf(id);
    uint8_t field = commonFieldOf(id);
    (void)element;

    switch ((CommonBlock)block) {
    case CommonBlock::Arp1:
        return (uint16_t)(28 + field);
    case CommonBlock::Arp2:
        if (field < 4) {
            return (uint16_t)(32 + field);
        }
        // Appended legacy indices for the new lengths/seed/swing/groove/humanize.
        return (uint16_t)(248 + (field - 4));
    case CommonBlock::ArpPattern:
        // Legacy pattern mask (36..39) is handled as a virtual parameter by the
        // NRPN layer; the per-step state/action params use their own range.
        return 0xFFFF;
    case CommonBlock::Effect1:
        return (uint16_t)(40 + field);
    case CommonBlock::Effect2:
        return (uint16_t)(244 + field);
    case CommonBlock::PresetName:
        return (uint16_t)(228 + field);
    default:
        return 0xFFFF;
    }
}

float commonGetParam(const TimbreSharedParams& shared, CommonParamId id) {
    const ParamDesc& d = commonDesc(id);
    if (d.access == ParamAccess::Custom) {
        const CommonBlock block = (CommonBlock)commonBlockOf(id);
        const int field = commonFieldOf(id);
        if (block == CommonBlock::ArpPattern) {
            const int pattern = commonElementOf(id);
            const int step = field >> 1;
            const arp_pattern_t word = shared.engineArpUserPatterns.patterns[pattern];
            if ((field & 1) == 0) {
                if (!((ARP_PATTERN_GETMASK(word) >> step) & 0x1u)) {
                    return 0.0f;
                }
                return ((ARP_PATTERN_GETACCENT(word) >> step) & 0x1u) ? 2.0f : 1.0f;
            }
            return (float)arpAdvancedGetStepMode(shared.arpAdvanced, pattern, step);
        }
        if (block == CommonBlock::Arp2 && field >= 4) {
            switch (field) {
            case 4:
            case 5:
            case 6:
            case 7:
                return (float)arpAdvancedGetUserLength(shared.arpAdvanced, field - 4);
            case 8:
                return (float)arpAdvancedGetEuclideanSeed(shared.arpAdvanced);
            case 9:
                return (float)arpAdvancedGetSwing(shared.arpAdvanced);
            case 10:
                return (float)arpAdvancedGetGroove(shared.arpAdvanced);
            case 11:
                return (float)arpAdvancedGetHumanize(shared.arpAdvanced);
            default:
                break;
            }
        }
        return 0.0f;
    }
    const uint8_t* p = (const uint8_t*)&shared + commonOffset(id);
    switch (d.access) {
    case ParamAccess::Float:
        return *(const float*)p;
    case ParamAccess::U8:
    case ParamAccess::Char:
        return (float)*p;
    case ParamAccess::U16:
        return (float)*(const uint16_t*)p;
    case ParamAccess::Bitfield:
        return (float)(*(const uint32_t*)p & 0xFFFF);
    default:
        return 0.0f;
    }
}

void commonSetParam(TimbreSharedParams& shared, CommonParamId id, float value) {
    const ParamDesc& d = commonDesc(id);
    if (d.access == ParamAccess::Custom) {
        const CommonBlock block = (CommonBlock)commonBlockOf(id);
        const int field = commonFieldOf(id);
        int ivalue = (int)(value + 0.5f);
        if (block == CommonBlock::ArpPattern) {
            const int pattern = commonElementOf(id);
            const int step = field >> 1;
            if ((field & 1) == 0) {
                if (ivalue < 0) {
                    ivalue = 0;
                } else if (ivalue > 2) {
                    ivalue = 2;
                }
                arp_pattern_t word = shared.engineArpUserPatterns.patterns[pattern];
                uint16_t mask = ARP_PATTERN_GETMASK(word);
                uint16_t accent = ARP_PATTERN_GETACCENT(word);
                const uint16_t bit = (uint16_t)(1u << step);
                if (ivalue == 0) {
                    mask &= (uint16_t)~bit;
                    accent &= (uint16_t)~bit;
                } else {
                    mask |= bit;
                    if (ivalue == 2) {
                        accent |= bit;
                    } else {
                        accent &= (uint16_t)~bit;
                    }
                }
                shared.engineArpUserPatterns.patterns[pattern] = ARP_PATTERN_ACCENT(mask, accent);
            } else {
                if (ivalue < 0) {
                    ivalue = 0;
                } else if (ivalue > 7) {
                    ivalue = 7;
                }
                arpAdvancedSetStepMode(shared.arpAdvanced, pattern, step, ivalue);
            }
            return;
        }
        if (block == CommonBlock::Arp2 && field >= 4) {
            switch (field) {
            case 4:
            case 5:
            case 6:
            case 7:
                arpAdvancedSetUserLength(shared.arpAdvanced, field - 4, ivalue);
                break;
            case 8:
                arpAdvancedSetEuclideanSeed(shared.arpAdvanced, ivalue);
                break;
            case 9:
                arpAdvancedSetSwing(shared.arpAdvanced, ivalue);
                break;
            case 10:
                arpAdvancedSetGroove(shared.arpAdvanced, ivalue);
                break;
            case 11:
                arpAdvancedSetHumanize(shared.arpAdvanced, ivalue);
                break;
            default:
                break;
            }
            return;
        }
        return;
    }
    uint8_t* p = (uint8_t*)&shared + commonOffset(id);
    switch (d.access) {
    case ParamAccess::Float: {
        if (value < d.min) {
            value = d.min;
        }
        if (value > d.max) {
            value = d.max;
        }
        *(float*)p = value;
        break;
    }
    case ParamAccess::U8:
    case ParamAccess::Char:
        *p = (uint8_t)value;
        break;
    case ParamAccess::U16:
        *(uint16_t*)p = (uint16_t)value;
        break;
    case ParamAccess::Bitfield:
        *(uint32_t*)p = (uint32_t)value;
        break;
    default:
        break;
    }
}

CommonParamId commonFlatToParam(uint16_t flat) {
    commonInitTables();
    if (flat >= 260) {
        return COMMON_PARAM_NONE;
    }
    return (CommonParamId)flatToCommonParam[flat];
}

uint16_t commonParamCount() {
    commonInitTables();
    return commonParamTotal;
}

uint16_t commonParamIndex(CommonParamId id) {
    commonInitTables();
    uint8_t block = commonBlockOf(id);
    if (block >= (uint8_t)CommonBlock::Count) {
        return 0xFFFF;
    }
    const ParamBlock& b = commonBlocks[block];
    uint8_t element = commonElementOf(id);
    uint8_t field = commonFieldOf(id);
    if (element >= b.count || field >= b.fieldCount) {
        return 0xFFFF;
    }
    return (uint16_t)(commonOrdinalBase[block] + element * b.fieldCount + field);
}

CommonParamId commonParamByIndex(uint16_t index) {
    commonInitTables();
    if (index >= commonParamTotal) {
        return COMMON_PARAM_NONE;
    }
    for (int b = 0; b < (int)CommonBlock::Count; b++) {
        const ParamBlock& block = commonBlocks[b];
        uint16_t count = (uint16_t)(block.count * block.fieldCount);
        if (index < count) {
            uint8_t element = (uint8_t)(index / block.fieldCount);
            uint8_t field = (uint8_t)(index % block.fieldCount);
            return commonParam((CommonBlock)b, element, field);
        }
        index = (uint16_t)(index - count);
    }
    return COMMON_PARAM_NONE;
}

uint16_t commonParamOrdinal(CommonParamId id) {
    uint16_t index = commonParamIndex(id);
    if (index == 0xFFFF) {
        return 0xFFFF;
    }
    return (uint16_t)(PFM3_COMMON_BASE + index);
}

CommonParamId commonParamFromOrdinal(uint16_t ordinal) {
    if (ordinal < PFM3_COMMON_BASE) {
        return COMMON_PARAM_NONE;
    }
    return commonParamByIndex((uint16_t)(ordinal - PFM3_COMMON_BASE));
}

const ParamRef& pfm3NrpnToParam(uint16_t nrpn) {
    return nrpnToParam[nrpn & 0xFF];
}

void paramNrpnClear() {
    for (int i = 0; i < 256; i++) {
        nrpnToParam[i].id = PFM3_PARAM_NONE;
        nrpnToParam[i].store = 0;
        nrpnToParam[i].transform = MidiTransform::Raw;
    }
}

void paramNrpnBind(uint16_t nrpn, uint16_t id, ParamStore store, MidiTransform transform) {
    if (nrpn != 0xFFFF && nrpn < 256) {
        nrpnToParam[nrpn].id = id;
        nrpnToParam[nrpn].store = (uint8_t)store;
        nrpnToParam[nrpn].transform = transform;
    }
}

void commonInitTables() {
    if (tablesReady) {
        return;
    }
    tablesReady = true;

    uint16_t commonOrdinal = 0;
    for (int b = 0; b < (int)CommonBlock::Count; b++) {
        commonOrdinalBase[b] = commonOrdinal;
        commonOrdinal = (uint16_t)(commonOrdinal + commonBlocks[b].count * commonBlocks[b].fieldCount);
    }
    commonParamTotal = commonOrdinal;

    for (int i = 0; i < 260; i++) {
        flatToCommonParam[i] = PFM3_PARAM_NONE;
    }
    for (int b = 0; b < (int)CommonBlock::Count; b++) {
        const ParamBlock& block = commonBlocks[b];
        for (int element = 0; element < block.count; element++) {
            for (int field = 0; field < block.fieldCount; field++) {
                CommonParamId id = commonParam((CommonBlock)b, (uint8_t)element, (uint8_t)field);
                uint16_t flat = commonFlatIndex(id);
                if (flat != 0xFFFF && flat < 260) {
                    flatToCommonParam[flat] = (uint16_t)id;
                }
            }
        }
    }

    paramNrpnClear();
    for (int b = 0; b < (int)CommonBlock::Count; b++) {
        const ParamBlock& block = commonBlocks[b];
        for (int element = 0; element < block.count; element++) {
            for (int field = 0; field < block.fieldCount; field++) {
                CommonParamId id = commonParam((CommonBlock)b, (uint8_t)element, (uint8_t)field);
                paramNrpnBind(commonNrpn(id), (uint16_t)id, ParamStore::Shared, commonDesc(id).midi);
            }
        }
    }
}

bool commonValidateTables() {
    commonInitTables();

    const uint16_t commonDescCount = (uint16_t)(sizeof(pfm3CommonParams) / sizeof(pfm3CommonParams[0]));

    uint16_t expected = 0;
    for (int b = 0; b < (int)CommonBlock::Count; b++) {
        const ParamBlock& block = commonBlocks[b];
        if (block.descBase != expected) {
            return false;
        }
        expected = (uint16_t)(expected + block.fieldCount);
    }
    if (expected != commonDescCount) {
        return false;
    }

    for (int b = 0; b < (int)CommonBlock::Count; b++) {
        const ParamBlock& block = commonBlocks[b];
        for (int element = 0; element < block.count; element++) {
            for (int field = 0; field < block.fieldCount; field++) {
                CommonParamId id = commonParam((CommonBlock)b, (uint8_t)element, (uint8_t)field);
                const ParamDesc& d = commonDesc(id);
                if (commonDescIndex(id) >= commonDescCount) {
                    return false;
                }
                if (!paramAccessSizeOk(d.access, commonOffset(id), sizeof(TimbreSharedParams))) {
                    return false;
                }
                uint16_t nrpn = commonNrpn(id);
                if (nrpn != 0xFFFF && nrpn < 256 && nrpnToParam[nrpn].id != (uint16_t)id) {
                    return false;
                }
            }
        }
    }

    return true;
}

bool commonValidateDefaults(const TimbreSharedParams& shared, const float* flat) {
    for (int b = 0; b < (int)CommonBlock::Count; b++) {
        const ParamBlock& block = commonBlocks[b];
        for (int element = 0; element < block.count; element++) {
            for (int field = 0; field < block.fieldCount; field++) {
                CommonParamId id = commonParam((CommonBlock)b, (uint8_t)element, (uint8_t)field);
                const ParamDesc& d = commonDesc(id);
                if (d.access != ParamAccess::Float) {
                    continue;
                }
                uint16_t flatIndex = commonFlatIndex(id);
                if (flatIndex == 0xFFFF) {
                    continue;
                }
                if (fabsf(commonGetParam(shared, id) - flat[flatIndex]) > 0.0001f) {
                    return false;
                }
            }
        }
    }
    return true;
}
