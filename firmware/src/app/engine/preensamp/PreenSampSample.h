/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef PREENSAMP_SAMPLE_H_
#define PREENSAMP_SAMPLE_H_

#include <stdint.h>

#include "Common.h" // NUMBER_OF_TIMBRES

// Phase 3 streaming layout:
//  - a resident preload window holds PRELOAD_FRAMES frames starting at the
//    sample's start pointer (instant note-on, never overwritten by refills),
//    shared by all voices. It is reloaded when the start pointer settles;
//  - each voice has its own double buffer of two HALF-sized halves, refilled by
//    the main loop while the audio ISR reads the other half.
#define PREENSAMP_PRELOAD_FRAMES 2048 // 4 KiB (shared)
#define PREENSAMP_STREAM_HALF    2048 // 4 KiB per half, per voice (8 KiB/voice)

// Waveform overview (min/max per column). Matches the oscillo width.
#define PREENSAMP_OVERVIEW_COLS 160

// Max bytes read from SD per main-loop iteration across all voices, so one
// refill call cannot stall the UI. Larger than the old 512-frame cap so a
// high-pitched voice (fast read head) can be refilled ahead of demand.
#define PREENSAMP_FILL_BUDGET_BYTES 8192

// Delay after the last start-pointer edit before the preload window reloads.
#define PREENSAMP_PRELOAD_DEBOUNCE_MS 300

// Per-voice streaming state: each playing voice has its own read position and
// double buffer so chords at different pitches diverge independently.
struct PreenSampVoiceState {
    // Absolute frame index held by each half and how many frames are valid.
    uint32_t halfStart[2];
    uint16_t halfValid[2];
    // Absolute frame the audio ISR is currently reading (set by the engine).
    volatile uint32_t playFrame;
    // Last frame a one-shot will ever play: `end` plus the release tail, clipped
    // to the file. The streamer must not read past it. 0 = not known yet.
    uint32_t tailEnd;
    // Half currently being filled by the main loop (-1 = idle).
    int8_t fillHalf;
    bool active;
    // Play head jumped (start/end edit, restart): the stream window is being
    // re-anchored. Pressure is not measured until the needed half is filled,
    // so a deliberate seek does not read as starvation.
    volatile bool seekPending;
    // Loop region and mode, published by the engine. The refill treats the loop
    // as a working set: the next 2*H frames in *travel order* are what must be
    // resident, and a buffer is only reassigned when it holds none of them.
    volatile uint32_t loopStart;
    volatile uint32_t loopEnd;
    volatile bool loopActive; // forward loop is on
    // Which sample this slot plays. The pool is shared by every PreenSamp
    // timbre, so a slot must know whose preload window and data it reads.
    uint8_t sample;
};

struct PreenSampSample {
    uint8_t index;         // 0..PREENSAMP_MAX_SAMPLES-1 (which timbre)
    int16_t* preload;      // resident window (in .ram_d2)
    uint32_t preloadStart; // absolute frame of preload[0]
    uint32_t preloadFrames;
    int16_t* stream; // PREENSAMP_MAX_VOICES * 2 * PREENSAMP_STREAM_HALF (in .ram_d2)

    uint32_t frames; // total frames in the file
    uint32_t sampleRate;
    uint8_t channels;
    uint8_t bitsPerSample;
    uint32_t dataOffset; // file offset of the sample data
    bool loaded;
    bool streaming; // true when data exists beyond the preload window
    bool fromFlash; // data comes from the built-in default sample, not a file

    // Preload window reload (start pointer changed, debounced). Main loop only.
    bool preloadDirty;
    uint32_t preloadChangeMs;
    uint32_t pendingStart; // absolute frame requested for the new window

    // Shared file cursor (one FIL handle, main loop only).
    uint32_t fileFramePos; // absolute frame of the file cursor
    bool fileOpen;

    // --- Waveform overview (built lazily, in columns) ---
    // Full 16-bit resolution: 8-bit was fine at 1.0x (the file peak uses the
    // whole range) but a zoomed-in window is normalised by its own, much
    // smaller peak, which turned the trace into a handful of steps.
    int16_t overviewMin[PREENSAMP_OVERVIEW_COLS];
    int16_t overviewMax[PREENSAMP_OVERVIEW_COLS];
    uint32_t overviewStart;  // first frame covered by the overview
    uint32_t overviewFrames; // frames covered by the overview (view window)
    int16_t overviewPeak;    // largest |min|/|max| over all columns (for normalization)
    int16_t overviewNextCol; // next column to build; == COLS when done
    bool overviewValid;      // fully built for the current sample
};

// One instance per timbre. The stream voice pool itself is shared: it lives
// outside this struct, so a timbre's sample state costs only its preload window
// and bookkeeping.
#define PREENSAMP_MAX_SAMPLES NUMBER_OF_TIMBRES

PreenSampSample& sampData(int sample);

// --- Sampler mode ---
// While sampler mode is active the engine is silent (note-on ignored,
// voices released, streaming stopped) and the first 8 KiB of the voice stream
// area are lent to the recorder as staging. Main loop only.
bool sampEnterSamplerMode();
void sampExitSamplerMode();
bool sampInSamplerMode();
// Borrowed staging (2 * PREENSAMP_SAMPLER_STAGING int16), null when not in
// sampler mode.
int16_t* sampStaging();
// Samples the recorder may use for each half of the staging area.
#define PREENSAMP_SAMPLER_STAGING 2048

