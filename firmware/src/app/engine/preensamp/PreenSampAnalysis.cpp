/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "PreenSampAnalysis.h"

#include <math.h>

#include "PreenSampParams.h"
#include "PreenSampSample.h"

// Difference between the sound and itself `lag` frames later: 0 when lag is a period.
static float difference(const int16_t* data, int window, int lag) {
    float sum = 0.0f;
    for (int i = 0; i < window; i++) {
        const float d = (float)(data[i] - data[i + lag]);
        sum += d * d;
    }
    return sum;
}

// Exact position of the minimum of a parabola through three points, around 0.
static float parabolaMinimum(float before, float center, float after) {
    const float curve = before - 2.0f * center + after;
    return curve > 0.0f ? 0.5f * (before - after) / curve : 0.0f;
}

// YIN: the first lag where the difference is small compared with its average over
// the shorter lags.
float sampDetectPitch(const int16_t* data, int frames, float sampleRate) {
    static const float kThreshold = 0.15f;
    static const float kMaxFrequency = 4200.0f;
    static const float kMinRms = 30.0f; // -60 dB

    const int window = frames / 2;
    const int maxLag = frames - window - 1;
    const int minLag = (int)(sampleRate / kMaxFrequency);
    if (minLag < 2 || maxLag <= 2 * minLag) {
        return 0.0f;
    }

    float mean = 0.0f;
    for (int i = 0; i < window; i++) {
        mean += data[i];
    }
    mean /= (float)window;
    float energy = 0.0f;
    for (int i = 0; i < window; i++) {
        energy += (data[i] - mean) * (data[i] - mean);
    }
    if (energy < kMinRms * kMinRms * (float)window) {
        return 0.0f;
    }

    float sum = 0.0f;
    float before = 0.0f; // difference and ratio at lag - 1
    float ratioBefore = 1.0f;
    float beforeThat = 0.0f; // difference at lag - 2
    float period = 0.0f;
    for (int lag = 1; lag <= maxLag; lag++) {
        const float d = difference(data, window, lag);
        sum += d;
        const float ratio = sum > 0.0f ? d * (float)lag / sum : 1.0f;
        if (lag > minLag && ratioBefore < kThreshold && ratio >= ratioBefore) {
            period = (float)(lag - 1) + parabolaMinimum(beforeThat, before, d);
            break;
        }
        beforeThat = before;
        before = d;
        ratioBefore = ratio;
    }
    if (period == 0.0f) {
        return 0.0f;
    }

    // A period is a few frames only for a high note. Measure 2, 4, then 8 periods.
    for (int count = 2; count <= 8; count *= 2) {
        const int center = (int)(period * (float)count + 0.5f);
        if (center + 3 > maxLag) {
            break;
        }
        float d[7];
        int best = 1;
        for (int k = 0; k < 7; k++) {
            d[k] = difference(data, window, center - 3 + k);
            if (k >= 1 && k <= 5 && d[k] < d[best]) {
                best = k;
            }
        }
        if (best == 1 || best == 5) {
            break; // not a multiple: the pitch moves
        }
        period = ((float)(center - 3 + best) + parabolaMinimum(d[best - 1], d[best], d[best + 1])) / (float)count;
    }
    return sampleRate / period;
}

