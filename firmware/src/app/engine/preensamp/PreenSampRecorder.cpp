/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "PreenSampRecorder.h"

#include <math.h>
#include <string.h>

#include "Common.h"
#include "PreenSampSample.h"
#include "Sequencer.h"
#include "fatfs.h"
#include "record_input.h"
#include "sd_profiler.h"
#include "stm32h7xx_hal.h"

#define PREENSAMP_SAMPLE_DIR "0:/samples"

extern Sequencer sequencer;

// Read step in the tap for one frame at 32 kHz. USB: exactly 3/2.
#define REC_PHASE_ONE       ((uint32_t)1 << 16)
#define REC_STEP_USB        ((uint32_t)((3u * REC_PHASE_ONE) / 2u))
#define REC_STEP_INSTRUMENT ((uint32_t)(PREENFM_FREQUENCY / PREENSAMP_REC_SAMPLE_RATE * (float)REC_PHASE_ONE + 0.5f))

// Low-pass of the conversion to 32 kHz: a windowed sinc, tabulated for 32
// positions between two frames.
#define REC_FIR_TAPS      32
#define REC_FIR_PHASES    32
#define REC_FIR_FRAC_BITS 11 // 16-bit phase = 5-bit position + this

// A take starts above this level (-50 dB), a little before it.
#define REC_START_LEVEL     100
#define REC_START_PREROLL   48

// Staging halves borrowed from sampStream (PREENSAMP_SAMPLER_STAGING int16
// each): 1024 stereo frames in, and 2048 mono or 1024 stereo frames out.
#define REC_IN_FRAMES  (PREENSAMP_SAMPLER_STAGING / 2)
#define REC_OUT_VALUES PREENSAMP_SAMPLER_STAGING

// WAV header is padded to 512 bytes so the PCM data starts sector-aligned and
// FatFs can use direct multi-sector writes.
#define REC_HEADER_BYTES 512
#define REC_MAX_ATTEMPTS 99
#define REC_MAX_NUMBER   99999

/*
 * Storage for the audio tap. The tap is 48 kHz stereo, so 4096 frames = 16 KiB
 * = 85 ms: a stall buffer for the longest main-loop stall while the recorder
 * cannot drain it (worst measured f_write() was 39 ms). It lives here, in the
 * engine that consumes it, and is registered at boot, so a build without
 * PreenSamp does not reserve the RAM at all. CPU-only, so it goes to RAM_D2 with
 * the sample buffers.
 */
#define REC_INPUT_RING_FRAMES 4096
#define RAM_D2_SECTION __attribute__((section(".ram_d2")))
static int16_t recInputRing[2 * REC_INPUT_RING_FRAMES] RAM_D2_SECTION __attribute__((aligned(32)));

static int16_t recFir[REC_FIR_PHASES + 1][REC_FIR_TAPS] RAM_D2_SECTION;

// Modified Bessel function, for the Kaiser window.
static float besselI0(float x) {
    float sum = 1.0f;
    float term = 1.0f;
    for (int k = 1; k < 16; k++) {
        term *= (x * 0.5f / (float)k) * (x * 0.5f / (float)k);
        sum += term;
    }
    return sum;
}

static void buildFir() {
    const float pi = 3.14159265f;
    const float cutoff = 2.0f / 3.0f; // 16 kHz, relative to half of 48 kHz
    const float beta = 4.5f;
    for (int p = 0; p <= REC_FIR_PHASES; p++) {
        float taps[REC_FIR_TAPS];
        float sum = 0.0f;
        for (int k = 0; k < REC_FIR_TAPS; k++) {
            const float d = (float)(k - (REC_FIR_TAPS / 2 - 1)) - (float)p / (float)REC_FIR_PHASES;
            const float w = d / (float)(REC_FIR_TAPS / 2);
            const float x = pi * cutoff * d;
            const float sinc = fabsf(x) < 1e-6f ? 1.0f : sinf(x) / x;
            const float inside = 1.0f - w * w;
            taps[k] = sinc * besselI0(beta * sqrtf(inside > 0.0f ? inside : 0.0f));
            sum += taps[k];
        }
        for (int k = 0; k < REC_FIR_TAPS; k++) {
            recFir[p][k] = (int16_t)lrintf(taps[k] / sum * 32768.0f);
        }
    }
}