// Parse a RIFF/WAVE file and load/prime it. MUST be called from the main loop
// (uses FatFs). Returns false on error.
bool sampLoadWav(int sample, const char* path);

// Load the built-in mu-law sample compiled into the firmware. No FatFs access,
// so it is safe from PreenSampEngine::init() before the SD card is mounted.
bool sampLoadDefault(int sample);

// Release the current sample: the engine is silent until a new one is loaded.
void sampClearSample(int sample);

// --- Per-voice streaming context ---
// Claim a free voice context. Returns its index (0..PREENSAMP_MAX_VOICES-1) or
// -1 if all are busy. Main loop only.
int sampVoiceAcquire(int sample);

// Shared voice pool slot, for the engine to publish the loop region and the
// one-shot tail from the audio ISR.
PreenSampVoiceState& sampVoice(int v);

// Release a voice context (its double buffer becomes reusable).
void sampVoiceRelease(int v);

// Prepare a voice context to play from absolute frame `startFrame`.
void sampVoiceReset(int v, uint32_t startFrame);

// Request a preload-window reload starting at absolute `startFrame` (debounced;
// no SD access here). Main loop / param-change context only.
void sampMarkPreloadDirty(int sample, uint32_t startFrame, uint32_t nowMs);

// Main-loop maintenance: once the debounce elapses, reload the preload window
// from `pendingStart`. Returns true when a reload just completed and provides
// the newly applied absolute start frame in `appliedStart` (else false).
bool sampMaintenanceTask(int sample, uint32_t nowMs, uint32_t& appliedStart);

// Main-loop streaming step: refill the inactive half of every active voice.
// Never blocks on audio.
void sampStreamTask();

// Whole-engine main-loop service: preload maintenance for every sample plus one
// streaming pass over the shared pool. Call once per preenfm3Loop().
void sampGlobalTask();

// Absolute frame index -> mono int16 for voice `v` (from preload or its stream
// buffer). Returns false if the frame is not currently buffered (underrun).
bool sampReadFrame(int v, uint32_t frame, int16_t& out);

// Peak SD read cost (0..100) since the last sampLoadReset().
int sampLoadPeak();

// Clear the read-cost peak (called from slowTick after it is displayed).
void sampLoadReset();

// Last load result for diagnostics: 0 = OK, >0 = failure stage, <0 = -FRESULT.
int sampLastLoadError(int sample);

// Frames the audio ISR asked for that the stream window did not hold: audible
// holes in sample playback. The counter lives in the framework
// (synth/stream_stats.h) so the console can read it without this engine.
// --- Sample browser (0:/samples) ---
#define PREENSAMP_MAX_FILES 32
// Folder name relative to the volume root, as used by notifyFileChanged().
#define PREENSAMP_SAMPLE_FOLDER "samples"

// (Re)scan 0:/samples for .wav files. Returns the number of files found.
// Main loop only (uses FatFs).
int sampScanSamples();

// Mark the cached file list stale so the next sampCount() rescans.
// No SD access, so it is safe to call from the console (main loop).
void sampInvalidateSamples();

// Number of files found by the last scan (0 if never scanned).
int sampCount();

// Name of file `index` (without path), or "" when out of range.
const char* sampSampleName(int index);

// Index of the currently loaded file (-1 if none).
int sampCurrentSample(int sample);

// Load file `index` from the scanned list. Main loop only.
bool sampLoadSample(int sample, int index);

// True if the loaded sample's path matches `relPath` (relative to the volume
// root, e.g. "samples/kick.wav"). Main loop only.
bool sampLoadedPathIs(int sample, const char* relPath);

// Index of the scanned sample whose base name matches `name`, compared
// case-insensitively, or -1. Main loop only (may scan 0:/samples).
int sampFindSampleByName(const char* name);

// Base name of the currently loaded sample (e.g. "KICK.WAV"), or "" when none.
// Used to store the sample reference inside a preset.
const char* sampLoadedSampleName(int sample);

// Reload the currently loaded sample from disk (re-reads header + buffers).
// Main loop only.
bool sampReloadCurrent(int sample);

// Unload the current sample (engine goes silent, browser shows "-----").
void sampClearCurrent(int sample);

// Bumped on every successful load and on clear, so the UI can refresh.
uint16_t sampLoadGeneration(int sample);

// --- Waveform overview (lazy) ---
// Reset the overview to "not built" (done at load).
// Rebuild the overview over [startFrame, startFrame+frames): the editor passes
// the visible window, so the plot keeps one column per pixel at any zoom.
void sampOverviewReset(int sample, uint32_t startFrame, uint32_t frames);

// Build a few columns of the overview (call from the main loop). Returns true
// once the overview is complete. Cheap per call; no full-file pass.
bool sampOverviewTask(int sample);

// True once the whole overview is available.
bool sampOverviewValid(int sample);

// Column value (-128..127) for min/max; only valid after sampOverviewValid().
int16_t sampOverviewMin(int sample, int col);
int16_t sampOverviewMax(int sample, int col);
// Peak magnitude over all columns (1..128); use to normalize the display.
int16_t sampOverviewPeak(int sample);

#endif
