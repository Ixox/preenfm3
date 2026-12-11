/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef COMMON_PARAM_H_
#define COMMON_PARAM_H_

#include <stdint.h>

struct Pfm3TimbreParams;
struct TimbreSharedParams;

/*
 * Engine-neutral parameter model.
 *
 * The 16-bit parameter identity and the descriptor types are shared by every
 * engine; the common blocks (Arp/Fx/preset name) are owned by Timbre, not by a
 * sound engine, so this layer is compiled even when no engine is listed in
 * EngineList.def.
 *
 * 16 bits: 5 bits block, 5 bits element, 5 bits field.
 * Bit 15 stays free, so 0xFFFF means "no parameter".
 */
constexpr uint16_t PFM3_PARAM_NONE = 0xFFFF;

// element: operator, matrix row, LFO, step... within the block.
// field: parameter within that element (shape, freq, attack...).
constexpr uint16_t paramIdMake(uint8_t block, uint8_t element, uint8_t field) {
    return (uint16_t)(((uint16_t)block << 10) | ((element & 0x1F) << 5) | (field & 0x1F));
}
constexpr uint8_t paramIdBlockOf(uint16_t id) {
    return (uint8_t)((id >> 10) & 0x1F);
}
constexpr uint8_t paramIdElementOf(uint16_t id) {
    return (uint8_t)((id >> 5) & 0x1F);
}
constexpr uint8_t paramIdFieldOf(uint16_t id) {
    return (uint8_t)(id & 0x1F);
}

/*
 * Shared (engine-neutral) parameters: Arp/Fx and preset name.
 * A separate namespace so DX7/BYOS common pages never depend on Pfm3Param.
 */
enum class CommonBlock : uint8_t {
    Arp1 = 0,
    Arp2,
    ArpPattern,
    Effect1,
    Effect2,
    PresetName,
    // Reverb send into the global (mixer) reverb. Engine-neutral: it lives in
    // TimbreSharedParams, so every engine's preset carries one.
    Reverb,
    Count
};

// Context reserved for engine-neutral/shared (Arp/Fx) parameters. Engine
// editors use small values (0..N) for their own grouping, so 0xFF is free.
constexpr uint8_t CONTEXT_COMMON = 0xFF;

/* Protocol ordinals: engine params use 0..count-1, common params start here. */
constexpr uint16_t PFM3_COMMON_BASE = 1000;

enum class CommonParamId : uint16_t {};

constexpr CommonParamId COMMON_PARAM_NONE = (CommonParamId)PFM3_PARAM_NONE;

constexpr CommonParamId commonParam(CommonBlock block, uint8_t element, uint8_t field) {
    return (CommonParamId)paramIdMake((uint8_t)block, element, field);
}
constexpr uint8_t commonBlockOf(CommonParamId id) {
    return paramIdBlockOf((uint16_t)id);
}
constexpr uint8_t commonElementOf(CommonParamId id) {
    return paramIdElementOf((uint16_t)id);
}
constexpr uint8_t commonFieldOf(CommonParamId id) {
    return paramIdFieldOf((uint16_t)id);
}

enum ParameterDisplayType {
    DISPLAY_TYPE_NONE = 0,
    DISPLAY_TYPE_FLOAT,
    DISPLAY_TYPE_FLOAT_OSC_FREQUENCY,
    DISPLAY_TYPE_FLOAT_LFO_FREQUENCY,
    DISPLAY_TYPE_INT,
    DISPLAY_TYPE_STRINGS,
    DISPLAY_TYPE_STEP_SEQ_BPM,
    DISPLAY_TYPE_LFO_KSYN,
    DISPLAY_TYPE_SCALA_SCALE,
    // Float 0..1 shown as a percentage ("  50%").
    DISPLAY_TYPE_PERCENT
};

enum class ParamAccess : uint8_t { Float, U8, U16, Bitfield, Char, Custom };

enum class MidiTransform : uint8_t {
    Raw,
    Float100,
    Float127,
    Bipolar,
    ImTimes10,
    OscFrequency,
    MatrixMul,
    LfoFrequency,
    EnvAttack,
    EnvRelease,
    Percent,
    Linear8,
    Bipolar64,
    UnisonDetune,
    PlayMode,
    GlideSpeed
};

enum class CcKind : uint8_t { Engine, Shared, EnvAllAttackModulator, EnvAllAttackCarrier, EnvAllReleaseModulator, EnvAllReleaseCarrier };

