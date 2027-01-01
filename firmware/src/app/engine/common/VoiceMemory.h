/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef VOICE_MEMORY_H_
#define VOICE_MEMORY_H_

#include "Common.h"

/*
 * Memory of the voices, shared by the engines: a voice plays for one engine at a
 * time, so there is one slot per voice, as big as the largest engine of the build.
 *
 * bindVoice() must call takeVoiceMemory() before any other access. An engine must
 * not touch the slot of a voice that it has lost.
 */

// A multiple of 32 (cache line). Each engine checks its own size with a static_assert.
#if ENGINE_ENABLED_PFM3
#define VOICE_MEMORY_SIZE 1472
#elif ENGINE_ENABLED_DX7
#define VOICE_MEMORY_SIZE 1024
#elif ENGINE_ENABLED_PREENWAVE
#define VOICE_MEMORY_SIZE 544
#else
#define VOICE_MEMORY_SIZE 32
#endif

extern uint8_t voiceMemory_[MAX_NUMBER_OF_VOICES][VOICE_MEMORY_SIZE];

// Gives the slot to the engine. True when another engine had it: it is then filled
// with 0, and the engine must build its state in it.
bool takeVoiceMemory(int slot, SynthEngineType engine);

template <class State> inline State& voiceMemory(int slot) {
    static_assert(sizeof(State) <= VOICE_MEMORY_SIZE, "VOICE_MEMORY_SIZE is too small for this engine");
    return *reinterpret_cast<State*>(voiceMemory_[slot]);
}

#endif
