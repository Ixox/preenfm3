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
 * Records the USB host audio stream, one instrument or the mix of the others, to
 * 0:/samples/RECnnnnn.WAV: 32 kHz, 16-bit PCM, mono or stereo. A take starts at the
 * first sound, or on a bar of the sequencer.
 * The recorder reads the audio tap (record_input.h) and resamples to 32 kHz. The
 * ring of the tap is its own (16 KiB). Its staging buffers are borrowed from the voice
 * stream area, see sampEnterSamplerMode().
 *
 * All file access happens in sampRecorderTask(), from the main loop.
 */

enum PreenSampRecorderState : uint8_t {
    PREENSAMP_REC_IDLE = 0,
    PREENSAMP_REC_WAITING,  // file open, waiting for the first sound
    PREENSAMP_REC_RECORDING,
    PREENSAMP_REC_ERROR,
};

#define PREENSAMP_REC_SAMPLE_RATE 32000
#define PREENSAMP_REC_BITS        16
// ~8 min 44 s: 32 MiB of PCM data in mono, 64 MiB in stereo.
#define PREENSAMP_REC_MAX_FRAMES (16u * 1024u * 1024u)

// RECORD_INPUT_SOURCE_USB, 1..6 for an instrument, or RECORD_INPUT_SOURCE_MIX. Ignored during a take.
void sampRecorderSetSource(int source);
int sampRecorderSource();
// Mono by default: the two sides are mixed. Ignored during a take.
void sampRecorderSetStereo(bool stereo);
bool sampRecorderStereo();
// Length of the take: 1, 2, 4 or 8 bars of the sequencer, 0 = stopped by hand. With bars,
// the take starts on a bar, and starts the sequencer if it is stopped. Ignored during a take.
void sampRecorderSetBars(int bars);
int sampRecorderBars();
// The last take kept is in `sample` and has all its bars.
bool sampRecorderIsLoop(int sample);
// Listen to the source between the takes too, for the meter of the Record page.
void sampRecorderMonitor(bool on);
// Loudest sample (0..32767) since the last call, as it is recorded: of the louder side in
// stereo.
uint16_t sampRecorderPeak();
// Waiting for a USB host that sends nothing.
bool sampRecorderNoUsb();

// Request a recording into `sample` (the timbre's sample slot). Only flags it:
// the file is opened by the next sampRecorderTask(). Returns false if a
// recording is already running.
bool sampRecorderStart(int sample);
// Abandon the take: stop and delete the file that was created for it, without
// loading it. Main loop only.
void sampRecorderCancel();
// Stop and close immediately, keeping the take. Main loop only.
void sampRecorderShutdown();

bool sampRecorderActive();
PreenSampRecorderState sampRecorderState();
// Recorded frames (32 kHz).
uint32_t sampRecorderFrames();
// Frames lost by the tap since the start.
uint32_t sampRecorderDropped();
// True when the last take was finished normally (kept and auto-loaded). False
// after a cancel, an empty take or an error.
bool sampRecorderTakeKept();
// Name of the take being recorded, or else of the next one ("REC00001.WAV"),
// empty if there is none left. Reads the folder: main loop only.
const char* sampRecorderNextName();

// Main-loop service: open/write/close. Call once per preenfm3Loop().
void sampRecorderTask();

// Register the USB input tap ring. Called once at boot (from the engine
// descriptor's initDsp hook) so the RAM is only reserved when PreenSamp is
// part of the build.
void sampRecorderInit();

#endif
