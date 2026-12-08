/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "Dx7SynthEngine.h"
#include "EditorDx7.h"
#include "engine/EngineDescriptor.h"

static SynthEngine* dx7EngineFor(int timbre) {
    static Dx7SynthEngine engines[NUMBER_OF_TIMBRES];
    return &engines[timbre];
}

static void dx7InitDsp() {
    Dx7SynthEngine::initGlobal();
}

static EditorDx7 editorDx7Instance;

static EditorEngine* dx7EditorFactory() {
    return &editorDx7Instance;
}

static const PresetMagicInfo dx7Magics[] = {
    {
        PRESET_DX7,
        SYNTH_ENGINE_DX7,
        "DX7"
    },
};

extern const EngineDescriptor dx7EngineDescriptor = {
    SYNTH_ENGINE_DX7,
    "DX7",
    dx7Magics,
    1,
    0,
    dx7EngineFor,
    dx7InitDsp,
    nullptr,
    dx7EditorFactory,
    nullptr
};