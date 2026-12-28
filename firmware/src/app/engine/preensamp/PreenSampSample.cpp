/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "PreenSampSample.h"

#include "PreenSampDefaultSample.h"

#include <string.h>

#include "SelectionSort.h"
#include "fatfs.h"
#include "sd_profiler.h"
#include "stream_stats.h"
#include "stm32h7xx_hal.h"

// Sample buffers live in RAM_D2, cacheable and CPU-only like RAM_D1: WAV bytes
// are read via FatFs/DMA into a non-cacheable RAM_D2C chunk, then CPU-copied
// here, so no cache maintenance is needed on the audio path. RAM_D2 is also
// where the JT-8000 delay pool lives, so the two engines cannot be built
// together (see the check below).
#if defined(ENGINE_ENABLED_PREENSAMP) && defined(ENGINE_ENABLED_JT8000)
#error "PreenSamp (sample buffers) and JT8000 (delay pool) both claim RAM_D2; enable only one in EngineList.def"
#endif
// Resident preload windows, so every PreenSamp timbre that plays can hold its own start
// pointer without touching the card on note-on. See sampSetPreloads().
__attribute__((section(".ram_d2"))) __attribute__((aligned(32)))
static int16_t sampPreloads[PREENSAMP_MAX_VOICES][PREENSAMP_PRELOAD_FRAMES];
// The stream voice pool is shared: four slots, two halves each, whatever the
// number of timbres using the engine.
__attribute__((section(".ram_d2"))) __attribute__((aligned(32))) static int16_t sampStream[PREENSAMP_MAX_VOICES * 2 * PREENSAMP_STREAM_HALF];
__attribute__((section(".ram_d2c"))) __attribute__((aligned(32))) static uint8_t sampReadChunk[2048];
// Small header scratch and FIL must be DMA-accessible (SD uses DMA; DTCM is not).
__attribute__((section(".ram_d2c"))) __attribute__((aligned(32))) static uint8_t sampHdrBuf[64];
// One streaming cursor per place. These MUST be non-cacheable and DMA-visible:
// the SD driver fills the FatFs sector window by DMA, and RAM_D2B is cacheable
// (MPU region 3), so a FIL there reads stale sectors. With FF_FS_TINY == 1 the
// window lives in USERFatFS.win (already in .ram_d2c) and a FIL is ~40 bytes.
__attribute__((section(".ram_d2c"))) static FIL sampFiles[PREENSAMP_PLACES];

// The waveform overview uses its OWN file handle and buffer so its seeks never
// disturb a streaming cursor. It is SHARED: only the timbre being displayed is
// ever built, and one more FIL does not fit in RAM_D2C. Keeping independent FILs
// open on the same file is allowed by FatFs.
__attribute__((section(".ram_d2c"))) __attribute__((aligned(32))) static uint8_t sampOverviewChunk[1024];
__attribute__((section(".ram_d2c"))) static FIL sampOverviewFile;
static bool sampOverviewFileOpen = false;
static int sampOverviewSample = -1; // which sample the shared handle is on
static char sampPaths[PREENSAMP_MAX_SAMPLES][48]; // kept without a place too, empty = built-in
static uint16_t sampLoadGenerationValues[PREENSAMP_MAX_SAMPLES];

// SD read-cost gauge: device-wide on purpose. It answers "can the card keep up
// with what is playing", so it shows the worst read of any timbre.
static volatile uint8_t sampLoadMaxPercent = 0;

static PreenSampSample sampInstances[PREENSAMP_PLACES];
static PreenSampSample sampNone;                     // sample of a timbre without a place: never loaded
static volatile int8_t sampPlaces[PREENSAMP_MAX_SAMPLES]; // place of each timbre, -1 = none
// Shared voice pool: the slots belong to whichever timbre acquired them.
static PreenSampVoiceState sampVoices[PREENSAMP_MAX_VOICES];
static bool sampSampleInit = false;
static int sampLoadErrors[PREENSAMP_MAX_SAMPLES];
static bool sampIsTakeFlags[PREENSAMP_MAX_SAMPLES];
static bool sampNewTakeFlags[PREENSAMP_MAX_SAMPLES];

int sampLastLoadError(int sample) {
    if (sample < 0 || sample >= PREENSAMP_MAX_SAMPLES) {
        return 0;
    }
    return sampLoadErrors[sample];
}

PreenSampSample& sampData(int sample) {
    if (sample < 0 || sample >= PREENSAMP_MAX_SAMPLES) {
        sample = 0;
    }
    if (!sampSampleInit) {
        memset(sampInstances, 0, sizeof(sampInstances));
        memset(&sampNone, 0, sizeof(sampNone));
        for (int i = 0; i < PREENSAMP_PLACES; i++) {
            sampInstances[i].index = (uint8_t)i;
            sampInstances[i].stream = sampStream;
        }
        for (int i = 0; i < PREENSAMP_MAX_SAMPLES; i++) {
            sampPlaces[i] = -1;
            sampLoadErrors[i] = 0;
            sampPaths[i][0] = 0;
            sampLoadGenerationValues[i] = 0;
        }
        for (int v = 0; v < PREENSAMP_MAX_VOICES; v++) {
            sampVoices[v].fillHalf = -1;
            sampVoices[v].active = false;
            sampVoices[v].sample = 0;
            sampVoices[v].rightSlot = -1;
            sampVoices[v].isRight = false;
        }
        sampSampleInit = true;
    }
    const int place = sampPlaces[sample];
    return place >= 0 ? sampInstances[place] : sampNone;
}

// --- Sampler mode ----------------------------------------------------------
// The audio ISR checks this flag in PreenSampEngine::voicesNextBlock() and stops
// touching sampStream as soon as it is set, so the recorder can borrow the
// first 8 KiB of the voice stream area as staging.
static volatile bool sampMode = false;

bool sampInSamplerMode() {
    return sampMode;
}

int16_t* sampStaging() {
    return sampMode ? sampStream : nullptr;
}

bool sampEnterSamplerMode() {
    if (sampMode) {
        return true;
    }
    // Ask every engine to go silent, then let one audio block drain so the ISR is
    // no longer reading the stream area.
    sampMode = true;
    HAL_Delay(3);

    for (int v = 0; v < PREENSAMP_MAX_VOICES; v++) {
        sampVoices[v].fillHalf = -1;
        sampVoices[v].active = false;
        sampVoices[v].halfValid[0] = 0;
        sampVoices[v].halfValid[1] = 0;
        sampVoices[v].rightSlot = -1;
        sampVoices[v].isRight = false;
    }
    return true;
}

void sampExitSamplerMode() {
    if (!sampMode) {
        return;
    }
    // The staging area held recorder data: every voice window is invalid so the
    // first new note refills from SD.
    for (int v = 0; v < PREENSAMP_MAX_VOICES; v++) {
        sampVoices[v].fillHalf = -1;
        sampVoices[v].active = false;
        sampVoices[v].halfValid[0] = 0;
        sampVoices[v].halfValid[1] = 0;
        sampVoices[v].rightSlot = -1;
        sampVoices[v].isRight = false;
    }
    sampMode = false;
}

// Drop every voice slot that plays `sample`.
static void releaseVoicesOf(int sample) {
    __disable_irq();
    for (int v = 0; v < PREENSAMP_MAX_VOICES; v++) {
        if (sampVoices[v].sample != (uint8_t)sample) {
            continue;
        }
        // The note that had the slot must not use it, nor free it, any more.
        sampVoices[v].owner = sampVoices[v].owner + 1;
        sampVoices[v].fillHalf = -1;
        sampVoices[v].active = false;
        sampVoices[v].playFrame = 0;
        sampVoices[v].halfStart[0] = 0;
        sampVoices[v].halfStart[1] = 0;
        sampVoices[v].halfValid[0] = 0;
        sampVoices[v].halfValid[1] = 0;
        sampVoices[v].halfLen[0] = 0;
        sampVoices[v].halfLen[1] = 0;
        sampVoices[v].loopStart = 0;
        sampVoices[v].loopEnd = 0;
        sampVoices[v].loopActive = false;
        sampVoices[v].tailEnd = 0;
        sampVoices[v].rightSlot = -1;
        sampVoices[v].isRight = false;
    }
    __enable_irq();
}

static void closeFiles(int sample) {
    PreenSampSample& s = sampData(sample);
    if (s.fileOpen) {
        f_close(&sampFiles[s.index]);
        s.fileOpen = false;
    }
    if (sampOverviewFileOpen && sampOverviewSample == sample) {
        f_close(&sampOverviewFile);
        sampOverviewFileOpen = false;
        sampOverviewSample = -1;
    }
}

