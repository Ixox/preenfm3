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
class Storage;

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
    // Voice pool shared by every timbre using this engine, or 0 when the engine
    // has none. When non-zero, Synth re-resolves the stored per-timbre counts
    // after any of them changes.
    uint8_t sharedVoicePool;
    // Maximum number of timbres that may select this engine at once. 0 = no
    // limit. An engine with a single runtime (one core, one shared FX bus) must
    // be capped at 1: a second timbre would take the core and silence the first.
    uint8_t maxInstances;
    SynthEngine* (*engineFor)(int timbre);
    // One-time DSP table initialization, before any engine/voice init.
    void (*initDsp)();
    // Engine-wide main-loop service: called once per main loop pass, whatever
    // the timbres have selected. Not to be confused with
    // SynthEngine::mainLoopTask(), which is per timbre.
    void (*mainLoop)();
    EditorEngine* (*editor)();
    // One-time load of the engine-owned SD data (user tables, samples), after
    // Storage is initialized and before the first note.
    void (*bootLoad)(Storage*);
};

#endif /* ENGINE_DESCRIPTOR_H_ */