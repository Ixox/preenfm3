/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef PREENSAMP_ANALYSIS_H_
#define PREENSAMP_ANALYSIS_H_

#include <stdint.h>

// Frequency of a periodic sound, in Hz, or 0 when there is none (noise, drum,
// chord, silence).
float sampDetectPitch(const int16_t* data, int frames, float sampleRate);

// Pitch of the sample between two frames: the nearest MIDI note and the cents to
// add to it. Returns false when there is no clear pitch. Main loop only: reads the
// card, and silences PreenSamp because it borrows the stream buffers.
bool sampFindRoot(int sample, uint32_t start, uint32_t end, int& note, int& cents);

// How much two parts of the sample are alike: 1 = the same, 0 = nothing in common. Never
// below -0.5. Main loop only: reads the card.
float sampFadeCorrelation(int sample, uint32_t first, uint32_t second, uint32_t frames);

// Among the `places` first frames of `data`, the one where the sound is the most like
// `target`, over `window` frames. `from` is preferred between two good places. -1 when
// nothing is close enough.
int sampFindMatch(const int16_t* target, const int16_t* data, int window, int places, int from);

// Looks around `loopStart`, not before `start`, for the frame where the sound is the
// most like what it is at `end`. Returns false when nothing is close enough. Main loop
// only: reads the card, and silences PreenSamp like sampFindRoot().
bool sampFindLoopStart(int sample, uint32_t start, uint32_t loopStart, uint32_t end, uint32_t& found);

// Loudest point of the sample between two frames, read a little at each call of
// sampPeakSearchTask(): a long sample takes a few seconds.
struct PreenSampPeakSearch {
    bool running = false;
    bool failed = false;
    int sample = 0;
    uint16_t generation = 0; // of the loaded sample
    uint32_t start = 0;
    uint32_t end = 0;
    uint32_t next = 0;
    int peak = 0;        // 0..32768
    bool stereo = false; // of the louder channel, else of the two mixed
};

void sampPeakSearchStart(PreenSampPeakSearch& search, int sample, uint32_t start, uint32_t end, bool stereo = false);
// Main loop only. `running` goes back to false at the end, or when it `failed`.
void sampPeakSearchTask(PreenSampPeakSearch& search);

// Gain that brings a peak to full scale, in tenths of dB. Never cuts.
int sampGainForPeak(int peak);

#endif
