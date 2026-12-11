/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef PERSISTENCE_MAGIC_H_
#define PERSISTENCE_MAGIC_H_

#include <stdint.h>

#ifdef __cplusplus
#include "Common.h"
#endif

// Magic numbers stored at the end of each 1024-byte preset/mixer slot.
// New engine magics must be printable ASCII 4CCs: the hex digits spell the
// code (0x42594F53 = "BYOS"), even though the value is stored little-endian.
enum PRESET_VERSION {
    PRESET_VERSION1 = 0,
    PRESET_VERSION2 = 292928062, // random 32 bits number for the first preenfm3
    PRESET_DX7 = 1297303090,     // random 32 bits number for DX7 presets
};

#define PRESET_CURRENT_VERSION PRESET_VERSION1

#ifdef __cplusplus
// A magic number only identifies which engine wrote a preset slot; the name
// shown in the UI always comes from EngineDescriptor::displayName.
struct PresetMagicInfo {
    uint32_t magic;
    SynthEngineType engine;
};

// Implemented in SynthEngineFactory.cpp from the engine descriptor table.
int presetMagicCount();
const PresetMagicInfo& presetMagicAt(int index);
const PresetMagicInfo* presetMagicInfo(uint32_t magic);
const char* presetEngineName(uint32_t magic);
#endif

#endif /* PERSISTENCE_MAGIC_H_ */
