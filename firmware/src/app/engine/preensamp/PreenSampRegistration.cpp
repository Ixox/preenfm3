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
#include "PreenSampRecorder.h"
#include "PreenSampSample.h"
#include "engine/EngineDescriptor.h"

static SynthEngine* preensampEngineFor(int timbre) {
    static PreenSampEngine engines[NUMBER_OF_TIMBRES];
    return &engines[timbre];
}

// Engine-wide main-loop service: one recording state machine and one streaming
// pass over the shared voice pool, so it runs once per loop, not per timbre.
static void preensampMainLoop() {
    sampRecorderTask();
    sampGlobalTask();
}

// Boot-time: register the USB input tap ring, which lives in this engine's
// folder. With PreenSamp out of the build the ring is not linked at all.
static void preensampInitDsp() {
    sampRecorderInit();
}

static EditorPreenSamp editorPreenSampInstance;

static EditorEngine* preensampEditorFactory() {
    return &editorPreenSampInstance;
}

static const PresetMagicInfo sampMagics[] = {
    {
        PREENSAMP_PRESET_MAGIC,
        SYNTH_ENGINE_PREENSAMP,
    },
};

extern const EngineDescriptor preensampEngineDescriptor = {
    SYNTH_ENGINE_PREENSAMP,
    "SAMP",
    sampMagics,
    1,
    PREENSAMP_MAX_VOICES,
    PREENSAMP_MAX_VOICES,
    preensampEngineFor,
    preensampInitDsp,
    preensampMainLoop,
    preensampEditorFactory,
    nullptr
};