// --- Places ------------------------------------------------------------------
// Only the timbres that use PreenSamp need one, and maxInstances limits them. The others
// keep theirs until it is needed.

bool sampHasPlace(int sample) {
    return sample >= 0 && sample < PREENSAMP_MAX_SAMPLES && &sampData(sample) != &sampNone;
}

// Gives a place to the timbre: a free one, or the one of a timbre that has another
// engine now.
static bool takePlace(int sample) {
    if (sampHasPlace(sample)) {
        return true;
    }
    int owners[PREENSAMP_PLACES] = {-1, -1, -1, -1};
    for (int t = 0; t < PREENSAMP_MAX_SAMPLES; t++) {
        if (sampPlaces[t] >= 0) {
            owners[sampPlaces[t]] = t;
        }
    }
    int place = -1;
    for (int p = 0; p < PREENSAMP_PLACES; p++) {
        if (owners[p] < 0) {
            place = p;
            break;
        }
        if (place < 0 && !sampTimbreUsesEngine(owners[p])) {
            place = p;
        }
    }
    if (place < 0) {
        return false;
    }
    const int old = owners[place];
    if (old >= 0) {
        sampInstances[place].loaded = false;
        sampInstances[place].streaming = false;
        closeFiles(old);
        releaseVoicesOf(old);
        sampPlaces[old] = -1;
        sampLoadGenerationValues[old]++;
    }
    PreenSampSample& s = sampInstances[place];
    s.loaded = false;
    s.streaming = false;
    s.preloadDirty = false;
    s.preloadFrames = 0;
    s.frames = 0;
    __DMB();
    sampPlaces[sample] = (int8_t)place;
    return true;
}

bool sampEnsureLoaded(int sample) {
    if (sampMode || sampHasPlace(sample) || !takePlace(sample)) {
        return false;
    }
    // Loading forgets that the sample is a take.
    const bool isTake = sampIsTakeFlags[sample];
    const bool isNewTake = sampNewTakeFlags[sample];
    if (sampPaths[sample][0] == 0) {
        sampLoadDefault(sample);
    } else if (sampLoadWav(sample, sampPaths[sample])) {
        sampIsTakeFlags[sample] = isTake;
        sampNewTakeFlags[sample] = isNewTake;
    } else {
        sampClearCurrent(sample);
    }
    return true;
}

// --- Preload buffers -----------------------------------------------------------

static inline int16_t mixToMono(int16_t left, int16_t right) {
    return (int16_t)(((int32_t)left + (int32_t)right) / 2);
}

static inline int16_t preloadMono(const PreenSampSample& s, uint32_t index) {
    return s.preloadRight != nullptr ? mixToMono(s.preload[index], s.preloadRight[index]) : s.preload[index];
}

// Nothing is resident any more: the voices read the card. Interrupts off.
static void emptyPreload(PreenSampSample& s) {
    s.preloadFrames = 0;
    s.streaming = s.loaded;
    for (int v = 0; v < PREENSAMP_MAX_VOICES; v++) {
        if (sampVoices[v].active && &sampData(sampVoices[v].sample) == &s) {
            sampVoices[v].seekPending = true;
        }
    }
}

static void freePreloads(PreenSampSample& s) {
    __disable_irq();
    emptyPreload(s);
    s.preload = nullptr;
    s.preloadRight = nullptr;
    __enable_irq();
}

static int16_t* findFreePreload() {
    for (int b = 0; b < PREENSAMP_MAX_VOICES; b++) {
        bool used = false;
        for (int p = 0; p < PREENSAMP_PLACES; p++) {
            used = used || sampInstances[p].preload == sampPreloads[b] || sampInstances[p].preloadRight == sampPreloads[b];
        }
        if (!used) {
            return sampPreloads[b];
        }
    }
    return nullptr;
}

// A free buffer, or one of a timbre that has another engine now. Null when a timbre has
// not given its own back yet.
static int16_t* takePreload() {
    int16_t* buffer = findFreePreload();
    for (int t = 0; t < PREENSAMP_MAX_SAMPLES && buffer == nullptr; t++) {
        if (sampPlaces[t] >= 0 && !sampTimbreUsesEngine(t)) {
            freePreloads(sampInstances[sampPlaces[t]]);
            buffer = findFreePreload();
        }
    }
    return buffer;
}

void sampClearSample(int sample) {
    if (!sampHasPlace(sample)) {
        return;
    }
    PreenSampSample& s = sampData(sample);
    closeFiles(sample);
    s.preloadStart = 0;
    s.preloadFrames = 0;
    s.preloadDirty = false;
    s.frames = 0;
    s.sampleRate = 0;
    s.channels = 0;
    s.bitsPerSample = 0;
    s.loaded = false;
    s.streaming = false;
    releaseVoicesOf(sample);
}

