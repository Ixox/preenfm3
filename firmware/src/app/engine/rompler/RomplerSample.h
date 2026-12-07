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
//  - a resident preload window holds PRELOAD_FRAMES frames starting at the
//    sample's start pointer (instant note-on, never overwritten by refills),
//    shared by all voices. It is reloaded when the start pointer settles;
//  - each voice has its own double buffer of two HALF-sized halves, refilled by
//    the main loop while the audio ISR reads the other half.
#define ROMPLER_MAX_VOICES     4
#define ROMPLER_PRELOAD_FRAMES 2048 // 4 KiB (shared)
#define ROMPLER_STREAM_HALF    2048 // 4 KiB per half, per voice (8 KiB/voice)

// Waveform overview (min/max per column). Matches the oscillo width.
#define ROMPLER_OVERVIEW_COLS 160

// Max bytes read from SD per main-loop iteration across all voices, so one
// refill call cannot stall the UI. Larger than the old 512-frame cap so a
// high-pitched voice (fast read head) can be refilled ahead of demand.
#define ROMPLER_FILL_BUDGET_BYTES 8192

// Delay after the last start-pointer edit before the preload window reloads.
#define ROMPLER_PRELOAD_DEBOUNCE_MS 300

// Per-voice streaming state: each playing voice has its own read position and
// double buffer so chords at different pitches diverge independently.
struct RomplerVoiceState {
    // Absolute frame index held by each half and how many frames are valid.
    uint32_t halfStart[2];
    uint16_t halfValid[2];
    // Absolute frame the audio ISR is currently reading (set by the engine).
    volatile uint32_t playFrame;
    // Half currently being filled by the main loop (-1 = idle).
    int8_t fillHalf;
    bool active;
    // Play head jumped (start/end edit, restart): the stream window is being
    // re-anchored. Pressure is not measured until the needed half is filled,
    // so a deliberate seek does not read as starvation.
    volatile bool seekPending;
};

struct RomplerSample {
    int16_t* preload;      // resident window (in .ram_d1)
    uint32_t preloadStart; // absolute frame of preload[0]
    uint32_t preloadFrames;
    int16_t* stream; // ROMPLER_MAX_VOICES * 2 * ROMPLER_STREAM_HALF (in .ram_d1)

    uint32_t frames; // total frames in the file
    uint32_t sampleRate;
    uint8_t channels;
    uint8_t bitsPerSample;
    uint32_t dataOffset; // file offset of the sample data
    bool loaded;
    bool streaming; // true when data exists beyond the preload window

    // Preload window reload (start pointer changed, debounced). Main loop only.
    bool preloadDirty;
    uint32_t preloadChangeMs;
    uint32_t pendingStart; // absolute frame requested for the new window

    // Shared file cursor (one FIL handle, main loop only).
    uint32_t fileFramePos; // absolute frame of the file cursor
    bool fileOpen;

    // Per-voice streaming state.
    RomplerVoiceState voice[ROMPLER_MAX_VOICES];

    // Peak stream pressure (%) since the last reset. 0 = free, 100 = underrun.
    // Written from the audio ISR, read/reset from slowTick().
    volatile uint8_t pressureMaxPercent;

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

// --- Per-voice streaming context ---
// Claim a free voice context. Returns its index (0..ROMPLER_MAX_VOICES-1) or
// -1 if all are busy. Main loop only.
int romplerVoiceAcquire();

// Release a voice context (its double buffer becomes reusable).
void romplerVoiceRelease(int v);

// Prepare a voice context to play from absolute frame `startFrame`.
void romplerVoiceReset(int v, uint32_t startFrame);

// Request a preload-window reload starting at absolute `startFrame` (debounced;
// no SD access here). Main loop / param-change context only.
void romplerMarkPreloadDirty(uint32_t startFrame, uint32_t nowMs);

// Main-loop maintenance: once the debounce elapses, reload the preload window
// from `pendingStart`. Returns true when a reload just completed and provides
// the newly applied absolute start frame in `appliedStart` (else false).
bool romplerMaintenanceTask(uint32_t nowMs, uint32_t& appliedStart);

// Main-loop streaming step: refill the inactive half of every active voice.
// Never blocks on audio.
void romplerStreamTask();

// Absolute frame index -> mono int16 for voice `v` (from preload or its stream
// buffer). Returns false if the frame is not currently buffered (underrun).
bool romplerReadFrame(int v, uint32_t frame, int16_t& out);

// Called once per audio block per voice (ISR) to update the pressure peak.
void romplerObserveHead(int v, uint32_t head);

// Peak stream pressure (0..100) since the last romplerPressureReset().
int romplerPressurePeak();

// Clear the pressure peak (called from slowTick after it is displayed).
void romplerPressureReset();

// Last load result for diagnostics: 0 = OK, >0 = failure stage, <0 = -FRESULT.
int romplerLastLoadError();

// --- Sample browser (0:/samples) ---
#define ROMPLER_MAX_FILES 32
// Folder name relative to the volume root, as used by notifyFileChanged().
#define ROMPLER_SAMPLE_FOLDER "samples"

// (Re)scan 0:/samples for .wav files. Returns the number of files found.
// Main loop only (uses FatFs).
int romplerScanSamples();

// Mark the cached file list stale so the next romplerSampleCount() rescans.
// No SD access, so it is safe to call from the console (main loop).
void romplerInvalidateSamples();

// Number of files found by the last scan (0 if never scanned).
int romplerSampleCount();

// Name of file `index` (without path), or "" when out of range.
const char* romplerSampleName(int index);

// Index of the currently loaded file (-1 if none).
int romplerCurrentSample();

// Load file `index` from the scanned list. Main loop only.
bool romplerLoadSample(int index);

// True if the loaded sample's path matches `relPath` (relative to the volume
// root, e.g. "samples/kick.wav"). Main loop only.
bool romplerLoadedPathIs(const char* relPath);

// Reload the currently loaded sample from disk (re-reads header + buffers).
// Main loop only.
bool romplerReloadCurrent();

// Unload the current sample (engine goes silent, browser shows "-----").
void romplerClearCurrent();

// Bumped on every successful load and on clear, so the UI can refresh.
uint16_t romplerLoadGeneration();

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