bool sampFindRoot(int sample, uint32_t start, uint32_t end, int& note, int& cents) {
    static const int kPlaces = 7;
    static const uint32_t kFrames = 2 * PREENSAMP_SAMPLER_STAGING;

    const PreenSampSample& s = sampData(sample);
    if (!s.loaded || sampInSamplerMode()) {
        return false;
    }
    if (end > s.frames) {
        end = s.frames;
    }
    if (end <= start) {
        return false;
    }
    const uint32_t length = end - start;
    const uint32_t frames = length < kFrames ? length : kFrames;
    const int places = length < 2 * kFrames ? 1 : kPlaces;

    // Pitch at several places, in semitones, sorted.
    float pitches[kPlaces];
    int count = 0;
    sampEnterSamplerMode();
    int16_t* data = sampStaging();
    for (int p = 0; p < places; p++) {
        const uint32_t offset = (uint32_t)((uint64_t)(length - frames) * (uint32_t)(2 * p + 1) / (uint32_t)(2 * places));
        const uint32_t got = sampReadBlock(sample, start + offset, data, frames);
        const float frequency = got == frames ? sampDetectPitch(data, (int)frames, (float)s.sampleRate) : 0.0f;
        if (frequency > 0.0f) {
            const float pitch = 69.0f + 12.0f * log2f(frequency / 440.0f);
            int i = count++;
            while (i > 0 && pitches[i - 1] > pitch) {
                pitches[i] = pitches[i - 1];
                i--;
            }
            pitches[i] = pitch;
        }
    }
    sampExitSamplerMode();
    if (count == 0) {
        return false;
    }

    // Average of the places that agree with the middle one, if they are the most.
    const float middle = pitches[count / 2];
    float sum = 0.0f;
    int agree = 0;
    for (int i = 0; i < count; i++) {
        if (fabsf(pitches[i] - middle) < 0.5f) {
            sum += pitches[i];
            agree++;
        }
    }
    if (agree * 2 <= count || (places > 1 && agree < 2)) {
        return false;
    }
    const float pitch = sum / (float)agree;
    note = (int)floorf(pitch + 0.5f);
    if (note < 0 || note > 127) {
        return false;
    }
    // Sharp by 10 cents: play it 10 cents lower.
    cents = -(int)lroundf((pitch - (float)note) * 100.0f);
    return true;
}

float sampFadeCorrelation(int sample, uint32_t first, uint32_t second, uint32_t frames) {
    // On the stack: the stream buffers are playing.
    static const uint32_t kFrames = 256;
    int16_t a[kFrames];
    int16_t b[kFrames];

    float both = 0.0f;
    float energyA = 0.0f;
    float energyB = 0.0f;
    for (uint32_t done = 0; done < frames; done += kFrames) {
        const uint32_t want = frames - done < kFrames ? frames - done : kFrames;
        if (sampReadBlock(sample, first + done, a, want) != want || sampReadBlock(sample, second + done, b, want) != want) {
            return 0.0f;
        }
        for (uint32_t i = 0; i < want; i++) {
            both += (float)a[i] * (float)b[i];
            energyA += (float)a[i] * (float)a[i];
            energyB += (float)b[i] * (float)b[i];
        }
    }
    if (energyA <= 0.0f || energyB <= 0.0f) {
        return 0.0f;
    }
    const float correlation = both / (sqrtf(energyA) * sqrtf(energyB));
    // Two opposite sides cancel each other: no gain can repair that.
    return correlation < -0.5f ? -0.5f : (correlation > 1.0f ? 1.0f : correlation);
}

int sampFindMatch(const int16_t* target, const int16_t* data, int window, int places, int from) {
    static const float kMaxDifference = 0.5f; // 0 = the same, 1 = nothing in common
    static const float kFarPenalty = 0.02f;   // between two good places, the nearest

    float targetEnergy = 0.0f;
    for (int i = 0; i < window; i++) {
        targetEnergy += (float)target[i] * (float)target[i];
    }
    int found = -1;
    float best = 0.0f;
    for (int p = 0; p < places; p++) {
        float energy = targetEnergy;
        float sum = 0.0f;
        for (int i = 0; i < window; i++) {
            const float v = (float)data[p + i];
            const float d = v - (float)target[i];
            energy += v * v;
            sum += d * d;
        }
        if (energy <= 0.0f || sum > kMaxDifference * energy) {
            continue;
        }
        const int distance = p > from ? p - from : from - p;
        const float score = sum / energy + kFarPenalty * (float)distance / (float)places;
        if (found < 0 || score < best) {
            best = score;
            found = p;
        }
    }
    return found;
}