static uint32_t le16(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static uint32_t le32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

// Decode one sample to int16.
static int16_t decodeSample(const uint8_t* s, uint32_t bits, bool isFloat) {
    switch (bits) {
    case 8:
        return (int16_t)(((int32_t)s[0] - 128) << 8); // unsigned 8-bit
    case 16:
        return (int16_t)((uint16_t)s[0] | ((uint16_t)s[1] << 8));
    case 24: // the 16 high bits
        return (int16_t)((uint16_t)s[1] | ((uint16_t)s[2] << 8));
    case 32: {
        const uint32_t raw = le32(s);
        if (isFloat) {
            float f = 0.0f;
            if ((raw & 0x7F800000u) != 0x7F800000u) { // not infinite or NaN
                memcpy(&f, &raw, sizeof(f));
            }
            f = f > 1.0f ? 1.0f : (f < -1.0f ? -1.0f : f);
            return (int16_t)(f * 32767.0f);
        }
        return (int16_t)(raw >> 16); // 32 -> 16 bit
    }
    default:
        return 0;
    }
}

// Decode one interleaved frame (one or two channels) to a mono int16.
static int16_t decodeFrame(const uint8_t* p, uint32_t channels, uint32_t bits, bool isFloat) {
    const int16_t left = decodeSample(p, bits, isFloat);
    return channels == 2 ? mixToMono(left, decodeSample(p + bits / 8, bits, isFloat)) : left;
}

// Read `frames` decoded mono frames starting at absolute frame `frame` into
// `dest`. With `right`, the two channels of a stereo file are kept apart: `dest` is the
// left one. Seeks the file if the cursor is not already there. Main loop only.
static uint32_t readFrames(PreenSampSample& s, uint32_t frame, int16_t* dest, uint32_t frames, uint32_t bytesPerFrame,
                           int16_t* right = nullptr) {
    if (frames == 0) {
        return 0;
    }
    if (s.fromFlash) {
        // The built-in sample: mu-law bytes in flash, decoded to PCM here. The
        // destination is one int16 per frame, so bytesPerFrame is unused.
        if (frame >= s.frames) {
            return 0;
        }
        const uint32_t avail = s.frames - frame;
        const uint32_t n = frames < avail ? frames : avail;
        const uint8_t* src = preensampDefaultSample_Data + frame;
        for (uint32_t i = 0; i < n; i++) {
            dest[i] = preensampDefaultSample_Table[src[i]];
        }
        return n;
    }
    FIL& file = sampFiles[s.index];
    if (!s.fileOpen || s.fileFramePos != frame) {
        if (f_lseek(&file, s.dataOffset + frame * bytesPerFrame) != FR_OK) {
            return 0;
        }
        s.fileFramePos = frame;
    }

    const uint32_t chunkBytes = sizeof(sampReadChunk);
    const uint32_t framesPerChunk = chunkBytes / bytesPerFrame;
    // Mono 16-bit source already matches the int16-mono destination: bulk-copy
    // after the DMA read instead of per-frame decoding through decodeFrame().
    const bool fastPath = (s.channels == 1 && s.bitsPerSample == 16);
    uint32_t done = 0;
    while (done < frames) {
        uint32_t want = frames - done;
        if (want > framesPerChunk) {
            want = framesPerChunk;
        }
        UINT wantBytes = (UINT)(want * bytesPerFrame);
        UINT br = 0;
        const SdProfStamp profStart = sdProfStart();
        const FRESULT fr = f_read(&file, sampReadChunk, wantBytes, &br);
        sdProfEnd(SD_PROF_READ, profStart);
        if (fr != FR_OK || br < wantBytes) {
            break;
        }
        if (fastPath) {
            // br is a multiple of 2 here (16-bit mono frames).
            memcpy(dest + done, sampReadChunk, (size_t)(br / 2) * sizeof(int16_t));
            done += br / 2;
        } else if (right != nullptr && s.channels == 2) {
            const uint32_t bytes = s.bitsPerSample / 8;
            for (uint32_t i = 0; i < want; i++) {
                const uint8_t* p = sampReadChunk + i * bytesPerFrame;
                dest[done + i] = decodeSample(p, s.bitsPerSample, s.isFloat);
                right[done + i] = decodeSample(p + bytes, s.bitsPerSample, s.isFloat);
            }
            done += want;
        } else {
            for (uint32_t i = 0; i < want; i++) {
                dest[done + i] = decodeFrame(sampReadChunk + i * bytesPerFrame, s.channels, s.bitsPerSample, s.isFloat);
            }
            done += want;
        }
    }
    s.fileFramePos += done;
    return done;
}

// Fill the preload window from `frame`, if the sample has a buffer.
static void readPreload(PreenSampSample& s, uint32_t frame) {
    uint32_t got = 0;
    if (s.preload != nullptr) {
        const uint32_t left = s.frames - frame;
        const uint32_t frames = left < PREENSAMP_PRELOAD_FRAMES ? left : PREENSAMP_PRELOAD_FRAMES;
        got = readFrames(s, frame, s.preload, frames, s.channels * (s.bitsPerSample / 8), s.preloadRight);
    }
    __disable_irq();
    s.preloadStart = frame;
    s.preloadFrames = got;
    s.streaming = got == 0 || s.frames > frame + got;
    __enable_irq();
}

// For a sample that is being loaded: keeps its buffers, or takes one if there is.
static void prepareLoadPreload(PreenSampSample& s) {
    if (s.preload == nullptr) {
        s.preload = takePreload();
    }
    if (s.channels != 2) {
        s.preloadRight = nullptr;
    }
}

void sampSetPreloads(int sample, int count) {
    if (sampMode || !sampHasPlace(sample)) {
        return;
    }
    PreenSampSample& s = sampData(sample);
    const int before = s.preload == nullptr ? 0 : (s.preloadRight == nullptr ? 1 : 2);
    if (!s.loaded || count == before) {
        return;
    }
    if (count == 0) {
        freePreloads(s);
        return;
    }
    if (count < before) {
        // About 20 us.
        __disable_irq();
        for (uint32_t i = 0; i < s.preloadFrames; i++) {
            s.preload[i] = mixToMono(s.preload[i], s.preloadRight[i]);
        }
        s.preloadRight = nullptr;
        __enable_irq();
        return;
    }
    // The missing ones, all or nothing. If there is none yet, at the next loop.
    int16_t* first = s.preload != nullptr ? s.preload : takePreload();
    if (first == nullptr) {
        return;
    }
    int16_t* second = nullptr;
    if (count == 2) {
        int16_t* const old = s.preload;
        s.preload = first; // not free any more
        second = takePreload();
        if (second == nullptr) {
            s.preload = old;
            return;
        }
    }
    __disable_irq();
    emptyPreload(s);
    s.preload = first;
    s.preloadRight = second;
    __enable_irq();
    readPreload(s, s.preloadStart);
}

static bool sampLoadWavInner(int sample, const char* path);

bool sampLoadWav(int sample, const char* path) {
    const SdProfStamp loadStart = sdProfStart();
    const bool ok = sampLoadWavInner(sample, path);
    sdProfEnd(SD_PROF_LOAD, loadStart);
    return ok;
}

static bool sampLoadWavInner(int sample, const char* path) {
    if (sample < 0 || sample >= PREENSAMP_MAX_SAMPLES) {
        return false;
    }
    sampLoadErrors[sample] = 0;
    sampIsTakeFlags[sample] = false;
    sampNewTakeFlags[sample] = false;
    // Remember the path: the overview opens the file on its own, and a timbre without
    // a place loads it later.
    {
        int n = 0;
        while (path[n] != 0 && n < (int)sizeof(sampPaths[sample]) - 1) {
            sampPaths[sample][n] = path[n];
            n++;
        }
        sampPaths[sample][n] = 0;
    }
    if (!takePlace(sample)) {
        sampLoadGenerationValues[sample]++;
        return true;
    }
    PreenSampSample& s = sampData(sample);
    FIL* file = &sampFiles[s.index];

    // Stop any playback/streaming before touching the buffers.
    s.loaded = false;
    s.streaming = false;
    releaseVoicesOf(sample);
    closeFiles(sample);
    s.fromFlash = false;

    SdProfStamp profStart = sdProfStart();
    FRESULT fr = f_open(file, path, FA_READ);
    sdProfEnd(SD_PROF_OPEN, profStart);
    if (fr != FR_OK) {
        sampLoadErrors[sample] = -100 - (int)fr;
        return false;
    }

    uint8_t* hdr = sampHdrBuf;
    UINT br = 0;
    if (f_read(file, hdr, 12, &br) != FR_OK || br < 12 || memcmp(hdr, "RIFF", 4) != 0 || memcmp(hdr + 8, "WAVE", 4) != 0) {
        f_close(file);
        sampLoadErrors[sample] = 1;
        return false;
    }

    uint32_t format = 0;
    uint32_t channels = 0;
    uint32_t rate = 0;
    uint32_t bits = 0;
    uint32_t dataOffset = 0;
    uint32_t dataSize = 0;
    bool haveFmt = false;
    bool haveData = false;

    for (int guard = 0; guard < 64; guard++) {
        uint8_t* chdr = sampHdrBuf;
        if (f_read(file, chdr, 8, &br) != FR_OK || br < 8) {
            break;
        }
        uint32_t csize = le32(chdr + 4);
        uint32_t chunkStart = (uint32_t)f_tell(file);

        if (memcmp(chdr, "fmt ", 4) == 0) {
            uint8_t* fmtbuf = sampHdrBuf;
            // 26 bytes hold the real format of an "extensible" file.
            const UINT fmtBytes = csize >= 26 ? 26 : 16;
            if (f_read(file, fmtbuf, fmtBytes, &br) != FR_OK || br < fmtBytes) {
                break;
            }
            format = le16(fmtbuf + 0);
            if (format == 0xFFFE && fmtBytes == 26) {
                format = le16(fmtbuf + 24);
            }
            channels = le16(fmtbuf + 2);
            rate = le32(fmtbuf + 4);
            bits = le16(fmtbuf + 14);
            haveFmt = true;
        } else if (memcmp(chdr, "data", 4) == 0) {
            dataOffset = chunkStart;
            dataSize = csize;
            haveData = true;
        }

        if (haveFmt && haveData) {
            break;
        }
        if (f_lseek(file, chunkStart + csize + (csize & 1)) != FR_OK) {
            break;
        }
    }

    const bool pcm = format == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32);
    const bool ieeeFloat = format == 3 && bits == 32;
    if (!haveFmt || !haveData || (!pcm && !ieeeFloat) || channels == 0 || channels > 2 || rate == 0) {
        f_close(file);
        sampLoadErrors[sample] = 2;
        return false;
    }

    // A recorder that was cut short leaves a wrong size: trust the file.
    const uint32_t fileSize = (uint32_t)f_size(file);
    const uint32_t available = fileSize > dataOffset ? fileSize - dataOffset : 0;
    if (dataSize > available) {
        dataSize = available;
    }

    const uint32_t bytesPerFrame = channels * (bits / 8);
    uint32_t frames = dataSize / bytesPerFrame;
    if (frames == 0) {
        f_close(file);
        sampLoadErrors[sample] = 3;
        return false;
    }

    // Fill the sample fields used by readFrames()/decode.
    s.channels = (uint8_t)channels;
    s.bitsPerSample = (uint8_t)bits;
    s.isFloat = ieeeFloat;
    s.dataOffset = dataOffset;
    s.frames = frames;
    s.sampleRate = rate;
    s.fileFramePos = 0xFFFFFFFFu; // force a seek
    s.fileOpen = true;

    // Preload the first frames (resident cache) starting at frame 0.
    prepareLoadPreload(s);
    readPreload(s, 0);
    if (s.preload != nullptr && s.preloadFrames == 0) {
        f_close(file);
        s.fileOpen = false;
        sampLoadErrors[sample] = 5;
        return false;
    }
    s.preloadDirty = false;

    // Waveform overview is built lazily by the editor (sampOverviewTask).
    s.overviewPeak = 0;
    sampOverviewReset(sample, 0, s.frames);

    s.loaded = true;
    sampLoadGenerationValues[sample]++;
    return true;
}

uint32_t sampReadBlock(int sample, uint32_t frame, int16_t* dest, uint32_t frames, int16_t* right) {
    PreenSampSample& s = sampData(sample);
    if (!s.loaded) {
        return 0;
    }
    return readFrames(s, frame, dest, frames, s.channels * (s.bitsPerSample / 8), right);
}

