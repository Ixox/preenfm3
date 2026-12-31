/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "EditorPreenWave.h"
#include "PreenWaveEngine.h"
#include "PreenWaveTables.h"
#include "engine/EngineDescriptor.h"

static SynthEngine* preenWaveEngineFor(int timbre) {
    static PreenWaveEngine engines[NUMBER_OF_TIMBRES];
    return &engines[timbre];
}

static EditorPreenWave editorPreenWaveInstance;

static EditorEngine* preenWaveEditorFactory() {
    return &editorPreenWaveInstance;
}

static const PresetMagicInfo preenWaveMagics[] = {
    {
        PREENWAVE_PRESET_MAGIC,
        SYNTH_ENGINE_PREENWAVE,
    },
    {
        PREENWAVE_OLD_PRESET_MAGIC,
        SYNTH_ENGINE_PREENWAVE,
    },
};

extern const EngineDescriptor preenwaveEngineDescriptor = {
    SYNTH_ENGINE_PREENWAVE, "WAVE", preenWaveMagics, 2, 0, 0, preenWaveEngineFor, nullptr, preenWaveTablesTask,
    preenWaveEditorFactory, nullptr};
