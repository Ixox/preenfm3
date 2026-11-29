/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "EditorTb303.h"
#include "Tb303Engine.h"
#include "engine/EngineDescriptor.h"

static Tb303Engine tb303Engines[NUMBER_OF_TIMBRES] __attribute__((section(".ram_d1")));

static SynthEngine* tb303EngineFor(int timbre) {
    return &tb303Engines[timbre];
}

static EditorTb303 editorTb303Instance;

static EditorEngine* tb303EditorFactory() {
    return &editorTb303Instance;
}

static const PresetMagicInfo tb303Magics[] = {
    {TB303_PRESET_MAGIC, SYNTH_ENGINE_TB303, "303"},
};

extern const EngineDescriptor tb303EngineDescriptor = {SYNTH_ENGINE_TB303, "303",   tb303Magics, 1,      tb303EngineFor, nullptr,
                                                       tb303EditorFactory, nullptr, nullptr,     nullptr};