// Find which half of a voice currently holds a *valid* `frame`; -1 if none.
static int halfForFrame(const PreenSampVoiceState& vs, uint32_t frame) {
    for (int h = 0; h < 2; h++) {
        if (frame >= vs.halfStart[h] && frame < vs.halfStart[h] + vs.halfValid[h]) {
            return h;
        }
    }
    return -1;
}

// Takes a second free slot for the right channel of the voice, if there is one.
static void takeRightSlot(int v) {
    for (int r = 0; r < PREENSAMP_MAX_VOICES; r++) {
        if (!sampVoices[r].active) {
            sampVoices[r].active = true;
            sampVoices[r].isRight = true;
            sampVoices[r].rightSlot = -1;
            sampVoices[r].fillHalf = -1;
            sampVoices[r].sample = sampVoices[v].sample;
            sampVoices[r].generation = sampVoices[r].generation + 1;
            sampVoices[r].owner = sampVoices[r].owner + 1;
            sampVoices[v].rightSlot = (int8_t)r;
            return;
        }
    }
}

static void freeRightSlot(int v) {
    const int r = sampVoices[v].rightSlot;
    if (r >= 0) {
        sampVoices[r].active = false;
        sampVoices[r].isRight = false;
        sampVoices[v].rightSlot = -1;
    }
}

int sampVoiceAcquire(int sample, bool stereo) {
    if (sample < 0 || sample >= PREENSAMP_MAX_SAMPLES) {
        return -1;
    }
    for (int v = 0; v < PREENSAMP_MAX_VOICES; v++) {
        if (!sampVoices[v].active) {
            sampVoices[v].active = true;
            sampVoices[v].fillHalf = -1;
            sampVoices[v].seekPending = true;
            sampVoices[v].sample = (uint8_t)sample;
            sampVoices[v].generation = sampVoices[v].generation + 1;
            sampVoices[v].owner = sampVoices[v].owner + 1;
            sampVoices[v].rightSlot = -1;
            sampVoices[v].isRight = false;
            if (stereo) {
                takeRightSlot(v);
            }
            return v;
        }
    }
    return -1;
}

PreenSampVoiceState& sampVoice(int v) {
    if (v < 0 || v >= PREENSAMP_MAX_VOICES) {
        v = 0;
    }
    return sampVoices[v];
}

void sampVoiceRelease(int v) {
    if (v < 0 || v >= PREENSAMP_MAX_VOICES) {
        return;
    }
    freeRightSlot(v);
    sampVoices[v].active = false;
    sampVoices[v].fillHalf = -1;
}

void sampVoiceSetStereo(int v, bool stereo) {
    if (v < 0 || v >= PREENSAMP_MAX_VOICES || stereo == (sampVoices[v].rightSlot >= 0)) {
        return;
    }
    if (stereo) {
        takeRightSlot(v);
        if (sampVoices[v].rightSlot < 0) {
            return;
        }
    } else {
        freeRightSlot(v);
    }
    // The buffers hold the other format.
    PreenSampVoiceState& vs = sampVoices[v];
    vs.generation = vs.generation + 1;
    vs.halfValid[0] = 0;
    vs.halfValid[1] = 0;
    vs.fillHalf = -1;
    vs.seekPending = true;
}

void sampVoiceReset(int v, uint32_t startFrame) {
    if (v < 0 || v >= PREENSAMP_MAX_VOICES) {
        return;
    }
    PreenSampVoiceState& vs = sampVoices[v];
    vs.active = true;
    vs.generation = vs.generation + 1;
    vs.playFrame = startFrame;
    // Both halves are empty: planRefill() fills them after the preload window.
    vs.halfStart[0] = startFrame;
    vs.halfStart[1] = startFrame;
    vs.halfValid[0] = 0;
    vs.halfValid[1] = 0;
    vs.halfLen[0] = 0;
    vs.halfLen[1] = 0;
    vs.fillHalf = -1;
    vs.seekPending = true;
    vs.loopStart = 0;
    vs.loopEnd = 0;
    vs.loopActive = false;
    vs.tailEnd = 0;
}

// Raise the SD read-cost peak. `full` is the length of the buffer, in frames, and
// `offset` is where the head was when the read finished, measured from the start of
// the buffer it was reading.
// 0 % means the head had just entered the buffer (the read was instant), 100 %
// means the head had already left it.
static inline void raiseLoad(uint32_t offset, uint32_t full) {
    if (full == 0) {
        return;
    }
    uint32_t o = offset < full ? offset : full;
    uint32_t pct = (o * 100u) / full;
    if (pct > sampLoadMaxPercent) {
        sampLoadMaxPercent = (uint8_t)pct;
    }
}

// --- Buffered-range model ---------------------------------------------------
//
// Three read-only caches hold sample frames: the preload window of the sample and the
// voice's two stream halves. Each is just a frame range. What the head needs is
// the next 2*H frames *in travel order*: up to the loop end, then on from the loop
// start. A buffer is reassigned only when it holds none of those frames, so the
// wrap reuses what is already resident.

// The next 2*H frames never need more than two ranges: one before the wrap, one
// after.
struct PlayRange {
    uint32_t start; // first frame, inclusive
    uint32_t end;   // last frame + 1
};

static const uint32_t kStreamWindow = 2 * PREENSAMP_STREAM_HALF;

// Ranges covering the next kStreamWindow frames in travel order.
static int buildNeededRanges(const PreenSampSample& s, const PreenSampVoiceState& vs, PlayRange* out) {
    const uint32_t head = vs.playFrame;
    const uint32_t loopStart = vs.loopStart;
    const uint32_t loopEnd = vs.loopEnd;
    // A one-frame loop is still a loop: `loopEnd == loopStart + 1`. Treating it
    // as one-shot made the streamer read a full window ahead for nothing.
    const bool looping = vs.loopActive && loopEnd > loopStart && head < loopEnd;

    if (!looping) {
        if (head >= s.frames) {
            return 0;
        }
        uint32_t end = head + kStreamWindow;
        // One-shot: nothing past `end + release tail` is ever played, so do not
        // read a whole window ahead of it (tailEnd == 0 means "not known yet").
        if (vs.tailEnd > head && end > vs.tailEnd) {
            end = vs.tailEnd;
        }
        if (end > s.frames) {
            end = s.frames;
        }
        out[0] = PlayRange{head, end};
        return 1;
    }

    const uint32_t toEnd = loopEnd - head;
    if (toEnd >= kStreamWindow) {
        out[0] = PlayRange{head, head + kStreamWindow};
        return 1;
    }
    out[0] = PlayRange{head, loopEnd};
    if (head <= loopStart) {
        return 1; // the attack: the whole loop is already in the range
    }
    // Stop at the head: a short loop is resident in full, and no frame is needed
    // twice.
    uint32_t wrapEnd = loopStart + kStreamWindow - toEnd;
    if (wrapEnd > head) {
        wrapEnd = head;
    }
    out[1] = PlayRange{loopStart, wrapEnd};
    return 2;
}

// End of the buffer interval covering `frame`, or 0 when nothing holds it.
static uint32_t coveredEnd(const PreenSampSample& s, const PreenSampVoiceState& vs, uint32_t frame) {
    uint32_t best = 0;
    if (frame >= s.preloadStart && frame < s.preloadStart + s.preloadFrames) {
        best = s.preloadStart + s.preloadFrames;
    }
    for (int h = 0; h < 2; ++h) {
        if (frame >= vs.halfStart[h] && frame < vs.halfStart[h] + vs.halfValid[h]) {
            uint32_t e = vs.halfStart[h] + vs.halfValid[h];
            if (e > best) {
                best = e;
            }
        }
    }
    return best;
}

// How much of the window is resident, and where the first hole is.
struct NeededGap {
    uint32_t gapStart; // first frame the head will need and does not have
    uint32_t gapLen;   // length of that missing run (0 = nothing missing)
    uint32_t covered;  // frames present before the hole
    uint32_t total;    // frames in the window (clipped at the end of the file)
};

// Walk the window forward, jumping buffer to buffer. Only two ranges and three
// buffers, and a forward loop's two ranges never overlap, so this stays tiny and
// is safe to call from the audio ISR.
static NeededGap measureNeeded(const PreenSampSample& s, const PreenSampVoiceState& vs) {
    NeededGap result = NeededGap{0, 0, 0, 0};
    PlayRange ranges[2];
    const int count = buildNeededRanges(s, vs, ranges);

    for (int i = 0; i < count; ++i) {
        const PlayRange& r = ranges[i];
        if (r.end <= r.start) {
            continue;
        }
        result.total += r.end - r.start;
        uint32_t f = r.start;
        while (f < r.end) {
            uint32_t e = coveredEnd(s, vs, f);
            if (e == 0) {
                result.gapStart = f;
                result.gapLen = r.end - f;
                return result;
            }
            if (e > r.end) {
                e = r.end;
            }
            result.covered += e - f;
            f = e;
        }
    }
    return result;
}

