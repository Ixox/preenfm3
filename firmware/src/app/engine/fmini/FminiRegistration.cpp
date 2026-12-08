/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "EditorFmini.h"
#include "FminiEngine.h"
#include "engine/EngineDescriptor.h"

static FminiEngine fminiEngines[NUMBER_OF_TIMBRES] __attribute__((section(".ram_d1")));

static SynthEngine* fminiEngineFor(int timbre) {
    return &fminiEngines[timbre];
}

static EditorFmini editorFminiInstance;

static EditorEngine* fminiEditorFactory() {
    return &editorFminiInstance;
}

static const PresetMagicInfo fminiMagics[] = {
    {
        FMINI_PRESET_MAGIC,
        SYNTH_ENGINE_FMINI,
        "FMN"
    },
};

extern const EngineDescriptor fminiEngineDescriptor = {
    SYNTH_ENGINE_FMINI,
    "FMini",
    fminiMagics,
    1,
    0,
    fminiEngineFor,
    nullptr,
    nullptr,
    fminiEditorFactory,
    nullptr
};