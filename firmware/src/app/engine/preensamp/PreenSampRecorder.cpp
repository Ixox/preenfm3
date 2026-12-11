/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "PreenSampRecorder.h"

#include <string.h>

#include "PreenSampSample.h"
#include "fatfs.h"
#include "sd_profiler.h"
#include "stm32h7xx_hal.h"
#include "usb_audio_input.h"

#define PREENSAMP_SAMPLE_DIR "0:/samples"

// 48 kHz stereo in, 32 kHz mono out: the ratio is exactly 3/2.
#define REC_PHASE_ONE ((uint32_t)1 << 16)
#define REC_STEP      ((uint32_t)((3u * REC_PHASE_ONE) / 2u))

// Staging halves borrowed from sampStream (PREENSAMP_SAMPLER_STAGING int16
// each): 2048 mono frames in, 2048 mono frames out. The tap is already mono, so
// input and output staging are the same size.
#define REC_IN_FRAMES PREENSAMP_SAMPLER_STAGING
#define REC_OUT_MAX   PREENSAMP_SAMPLER_STAGING

// WAV header is padded to 512 bytes so the PCM data starts sector-aligned and
// FatFs can use direct multi-sector writes.
#define REC_HEADER_BYTES 512
#define REC_MAX_ATTEMPTS 99

/*
 * Storage for the USB input tap. The tap is 48 kHz mono, so 4096 frames = 8 KiB
 * = 85 ms: a stall buffer for the longest main-loop stall while the recorder
 * cannot drain it (worst measured f_write() was 39 ms). It lives here, in the
 * engine that consumes it, and is registered at boot, so a build without
 * PreenSamp does not reserve the RAM at all. CPU-only, so it goes to RAM_D2 with
 * the sample buffers.
 */
#define REC_INPUT_RING_FRAMES 4096
#define RAM_D2_SECTION __attribute__((section(".ram_d2")))
static int16_t recInputRing[REC_INPUT_RING_FRAMES] RAM_D2_SECTION __attribute__((aligned(32)));

void sampRecorderInit() {
    usbInputSetRing(recInputRing, REC_INPUT_RING_FRAMES);
}

#define RAM_D2C_SECTION __attribute__((section(".ram_d2c")))

static FIL recFile RAM_D2C_SECTION;
static uint8_t recHeader[REC_HEADER_BYTES] RAM_D2C_SECTION __attribute__((aligned(32)));

static volatile PreenSampRecorderState recState = PREENSAMP_REC_IDLE;
static volatile bool recStartRequested = false;
static volatile bool recStopRequested = false;
static bool recCancelRequested = false;
static bool recFileOpen = false;
static bool recTakeKept = false;

static char recFileName[13] = "";
static uint32_t recFrames = 0;   // frames written to the file
static uint32_t recDropped = 0;  // USB ring frames lost
static uint32_t recLastDropCount = 0;
static uint32_t recWaitStartMs = 0;

// Input chunk (stereo frames) and output chunk (mono frames).
static int16_t* recIn = nullptr;
static int16_t* recOut = nullptr;
static uint32_t recInCount = 0;
static uint32_t recInPos = 0;
static uint32_t recOutCount = 0;

// Resampler state.
static int16_t recPrev = 0;
static int16_t recCur = 0;
static uint32_t recPhase = 0;
static bool recPrimed = false;