bool sampReadFrame(int v, uint32_t frame, int16_t& left, int16_t& right) {
    if (v < 0 || v >= PREENSAMP_MAX_VOICES) {
        return false;
    }
    const PreenSampVoiceState& vs = sampVoices[v];
    PreenSampSample& s = sampData(vs.sample);
    if (!s.loaded) {
        return false;
    }
    if (frame >= s.preloadStart && frame < s.preloadStart + s.preloadFrames) {
        const uint32_t index = frame - s.preloadStart;
        if (vs.rightSlot >= 0 && s.preloadRight != nullptr) {
            left = s.preload[index];
            right = s.preloadRight[index];
        } else {
            left = preloadMono(s, index);
            right = left;
        }
        return true;
    }
    if (!s.streaming) {
        return false;
    }
    int h = halfForFrame(vs, frame);
    if (h < 0) {
        if (vs.seekPending) {
            // The half was re-anchored under the head and is still being filled:
            // the refill moving the window, not the card being slow. It costs a
            // sample or two and is masked by the envelope, so it must not raise
            // the load alarm.
            return false;
        }
        // A frame the head asked for is missing with no re-anchor in progress:
        // a genuine underrun.
        audioStreamMissCount++;
        raiseLoad(PREENSAMP_STREAM_HALF, PREENSAMP_STREAM_HALF);
        return false;
    }
    const uint32_t index = h * PREENSAMP_STREAM_HALF + (frame - vs.halfStart[h]);
    left = sampStream[v * 2 * PREENSAMP_STREAM_HALF + index];
    right = vs.rightSlot >= 0 ? sampStream[vs.rightSlot * 2 * PREENSAMP_STREAM_HALF + index] : left;
    return true;
}

int sampLoadPeak() {
    return (int)sampLoadMaxPercent;
}

void sampLoadReset() {
    sampLoadMaxPercent = 0;
}


// SD read cost, in %, when a read of `already` + new frames completes: how much of
// the buffer it is playing the head went through meanwhile. A buffer cut short by
// a loop bound can leave more time than it looks, because the next one is already
// there: `margin`, the frames left before the hole, limits the value.
static uint32_t readCostPercent(const PreenSampSample& s, const PreenSampVoiceState& vs, uint32_t already) {
    const uint32_t head = vs.playFrame;
    const int h = halfForFrame(vs, head);
    uint32_t cost = 100; // head outside every buffer: as late as it gets
    if (h >= 0) {
        cost = (head - vs.halfStart[h]) * 100u / vs.halfLen[h];
    } else if (head >= s.preloadStart && head < s.preloadStart + s.preloadFrames) {
        cost = (head - s.preloadStart) * 100u / s.preloadFrames;
    }
    const uint32_t covered = measureNeeded(s, vs).covered;
    const uint32_t margin = covered > already ? covered - already : 0;
    const uint32_t late = margin < PREENSAMP_STREAM_HALF ? (PREENSAMP_STREAM_HALF - margin) * 100u / PREENSAMP_STREAM_HALF : 0;
    return cost < late ? cost : late;
}

// Size of the equal blocks that `total` frames are cut in.
static uint32_t equalBlock(uint32_t total) {
    const uint32_t blocks = (total + PREENSAMP_STREAM_HALF - 1) / PREENSAMP_STREAM_HALF;
    return (total + blocks - 1) / blocks;
}

// Length of the block to load at `start`. A block stops at the loop start, and the
// loop is cut in equal blocks: none is so short that the next one could not be read
// in time, in particular the one after the wrap.
static uint32_t blockLength(const PreenSampSample& s, const PreenSampVoiceState& vs, uint32_t start) {
    const uint32_t loopEnd = vs.loopEnd < s.frames ? vs.loopEnd : s.frames;
    if (!vs.loopActive || loopEnd <= vs.loopStart || start >= loopEnd) {
        const uint32_t left = s.frames - start;
        return left < PREENSAMP_STREAM_HALF ? left : PREENSAMP_STREAM_HALF;
    }
    if (start < vs.loopStart) {
        return equalBlock(vs.loopStart - start);
    }
    const uint32_t total = loopEnd - vs.loopStart;
    const uint32_t length = equalBlock(total);
    // Up to the next cut, wherever `start` is: the blocks fall back on the same
    // cuts after the loop was changed under a playing note.
    const uint32_t offset = start - vs.loopStart;
    const uint32_t next = (offset / length + 1) * length;
    return (next < total ? next : total) - offset;
}

// True when the half holds some of the next `covered` frames that the head will read.
static bool halfInUse(const PreenSampSample& s, const PreenSampVoiceState& vs, int h, uint32_t covered) {
    PlayRange ranges[2];
    const int count = buildNeededRanges(s, vs, ranges);
    const uint32_t start = vs.halfStart[h];
    const uint32_t end = start + vs.halfValid[h];
    for (int i = 0; i < count && covered > 0; ++i) {
        uint32_t len = ranges[i].end - ranges[i].start;
        if (len > covered) {
            len = covered;
        }
        if (start < ranges[i].start + len && end > ranges[i].start) {
            return true;
        }
        covered -= len;
    }
    return false;
}

// The head is in a loop that fits in the two halves.
static bool residentLoop(const PreenSampVoiceState& vs) {
    return vs.loopActive && vs.playFrame >= vs.loopStart && vs.playFrame < vs.loopEnd &&
           vs.loopEnd - vs.loopStart <= kStreamWindow;
}

// Such a loop is needed in full, so a half is never free. When there is a hole (the
// loop was changed under a playing note), replace a half that does not hold a block
// of the loop, but not the one the head is reading. Returns -1 when there is none,
// else moves `start` to the beginning of its block.
static int wrongHalf(const PreenSampVoiceState& vs, uint32_t& start) {
    const uint32_t loopLen = vs.loopEnd - vs.loopStart;
    const uint32_t length = equalBlock(loopLen);
    const int playing = halfForFrame(vs, vs.playFrame);
    for (int h = 0; h < 2; h++) {
        const uint32_t offset = vs.halfStart[h] - vs.loopStart; // huge before the loop
        const bool right = vs.halfValid[h] > 0 && offset < loopLen && offset % length == 0 &&
                           vs.halfLen[h] == (loopLen - offset < length ? loopLen - offset : length);
        if (h != playing && !right) {
            start -= (start - vs.loopStart) % length;
            return h;
        }
    }
    return -1;
}

// One SD read decided by planRefill().
struct RefillJob {
    uint8_t sample;
    int half;
    int rightSlot;          // slot of the right channel, -1 = mono
    uint32_t start;         // absolute first frame of the half
    uint32_t already;       // frames the half already holds
    uint32_t end;           // absolute end of the half
    uint32_t want;          // frames to read now
    uint32_t bytesPerFrame;
    uint32_t generation;
};

// After a jump, the missing frames count as dropouts again once the head has enough
// frames in front of it for the next read.
static void endSeek(PreenSampVoiceState& vs, const NeededGap& gap) {
    if (gap.gapLen == 0 || gap.covered >= PREENSAMP_STREAM_HALF / 2) {
        vs.seekPending = false;
    }
}

// Choose the half to refill and move it if needed. A note-on in the audio ISR
// resets the same fields: call it with the interrupts off. Returns false when
// there is nothing to read.
static bool planRefill(int v, uint32_t budgetBytes, RefillJob& job) {
    PreenSampVoiceState& vs = sampVoices[v];
    const PreenSampSample& s = sampData(vs.sample);

    // Everything the head will need is already resident: no SD access at all.
    // This is the short-loop case.
    NeededGap gap = measureNeeded(s, vs);
    endSeek(vs, gap);
    if (gap.gapLen == 0) {
        vs.fillHalf = -1;
        return false;
    }
    if (gap.gapStart >= s.frames) {
        vs.fillHalf = -1;
        return false;
    }

    // The budget ran out before the end of a half: finish it.
    int target = -1;
    for (int h = 0; h < 2; h++) {
        if (vs.halfValid[h] > 0 && vs.halfValid[h] < vs.halfLen[h] && gap.gapStart == vs.halfStart[h] + vs.halfValid[h]) {
            target = h;
        }
    }
    if (target < 0) {
        uint32_t start = gap.gapStart;
        if (residentLoop(vs)) {
            target = wrongHalf(vs, start);
        } else {
            // Load the hole in a half whose frames are all behind the head.
            for (int h = 0; h < 2 && target < 0; h++) {
                if (!halfInUse(s, vs, h, gap.covered)) {
                    target = h;
                }
            }
        }
        if (target < 0) {
            vs.fillHalf = -1;
            return false;
        }
        vs.halfStart[target] = start;
        vs.halfLen[target] = (uint16_t)blockLength(s, vs, start);
        vs.halfValid[target] = 0;
    }

    const uint32_t start = vs.halfStart[target];
    const uint32_t end = start + vs.halfLen[target];
    const uint32_t already = vs.halfValid[target];
    uint32_t want = end - (start + already);
    uint32_t bytesPerFrame = s.channels * (s.bitsPerSample / 8);
    uint32_t budgetFrames = bytesPerFrame > 0 ? budgetBytes / bytesPerFrame : 0;
    if (want > budgetFrames) {
        want = budgetFrames;
    }
    if (want == 0) {
        vs.fillHalf = -1;
        return false;
    }
    job.sample = vs.sample;
    job.half = target;
    job.rightSlot = vs.rightSlot;
    job.start = start;
    job.already = already;
    job.end = end;
    job.want = want;
    job.bytesPerFrame = bytesPerFrame;
    job.generation = vs.generation;
    return true;
}