bool sampFindLoopStart(int sample, uint32_t start, uint32_t loopStart, uint32_t end, uint32_t& found) {
    // Longer, a voice or an instrument has changed too much to look like itself.
    static const uint32_t kWindow = 512;
    static const uint32_t kMinWindow = 128;
    static const uint32_t kRange = 1024;
    static_assert(2 * kWindow + 2 * kRange <= 2 * PREENSAMP_SAMPLER_STAGING, "does not fit in the staging area");

    const PreenSampSample& s = sampData(sample);
    if (!s.loaded || sampInSamplerMode() || end > s.frames || loopStart >= end || start > loopStart) {
        return false;
    }
    const uint32_t quarter = (end - loopStart) / 4;
    const uint32_t range = quarter < kRange ? quarter : kRange;
    const uint32_t low = loopStart - start < range ? start : loopStart - range;
    const uint32_t places = loopStart + range - low + 1;

    // Compare what comes before, like the crossfade, and what comes after if the
    // beginning of the file is too close.
    const uint32_t before = low < kWindow ? low : kWindow;
    const uint32_t left = s.frames - end;
    const uint32_t after = kWindow - before < left ? kWindow - before : left;
    const uint32_t window = before + after;
    if (range == 0 || window < kMinWindow) {
        return false;
    }

    // `window` frames at the end, then those around the loop start: they fit in the
    // staging area.
    const uint32_t frames = places - 1 + window;
    int place = -1;
    sampEnterSamplerMode();
    int16_t* target = sampStaging();
    int16_t* data = target + window;
    if (sampReadBlock(sample, end - before, target, window) == window &&
        sampReadBlock(sample, low - before, data, frames) == frames) {
        place = sampFindMatch(target, data, (int)window, (int)places, (int)(loopStart - low));
    }
    sampExitSamplerMode();
    if (place < 0) {
        return false;
    }
    found = low + (uint32_t)place;
    return true;
}

void sampPeakSearchStart(PreenSampPeakSearch& search, int sample, uint32_t start, uint32_t end, bool stereo) {
    const PreenSampSample& s = sampData(sample);
    search.sample = sample;
    search.generation = sampLoadGeneration(sample);
    search.start = start;
    search.end = end < s.frames ? end : s.frames;
    search.next = start;
    search.peak = 0;
    search.stereo = stereo && s.channels == 2;
    search.running = true;
    search.failed = false;
}

void sampPeakSearchTask(PreenSampPeakSearch& search) {
    // On the stack: the stream buffers are playing.
    static const uint32_t kFrames = 512;
    int16_t data[2 * kFrames];

    if (!search.running) {
        return;
    }
    if (search.generation != sampLoadGeneration(search.sample) || sampInSamplerMode()) {
        search.running = false;
        search.failed = true;
        return;
    }
    // A few ms of card at each call: the notes are still read in time.
    for (int k = 0; k < 4 && search.next < search.end; k++) {
        const uint32_t left = search.end - search.next;
        const uint32_t want = left < kFrames ? left : kFrames;
        if (sampReadBlock(search.sample, search.next, data, want, search.stereo ? data + want : nullptr) != want) {
            search.running = false;
            search.failed = true;
            return;
        }
        const uint32_t values = search.stereo ? 2 * want : want;
        for (uint32_t i = 0; i < values; i++) {
            const int v = data[i] < 0 ? -(int)data[i] : (int)data[i];
            if (v > search.peak) {
                search.peak = v;
            }
        }
        search.next += want;
    }
    search.running = search.next < search.end;
}

int sampGainForPeak(int peak) {
    if (peak <= 0) {
        return 0;
    }
    const int gain = (int)floorf(200.0f * log10f(32767.0f / (float)peak));
    return gain < 0 ? 0 : (gain > PREENSAMP_GAIN_MAX ? PREENSAMP_GAIN_MAX : gain);
}
