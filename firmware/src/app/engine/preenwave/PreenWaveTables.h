/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef PREENWAVE_TABLES_H_
#define PREENWAVE_TABLES_H_

#include <stdint.h>

#include "PreenWaveParams.h"

/*
 * The wavetables: 8 in flash, and the .wav files of the user. With PREENWAVE_LITE
 * (small and prod firmwares): 2 in flash, and one file in RAM instead of 2.
 *
 * A file has frames of 2048 samples, the format of Serum. It is converted to the
 * layout of the factory tables in one of the places in RAM. The places are
 * shared by all the instruments: a file used twice is loaded once.
 */
#define PW_TABLE_DIR   "0:/pfm3/wavetbl"
#define PW_MAX_FILES   64
#ifdef PREENWAVE_LITE
#define PW_USER_TABLES 1
#else
#define PW_USER_TABLES 2
#endif

// Copies the names of the .wav files, without extension. Main loop only.
int preenWaveScanFiles();
int preenWaveFileCount();
const char* preenWaveFileName(int index);

// The tables of this firmware: the first ones of PW_FACTORY_TABLES.
int preenWaveFactoryCount();
// The first table instead of one that is not in this firmware.
const int16_t* preenWaveFactoryTable(int table);
// Its level of 256 harmonics, for the low notes, or nullptr.
const int16_t* preenWaveFactoryLowTable(int table);

// PW_FILE_READY with the table, PW_FILE_MISSING, PW_FILE_NO_ROOM, or
// PW_FILE_LOADING when it is not known yet.
PreenWaveFileState preenWaveFindFile(const char* name, const int16_t** table);

// Loads what the instruments need. Main loop only.
void preenWaveTablesTask();

#endif