// Refill one voice's inactive half from the file of its sample. `budgetBytes`
// is the remaining per-iteration read budget; it is decremented by the bytes
// read. Returns the number of source frames filled.
static uint32_t streamVoice(int v, uint32_t& budgetBytes) {
    PreenSampVoiceState& vs = sampVoices[v];
    RefillJob job;

    __disable_irq();
    const bool wanted = planRefill(v, budgetBytes, job);
    __enable_irq();
    if (!wanted) {
        return 0;
    }

    PreenSampSample& s = sampData(job.sample);
    int16_t* dest = sampStream + (v * 2 + job.half) * PREENSAMP_STREAM_HALF + job.already;
    int16_t* right =
        job.rightSlot >= 0 ? sampStream + (job.rightSlot * 2 + job.half) * PREENSAMP_STREAM_HALF + job.already : nullptr;
    const uint32_t got = readFrames(s, job.start + job.already, dest, job.want, job.bytesPerFrame, right);
    budgetBytes -= got * job.bytesPerFrame;

    __disable_irq();
    if (vs.generation == job.generation) {
        // A half is complete once it holds every frame up to its end. That is the
        // moment the read cost is known: how far the head had travelled into the
        // buffer it is playing while this one was being fetched.
        if (job.already + got >= job.end - job.start) {
            raiseLoad(readCostPercent(s, vs, job.already), 100);
        }
        vs.halfValid[job.half] = (uint16_t)(job.already + got);
        vs.fillHalf = (int8_t)job.half;

        endSeek(vs, measureNeeded(s, vs));
    }
    __enable_irq();
    return got;
}

// Frames the head can read before it starves; used to order refills.
static uint32_t voiceLookahead(const PreenSampVoiceState& vs) {
    const PreenSampSample& s = sampData(vs.sample);
    NeededGap gap = measureNeeded(s, vs);
    return gap.covered;
}

// Main-loop service for the whole engine: apply pending preload reloads for
// every sample, then run one streaming pass over the shared voice pool. Called
// once per preenfm3Loop(), not per engine, because the pool is shared.
void sampGlobalTask() {
    if (sampMode) {
        return;
    }
    const uint32_t nowMs = HAL_GetTick();
    for (int i = 0; i < PREENSAMP_MAX_SAMPLES; i++) {
        uint32_t appliedStart = 0;
        sampMaintenanceTask(i, nowMs, appliedStart);
    }
    sampStreamTask();
}

void sampStreamTask() {
    if (sampMode) {
        return;
    }
    uint32_t budgetBytes = PREENSAMP_FILL_BUDGET_BYTES;

    // Fill the most-starved voice first so a fast (high-pitched) read head gets
    // its data ahead of a slower one. Pick the minimum lookahead each pass.
    bool done[PREENSAMP_MAX_VOICES] = {false, false, false, false};
    for (int pass = 0; pass < PREENSAMP_MAX_VOICES && budgetBytes > 0; pass++) {
        int pick = -1;
        uint32_t pickLookahead = 0xFFFFFFFFu;
        for (int v = 0; v < PREENSAMP_MAX_VOICES; v++) {
            const PreenSampVoiceState& vs = sampVoices[v];
            if (done[v] || !vs.active || vs.isRight) {
                continue;
            }
            const PreenSampSample& s = sampData(vs.sample);
            if (!s.loaded || !s.streaming) {
                continue;
            }
            uint32_t la = voiceLookahead(vs);
            if (pick < 0 || la < pickLookahead) {
                pick = v;
                pickLookahead = la;
            }
        }
        if (pick < 0) {
            break;
        }
        done[pick] = true;
        streamVoice(pick, budgetBytes);
    }
}

// --- Preload window reload (debounced) -------------------------------------

void sampMarkPreloadDirty(int sample, uint32_t startFrame, uint32_t nowMs) {
    if (sample < 0 || sample >= PREENSAMP_MAX_SAMPLES) {
        return;
    }
    PreenSampSample& s = sampData(sample);
    s.pendingStart = startFrame;
    s.preloadChangeMs = nowMs;
    s.preloadDirty = true;
}

bool sampMaintenanceTask(int sample, uint32_t nowMs, uint32_t& appliedStart) {
    if (sample < 0 || sample >= PREENSAMP_MAX_SAMPLES) {
        return false;
    }
    PreenSampSample& s = sampData(sample);
    if (!s.preloadDirty || !s.loaded) {
        return false;
    }
    if ((uint32_t)(nowMs - s.preloadChangeMs) < PREENSAMP_PRELOAD_DEBOUNCE_MS) {
        return false;
    }
    // Reload the window to start exactly at the requested frame.
    uint32_t sf = s.pendingStart;
    if (sf >= s.frames) {
        sf = s.frames > 0 ? s.frames - 1 : 0;
    }
    // A playing note must not read the buffer while it is filled.
    __disable_irq();
    emptyPreload(s);
    __enable_irq();
    readPreload(s, sf);
    s.preloadDirty = false;
    // Active voices of this sample must re-anchor onto the new window.
    for (int v = 0; v < PREENSAMP_MAX_VOICES; v++) {
        if (sampVoices[v].active && sampVoices[v].sample == (uint8_t)sample) {
            sampVoices[v].seekPending = true;
        }
    }
    appliedStart = sf;
    return true;
}

// --- Sample browser (0:/samples) -------------------------------------------

#define PREENSAMP_SAMPLE_DIR "0:/samples"

// With the other FatFs objects, in non-cacheable memory.
__attribute__((section(".ram_d2c"))) static DIR sampDir;
__attribute__((section(".ram_d2c"))) static FILINFO sampFileInfo;

// CPU-only: FatFs fills sampFileInfo, not this list.
__attribute__((section(".ram_d2"))) static char sampNames[PREENSAMP_MAX_FILES][13];
static int sampCountValue = -1; // -1 = not scanned yet
static int sampCurrentSampleValues[PREENSAMP_MAX_SAMPLES] = {-1, -1, -1, -1, -1, -1};

static bool hasWavExtension(const char* name) {
    int len = 0;
    while (name[len] != 0) {
        len++;
    }
    if (len < 4) {
        return false;
    }
    char a = name[len - 4];
    char b = name[len - 3];
    char c = name[len - 2];
    char d = name[len - 1];
    if (a != '.') {
        return false;
    }
    // WAV / wav / WaV ...
    return (b == 'w' || b == 'W') && (c == 'a' || c == 'A') && (d == 'v' || d == 'V');
}

// Pointer to the file name part of a path ("0:/samples/kick.wav" -> "kick.wav").
static const char* pathBaseName(const char* path) {
    const char* base = path;
    for (const char* p = path; *p != 0; ++p) {
        if (*p == '/' || *p == ':') {
            base = p + 1;
        }
    }
    return base;
}

