/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef ROMPLER_SAMPLE_H_
#define ROMPLER_SAMPLE_H_

#include <stdint.h>

// Phase 3 streaming layout:
//  - a resident preload cache holds the first PRELOAD_FRAMES frames (instant
//    note-on / loop start, never overwritten by refills);
//  - a double buffer of two HALF-sized halves holds the rest, refilled by the
//    main loop while the audio ISR reads the other half.
#define ROMPLER_PRELOAD_FRAMES 8192 // 16 KiB
#define ROMPLER_STREAM_HALF    4096 // 8 KiB per half (16 KiB total)

// Waveform overview (min/max per column). Matches the oscillo width.
#define ROMPLER_OVERVIEW_COLS 160

struct RomplerSample {
    int16_t* preload; // resident first frames (in .ram_d1)
    uint32_t preloadFrames;
    int16_t* stream; // 2 * ROMPLER_STREAM_HALF ring halves (in .ram_d1)

    uint32_t frames; // total frames in the file
    uint32_t sampleRate;
    uint8_t channels;
    uint8_t bitsPerSample;
    uint32_t dataOffset; // file offset of the sample data
    bool loaded;
    bool streaming; // true when frames > preloadFrames

    // --- Streaming state (double buffer) ---
    // Absolute frame index held by each half and how many frames are valid.
    uint32_t halfStart[2];
    uint16_t halfValid[2];
    // Absolute frame the audio ISR is currently reading (set by the engine).
    volatile uint32_t playFrame;
    // Half currently being filled by the main loop (-1 = idle).
    int8_t fillHalf;
    uint32_t fileFramePos; // absolute frame of the file cursor
    bool fileOpen;

    // --- Waveform overview (built lazily, in columns) ---
    int8_t overviewMin[ROMPLER_OVERVIEW_COLS];
    int8_t overviewMax[ROMPLER_OVERVIEW_COLS];
    int8_t overviewPeak;     // largest |min|/|max| over all columns (for normalization)
    int16_t overviewNextCol; // next column to build; == COLS when done
    bool overviewValid;      // fully built for the current sample
};

// Shared, single instance (one streaming voice).
RomplerSample& romplerSample();

// Parse a RIFF/WAVE file and load/prime it. MUST be called from the main loop
// (uses FatFs). Returns false on error.
bool romplerLoadWav(const char* path);

// Release the current sample (engine falls back to its built-in sine).
void romplerClearSample();

// Main-loop streaming step: refill the inactive half. Never blocks on audio.
void romplerStreamTask();

// Absolute frame index -> mono int16 (from preload or stream buffer).
// Returns false if the frame is not currently buffered (underrun).
bool romplerReadFrame(uint32_t frame, int16_t& out);

// Last load result for diagnostics: 0 = OK, >0 = failure stage, <0 = -FRESULT.
int romplerLastLoadError();

// --- Sample browser (0:/samples) ---
#define ROMPLER_MAX_FILES 32

// (Re)scan 0:/samples for .wav files. Returns the number of files found.
// Main loop only (uses FatFs).
int romplerScanSamples();

// Number of files found by the last scan (0 if never scanned).
int romplerSampleCount();

// Name of file `index` (without path), or "" when out of range.
const char* romplerSampleName(int index);

// Index of the currently loaded file (-1 if none).
int romplerCurrentSample();

// Load file `index` from the scanned list. Main loop only.
bool romplerLoadSample(int index);

// --- Waveform overview (lazy) ---
// Reset the overview to "not built" (done at load).
void romplerOverviewReset();

// Build a few columns of the overview (call from the main loop). Returns true
// once the overview is complete. Cheap per call; no full-file pass.
bool romplerOverviewTask();

// True once the whole overview is available.
bool romplerOverviewValid();

// Column value (-128..127) for min/max; only valid after romplerOverviewValid().
int8_t romplerOverviewMin(int col);
int8_t romplerOverviewMax(int col);
// Peak magnitude over all columns (1..128); use to normalize the display.
int8_t romplerOverviewPeak();

#endif
