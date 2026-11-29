/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef ENGINE_DESCRIPTOR_H_
#define ENGINE_DESCRIPTOR_H_

#include "Common.h"
#include "PersistenceMagic.h"

class SynthEngine;
class EditorEngine;

struct EngineUiHooks;
struct EngineStorageHooks;
struct EngineConsoleHooks;

/*
 * Everything the firmware needs to know about one engine. The table built from
 * EngineList.def is the single runtime registry; an engine is present in the
 * build if and only if its descriptor is in that table.
 */
struct EngineDescriptor {
    SynthEngineType type;
    const char* displayName;
    const PresetMagicInfo* magics;
    uint8_t magicCount;
    SynthEngine* (*engineFor)(int timbre);
    void (*initDsp)();
    EditorEngine* (*editor)();
    const EngineUiHooks* ui;
    const EngineStorageHooks* storage;
    const EngineConsoleHooks* console;
};

#endif /* ENGINE_DESCRIPTOR_H_ */