int sampScanSamples() {
    sampCountValue = 0;
    const SdProfStamp profStart = sdProfStart();
    FRESULT res = f_opendir(&sampDir, PREENSAMP_SAMPLE_DIR);
    sdProfEnd(SD_PROF_SCAN, profStart);
    if (res != FR_OK) {
        return 0;
    }
    while (sampCountValue < PREENSAMP_MAX_FILES) {
        res = f_readdir(&sampDir, &sampFileInfo);
        if (res != FR_OK || sampFileInfo.fname[0] == 0) {
            break;
        }
        if (sampFileInfo.fattrib & AM_DIR) {
            continue;
        }
        if (!hasWavExtension(sampFileInfo.fname)) {
            continue;
        }
        char* dst = sampNames[sampCountValue];
        int k = 0;
        while (k < 12 && sampFileInfo.fname[k] != 0) {
            dst[k] = sampFileInfo.fname[k];
            k++;
        }
        dst[k] = 0;
        sampCountValue++;
    }
    f_closedir(&sampDir);

    // Alphabetical order. FatFs returns upper-case 8.3 names, so a plain
    // strcmp matches the bank listing's ordering.
    selectionSort(sampNames, sampCountValue, [](const char* a, const char* b) { return strcmp(a, b) < 0; });

    // Keep each browser selection on its loaded file after the re-sort.
    for (int k = 0; k < PREENSAMP_MAX_SAMPLES; k++) {
        if (sampPaths[k][0] == 0) {
            continue;
        }
        const char* base = pathBaseName(sampPaths[k]);
        for (int i = 0; i < sampCountValue; i++) {
            if (strcmp(sampNames[i], base) == 0) {
                sampCurrentSampleValues[k] = i + 1; // 0 is the built-in sample
                break;
            }
        }
    }
    return sampCountValue;
}

int sampCount() {
    if (sampCountValue < 0) {
        sampScanSamples();
    }
    // Index 0 is the built-in sample, so the browser always has one entry.
    return (sampCountValue < 0 ? 0 : sampCountValue) + 1;
}

void sampInvalidateSamples() {
    sampCountValue = -1;
}

const char* sampSampleName(int index) {
    if (index < 0 || index >= sampCount()) {
        return "";
    }
    if (index == 0) {
        return PREENSAMP_DEFAULT_SAMPLE_NAME;
    }
    return sampNames[index - 1];
}

int sampCurrentSample(int sample) {
    if (sample < 0 || sample >= PREENSAMP_MAX_SAMPLES) {
        return -1;
    }
    return sampCurrentSampleValues[sample];
}

static bool loadFromSampleDir(int sample, const char* name) {
    char path[48];
    int n = 0;
    const char* dir = PREENSAMP_SAMPLE_DIR;
    while (dir[n] != 0) {
        path[n] = dir[n];
        n++;
    }
    path[n++] = '/';
    for (int k = 0; name[k] != 0 && n < (int)sizeof(path) - 1; k++) {
        path[n++] = name[k];
    }
    path[n] = 0;
    return sampLoadWav(sample, path);
}

bool sampLoadSample(int sample, int index) {
    if (sample < 0 || sample >= PREENSAMP_MAX_SAMPLES) {
        return false;
    }
    int count = sampCount();
    if (count == 0) {
        sampScanSamples();
        count = sampCount();
    }
    if (index < 0 || index >= count) {
        return false;
    }
    if (index == 0) {
        return sampLoadDefault(sample);
    }
    if (loadFromSampleDir(sample, sampNames[index - 1])) {
        sampCurrentSampleValues[sample] = index;
        return true;
    }
    return false;
}

bool sampLoadSampleByName(int sample, const char* name) {
    if (sample < 0 || sample >= PREENSAMP_MAX_SAMPLES || name == nullptr || name[0] == 0) {
        return false;
    }
    if (!loadFromSampleDir(sample, name)) {
        return false;
    }
    // -1 when the folder holds more files than the browser lists.
    sampCurrentSampleValues[sample] = sampFindSampleByName(name);
    return true;
}

void sampMarkTake(int sample) {
    if (sample >= 0 && sample < PREENSAMP_MAX_SAMPLES) {
        sampIsTakeFlags[sample] = true;
        sampNewTakeFlags[sample] = true;
    }
}

bool sampIsTake(int sample) {
    return sample >= 0 && sample < PREENSAMP_MAX_SAMPLES && sampIsTakeFlags[sample];
}

bool sampConsumeNewTake(int sample) {
    if (sample < 0 || sample >= PREENSAMP_MAX_SAMPLES || !sampNewTakeFlags[sample]) {
        return false;
    }
    sampNewTakeFlags[sample] = false;
    return true;
}

// Load the built-in flash sample (browser index 0). It is mu-law in flash and
// decoded by readFrames(), so it behaves like a 16-bit mono file everywhere
// else, but needs no FatFs call: safe before the SD card is mounted.
bool sampLoadDefault(int sample) {
    if (sample < 0 || sample >= PREENSAMP_MAX_SAMPLES) {
        return false;
    }
    sampLoadErrors[sample] = 0;
    sampIsTakeFlags[sample] = false;
    sampNewTakeFlags[sample] = false;
    if (!takePlace(sample)) {
        sampPaths[sample][0] = 0;
        sampCurrentSampleValues[sample] = 0;
        sampLoadGenerationValues[sample]++;
        return true;
    }
    PreenSampSample& s = sampData(sample);

    s.loaded = false;
    s.streaming = false;
    releaseVoicesOf(sample);
    closeFiles(sample);
    sampPaths[sample][0] = 0;

    s.channels = 1;
    s.bitsPerSample = 16; // format after decoding, see readFrames()
    s.isFloat = false;
    s.dataOffset = 0;
    s.frames = preensampDefaultSample_Frames;
    s.sampleRate = preensampDefaultSample_Rate;
    s.fileFramePos = 0;
    s.fileOpen = false;
    s.fromFlash = true;

    prepareLoadPreload(s);
    readPreload(s, 0);
    s.preloadDirty = false;

    s.overviewPeak = 0;
    sampOverviewReset(sample, 0, s.frames);

    s.loaded = true;
    sampCurrentSampleValues[sample] = 0; // the built-in sample's browser index
    sampLoadGenerationValues[sample]++;
    return true;
}

// FatFs returns upper-case 8.3 names while a pushed path or a stored preset name
// keeps the host's case: compare case-insensitively.
static bool sameNameNoCase(const char* a, const char* b) {
    while (*a != 0 && *b != 0) {
        char ca = *a;
        char cb = *b;
        if (ca >= 'A' && ca <= 'Z') {
            ca = (char)(ca - 'A' + 'a');
        }
        if (cb >= 'A' && cb <= 'Z') {
            cb = (char)(cb - 'A' + 'a');
        }
        if (ca != cb) {
            return false;
        }
        ++a;
        ++b;
    }
    return *a == 0 && *b == 0;
}

bool sampLoadedPathIs(int sample, const char* relPath) {
    if (sample < 0 || sample >= PREENSAMP_MAX_SAMPLES || relPath == nullptr || sampPaths[sample][0] == 0) {
        return false;
    }
    // Compare base names only (ignore directory and volume prefix).
    return sameNameNoCase(pathBaseName(sampPaths[sample]), pathBaseName(relPath));
}

const char* sampLoadedSampleName(int sample) {
    if (sample < 0 || sample >= PREENSAMP_MAX_SAMPLES || sampPaths[sample][0] == 0) {
        return "";
    }
    return pathBaseName(sampPaths[sample]);
}

int sampFindSampleByName(const char* name) {
    if (name == nullptr || name[0] == 0) {
        return -1;
    }
    if (sampCountValue < 0) {
        sampScanSamples();
    }
    // Index 0 is the built-in sample, which has no card file: walk the SD
    // entries and return their browser index (i + 1).
    const int count = sampCountValue < 0 ? 0 : sampCountValue;
    for (int i = 0; i < count; i++) {
        if (sameNameNoCase(sampNames[i], name)) {
            return i + 1;
        }
    }
    return -1;
}

bool sampReloadCurrent(int sample) {
    if (sample < 0 || sample >= PREENSAMP_MAX_SAMPLES || sampPaths[sample][0] == 0) {
        return false;
    }
    return sampLoadWav(sample, sampPaths[sample]);
}

void sampClearCurrent(int sample) {
    if (sample < 0 || sample >= PREENSAMP_MAX_SAMPLES) {
        return;
    }
    sampClearSample(sample);
    sampPaths[sample][0] = 0;
    sampCurrentSampleValues[sample] = -1;
    sampLoadGenerationValues[sample]++;
    // Never leave the timbre silent: fall back to the built-in sample.
    sampLoadDefault(sample);
}

uint16_t sampLoadGeneration(int sample) {
    if (sample < 0 || sample >= PREENSAMP_MAX_SAMPLES) {
        return 0;
    }
    return sampLoadGenerationValues[sample];
}

// --- Waveform overview (lazy, a few columns per call) ----------------------

// Frames sampled per column (window) when streaming from SD.
#define PREENSAMP_OVERVIEW_WINDOW 128

