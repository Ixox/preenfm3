/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "EditorPfm3.h"
#include "Pfm3Param.h"
#include "Preenfm3Engine.h"
#include "engine/EngineDescriptor.h"

static SynthEngine* pfm3EngineFor(int timbre) {
    static Preenfm3Engine engines[NUMBER_OF_TIMBRES];
    return &engines[timbre];
}

static EditorPfm3 editorPfm3Instance;

static EditorEngine* pfm3EditorFactory() {
    return &editorPfm3Instance;
}

static const PresetMagicInfo pfm3Magics[] = {
    {
        PRESET_VERSION1,
        SYNTH_ENGINE_PFM3,
        "preenfm3"
    },
    {
        PRESET_VERSION2,
        SYNTH_ENGINE_PFM3,
        "preenfm3"
    },
};

extern const EngineDescriptor pfm3EngineDescriptor = {
    SYNTH_ENGINE_PFM3,
    "PFM3",
    pfm3Magics,
    2,
    0,
    pfm3EngineFor,
    pfm3InitTables,
    nullptr,
    pfm3EditorFactory
};