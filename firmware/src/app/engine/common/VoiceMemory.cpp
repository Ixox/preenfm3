/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "VoiceMemory.h"

#include <string.h>

uint8_t voiceMemory_[MAX_NUMBER_OF_VOICES][VOICE_MEMORY_SIZE] __attribute__((section(".ram_d1"), aligned(32)));

// SynthEngineType + 1 of the content, 0 = none.
static uint8_t contents_[MAX_NUMBER_OF_VOICES];

bool takeVoiceMemory(int slot, SynthEngineType engine) {
    const uint8_t content = (uint8_t)engine + 1;
    if (contents_[slot] == content) {
        return false;
    }
    contents_[slot] = content;
    memset(voiceMemory_[slot], 0, VOICE_MEMORY_SIZE);
    return true;
}
