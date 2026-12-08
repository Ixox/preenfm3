/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef STREAM_STATS_H_
#define STREAM_STATS_H_

#include <stdint.h>

/*
 * Audio stream misses: frames the audio ISR asked for and the sample stream
 * window did not hold, i.e. audible holes in sample playback.
 *
 * The counter is firmware-wide (the diagnostic line is not engine-specific),
 * so an engine that streams samples increments it through this header. The
 * counter lives here rather than in the engine so the USB console can read it
 * whether or not that engine is part of the build.
 */
extern volatile uint32_t audioStreamMissCount;

uint32_t audioStreamMisses();
void audioStreamClearMisses();

#endif /* STREAM_STATS_H_ */