/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "EditorRompler.h"
#include "RomplerEngine.h"
#include "engine/EngineDescriptor.h"

static SynthEngine* romplerEngineFor(int timbre) {
    static RomplerEngine engines[NUMBER_OF_TIMBRES];
    return &engines[timbre];
}

static EditorRompler editorRomplerInstance;

static EditorEngine* romplerEditorFactory() {
    return &editorRomplerInstance;
}

static const PresetMagicInfo romplerMagics[] = {
    {ROMPLER_PRESET_MAGIC_V2, SYNTH_ENGINE_ROMP, "ROMQ"},
    {ROMPLER_PRESET_MAGIC, SYNTH_ENGINE_ROMP, "ROMP"},
};

extern const EngineDescriptor romplerEngineDescriptor = {SYNTH_ENGINE_ROMP,     "ROMP",   romplerMagics, 2,      romplerEngineFor, nullptr,
                                                         romplerEditorFactory, nullptr, nullptr,       nullptr};
