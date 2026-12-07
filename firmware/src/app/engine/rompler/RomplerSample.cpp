/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "RomplerSample.h"

#include <string.h>

#include "fatfs.h"

// Sample buffers live in RAM_D1 (cacheable, CPU-written). WAV bytes are read via
// FatFs/DMA into a non-cacheable RAM_D2C chunk, then CPU-copied here, so no
// cache maintenance is needed on the audio path.
__attribute__((section(".ram_d1"))) __attribute__((aligned(32))) static int16_t romplerPreload[ROMPLER_PRELOAD_FRAMES];
__attribute__((section(".ram_d1"))) __attribute__((aligned(32))) static int16_t romplerStream[2 * ROMPLER_STREAM_HALF];
__attribute__((section(".ram_d2c"))) __attribute__((aligned(32))) static uint8_t romplerReadChunk[2048];
// Small header scratch and FIL must be DMA-accessible (SD uses DMA; DTCM is not).
__attribute__((section(".ram_d2c"))) __attribute__((aligned(32))) static uint8_t romplerHdrBuf[64];
__attribute__((section(".ram_d2c"))) static FIL romplerFile;

// The waveform overview uses its OWN file handle and buffer so its seeks never
// disturb the streaming file cursor. Keeping two independent FILs open on the
// same file is allowed by FatFs.
__attribute__((section(".ram_d2c"))) __attribute__((aligned(32))) static uint8_t romplerOverviewChunk[1024];
__attribute__((section(".ram_d2c"))) static FIL romplerOverviewFile;
static bool romplerOverviewFileOpen = false;
static char romplerSamplePath[48]; // path of the loaded sample (for the overview)

static RomplerSample romplerSampleInstance;
static bool romplerSampleInit = false;
static int romplerLoadError = 0;

int romplerLastLoadError() {
    return romplerLoadError;
}

RomplerSample& romplerSample() {
    if (!romplerSampleInit) {
        memset(&romplerSampleInstance, 0, sizeof(romplerSampleInstance));
        romplerSampleInstance.preload = romplerPreload;
        romplerSampleInstance.stream = romplerStream;
        romplerSampleInstance.fillHalf = -1;
        romplerSampleInstance.fileOpen = false;
        romplerSampleInit = true;
    }
    return romplerSampleInstance;
}

void romplerClearSample() {
    RomplerSample& s = romplerSample();
    if (s.fileOpen) {
        f_close(&romplerFile);
        s.fileOpen = false;
    }
    if (romplerOverviewFileOpen) {
        f_close(&romplerOverviewFile);
        romplerOverviewFileOpen = false;
    }
    s.preloadFrames = 0;
    s.frames = 0;
    s.sampleRate = 0;
    s.channels = 0;
    s.bitsPerSample = 0;
    s.loaded = false;
    s.streaming = false;
    s.fillHalf = -1;
    s.playFrame = 0;
    s.halfStart[0] = 0;
    s.halfStart[1] = 0;
    s.halfValid[0] = 0;
    s.halfValid[1] = 0;
}

