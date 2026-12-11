/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "EditorJp8000.h"
#include "Jp8000Engine.h"
#include "engine/EngineDescriptor.h"

static SynthEngine* jp8000EngineFor(int timbre) {
    static Jp8000Engine engines[NUMBER_OF_TIMBRES];
    return &engines[timbre];
}

static EditorJp8000 editorJp8000Instance;

static EditorEngine* jp8000EditorFactory() {
    return &editorJp8000Instance;
}

static const PresetMagicInfo jp8000Magics[] = {
    {
        JP8000_PRESET_MAGIC,
        SYNTH_ENGINE_JT8000,
    },
};

extern const EngineDescriptor jt8000EngineDescriptor = {
    SYNTH_ENGINE_JT8000,
    "JP8K",
    jp8000Magics,
    1,
    0,
    1,
    jp8000EngineFor,
    nullptr,
    nullptr,
    jp8000EditorFactory,
    nullptr
};