void sampOverviewReset(int sample, uint32_t startFrame, uint32_t frames) {
    if (sample < 0 || sample >= PREENSAMP_MAX_SAMPLES) {
        return;
    }
    PreenSampSample& s = sampData(sample);
    if (sampOverviewFileOpen && sampOverviewSample == sample) {
        f_close(&sampOverviewFile);
        sampOverviewFileOpen = false;
        sampOverviewSample = -1;
    }
    s.overviewStart = startFrame;
    s.overviewFrames = frames;
    s.overviewNextCol = 0;
    s.overviewValid = false;
    // overviewPeak is deliberately kept: while the new window is being built
    // the plot is scaled with the previous window's peak instead of dropping to
    // the raw full scale, which made the trace flat for the whole rebuild.
}

bool sampOverviewValid(int sample) {
    if (sample < 0 || sample >= PREENSAMP_MAX_SAMPLES) {
        return false;
    }
    return sampData(sample).overviewValid;
}

int16_t sampOverviewMin(int sample, int col) {
    if (sample < 0 || sample >= PREENSAMP_MAX_SAMPLES || col < 0 || col >= PREENSAMP_OVERVIEW_COLS) {
        return 0;
    }
    return sampData(sample).overviewMin[col];
}

int16_t sampOverviewMax(int sample, int col) {
    if (sample < 0 || sample >= PREENSAMP_MAX_SAMPLES || col < 0 || col >= PREENSAMP_OVERVIEW_COLS) {
        return 0;
    }
    return sampData(sample).overviewMax[col];
}

int16_t sampOverviewPeak(int sample) {
    if (sample < 0 || sample >= PREENSAMP_MAX_SAMPLES) {
        return 0;
    }
    return sampData(sample).overviewPeak;
}

// Build one column: scan `count` frames from absolute frame `start`, track the
// min/max and store them.
static void buildOverviewColumn(PreenSampSample& s, int col, uint32_t start, uint32_t count) {
    int16_t mn = 32767;
    int16_t mx = -32768;
    bool any = false;

    if (count == 0) {
        s.overviewMin[col] = 0;
        s.overviewMax[col] = 0;
        return;
    }

    if (start >= s.preloadStart && start + count <= s.preloadStart + s.preloadFrames) {
        // Fully inside the resident preload window: no SD access.
        uint32_t base = start - s.preloadStart;
        for (uint32_t i = 0; i < count; i++) {
            int16_t v = preloadMono(s, base + i);
            if (v < mn) {
                mn = v;
            }
            if (v > mx) {
                mx = v;
            }
            any = true;
        }
    } else if (s.fromFlash) {
        // Built-in sample: decode the flash bytes directly, no file handle.
        uint32_t end = start + count;
        if (end > s.frames) {
            end = s.frames;
        }
        for (uint32_t f = start; f < end; f++) {
            int16_t v = preensampDefaultSample_Table[preensampDefaultSample_Data[f]];
            if (v < mn) {
                mn = v;
            }
            if (v > mx) {
                mx = v;
            }
            any = true;
        }
    } else if (sampOverviewFileOpen) {
        // Read a small window from SD through the OVERVIEW file handle (its own
        // cursor), so streaming is never disturbed.
        uint32_t bytesPerFrame = s.channels * (s.bitsPerSample / 8);
        uint32_t perChunk = sizeof(sampOverviewChunk) / bytesPerFrame;
        if (perChunk == 0) {
            perChunk = 1;
        }
        uint32_t done = 0;
        while (done < count) {
            uint32_t want = count - done;
            if (want > perChunk) {
                want = perChunk;
            }
            uint32_t frame = start + done;
            SdProfStamp profStart = sdProfStart();
            const FRESULT seekRes = f_lseek(&sampOverviewFile, s.dataOffset + frame * bytesPerFrame);
            sdProfEnd(SD_PROF_SEEK, profStart);
            if (seekRes != FR_OK) {
                break;
            }
            UINT wantBytes = (UINT)(want * bytesPerFrame);
            UINT br = 0;
            profStart = sdProfStart();
            const FRESULT readRes = f_read(&sampOverviewFile, sampOverviewChunk, wantBytes, &br);
            sdProfEnd(SD_PROF_READ, profStart);
            if (readRes != FR_OK || br < wantBytes) {
                break;
            }
            for (uint32_t i = 0; i < want; i++) {
                int16_t v = decodeFrame(sampOverviewChunk + i * bytesPerFrame, s.channels, s.bitsPerSample, s.isFloat);
                if (v < mn) {
                    mn = v;
                }
                if (v > mx) {
                    mx = v;
                }
                any = true;
            }
            done += want;
        }
    }

    if (!any) {
        s.overviewMin[col] = 0;
        s.overviewMax[col] = 0;
        return;
    }
    s.overviewMin[col] = mn;
    s.overviewMax[col] = mx;
}

bool sampOverviewTask(int sample) {
    if (sample < 0 || sample >= PREENSAMP_MAX_SAMPLES) {
        return true;
    }
    PreenSampSample& s = sampData(sample);
    if (s.overviewValid) {
        return true;
    }
    if (!s.loaded || s.frames == 0) {
        s.overviewValid = true;
        return true;
    }

    // Open the overview's own file handle on first use (only when the sample is
    // streamed; a fully-preloaded sample is read from RAM). The handle is shared
    // between samples, so it is reopened whenever the displayed one changes.
    if (s.streaming && !s.fromFlash && sampPaths[sample][0] != 0 &&
        (!sampOverviewFileOpen || sampOverviewSample != sample)) {
        if (sampOverviewFileOpen) {
            f_close(&sampOverviewFile);
            sampOverviewFileOpen = false;
            sampOverviewSample = -1;
        }
        if (f_open(&sampOverviewFile, sampPaths[sample], FA_READ) == FR_OK) {
            sampOverviewFileOpen = true;
            sampOverviewSample = sample;
        }
    }

    // ONE column per call. Each column that misses the preload window costs an
    // f_lseek + f_read on the SD card (~1-3 ms); building 16 at once meant up to
    // 16 random accesses in a single main-loop iteration, which starved the
    // audio buffers. The plot now takes ~124 iterations instead of ~10, which is
    // still a fraction of a second, and never blocks audio for long.
    const int kColsPerCall = 16;
    uint32_t span = s.overviewFrames;
    if (span == 0 || span > s.frames) {
        span = s.frames;
    }

    for (int k = 0; k < kColsPerCall && s.overviewNextCol < PREENSAMP_OVERVIEW_COLS; k++) {
        int col = s.overviewNextCol;
        const uint32_t start = s.overviewStart + (uint32_t)((uint64_t)col * span / PREENSAMP_OVERVIEW_COLS);
        const uint32_t next = s.overviewStart + (uint32_t)((uint64_t)(col + 1) * span / PREENSAMP_OVERVIEW_COLS);
        // The first frame of the next column too: the columns touch each other and
        // draw a continuous line.
        uint32_t window = next - start + 1;
        if (window > PREENSAMP_OVERVIEW_WINDOW) {
            window = PREENSAMP_OVERVIEW_WINDOW;
        }
        if (start >= s.frames) {
            s.overviewMin[col] = 0;
            s.overviewMax[col] = 0;
        } else {
            uint32_t count = s.frames - start;
            if (count > window) {
                count = window;
            }
            buildOverviewColumn(s, col, start, count);
            // Let the incremental drawing use a usable scale straight away: the
            // peak only grows during the build and is recomputed exactly at the
            // end.
            int lo = s.overviewMin[col];
            int hi = s.overviewMax[col];
            if (lo < 0) {
                lo = -lo;
            }
            if (hi < 0) {
                hi = -hi;
            }
            const int m = lo > hi ? lo : hi;
            if (m > s.overviewPeak) {
                s.overviewPeak = (int16_t)(m > 32767 ? 32767 : m);
            }
        }
        s.overviewNextCol++;
    }

    if (s.overviewNextCol >= PREENSAMP_OVERVIEW_COLS) {
        s.overviewValid = true;
        // Peak over all columns, for normalizing the display.
        int peak = 0;
        for (int col = 0; col < PREENSAMP_OVERVIEW_COLS; col++) {
            int lo = s.overviewMin[col];
            int hi = s.overviewMax[col];
            if (lo < 0) {
                lo = -lo;
            }
            if (hi < 0) {
                hi = -hi;
            }
            int m = lo > hi ? lo : hi;
            if (m > peak) {
                peak = m;
            }
        }
        s.overviewPeak = (int16_t)(peak > 32767 ? 32767 : peak);
        // Done: release the overview file handle (streaming keeps its own).
        if (sampOverviewFileOpen && sampOverviewSample == sample) {
            f_close(&sampOverviewFile);
            sampOverviewFileOpen = false;
            sampOverviewSample = -1;
        }
    }
    return s.overviewValid;
}
