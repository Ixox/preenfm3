/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef SYNTH_ENGINE_FACTORY_H_
#define SYNTH_ENGINE_FACTORY_H_

#include "Common.h"

class Timbre;
class SynthState;
class SynthEngine;
class Preenfm3Engine;
class Storage;
struct EngineDescriptor;
enum class FileChangeType : uint8_t;

/*
 * Runtime engine registry. The descriptor table is generated from
 * EngineList.def, so an engine exists in the build only when it is listed there.
 * Engine instances live in their engine folder, not here.
 */
class SynthEngineFactory {
public:
    static int count();
    static const EngineDescriptor* at(int index);
    static bool isEnabled(SynthEngineType type);
    static int indexOf(SynthEngineType type); // -1 when not built
    // Engine used when a timbre has no valid engine: the first entry of
    // EngineList.def (SYNTH_ENGINE_INVALID when the list is empty).
    static SynthEngineType defaultType();

    // One-time DSP table initialization, before any engine/voice init.
    static void initDsp();
    // One-time load of the engine-owned SD data, once Storage is ready.
    static void bootLoad(Storage* storage);
    // Engine-wide main-loop service, called once per main loop pass. Engines
    // that need slow global work (sample streaming, USB recording) register a
    // hook here; per-timbre work stays in SynthEngine::mainLoopTask().
    static void mainLoop();
    static void init(Timbre* timbre, SynthState* synthState);
    static SynthEngine* get(SynthEngineType type, int timbreNumber);
    static Preenfm3Engine* getPfm3(int timbreNumber);
    static const char* getEngineDisplayName(SynthEngineType type);
    // Maximum number of timbres that may select this engine at once,
    // 0 = no limit.
    static int maxInstances(SynthEngineType type);
    // Map a preset/mixer storage magic to its engine, or INVALID if unknown.
    static SynthEngineType engineTypeForStorageMagic(uint32_t magic);
    static SynthEngine* getForStorageMagic(uint32_t magic, int timbreNumber);

    // Notify every engine instance that a file changed on the SD card.
    // `path` is relative to the volume root, e.g. "samples/kick.wav".
    static void notifyFileChanged(FileChangeType type, const char* path);
};

#endif
