/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "EditorPreenSamp.h"
#include "PreenSampEngine.h"
#include "engine/EngineDescriptor.h"

static SynthEngine* preensampEngineFor(int timbre) {
    static PreenSampEngine engines[NUMBER_OF_TIMBRES];
    return &engines[timbre];
}

static EditorPreenSamp editorPreenSampInstance;

static EditorEngine* preensampEditorFactory() {
    return &editorPreenSampInstance;
}

static const PresetMagicInfo sampMagics[] = {
    {PREENSAMP_PRESET_MAGIC, SYNTH_ENGINE_PREENSAMP, "PSMP"},
};

extern const EngineDescriptor preensampEngineDescriptor = {SYNTH_ENGINE_PREENSAMP, "PSAM", sampMagics, 1, preensampEngineFor, nullptr,
                                                           preensampEditorFactory, nullptr, nullptr, nullptr};
