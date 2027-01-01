/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "Drum909Engine.h"
#include "EditorDrum909.h"
#include "engine/EngineDescriptor.h"

static SynthEngine* drum909EngineFor(int timbre) {
    static Drum909Engine engines[NUMBER_OF_TIMBRES];
    return &engines[timbre];
}

static EditorDrum909 editorDrum909Instance;

static EditorEngine* drum909EditorFactory() {
    return &editorDrum909Instance;
}

static const PresetMagicInfo drum909Magics[] = {
    {
        DRUM909_PRESET_MAGIC_V2,
        SYNTH_ENGINE_DRUM909,
    },
    {
        DRUM909_PRESET_MAGIC,
        SYNTH_ENGINE_DRUM909,
    },
};

extern const EngineDescriptor drum909EngineDescriptor = {
    SYNTH_ENGINE_DRUM909,
    "R909",
    drum909Magics,
    2,
    0,
    DRUM909_KITS,
    drum909EngineFor,
    nullptr,
    nullptr,
    drum909EditorFactory,
    nullptr
};