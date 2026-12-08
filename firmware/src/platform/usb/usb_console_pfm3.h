/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef USB_CONSOLE_PFM3_H_
#define USB_CONSOLE_PFM3_H_

#include <stdint.h>

/*
 * PFM3 user tables for the USB console: user waveforms (targets 21..26), user
 * envelope curves (31..34) and the builtin oscillator shapes (41..46).
 *
 * The console parses and streams the targets itself; only the table access is
 * engine-specific. Implemented in usb_console_pfm3.cpp, which is empty when
 * PFM3 is not in the build: every call then reports "not available" and the
 * console answers with its usual target error.
 */

// Number of samples of `target`, or false when the target is not a PFM3 table.
bool pfm3DumpSize(uint32_t target, uint16_t* count);
// Sample `ordinal` of `target`.
bool pfm3DumpSample(uint32_t target, uint16_t ordinal, float* value);
// Write sample `ordinal` of `target` (live table for the builtin shapes).
bool pfm3PushSample(uint32_t target, uint16_t ordinal, float value);
// Commit a pushed table: names it and resizes the wave table it feeds.
bool pfm3PushFinalize(uint32_t target, const char name[4], uint16_t count);
// Save a user table to the SD card.
bool pfm3Save(uint32_t target);

#endif /* USB_CONSOLE_PFM3_H_ */