void sampRecorderInit() {
    buildFir();
    recordInputSetRing(recInputRing, REC_INPUT_RING_FRAMES);
}

#define RAM_D2C_SECTION __attribute__((section(".ram_d2c")))

static FIL recFile RAM_D2C_SECTION;
static uint8_t recHeader[REC_HEADER_BYTES] RAM_D2C_SECTION __attribute__((aligned(32)));
static DIR recDir RAM_D2_SECTION;
static FILINFO recFileInfo RAM_D2_SECTION;

static volatile PreenSampRecorderState recState = PREENSAMP_REC_IDLE;
static volatile bool recStartRequested = false;
static volatile bool recStopRequested = false;
static bool recCancelRequested = false;
static bool recFileOpen = false;
static bool recTakeKept = false;
static bool recMonitor = false;

static char recFileName[13] = "";
static uint32_t recFrames = 0;   // frames written to the file
static uint32_t recDropped = 0;  // tap frames lost
static uint32_t recLastDropCount = 0;
static uint32_t recWaitStartMs = 0;

static uint32_t recChannels = 1; // of the file

// Take in bars.
#define REC_BAR_MARGIN 256 // frames left in the tap, so a bar is seen before they are read
static uint32_t recBars = 0;
static uint32_t recBarCount = 0;    // last bar seen, then the first one of the take
static uint32_t recBarPosition = 0; // of the first bar, in the tap
static bool recBarFound = false;
static uint32_t recTarget = 0;      // length in frames, 0 = not known
static uint32_t recMargin = 0;
static bool recSequencerStarted = false;
static int recLoopSample = -1;

// Input chunk (tap rate) and output chunk (32 kHz), with recChannels values per frame.
// The counts are in frames.
static int16_t* recIn = nullptr;
static int16_t* recOut = nullptr;
static uint32_t recInCount = 0;
static uint32_t recInPos = 0;
static uint32_t recOutCount = 0;

// Resampler state.
static int16_t recHistory[2][2 * REC_FIR_TAPS]; // written twice, so the last taps are contiguous
static int recHistoryPos = 0;
static uint32_t recPhase = 0;
static uint32_t recStep = REC_STEP_USB;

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

static uint32_t recFrameBytes() {
    return recChannels * (PREENSAMP_REC_BITS / 8);
}

static uint32_t recOutMax() {
    return REC_OUT_VALUES / recChannels;
}

