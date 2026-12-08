/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "stream_stats.h"

volatile uint32_t audioStreamMissCount = 0;

uint32_t audioStreamMisses() {
    return audioStreamMissCount;
}

void audioStreamClearMisses() {
    audioStreamMissCount = 0;
}