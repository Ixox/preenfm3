/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef PREENSAMP_RECORDER_H_
#define PREENSAMP_RECORDER_H_

#include <stdint.h>

/*
 * Records the USB host audio stream to 0:/samples/RECnnnnn.WAV:
 * 32 kHz, 16-bit PCM, mono.
 *
 * The recorder reads the generic USB input tap (48 kHz stereo) and resamples to
 * 32 kHz. Its staging buffers are borrowed from the voice stream area (see
 * sampEnterSamplerMode()), so the recorder allocates no audio RAM.
 *
 * All file access happens in sampRecorderTask(), from the main loop.
 */

enum PreenSampRecorderState : uint8_t {
    PREENSAMP_REC_IDLE = 0,
    PREENSAMP_REC_WAITING,  // file open, waiting for the first USB frame
    PREENSAMP_REC_RECORDING,
    PREENSAMP_REC_ERROR,
};

#define PREENSAMP_REC_SAMPLE_RATE 32000
#define PREENSAMP_REC_CHANNELS    1
#define PREENSAMP_REC_BITS        16
// 32 MiB of PCM data (~8 min 44 s at 64 KB/s).
#define PREENSAMP_REC_MAX_DATA_BYTES (32u * 1024u * 1024u)

// Request a recording. Only flags it: the file is opened by the next
// sampRecorderTask(). Returns false if a recording is already running.
bool sampRecorderStart();
// Request a stop. The file is closed by the next sampRecorderTask().
void sampRecorderStop();
// Stop and close immediately (used when leaving the page). Main loop only.
void sampRecorderShutdown();

bool sampRecorderActive();
PreenSampRecorderState sampRecorderState();
// Recorded frames (32 kHz mono).
uint32_t sampRecorderFrames();
// Frames lost by the USB ring since the start.
uint32_t sampRecorderDropped();
// Base name of the file being written ("REC00001.WAV"), or "".
const char* sampRecorderFileName();

// Main-loop service: open/write/close. Call once per preenfm3Loop().
void sampRecorderTask();

#endif