static void buildHeader(uint32_t dataBytes) {
    memset(recHeader, 0, REC_HEADER_BYTES);
    memcpy(recHeader + 0, "RIFF", 4);
    putLe32(recHeader + 4, 504u + dataBytes);
    memcpy(recHeader + 8, "WAVE", 4);
    memcpy(recHeader + 12, "fmt ", 4);
    putLe32(recHeader + 16, 16);
    putLe16(recHeader + 20, 1); // PCM
    putLe16(recHeader + 22, (uint16_t)recChannels);
    putLe32(recHeader + 24, PREENSAMP_REC_SAMPLE_RATE);
    putLe32(recHeader + 28, PREENSAMP_REC_SAMPLE_RATE * recFrameBytes());
    putLe16(recHeader + 32, (uint16_t)recFrameBytes());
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

// Number of "RECnnnnn.WAV", or 0 for any other name.
static int recNumber(const char* name) {
    if (strlen(name) != 12 || strncmp(name, "REC", 3) != 0 || strcmp(name + 8, ".WAV") != 0) {
        return 0;
    }
    int n = 0;
    for (int i = 3; i < 8; i++) {
        if (name[i] < '0' || name[i] > '9') {
            return 0;
        }
        n = n * 10 + (name[i] - '0');
    }
    return n;
}

// The number after the highest one on the card, found in one pass over the
// folder. 0 when there is none left.
static int nextRecNumber() {
    int highest = 0;
    if (f_opendir(&recDir, PREENSAMP_SAMPLE_DIR) == FR_OK) {
        while (f_readdir(&recDir, &recFileInfo) == FR_OK && recFileInfo.fname[0] != 0) {
            const int n = recNumber(recFileInfo.fname);
            if (n > highest) {
                highest = n;
            }
        }
        f_closedir(&recDir);
    }
    return highest < REC_MAX_NUMBER ? highest + 1 : 0;
}

const char* sampRecorderNextName() {
    static char nextName[13];
    if (recFileOpen) {
        return recFileName;
    }
    nextName[0] = 0;
    const int n = nextRecNumber();
    if (n > 0) {
        buildRecName(nextName, n);
    }
    return nextName;
}

static bool openNewFile() {
    f_mkdir(PREENSAMP_SAMPLE_DIR); // does nothing when the folder exists
    const int first = nextRecNumber();
    if (first == 0) {
        return false;
    }
    for (int n = first; n < first + REC_MAX_ATTEMPTS && n <= REC_MAX_NUMBER; n++) {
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
    const uint32_t bytes = recOutCount * recFrameBytes();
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
    const uint32_t dataBytes = recFrames * recFrameBytes();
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

static bool autoLoadRecording() {
    sampInvalidateSamples();
    sampScanSamples();
    if (!sampLoadSampleByName(recSample, recFileName)) {
        return false;
    }
    sampMarkTake(recSample);
    return true;
}

// Common exit of a take.
static void detachTap() {
    if (!recMonitor) {
        recordInputDetach(RECORD_INPUT_CONSUMER_RECORDER);
    }
}

// Only when the take started it.
static void stopSequencer() {
    if (recSequencerStarted) {
        recSequencerStarted = false;
        sequencer.stop();
        if (!sequencer.isExternalClockEnabled()) {
            sequencer.rewind();
        }
    }
}

static void startSequencer() {
    if (!sequencer.isRunning()) {
        if (!sequencer.isExternalClockEnabled()) {
            sequencer.rewind();
        }
        recSequencerStarted = true;
        sequencer.start();
    }
}

static void finishRecording() {
    stopSequencer();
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
        // The Name page renames or deletes the loaded sample: offer it only when
        // that sample is the take.
        recTakeKept = autoLoadRecording();
        if (recTakeKept && recTarget != 0 && recFrames == recTarget) {
            recLoopSample = recSample;
        }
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
    const uint32_t available = recordInputAvailable(RECORD_INPUT_CONSUMER_RECORDER);
    const uint32_t count = available > recMargin ? available - recMargin : 0;
    recInCount = recordInputRead(RECORD_INPUT_CONSUMER_RECORDER, recIn, count < REC_IN_FRAMES ? count : REC_IN_FRAMES);
    recInPos = 0;
    if (recChannels == 1) {
        for (uint32_t i = 0; i < recInCount; i++) {
            recIn[i] = recordInputMix(recIn[2 * i], recIn[2 * i + 1]);
        }
    }
    return recInCount > 0;
}

static void takeFrame() {
    for (uint32_t c = 0; c < recChannels; c++) {
        const int16_t v = recIn[recInPos * recChannels + c];
        recHistory[c][recHistoryPos] = v;
        recHistory[c][recHistoryPos + REC_FIR_TAPS] = v;
    }
    recInPos++;
    recHistoryPos = (recHistoryPos + 1) % REC_FIR_TAPS;
}

static int32_t filterFrame(uint32_t channel, const int16_t* taps) {
    const int16_t* in = recHistory[channel] + recHistoryPos; // oldest first
    int64_t sum = 0;
    for (int k = 0; k < REC_FIR_TAPS; k++) {
        sum += (int32_t)in[k] * taps[k];
    }
    return (int32_t)(sum >> 15);
}

static void pushSilence(uint32_t frames) {
    while (frames > 0 && recOutCount < recOutMax()) {
        for (uint32_t c = 0; c < recChannels; c++) {
            recOut[recOutCount * recChannels + c] = 0;
        }
        recOutCount++;
        frames--;
    }
}

// Produce 32 kHz samples from the tap until the output staging is full or the
// input runs dry.
static void pullFrames() {
    while (recOutCount < recOutMax() && (recTarget == 0 || recFrames + recOutCount < recTarget)) {
        while (recPhase >= REC_PHASE_ONE) {
            if (!refillInput()) {
                return;
            }
            takeFrame();
            recPhase -= REC_PHASE_ONE;
        }
        const uint32_t p = recPhase >> REC_FIR_FRAC_BITS;
        const int32_t frac = (int32_t)(recPhase & ((1u << REC_FIR_FRAC_BITS) - 1u));
        for (uint32_t c = 0; c < recChannels; c++) {
            int32_t v = filterFrame(c, recFir[p]);
            if (frac != 0) {
                v += (int32_t)(((int64_t)(filterFrame(c, recFir[p + 1]) - v) * frac) >> REC_FIR_FRAC_BITS);
            }
            recOut[recOutCount * recChannels + c] = (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
        }
        recOutCount++;
        recPhase += recStep;
    }
}

// Skip the silence before the first sound. True when the input chunk is placed
// just before it.
static bool findFirstSound() {
    recInPos = recInCount;
    while (refillInput()) {
        for (uint32_t i = 0; i < recInCount * recChannels; i++) {
            if (recIn[i] > REC_START_LEVEL || recIn[i] < -REC_START_LEVEL) {
                const uint32_t frame = i / recChannels;
                recInPos = frame > REC_START_PREROLL ? frame - REC_START_PREROLL : 0;
                return true;
            }
        }
        recInPos = recInCount;
    }
    return false;
}

// Wait for a bar, then place the input so that the first output frame is its start. The
// 2 bars start on the bar 1 or 3 of the sequence, the 4 and 8 bars on the bar 1.
static bool findBar() {
    if (!recBarFound) {
        const RecordInputBar last = recordInputLastBar();
        if (last.count != recBarCount && last.bar % recBars == 0 && !sampRecorderNoUsb()) {
            recBarFound = true;
            recBarPosition = last.position;
            // The MIDI clock has no known tempo: measured at the last bar.
            if (!sequencer.isExternalClockEnabled()) {
                recTarget = (uint32_t)lrintf((float)recBars * sequencer.getBarMillis() * (PREENSAMP_REC_SAMPLE_RATE / 1000));
                recMargin = 0;
            }
        }
        recBarCount = last.count;
    }
    if (!recBarFound) {
        while (refillInput()) {
            recInPos = recInCount;
        }
        return false;
    }
    // The filter is centered on the frame REC_FIR_TAPS / 2 before the newest one.
    const uint32_t end = recBarPosition + REC_FIR_TAPS / 2;
    while (refillInput()) {
        const uint32_t position = recordInputReadPosition(RECORD_INPUT_CONSUMER_RECORDER) - (recInCount - recInPos);
        const int32_t before = (int32_t)(end - position);
        if (before <= 0) {
            return true;
        }
        if (before < REC_FIR_TAPS) {
            takeFrame();
        } else {
            recInPos++;
        }
    }
    return false;
}

// The last bar of the take is over.
static void checkLastBar() {
    const RecordInputBar last = recordInputLastBar();
    if (last.count - recBarCount < recBars) {
        return;
    }
    stopSequencer();
    if (recTarget == 0) {
        const uint64_t length = (uint64_t)(last.position - recBarPosition) * REC_PHASE_ONE;
        recTarget = (uint32_t)((length + recStep / 2) / recStep);
        recMargin = 0;
    }
}

void sampRecorderSetSource(int source) {
    if (!sampRecorderActive() && !recStartRequested && source >= RECORD_INPUT_SOURCE_USB && source <= RECORD_INPUT_SOURCE_MIX) {
        recordInputSetSource(source);
    }
}

int sampRecorderSource() {
    return recordInputSource();
}

void sampRecorderSetStereo(bool stereo) {
    if (!sampRecorderActive() && !recStartRequested) {
        recChannels = stereo ? 2 : 1;
    }
}

bool sampRecorderStereo() {
    return recChannels == 2;
}

void sampRecorderSetBars(int bars) {
    if (!sampRecorderActive() && !recStartRequested) {
        recBars = (uint32_t)bars;
    }
}

int sampRecorderBars() {
    return (int)recBars;
}

bool sampRecorderIsLoop(int sample) {
    return sample == recLoopSample;
}

void sampRecorderMonitor(bool on) {
    recMonitor = on;
    if (on) {
        recordInputAttach(RECORD_INPUT_CONSUMER_RECORDER);
    } else if (!sampRecorderActive()) {
        recordInputDetach(RECORD_INPUT_CONSUMER_RECORDER);
    }
}

uint16_t sampRecorderPeak() {
    return recordInputPeak(recChannels == 2);
}

bool sampRecorderNoUsb() {
    return recordInputSource() == RECORD_INPUT_SOURCE_USB && !recordInputStreaming();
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

    // Start: open the file and wait for the first sound.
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
        recTarget = 0;
        recBarFound = false;
        recMargin = recBars != 0 ? REC_BAR_MARGIN : 0;
        recLoopSample = -1;
        recInCount = 0;
        recInPos = 0;
        recOutCount = 0;
        memset(recHistory, 0, sizeof(recHistory));
        recPhase = REC_PHASE_ONE;
        recStep = recordInputSource() == RECORD_INPUT_SOURCE_USB ? REC_STEP_USB : REC_STEP_INSTRUMENT;
        recFileName[0] = 0;

        recFileOpen = openNewFile();
        if (!recFileOpen || !writeHeader()) {
            closeFile();
            removeCurrentFile();
            detachTap();
            recState = PREENSAMP_REC_ERROR;
            return;
        }
        // Listen from now, not from before the file was created.
        recordInputAttach(RECORD_INPUT_CONSUMER_RECORDER);
        recWaitStartMs = HAL_GetTick();
        if (recBars != 0) {
            recBarCount = recordInputLastBar().count;
            startSequencer();
        }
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
        if (recStopRequested || (timedOut && sampRecorderNoUsb())) {
            recStopRequested = false;
            recCancelRequested = false;
            stopSequencer();
            closeFile();
            removeCurrentFile();
            detachTap();
            recState = PREENSAMP_REC_IDLE;
            return;
        }
        if (recBars != 0 ? !findBar() : !findFirstSound()) {
            return;
        }
        recLastDropCount = recordInputDropped(RECORD_INPUT_CONSUMER_RECORDER);
        recDropped = 0;
        recState = PREENSAMP_REC_RECORDING;
    }

    if (recState != PREENSAMP_REC_RECORDING) {
        return;
    }

    // Account for frames lost by the ring: keep the timeline roughly aligned.
    const uint32_t dropped = recordInputDropped(RECORD_INPUT_CONSUMER_RECORDER);
    if (dropped != recLastDropCount) {
        const uint32_t delta = dropped - recLastDropCount;
        recLastDropCount = dropped;
        recDropped += delta;
        pushSilence((delta * 2u) / 3u);
    }

    if (recBars != 0) {
        checkLastBar();
    }
    pullFrames();

    if (recOutCount >= recOutMax()) {
        flushOut();
    }
    if (recState == PREENSAMP_REC_ERROR) {
        stopSequencer();
        closeFile();
        return;
    }

    const uint32_t frames = recFrames + recOutCount;
    const bool full = frames >= PREENSAMP_REC_MAX_FRAMES || (recTarget != 0 && frames >= recTarget);
    if (recStopRequested || full) {
        recStopRequested = false;
        finishRecording();
    }
}