struct CcEntry {
    uint8_t cc;
    CcKind kind;
    uint16_t id;
    MidiTransform transform;
};

enum class ParamStore : uint8_t { Engine = 0, Shared = 1 };

enum class ParamSource : uint8_t { Ui, Midi, PresetLoad, Internal };

struct ParamDesc {
    ParamAccess access;
    uint16_t fieldOffset;
    float min;
    float max;
    float step;         // 0 = raw (char / bitfield / step index), no quantization
    MidiTransform midi; // legacy v1 NRPN value transform
};

struct ParamUiDesc {
    const char* name;
    ParameterDisplayType displayType;
    float values;
    const char* const* valueNames;
    const unsigned char* valueOrder;
    const unsigned char* valueOrderReversed;
};

struct ParamFullDescription {
    ParamDesc desc;
    ParamUiDesc ui;
};

struct ParamBlock {
    uint16_t descBase;  // first descriptor for element 0, field 0
    uint16_t liveBase;  // byte offset of element 0 in the live store
    uint16_t flatBase;  // flat Pfm3Preset index for defaults, 0xFFFF if N/A
    uint8_t count;      // number of elements
    uint8_t fieldCount; // fields per element
    uint8_t liveStride; // bytes per element in the live store
    uint8_t flatStride; // flat indices per element
    uint8_t store;      // ParamStore
};

struct ParamRef {
    uint16_t id;
    uint8_t store;
    MidiTransform transform;
};

/*
 * Editor name/order tables. Declared here so the definitions in
 * CommonParamTable.cpp keep external linkage; the engine tables and the UI
 * both index them.
 */
extern const char* polyMonoNames[];
extern const char* envCurveNames[];
extern char builtinShapeNames[8][5];
extern const char* oscShapeNames[];
extern const unsigned char oscShapeNamesOrder[];
extern const unsigned char oscShapeNamesPosition[];
extern const char* oscTypeNames[];
extern const unsigned char oscTypeNamesOrder[];
extern const unsigned char oscTypeNamesPosition[];
extern const char* lofEnv2Loop[];
extern const char* lfoShapeNames[];
extern const char* midiNoteCurves[];
extern const char* clockName[];
extern const char* dirName[];
extern const char* divNames[];
extern const char* activeName[];
extern const char* patternName[];
extern const char* fxName[];
extern const char* fx2Name[];
extern const unsigned char filtersOrder[];
extern const unsigned char filtersPosition[];

/*
 * Rename a built-in oscillator shape (0..7). Exactly 4 characters; bytes
 * outside printable ASCII are replaced by '#'. Live until reboot. The shape
 * name tables are engine-neutral: the UI, the user-waveform storage and the
 * engines all index them.
 */
void setBuiltinShapeName(int index, const char name[4]);

/* Shared table */
const ParamBlock& commonBlock(CommonParamId id);
const ParamDesc& commonDesc(CommonParamId id);
const ParamFullDescription& commonFullDesc(CommonParamId id);
uint16_t commonDescIndex(CommonParamId id);
uint16_t commonOffset(CommonParamId id);
uint16_t commonFlatIndex(CommonParamId id);
uint16_t commonNrpn(CommonParamId id);

float commonGetParam(const TimbreSharedParams& shared, CommonParamId id);
void commonSetParam(TimbreSharedParams& shared, CommonParamId id, float value);

/* Protocol ordinal mapping over common blocks (contiguous from PFM3_COMMON_BASE). */
uint16_t commonParamCount();
uint16_t commonParamIndex(CommonParamId id);
CommonParamId commonParamByIndex(uint16_t index);
uint16_t commonParamOrdinal(CommonParamId id);
CommonParamId commonParamFromOrdinal(uint16_t ordinal);

CommonParamId commonFlatToParam(uint16_t flat);

/* Common half of the table initialization and validation. */
void commonInitTables();
bool commonValidateTables();
bool commonValidateDefaults(const TimbreSharedParams& shared, const float* flat);

/*
 * Legacy NRPN table, shared by both stores. The engine table binds its own
 * entries after commonInitTables().
 */
const ParamRef& pfm3NrpnToParam(uint16_t nrpn);
void paramNrpnClear();
void paramNrpnBind(uint16_t nrpn, uint16_t id, ParamStore store, MidiTransform transform);

#endif /* COMMON_PARAM_H_ */
