/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef PFM3_PARAM_H_
#define PFM3_PARAM_H_

#include <stdint.h>

#include "CommonParam.h"

struct Pfm3TimbreParams;
struct TimbreSharedParams;

/*
 * Stable PFM3 parameter identity.
 * 16 bits: 5 bits block, 5 bits element, 5 bits field.
 * Bit 15 stays free, so 0xFFFF means "no parameter".
 *
 * The shared descriptor types and the engine-neutral common blocks live in
 * engine/common/CommonParam.h.
 */
enum class Pfm3Block : uint8_t {
    Engine1 = 0,
    Engine2,
    Mod,
    OscMix,
    Osc,
    EnvTime,
    EnvLevel,
    EnvCurve,
    Matrix,
    Performance,
    LfoOsc,
    LfoPhase,
    LfoEnv1,
    LfoEnv2,
    LfoSeq,
    MidiCurve,
    StepSeq,
    Count
};

// Opaque, type-safe 16-bit parameter id (no enumerators; see pfm3Param()).
enum class Pfm3Param : uint16_t {};

constexpr uint16_t pfm3ParamMake(Pfm3Block block, uint8_t element, uint8_t field) {
    return paramIdMake((uint8_t)block, element, field);
}
constexpr Pfm3Param pfm3Param(Pfm3Block block, uint8_t element, uint8_t field) {
    return (Pfm3Param)pfm3ParamMake(block, element, field);
}
constexpr uint8_t pfm3ParamBlockOf(Pfm3Param id) {
    return paramIdBlockOf((uint16_t)id);
}
constexpr uint8_t pfm3ParamElementOf(Pfm3Param id) {
    return paramIdElementOf((uint16_t)id);
}
constexpr uint8_t pfm3ParamFieldOf(Pfm3Param id) {
    return paramIdFieldOf((uint16_t)id);
}
constexpr Pfm3Param pfm3ParamWithBlock(Pfm3Param id, Pfm3Block block) {
    return (Pfm3Param)(((uint16_t)id & ~0x7C00u) | (((uint16_t)block & 0x1Fu) << 10));
}
constexpr Pfm3Param pfm3ParamWithElement(Pfm3Param id, uint8_t element) {
    return (Pfm3Param)(((uint16_t)id & ~0x03E0u) | ((element & 0x1Fu) << 5));
}
constexpr Pfm3Param pfm3ParamWithField(Pfm3Param id, uint8_t field) {
    return (Pfm3Param)(((uint16_t)id & ~0x001Fu) | (field & 0x1Fu));
}

/* Engine table */
const ParamBlock& pfm3Block(Pfm3Param id);
const ParamDesc& pfm3Desc(Pfm3Param id);
const ParamFullDescription& pfm3FullDesc(Pfm3Param id);
uint16_t pfm3DescIndex(Pfm3Param id);
uint16_t pfm3Offset(Pfm3Param id);
uint16_t pfm3FlatIndex(Pfm3Param id);
uint16_t pfm3Nrpn(Pfm3Param id);

/* Dense ordinal over engine blocks (0 .. count-1), independent of flat storage. */
uint16_t pfm3EngineParamCount();
uint16_t pfm3ParamOrdinal(Pfm3Param id);
Pfm3Param pfm3ParamFromOrdinal(uint16_t ordinal);

float pfm3GetParam(const Pfm3TimbreParams& params, Pfm3Param id);
void pfm3SetParam(Pfm3TimbreParams& params, Pfm3Param id, float value);

/* Tables and validation */
Pfm3Param pfm3FlatToParam(uint16_t flat);
const CcEntry* pfm3CcEntry(uint8_t cc);
float pfm3ApplyMidiTransform(MidiTransform transform, uint8_t value);
void pfm3InitTables();
bool pfm3ValidateTables();

bool pfm3ValidateDefaults(const Pfm3TimbreParams& params, const TimbreSharedParams& shared);

#endif
