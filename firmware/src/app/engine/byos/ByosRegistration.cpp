/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "ByosEngine.h"
#include "EditorByos.h"
#include "engine/EngineDescriptor.h"

static SynthEngine* byosEngineFor(int timbre) {
    static ByosEngine engines[NUMBER_OF_TIMBRES];
    return &engines[timbre];
}

static EditorByos editorByosInstance;

static EditorEngine* byosEditorFactory() {
    return &editorByosInstance;
}

static const PresetMagicInfo byosMagics[] = {
    {
        BYOS_PRESET_MAGIC,
        SYNTH_ENGINE_BYOS,
        "BYOS"
    },
};

extern const EngineDescriptor byosEngineDescriptor = {
    SYNTH_ENGINE_BYOS,
    "BYOS",
    byosMagics,
    1,
    0,
    byosEngineFor,
    nullptr,
    nullptr,
    byosEditorFactory,
    nullptr
};