static void putLe16(uint8_t* p, uint16_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void putLe32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void buildHeader(uint32_t dataBytes) {
    memset(recHeader, 0, REC_HEADER_BYTES);
    memcpy(recHeader + 0, "RIFF", 4);
    putLe32(recHeader + 4, 504u + dataBytes);
    memcpy(recHeader + 8, "WAVE", 4);
    memcpy(recHeader + 12, "fmt ", 4);
    putLe32(recHeader + 16, 16);
    putLe16(recHeader + 20, 1); // PCM
    putLe16(recHeader + 22, PREENSAMP_REC_CHANNELS);
    putLe32(recHeader + 24, PREENSAMP_REC_SAMPLE_RATE);
    putLe32(recHeader + 28, PREENSAMP_REC_SAMPLE_RATE * PREENSAMP_REC_CHANNELS * (PREENSAMP_REC_BITS / 8));
    putLe16(recHeader + 32, PREENSAMP_REC_CHANNELS * (PREENSAMP_REC_BITS / 8));
    putLe16(recHeader + 34, PREENSAMP_REC_BITS);
    memcpy(recHeader + 36, "JUNK", 4);
    putLe32(recHeader + 40, 460);
    memcpy(recHeader + 504, "data", 4);
    putLe32(recHeader + 508, dataBytes);
}

static void cleanForDma(const void* addr, uint32_t bytes) {
    const uint32_t a = (uint32_t)addr;
    const uint32_t size = (bytes + 31u) & ~31u;
    SCB_CleanDCache_by_Addr((uint32_t*)a, (int32_t)size);
}

// "REC00001.WAV": 8.3 safe, 8-character base name.
static void buildRecName(char* name, int n) {
    name[0] = 'R';
    name[1] = 'E';
    name[2] = 'C';
    name[3] = (char)('0' + (n / 10000) % 10);
    name[4] = (char)('0' + (n / 1000) % 10);
    name[5] = (char)('0' + (n / 100) % 10);
    name[6] = (char)('0' + (n / 10) % 10);
    name[7] = (char)('0' + n % 10);
    name[8] = '.';
    name[9] = 'W';
    name[10] = 'A';
    name[11] = 'V';
    name[12] = 0;
}

static void buildRecPath(char* path, const char* name) {
    int k = 0;
    const char* dir = PREENSAMP_SAMPLE_DIR;
    while (dir[k] != 0) {
        path[k] = dir[k];
        k++;
    }
    path[k++] = '/';
    for (int i = 0; i < 13 && name[i] != 0; i++) {
        path[k++] = name[i];
    }
    path[k] = 0;
}

// First name not on the card, for display on the Record page. Only called when
// the area is repainted (page entry, take finished), so a few f_stat() calls are
// fine; recomputing keeps it right after a rename without extra invalidation.
const char* sampRecorderNextName() {
    static char nextName[13];
    char path[32];
    nextName[0] = 0;
    for (int n = 1; n <= REC_MAX_ATTEMPTS; n++) {
        buildRecName(nextName, n);
        buildRecPath(path, nextName);
        if (f_stat(path, nullptr) == FR_NO_FILE) {
            break;
        }
        nextName[0] = 0;
    }
    return nextName;
}

static bool openNewFile() {
    for (int n = 1; n <= REC_MAX_ATTEMPTS; n++) {
        char name[13];
        buildRecName(name, n);

        char path[32];
        buildRecPath(path, name);

        SdProfStamp profStart = sdProfStart();
        const FRESULT fr = f_open(&recFile, path, FA_CREATE_NEW | FA_WRITE);
        sdProfEnd(SD_PROF_OPEN, profStart);
        if (fr == FR_OK) {
            memcpy(recFileName, name, sizeof(recFileName));
            return true;
        }
        // Only "already exists" is worth retrying with the next number.
        if (fr != FR_EXIST) {
            return false;
        }
    }
    return false;
}

static bool writeHeader() {
    buildHeader(0);
    cleanForDma(recHeader, REC_HEADER_BYTES);
    UINT bw = 0;
    if (f_write(&recFile, recHeader, REC_HEADER_BYTES, &bw) != FR_OK || bw != REC_HEADER_BYTES) {
        return false;
    }
    return true;
}



static void flushOut() {
    if (recOutCount == 0) {
        return;
    }
    const uint32_t bytes = recOutCount * 2;
    cleanForDma(recOut, bytes);
    UINT bw = 0;
    const SdProfStamp profStart = sdProfStart();
    const FRESULT wr = f_write(&recFile, recOut, (UINT)bytes, &bw);
    sdProfEnd(SD_PROF_WRITE, profStart);
    if (wr != FR_OK || bw != bytes) {
        recState = PREENSAMP_REC_ERROR;
        return;
    }
    recFrames += recOutCount;
    recOutCount = 0;
}

static void patchHeader() {
    const uint32_t dataBytes = recFrames * 2;
    uint8_t tmp[4];
    if (f_lseek(&recFile, 4) != FR_OK) {
        return;
    }
    putLe32(tmp, 504u + dataBytes);
    UINT bw = 0;
    if (f_write(&recFile, tmp, 4, &bw) != FR_OK || bw != 4) {
        return;
    }
    if (f_lseek(&recFile, 508) != FR_OK) {
        return;
    }
    putLe32(tmp, dataBytes);
    if (f_write(&recFile, tmp, 4, &bw) != FR_OK || bw != 4) {
        return;
    }
}

static void closeFile() {
    if (!recFileOpen) {
        return;
    }
    patchHeader();
    f_close(&recFile);
    recFileOpen = false;
}

static void removeCurrentFile() {
    if (recFileName[0] == 0) {
        return;
    }
    char path[32];
    int k = 0;
    const char* dir = PREENSAMP_SAMPLE_DIR;
    while (dir[k] != 0) {
        path[k] = dir[k];
        k++;
    }
    path[k++] = '/';
    for (int i = 0; i < 13 && recFileName[i] != 0; i++) {
        path[k++] = recFileName[i];
    }
    path[k] = 0;
    f_unlink(path);
    recFileName[0] = 0;
}

static int recSample = 0; // sample slot the recording is loaded back into

static void autoLoadRecording() {
    sampInvalidateSamples();
    sampScanSamples();
    const int index = sampFindSampleByName(recFileName);
    if (index >= 0) {
        sampLoadSample(recSample, index);
    }
}

// Common exit: the tap is only attached while a take is open.
static void detachTap() {
    usbInputDetach(USB_INPUT_CONSUMER_RECORDER);
}

static void finishRecording() {
    flushOut();
    const bool ok = (recState != PREENSAMP_REC_ERROR) && recFrames > 0;
    const bool empty = (recFrames == 0);
    closeFile();
    detachTap();
    recTakeKept = false;
    // The count describes one take: clear it so the page reads 0 afterwards.
    recDropped = 0;
    if (recCancelRequested) {
        // Abandoned take: delete the file, load nothing.
        recCancelRequested = false;
        removeCurrentFile();
        recState = PREENSAMP_REC_IDLE;
    } else if (ok) {
        recState = PREENSAMP_REC_IDLE;
        autoLoadRecording();
        recTakeKept = true;
    } else if (empty) {
        // Nothing was captured: do not leave an empty file behind.
        removeCurrentFile();
        recState = PREENSAMP_REC_IDLE;
    } else {
        recState = PREENSAMP_REC_ERROR;
    }
}

static bool refillInput() {
    if (recInPos < recInCount) {
        return true;
    }
    recInCount = usbInputRead(USB_INPUT_CONSUMER_RECORDER, recIn, REC_IN_FRAMES);
    recInPos = 0;
    return recInCount > 0;
}

// The tap already downmixed the host stream to mono, so this is a plain copy.
static int16_t takeMonoFrame() {
    return recIn[recInPos++];
}

static void pushSilence(uint32_t frames) {
    while (frames > 0 && recOutCount < REC_OUT_MAX) {
        recOut[recOutCount++] = 0;
        frames--;
    }
}

// Produce 32 kHz mono samples from the 48 kHz stereo ring until the output
// staging is full or the input runs dry.
static void pullFrames() {
    for (;;) {
        if (recOutCount >= REC_OUT_MAX) {
            return;
        }
        if (!recPrimed) {
            if (!refillInput()) {
                return;
            }
            recCur = takeMonoFrame();
            recPrev = recCur;
            recPhase = 0;
            recPrimed = true;
        }
        while (recPhase >= REC_PHASE_ONE) {
            if (!refillInput()) {
                return;
            }
            recPrev = recCur;
            recCur = takeMonoFrame();
            recPhase -= REC_PHASE_ONE;
        }
        const int32_t d = (int32_t)recCur - (int32_t)recPrev;
        recOut[recOutCount++] = (int16_t)(recPrev + (int16_t)((d * (int64_t)recPhase) >> 16));
        recPhase += REC_STEP;
    }
}

bool sampRecorderStart(int sample) {
    // A previous failure must not block a new attempt.
    if (recState == PREENSAMP_REC_ERROR) {
        recState = PREENSAMP_REC_IDLE;
    }
    if (recState != PREENSAMP_REC_IDLE) {
        return false;
    }
    recSample = (sample >= 0 && sample < PREENSAMP_MAX_SAMPLES) ? sample : 0;
    recStartRequested = true;
    recStopRequested = false;
    return true;
}

void sampRecorderCancel() {
    recCancelRequested = true;
    recStopRequested = true;
}

void sampRecorderShutdown() {
    recStartRequested = false;
    if (recState == PREENSAMP_REC_IDLE) {
        return;
    }
    recStopRequested = true;
    // Finish synchronously: the caller is about to leave sampler mode.
    if (recFileOpen) {
        finishRecording();
    } else {
        // No file open yet: nothing to delete, just drop the request.
        recCancelRequested = false;
        detachTap();
        recState = PREENSAMP_REC_IDLE;
    }
    recStopRequested = false;
}

bool sampRecorderActive() {
    return recState == PREENSAMP_REC_WAITING || recState == PREENSAMP_REC_RECORDING;
}

PreenSampRecorderState sampRecorderState() {
    return recState;
}

uint32_t sampRecorderFrames() {
    return recFrames + recOutCount;
}

uint32_t sampRecorderDropped() {
    return recDropped;
}

bool sampRecorderTakeKept() {
    return recTakeKept;
}

void sampRecorderTask() {
    if (!recStartRequested && recState == PREENSAMP_REC_IDLE) {
        return;
    }

    // Start: open the file and wait for the host to stream.
    if (recStartRequested) {
        recStartRequested = false;
        recCancelRequested = false;
        recTakeKept = false;
        recIn = sampStaging();
        if (recIn == nullptr) {
            recState = PREENSAMP_REC_ERROR;
            return;
        }
        recOut = recIn + PREENSAMP_SAMPLER_STAGING;

        recFrames = 0;
        recDropped = 0;
        // Attach now: usbInputPushFrames() does nothing without a consumer, and
        // usbInputStreaming() watches the write position, so without this the
        // WAITING state could never see the host start. The backlog this
        // accumulates is discarded by the re-attach below.
        usbInputAttach(USB_INPUT_CONSUMER_RECORDER);
        recInCount = 0;
        recInPos = 0;
        recOutCount = 0;
        recPrimed = false;
        recPhase = 0;
        recFileName[0] = 0;

        if (!openNewFile() || !writeHeader()) {
            closeFile();
            detachTap();
            recState = PREENSAMP_REC_ERROR;
            return;
        }
        recFileOpen = true;
        recWaitStartMs = HAL_GetTick();
        recState = PREENSAMP_REC_WAITING;
        return;
    }

    if (recState == PREENSAMP_REC_ERROR) {
        if (recStopRequested) {
            recStopRequested = false;
            recCancelRequested = false;
            detachTap();
            recState = PREENSAMP_REC_IDLE;
        }
        return;
    }

    if (recState == PREENSAMP_REC_WAITING) {
        // A stop request while still waiting (Cancel) must not leave an empty
        // file behind.
        const bool timedOut = (uint32_t)(HAL_GetTick() - recWaitStartMs) > 10000u;
        if (recStopRequested || (timedOut && !usbInputStreaming())) {
            recStopRequested = false;
            recCancelRequested = false;
            closeFile();
            removeCurrentFile();
            detachTap();
            recState = PREENSAMP_REC_IDLE;
            return;
        }
        if (!usbInputStreaming()) {
            return;
        }
        // Capture really starts here: re-attach to drop whatever the host
        // streamed while we were waiting, so the wait is not counted as dropped
        // audio and the WAV starts on the current frame.
        usbInputAttach(USB_INPUT_CONSUMER_RECORDER);
        recLastDropCount = usbInputDropped(USB_INPUT_CONSUMER_RECORDER);
        recDropped = 0;
        recState = PREENSAMP_REC_RECORDING;
    }

    if (recState != PREENSAMP_REC_RECORDING) {
        return;
    }

    // Account for frames lost by the ring: keep the timeline roughly aligned.
    const uint32_t dropped = usbInputDropped(USB_INPUT_CONSUMER_RECORDER);
    if (dropped != recLastDropCount) {
        const uint32_t delta = dropped - recLastDropCount;
        recLastDropCount = dropped;
        recDropped += delta;
        pushSilence((delta * 2u) / 3u);
        recPrimed = false;
    }

    pullFrames();

    if (recOutCount >= REC_OUT_MAX) {
        flushOut();
    }
    if (recState == PREENSAMP_REC_ERROR) {
        closeFile();
        return;
    }

    const bool full = (recFrames + recOutCount) >= (PREENSAMP_REC_MAX_DATA_BYTES / 2u);
    if (recStopRequested || full) {
        recStopRequested = false;
        finishRecording();
    }
}
