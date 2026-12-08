/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "Pfm3Param.h"
#include "Preenfm3Engine.h"

/*
 * USB console adapter: exposes the existing PFM3 parameter table through the
 * engine-neutral SynthEngine console interface. The ordinal space is the PFM3
 * dense engine ordinal (0..244), unchanged from the pre-registry protocol.
 */

uint16_t Preenfm3Engine::consoleParamCount() const {
    return pfm3EngineParamCount();
}

bool Preenfm3Engine::consoleParamDesc(uint16_t index, ConsoleParamDesc& out) const {
    pfm3InitTables();
    Pfm3Param id = pfm3ParamFromOrdinal(index);
    if ((uint16_t)id == PFM3_PARAM_NONE) {
        return false;
    }
    const ParamDesc& desc = pfm3Desc(id);
    out.id = (uint16_t)id;
    out.context = 0;
    out.access = desc.step > 0.0f ? (uint8_t)ConsoleParamAccess::FloatGrid : (uint8_t)ConsoleParamAccess::Raw;
    // Parameters with no flat preset slot (StepSeq) cannot be written through
    // the preset and stay read-only, as before.
    out.flags = pfm3FlatIndex(id) == 0xFFFF ? (uint8_t)CONSOLE_PARAM_READ_ONLY : (uint8_t)0;
    out.min = desc.min;
    out.max = desc.max;
    out.increment = desc.step;
    return true;
}

float Preenfm3Engine::consoleParamValue(uint16_t index) const {
    pfm3InitTables();
    Pfm3Param id = pfm3ParamFromOrdinal(index);
    if ((uint16_t)id == PFM3_PARAM_NONE) {
        return 0.0f;
    }
    return pfm3GetParam(pfm3Params(), id);
}

const char* Preenfm3Engine::consoleParamName(uint16_t index) const {
    pfm3InitTables();
    Pfm3Param id = pfm3ParamFromOrdinal(index);
    if ((uint16_t)id == PFM3_PARAM_NONE) {
        return nullptr;
    }
    return pfm3FullDesc(id).ui.name;
}

uint16_t Preenfm3Engine::consoleParamIndex(uint16_t id, uint8_t context) const {
    // Reached from the audio ISR: no lazy table init here. The tables are
    // initialized at boot by the descriptor's initDsp hook.
    if (context != 0) {
        return 0xFFFF;
    }
    return pfm3ParamOrdinal((Pfm3Param)id);
}

bool Preenfm3Engine::consoleParamSet(uint16_t index, float value) {
    pfm3InitTables();
    Pfm3Param id = pfm3ParamFromOrdinal(index);
    if ((uint16_t)id == PFM3_PARAM_NONE) {
        return false;
    }
    return setPfm3ValueFromExternal((uint16_t)id, value);
}

bool Preenfm3Engine::consoleCommonParamSet(uint16_t id, float value) {
    CommonParamId cid = (CommonParamId)id;
    if (commonBlockOf(cid) == (uint8_t)CommonBlock::PresetName) {
        return applyPresetNameChar(commonFieldOf(cid), value);
    }
    return applyCommonParam(cid, value);
}