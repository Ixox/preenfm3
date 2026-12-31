/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef PRESET_NAMES_H_
#define PRESET_NAMES_H_

#include <stdint.h>

// Names of two words, such as "Velvet Fog".
#define PRESET_NAME_COUNT 4096

// Writes the name `number`, 12 characters at most and a 0. Two numbers that
// follow each other give two different words, and all the names come once in
// PRESET_NAME_COUNT numbers.
void presetNameOf(uint32_t number, char name[13]);

#endif