static uint32_t le16(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static uint32_t le32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

// Decode one interleaved frame (channels samples) to a mono int16.
static int16_t decodeFrame(const uint8_t* p, uint32_t channels, uint32_t bits) {
    int32_t acc = 0;
    const uint32_t bytes = bits / 8;
    for (uint32_t c = 0; c < channels; c++) {
        const uint8_t* s = p + c * bytes;
        int32_t v = 0;
        switch (bits) {
        case 8:
            v = ((int32_t)s[0] - 128) << 8; // unsigned 8-bit
            break;
        case 16:
            v = (int16_t)((uint16_t)s[0] | ((uint16_t)s[1] << 8));
            break;
        case 24: {
            int32_t raw = (int32_t)((uint32_t)s[0] | ((uint32_t)s[1] << 8) | ((uint32_t)s[2] << 16));
            if (raw & 0x800000) {
                raw |= (int32_t)0xFF000000;
            }
            v = raw >> 8; // 24 -> 16 bit
            break;
        }
        case 32: {
            int32_t raw = (int32_t)le32(s);
            v = raw >> 16; // 32 -> 16 bit
            break;
        }
        default:
            v = 0;
            break;
        }
        acc += v;
    }
    return (int16_t)(acc / (int32_t)channels);
}

// Read `frames` decoded mono frames starting at absolute frame `frame` into
// `dest`. Seeks the file if the cursor is not already there. Main loop only.
static uint32_t readFrames(RomplerSample& s, uint32_t frame, int16_t* dest, uint32_t frames, uint32_t bytesPerFrame) {
    if (frames == 0) {
        return 0;
    }
    if (!s.fileOpen || s.fileFramePos != frame) {
        if (f_lseek(&romplerFile, s.dataOffset + frame * bytesPerFrame) != FR_OK) {
            return 0;
        }
        s.fileFramePos = frame;
    }

    const uint32_t chunkBytes = sizeof(romplerReadChunk);
    const uint32_t framesPerChunk = chunkBytes / bytesPerFrame;
    uint32_t done = 0;
    while (done < frames) {
        uint32_t want = frames - done;
        if (want > framesPerChunk) {
            want = framesPerChunk;
        }
        UINT wantBytes = (UINT)(want * bytesPerFrame);
        UINT br = 0;
        if (f_read(&romplerFile, romplerReadChunk, wantBytes, &br) != FR_OK || br < wantBytes) {
            break;
        }
        for (uint32_t i = 0; i < want; i++) {
            dest[done + i] = decodeFrame(romplerReadChunk + i * bytesPerFrame, s.channels, s.bitsPerSample);
        }
        done += want;
    }
    s.fileFramePos += done;
    return done;
}

bool romplerLoadWav(const char* path) {
    romplerLoadError = 0;
    RomplerSample& s = romplerSample();

    // Stop any playback/streaming before touching the buffers.
    s.loaded = false;
    s.streaming = false;
    s.fillHalf = -1;
    if (s.fileOpen) {
        f_close(&romplerFile);
        s.fileOpen = false;
    }
    if (romplerOverviewFileOpen) {
        f_close(&romplerOverviewFile);
        romplerOverviewFileOpen = false;
    }

    // Remember the path so the overview can reopen the file independently.
    {
        int n = 0;
        while (path[n] != 0 && n < (int)sizeof(romplerSamplePath) - 1) {
            romplerSamplePath[n] = path[n];
            n++;
        }
        romplerSamplePath[n] = 0;
    }

    FRESULT fr = f_open(&romplerFile, path, FA_READ);
    if (fr != FR_OK) {
        romplerLoadError = -100 - (int)fr;
        return false;
    }

    uint8_t* hdr = romplerHdrBuf;
    UINT br = 0;
    if (f_read(&romplerFile, hdr, 12, &br) != FR_OK || br < 12 || memcmp(hdr, "RIFF", 4) != 0 || memcmp(hdr + 8, "WAVE", 4) != 0) {
        f_close(&romplerFile);
        romplerLoadError = 1;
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
        uint8_t* chdr = romplerHdrBuf;
        if (f_read(&romplerFile, chdr, 8, &br) != FR_OK || br < 8) {
            break;
        }
        uint32_t csize = le32(chdr + 4);
        uint32_t chunkStart = (uint32_t)f_tell(&romplerFile);

        if (memcmp(chdr, "fmt ", 4) == 0) {
            uint8_t* fmtbuf = romplerHdrBuf;
            if (f_read(&romplerFile, fmtbuf, 16, &br) != FR_OK || br < 16) {
                break;
            }
            format = le16(fmtbuf + 0);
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
        if (f_lseek(&romplerFile, chunkStart + csize + (csize & 1)) != FR_OK) {
            break;
        }
    }

    if (!haveFmt || !haveData || format != 1 /* PCM */ || channels == 0 || (bits != 8 && bits != 16 && bits != 24 && bits != 32) ||
        rate == 0) {
        f_close(&romplerFile);
        romplerLoadError = 2;
        return false;
    }
    if (channels > 2) {
        channels = 2;
    }

    const uint32_t bytesPerFrame = channels * (bits / 8);
    uint32_t frames = dataSize / bytesPerFrame;
    if (frames == 0) {
        f_close(&romplerFile);
        romplerLoadError = 3;
        return false;
    }

    // Fill the sample fields used by readFrames()/decode.
    s.channels = (uint8_t)channels;
    s.bitsPerSample = (uint8_t)bits;
    s.dataOffset = dataOffset;
    s.frames = frames;
    s.sampleRate = rate;
    s.fileFramePos = 0xFFFFFFFFu; // force a seek
    s.fileOpen = true;

    // Preload the first frames (resident cache).
    uint32_t preloadFrames = frames < ROMPLER_PRELOAD_FRAMES ? frames : ROMPLER_PRELOAD_FRAMES;
    uint32_t got = readFrames(s, 0, romplerPreload, preloadFrames, bytesPerFrame);
    if (got == 0) {
        f_close(&romplerFile);
        s.fileOpen = false;
        romplerLoadError = 5;
        return false;
    }
    s.preloadFrames = got;
    s.streaming = frames > got;

    // The stream task anchors and fills the double buffer as playback needs it.
    s.halfStart[0] = got;
    s.halfStart[1] = got + ROMPLER_STREAM_HALF;
    s.halfValid[0] = 0;
    s.halfValid[1] = 0;
    s.fillHalf = -1;
    s.playFrame = 0;

    // Waveform overview is built lazily by the editor (romplerOverviewTask).
    s.overviewNextCol = 0;
    s.overviewValid = false;
    s.overviewPeak = 0;

    s.loaded = true;
    return true;
}

// Find which half currently holds a *valid* `frame`; -1 if none.
static int halfForFrame(const RomplerSample& s, uint32_t frame) {
    for (int h = 0; h < 2; h++) {
        if (frame >= s.halfStart[h] && frame < s.halfStart[h] + s.halfValid[h]) {
            return h;
        }
    }
    return -1;
}

bool romplerReadFrame(uint32_t frame, int16_t& out) {
    const RomplerSample& s = romplerSampleInstance;
    if (!s.loaded) {
        return false;
    }
    if (frame < s.preloadFrames) {
        out = romplerPreload[frame];
        return true;
    }
    if (!s.streaming) {
        return false;
    }
    int h = halfForFrame(s, frame);
    if (h < 0) {
        return false;
    }
    out = romplerStream[h * ROMPLER_STREAM_HALF + (frame - s.halfStart[h])];
    return true;
}

void romplerStreamTask() {
    RomplerSample& s = romplerSampleInstance;
    if (!s.loaded || !s.streaming) {
        return;
    }

    const uint32_t head = s.playFrame;

    // Pick the half the audio needs now (or the first stream half if the head is
    // still in the preload cache).
    int needHalf;
    int h = halfForFrame(s, head);
    if (h >= 0) {
        needHalf = h;
        // Ensure the following half is anchored right after this one.
        int other = 1 - needHalf;
        uint32_t expected = s.halfStart[needHalf] + ROMPLER_STREAM_HALF;
        if (s.halfStart[other] != expected) {
            s.halfStart[other] = expected;
            s.halfValid[other] = 0;
            if (s.fillHalf == other) {
                s.fillHalf = -1;
            }
        }
    } else if (head < s.preloadFrames) {
        // Head in preload: keep the first stream half anchored after it.
        if (s.halfStart[0] != s.preloadFrames) {
            s.halfStart[0] = s.preloadFrames;
            s.halfStart[1] = s.preloadFrames + ROMPLER_STREAM_HALF;
            s.halfValid[0] = 0;
            s.halfValid[1] = 0;
            s.fillHalf = -1;
        }
        needHalf = 0;
    } else {
        // Head jumped (seek / loop wrap) outside the window: re-anchor at head.
        s.halfStart[0] = head;
        s.halfStart[1] = head + ROMPLER_STREAM_HALF;
        s.halfValid[0] = 0;
        s.halfValid[1] = 0;
        s.fillHalf = -1;
        needHalf = 0;
    }

    // Choose a half to fill: the needed one first, then the lookahead half.
    int other = 1 - needHalf;
    int target = -1;
    for (int pass = 0; pass < 2 && target < 0; pass++) {
        int cand = (pass == 0) ? needHalf : other;
        uint32_t start = s.halfStart[cand];
        uint32_t end = start + ROMPLER_STREAM_HALF;
        if (end > s.frames) {
            end = s.frames;
        }
        if (start >= s.frames) {
            continue;
        }
        if (s.halfValid[cand] < (end - start)) {
            target = cand;
        }
    }
    if (target < 0) {
        s.fillHalf = -1;
        return;
    }

    // Fill the target in small chunks (never block for a whole half).
    uint32_t start = s.halfStart[target];
    uint32_t end = start + ROMPLER_STREAM_HALF;
    if (end > s.frames) {
        end = s.frames;
    }
    uint32_t already = s.halfValid[target];
    uint32_t want = end - (start + already);
    const uint32_t kChunk = 1024; // frames per main-loop iteration
    if (want > kChunk) {
        want = kChunk;
    }
    if (want == 0) {
        s.fillHalf = -1;
        return;
    }
    uint32_t bytesPerFrame = s.channels * (s.bitsPerSample / 8);
    int16_t* dest = romplerStream + target * ROMPLER_STREAM_HALF + already;
    uint32_t got = readFrames(s, start + already, dest, want, bytesPerFrame);
    s.halfValid[target] = (uint16_t)(already + got);
    s.fillHalf = (int8_t)target;
}

// --- Sample browser (0:/samples) -------------------------------------------

#define ROMPLER_SAMPLE_DIR "0:/samples"

// DIR holds a sector buffer (FF_FS_TINY == 0), so it must be DMA-accessible.
__attribute__((section(".ram_d2c"))) static DIR romplerDir;
__attribute__((section(".ram_d2c"))) static FILINFO romplerFileInfo;

static char romplerSampleNames[ROMPLER_MAX_FILES][13];
static int romplerSampleCountValue = -1; // -1 = not scanned yet
static int romplerCurrentSampleValue = -1;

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

int romplerScanSamples() {
    romplerSampleCountValue = 0;
    FRESULT res = f_opendir(&romplerDir, ROMPLER_SAMPLE_DIR);
    if (res != FR_OK) {
        return 0;
    }
    while (romplerSampleCountValue < ROMPLER_MAX_FILES) {
        res = f_readdir(&romplerDir, &romplerFileInfo);
        if (res != FR_OK || romplerFileInfo.fname[0] == 0) {
            break;
        }
        if (romplerFileInfo.fattrib & AM_DIR) {
            continue;
        }
        if (!hasWavExtension(romplerFileInfo.fname)) {
            continue;
        }
        char* dst = romplerSampleNames[romplerSampleCountValue];
        int k = 0;
        while (k < 12 && romplerFileInfo.fname[k] != 0) {
            dst[k] = romplerFileInfo.fname[k];
            k++;
        }
        dst[k] = 0;
        romplerSampleCountValue++;
    }
    f_closedir(&romplerDir);
    return romplerSampleCountValue;
}

int romplerSampleCount() {
    if (romplerSampleCountValue < 0) {
        romplerScanSamples();
    }
    return romplerSampleCountValue < 0 ? 0 : romplerSampleCountValue;
}

const char* romplerSampleName(int index) {
    if (index < 0 || index >= romplerSampleCount()) {
        return "";
    }
    return romplerSampleNames[index];
}

int romplerCurrentSample() {
    return romplerCurrentSampleValue;
}

bool romplerLoadSample(int index) {
    int count = romplerSampleCount();
    if (count == 0) {
        romplerScanSamples();
        count = romplerSampleCount();
    }
    if (index < 0 || index >= count) {
        return false;
    }
    char path[48];
    int n = 0;
    const char* dir = ROMPLER_SAMPLE_DIR;
    while (dir[n] != 0) {
        path[n] = dir[n];
        n++;
    }
    path[n++] = '/';
    const char* name = romplerSampleNames[index];
    int k = 0;
    while (name[k] != 0 && n < (int)sizeof(path) - 1) {
        path[n++] = name[k++];
    }
    path[n] = 0;

    if (romplerLoadWav(path)) {
        romplerCurrentSampleValue = index;
        return true;
    }
    return false;
}

// --- Waveform overview (lazy, a few columns per call) ----------------------

// Frames sampled per column (window) when streaming from SD.
#define ROMPLER_OVERVIEW_WINDOW 128

void romplerOverviewReset() {
    RomplerSample& s = romplerSampleInstance;
    if (romplerOverviewFileOpen) {
        f_close(&romplerOverviewFile);
        romplerOverviewFileOpen = false;
    }
    s.overviewNextCol = 0;
    s.overviewValid = false;
    s.overviewPeak = 0;
}

bool romplerOverviewValid() {
    return romplerSampleInstance.overviewValid;
}

int8_t romplerOverviewMin(int col) {
    if (col < 0 || col >= ROMPLER_OVERVIEW_COLS) {
        return 0;
    }
    return romplerSampleInstance.overviewMin[col];
}

int8_t romplerOverviewMax(int col) {
    if (col < 0 || col >= ROMPLER_OVERVIEW_COLS) {
        return 0;
    }
    return romplerSampleInstance.overviewMax[col];
}

int8_t romplerOverviewPeak() {
    return romplerSampleInstance.overviewPeak;
}

// Build one column: scan `count` frames from absolute frame `start`, track the
// min/max and store them scaled to int8.
static void buildOverviewColumn(RomplerSample& s, int col, uint32_t start, uint32_t count) {
    int16_t mn = 32767;
    int16_t mx = -32768;
    bool any = false;

    if (count == 0) {
        s.overviewMin[col] = 0;
        s.overviewMax[col] = 0;
        return;
    }

    if (start + count <= s.preloadFrames) {
        // Fully inside the resident preload: no SD access.
        for (uint32_t i = 0; i < count; i++) {
            int16_t v = romplerPreload[start + i];
            if (v < mn) {
                mn = v;
            }
            if (v > mx) {
                mx = v;
            }
            any = true;
        }
    } else if (romplerOverviewFileOpen) {
        // Read a small window from SD through the OVERVIEW file handle (its own
        // cursor), so streaming is never disturbed.
        uint32_t bytesPerFrame = s.channels * (s.bitsPerSample / 8);
        uint32_t perChunk = sizeof(romplerOverviewChunk) / bytesPerFrame;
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
            if (f_lseek(&romplerOverviewFile, s.dataOffset + frame * bytesPerFrame) != FR_OK) {
                break;
            }
            UINT wantBytes = (UINT)(want * bytesPerFrame);
            UINT br = 0;
            if (f_read(&romplerOverviewFile, romplerOverviewChunk, wantBytes, &br) != FR_OK || br < wantBytes) {
                break;
            }
            for (uint32_t i = 0; i < want; i++) {
                int16_t v = decodeFrame(romplerOverviewChunk + i * bytesPerFrame, s.channels, s.bitsPerSample);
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
    // Scale int16 -> int8.
    s.overviewMin[col] = (int8_t)(mn >> 8);
    s.overviewMax[col] = (int8_t)(mx >> 8);
}

bool romplerOverviewTask() {
    RomplerSample& s = romplerSampleInstance;
    if (s.overviewValid) {
        return true;
    }
    if (!s.loaded || s.frames == 0) {
        s.overviewValid = true;
        return true;
    }

    // Open the overview's own file handle on first use (only when the sample is
    // streamed; a fully-preloaded sample is read from RAM).
    if (s.streaming && !romplerOverviewFileOpen && romplerSamplePath[0] != 0) {
        if (f_open(&romplerOverviewFile, romplerSamplePath, FA_READ) == FR_OK) {
            romplerOverviewFileOpen = true;
        }
    }

    // Build a handful of columns per call so the UI stays responsive.
    const int kColsPerCall = 16;
    uint32_t colFrames = s.frames / ROMPLER_OVERVIEW_COLS;
    if (colFrames == 0) {
        colFrames = 1;
    }
    uint32_t window = colFrames < ROMPLER_OVERVIEW_WINDOW ? colFrames : ROMPLER_OVERVIEW_WINDOW;

    for (int k = 0; k < kColsPerCall && s.overviewNextCol < ROMPLER_OVERVIEW_COLS; k++) {
        int col = s.overviewNextCol;
        uint32_t start = (uint32_t)col * colFrames;
        if (start >= s.frames) {
            s.overviewMin[col] = 0;
            s.overviewMax[col] = 0;
        } else {
            uint32_t count = s.frames - start;
            if (count > window) {
                count = window;
            }
            buildOverviewColumn(s, col, start, count);
        }
        s.overviewNextCol++;
    }

    if (s.overviewNextCol >= ROMPLER_OVERVIEW_COLS) {
        s.overviewValid = true;
        // Peak over all columns, for normalizing the display.
        int peak = 0;
        for (int col = 0; col < ROMPLER_OVERVIEW_COLS; col++) {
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
        s.overviewPeak = (int8_t)(peak > 127 ? 127 : peak);
        // Done: release the overview file handle (streaming keeps its own).
        if (romplerOverviewFileOpen) {
            f_close(&romplerOverviewFile);
            romplerOverviewFileOpen = false;
        }
    }
    return s.overviewValid;
}
