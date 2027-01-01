/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "PreenWaveTables.h"

#include <math.h>
#include <string.h>

#include "PreenFMFileType.h"
#include "PreenWaveDsp.h"
#include "PreenWaveEngine.h"
#include "fatfs.h"
#include "preenwave_tables.h"
#include "stm32h7xx_hal.h"

static constexpr int kFactoryCount = sizeof(preenWaveFactoryTables) / sizeof(preenWaveFactoryTables[0]);
static_assert(sizeof(preenWaveFactoryTables[0]) == PW_TABLE_SIZE * sizeof(int16_t) &&
                  sizeof(preenWaveLowTables[0]) == PW_LOW_TABLE_SIZE * sizeof(int16_t) && kFactoryCount <= PW_FACTORY_TABLES,
              "gen_wavetables.py does not match PreenWaveDsp.h");

static int16_t ramTable0[PW_TABLE_SIZE] __attribute__((section(".ram_d1")));
#ifdef PREENWAVE_LITE
static int16_t* const ramTables[PW_USER_TABLES] = {ramTable0};
#else
static int16_t ramTable1[PW_TABLE_SIZE] __attribute__((section(".ram_d2")));
static int16_t* const ramTables[PW_USER_TABLES] = {ramTable0, ramTable1};
#endif

// Time without a change of file before it is loaded.
static const uint32_t kSettleMillis = 300;
// The audio stops reading a place, in a few blocks, before it is written.
static const uint32_t kReleaseMillis = 20;

static const int kFileFrame = 2048;
static const int kFftBits = 10;
static const int kFftSize = 1 << kFftBits;
static const int kHarmonics = 128;
static const uint32_t kMaxFileFrames = 256;

struct Place {
    char name[PW_FILE_NAME_SIZE]; // empty = free
    volatile bool ready;
};
static Place places[PW_USER_TABLES];
// The last files that could not be read. Forgotten by a new scan.
static char badFiles[4][PW_FILE_NAME_SIZE];
static uint8_t nextBad;
// Both places have a file that is used.
static bool full;

static char fileNames[PW_MAX_FILES][PW_FILE_NAME_SIZE];
static int fileCount;

static char wantedName[PW_FILE_NAME_SIZE];
static uint32_t wantedMillis;

// The file that is being read.
struct Loader {
    int place; // -1 = none
    uint32_t startMillis;
    bool opened;
    int frame; // next one to write
    uint32_t dataOffset;
    uint32_t bytesPerSample; // all the channels
    int bits;
    bool isFloat;
    uint32_t fileFrames;
    uint32_t shortLength; // a file with less than one frame, or 0
    float gain[PW_FRAMES];
};
static Loader loader = {-1, 0, false, 0, 0, 0, 0, false, 0, 0, {0.0f}};

// The DMA of the SD card reaches RAM_D2 and RAM_D2B, not the default memory.
// RAM_D2 is full in the prod firmware.
#ifdef PREENWAVE_LITE
#define PW_SD_SECTION ".ram_d2b"
#else
#define PW_SD_SECTION ".ram_d2"
#endif
static FIL wavFile __attribute__((section(PW_SD_SECTION)));
static DIR wavDir __attribute__((section(PW_SD_SECTION)));
static FILINFO wavInfo __attribute__((section(PW_SD_SECTION)));
// A multiple of all the sizes of sample.
static uint8_t readBuffer[1536] __attribute__((section(PW_SD_SECTION), aligned(32)));

// Complex numbers for the FFT, and one frame of the file.
// Shared with the loads and saves of presets, also in the main loop: nothing
// stays in it from one frame to the next.
static const int kWorkBytes = 2 * kFftSize * sizeof(float);
static_assert(kWorkBytes <= PROPERTY_FILE_SIZE, "storageBuffer is too small for the FFT");
static float* const work = (float*)storageBuffer;
static float spectrum[2 * (kHarmonics + 1)] __attribute__((section(".ram_d1")));

int preenWaveFactoryCount() {
    return kFactoryCount;
}

const int16_t* preenWaveFactoryTable(int table) {
    return preenWaveFactoryTables[table < kFactoryCount ? table : 0];
}

const int16_t* preenWaveFactoryLowTable(int table) {
    const int low = preenWaveLowIndex[table < kFactoryCount ? table : 0];
    return low >= 0 ? preenWaveLowTables[low] : nullptr;
}

static bool sameName(const char* a, const char* b) {
    return strncmp(a, b, PW_FILE_NAME_SIZE) == 0;
}

static void copyName(char* to, const char* from) {
    strncpy(to, from, PW_FILE_NAME_SIZE - 1);
    to[PW_FILE_NAME_SIZE - 1] = 0;
}

int preenWaveScanFiles() {
    fileCount = 0;
    memset(badFiles, 0, sizeof(badFiles));
    if (f_opendir(&wavDir, PW_TABLE_DIR) != FR_OK) {
        return 0;
    }
    while (fileCount < PW_MAX_FILES && f_readdir(&wavDir, &wavInfo) == FR_OK && wavInfo.fname[0] != 0) {
        const char* dot = strchr(wavInfo.fname, '.');
        if ((wavInfo.fattrib & AM_DIR) != 0 || dot == nullptr || dot == wavInfo.fname || dot - wavInfo.fname > PW_FILE_NAME_LENGTH ||
            (strcmp(dot, ".WAV") != 0 && strcmp(dot, ".wav") != 0)) {
            continue;
        }
        char name[PW_FILE_NAME_SIZE] = {0};
        memcpy(name, wavInfo.fname, dot - wavInfo.fname);
        // In alphabetical order.
        int i = fileCount++;
        for (; i > 0 && strcmp(fileNames[i - 1], name) > 0; i--) {
            memcpy(fileNames[i], fileNames[i - 1], PW_FILE_NAME_SIZE);
        }
        memcpy(fileNames[i], name, PW_FILE_NAME_SIZE);
    }
    f_closedir(&wavDir);
    return fileCount;
}

int preenWaveFileCount() {
    return fileCount;
}

const char* preenWaveFileName(int index) {
    return index >= 0 && index < fileCount ? fileNames[index] : "";
}

PreenWaveFileState preenWaveFindFile(const char* name, const int16_t** table) {
    if (name[0] == 0) {
        return PW_FILE_MISSING;
    }
    for (int p = 0; p < PW_USER_TABLES; p++) {
        if (sameName(places[p].name, name)) {
            *table = ramTables[p];
            return places[p].ready ? PW_FILE_READY : PW_FILE_LOADING;
        }
    }
    for (int i = 0; i < 4; i++) {
        if (sameName(badFiles[i], name)) {
            return PW_FILE_MISSING;
        }
    }
    return full ? PW_FILE_NO_ROOM : PW_FILE_LOADING;
}

static uint32_t readLittle(const uint8_t* bytes, int count) {
    uint32_t value = 0;
    for (int i = 0; i < count; i++) {
        value |= (uint32_t)bytes[i] << (8 * i);
    }
    return value;
}

static bool readBytes(uint32_t size) {
    UINT done = 0;
    const FRESULT result = f_read(&wavFile, readBuffer, size, &done);
    // The DMA writes behind the cache.
    SCB_InvalidateDCache_by_Addr((uint32_t*)readBuffer, sizeof(readBuffer));
    return result == FR_OK && done == size;
}

static bool readHeader() {
    if (!readBytes(12) || memcmp(readBuffer, "RIFF", 4) != 0 || memcmp(readBuffer + 8, "WAVE", 4) != 0) {
        return false;
    }
    uint32_t format = 0, channels = 0;
    for (int chunk = 0; chunk < 64; chunk++) {
        if (!readBytes(8)) {
            return false;
        }
        const uint32_t size = readLittle(readBuffer + 4, 4);
        const uint32_t start = (uint32_t)f_tell(&wavFile);
        if (memcmp(readBuffer, "fmt ", 4) == 0) {
            // 26 bytes hold the real format of an "extensible" file.
            const uint32_t bytes = size >= 26 ? 26 : 16;
            if (size < 16 || !readBytes(bytes)) {
                return false;
            }
            format = readLittle(readBuffer, 2);
            if (format == 0xFFFE && bytes == 26) {
                format = readLittle(readBuffer + 24, 2);
            }
            channels = readLittle(readBuffer + 2, 2);
            loader.bits = (int)readLittle(readBuffer + 14, 2);
        } else if (memcmp(readBuffer, "data", 4) == 0) {
            const int bits = loader.bits;
            loader.isFloat = format == 3;
            if (channels < 1 || channels > 2 || !(format == 3 ? bits == 32 : format == 1 && (bits == 16 || bits == 24 || bits == 32))) {
                return false;
            }
            const uint32_t available = (uint32_t)f_size(&wavFile) - start;
            loader.dataOffset = start;
            loader.bytesPerSample = channels * bits / 8;
            const uint32_t samples = (size < available ? size : available) / loader.bytesPerSample;
            loader.fileFrames = samples / kFileFrame;
            loader.shortLength = 0;
            if (loader.fileFrames == 0) {
                loader.fileFrames = 1;
                loader.shortLength = samples;
                return samples >= 16;
            }
            if (loader.fileFrames > kMaxFileFrames) {
                loader.fileFrames = kMaxFileFrames;
            }
            return true;
        }
        if (size > (uint32_t)f_size(&wavFile) || f_lseek(&wavFile, start + size + (size & 1)) != FR_OK) {
            return false;
        }
    }
    return false;
}

static float decodeSample(const uint8_t* bytes) {
    if (loader.isFloat) {
        // Also right for a file with a value that is not a number.
        const uint32_t bits = readLittle(bytes, 4);
        float value;
        memcpy(&value, &bits, sizeof(value));
        return ((bits >> 23) & 0xff) >= 127 + 8 ? 0.0f : value;
    }
    const int size = loader.bits / 8;
    return (float)(int32_t)(readLittle(bytes, size) << (32 - loader.bits)) * (1.0f / 2147483648.0f);
}

// Adds the first channel of one frame of the file to `work`.
static bool addFileFrame(uint32_t frame, float gain) {
    const uint32_t length = loader.shortLength > 0 ? loader.shortLength : (uint32_t)kFileFrame;
    if (f_lseek(&wavFile, loader.dataOffset + frame * kFileFrame * loader.bytesPerSample) != FR_OK) {
        return false;
    }
    const uint32_t perRead = sizeof(readBuffer) / loader.bytesPerSample;
    for (uint32_t done = 0; done < length;) {
        const uint32_t count = length - done < perRead ? length - done : perRead;
        if (!readBytes(count * loader.bytesPerSample)) {
            return false;
        }
        for (uint32_t i = 0; i < count; i++) {
            work[done + i] += gain * decodeSample(readBuffer + i * loader.bytesPerSample);
        }
        done += count;
    }
    return true;
}

// Stretches a single short wave to a whole frame, in place, from the end.
static void stretchShortWave() {
    const int length = (int)loader.shortLength;
    const float first = work[0];
    for (int i = kFileFrame - 1; i >= 0; i--) {
        const float place = (float)i * length / kFileFrame;
        const int n = (int)place;
        const float next = n + 1 < length ? work[n + 1] : first;
        work[i] = work[n] + (next - work[n]) * (place - n);
    }
}

// In place, on 1 << bits complex numbers. direction: -1 forward, 1 backward.
static void fft(float* x, int bits, float direction) {
    const int size = 1 << bits;
    for (int i = 1, j = 0; i < size; i++) {
        int bit = size >> 1;
        for (; (j & bit) != 0; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            const float real = x[2 * i], imaginary = x[2 * i + 1];
            x[2 * i] = x[2 * j];
            x[2 * i + 1] = x[2 * j + 1];
            x[2 * j] = real;
            x[2 * j + 1] = imaginary;
        }
    }
    for (int half = 1; half < size; half *= 2) {
        for (int k = 0; k < half; k++) {
            const float angle = direction * 3.14159265f * k / half;
            const float c = cosf(angle), s = sinf(angle);
            for (int i = k; i < size; i += 2 * half) {
                float* const a = x + 2 * i;
                float* const b = a + 2 * half;
                const float real = b[0] * c - b[1] * s;
                const float imaginary = b[0] * s + b[1] * c;
                b[0] = a[0] - real;
                b[1] = a[1] - imaginary;
                a[0] += real;
                a[1] += imaginary;
            }
        }
    }
}

// From the 2048 samples of `work` to the levels 1 to 7 of one frame.
static float writeFrame(int16_t* out) {
    static const uint8_t levelBits[PW_LEVELS] = {10, 9, 8, 7, 6, 6, 6, 6};

    // The even samples are the real parts, the odd ones the imaginary parts.
    fft(work, kFftBits, -1.0f);
    for (int h = 1; h <= kHarmonics; h++) {
        const float* a = work + 2 * h;
        const float* b = work + 2 * (kFftSize - h);
        const float evenReal = (a[0] + b[0]) * 0.5f, evenImaginary = (a[1] - b[1]) * 0.5f;
        const float oddReal = (a[1] + b[1]) * 0.5f, oddImaginary = (b[0] - a[0]) * 0.5f;
        const float angle = -3.14159265f * h / kFftSize;
        const float c = cosf(angle), s = sinf(angle);
        spectrum[2 * h] = (evenReal + oddReal * c - oddImaginary * s) * (2.0f / kFileFrame);
        spectrum[2 * h + 1] = (evenImaginary + oddReal * s + oddImaginary * c) * (2.0f / kFileFrame);
    }

    float peak = 0.0f, scale = 0.0f;
    for (int level = 1; level < PW_LEVELS; level++) {
        const int size = 1 << levelBits[level];
        memset(work, 0, 2 * size * sizeof(float));
        const int harmonics = kHarmonics >> (level - 1);
        for (int h = 1; h <= harmonics; h++) {
            work[2 * h] = spectrum[2 * h];
            work[2 * h + 1] = spectrum[2 * h + 1];
        }
        // Only the real part of the result is used.
        fft(work, levelBits[level], 1.0f);
        if (level == 1) {
            for (int i = 0; i < size; i++) {
                peak = fmaxf(peak, fabsf(work[2 * i]));
            }
            scale = peak > 1.0e-5f ? 32000.0f / peak : 0.0f;
        }
        for (int i = 0; i < size; i++) {
            const float value = work[2 * i] * scale;
            out[i] = (int16_t)(value > 32767.0f ? 32767.0f : (value < -32767.0f ? -32767.0f : value));
        }
        out[size] = out[0];
        out += size + 1;
    }
    return peak;
}

static bool loadFrame() {
    memset(work, 0, kWorkBytes);
    const float place = (float)loader.frame * (loader.fileFrames - 1) / (PW_FRAMES - 1);
    const uint32_t first = (uint32_t)place;
    const float part = place - first;
    if (!addFileFrame(first, 1.0f - part) || (part > 0.0f && !addFileFrame(first + 1, part))) {
        return false;
    }
    if (loader.shortLength > 0) {
        stretchShortWave();
    }
    loader.gain[loader.frame] = writeFrame(ramTables[loader.place] + loader.frame * PW_FRAME_SIZE);
    loader.frame++;
    return true;
}

// Each frame was written at full level: gives them back their own levels.
static void finishTable() {
    float loudest = 0.0f;
    for (int f = 0; f < PW_FRAMES; f++) {
        loudest = fmaxf(loudest, loader.gain[f]);
    }
    for (int f = 0; f < PW_FRAMES; f++) {
        const float gain = loudest > 0.0f ? loader.gain[f] / loudest : 0.0f;
        int16_t* samples = ramTables[loader.place] + f * PW_FRAME_SIZE;
        for (int i = 0; i < PW_FRAME_SIZE; i++) {
            samples[i] = (int16_t)(samples[i] * gain);
        }
    }
}

static void endLoading(bool done) {
    Place& place = places[loader.place];
    if (loader.opened) {
        f_close(&wavFile);
    }
    if (done) {
        finishTable();
        __DMB();
        place.ready = true;
    } else {
        copyName(badFiles[nextBad], place.name);
        nextBad = (uint8_t)((nextBad + 1) % 4);
        place.name[0] = 0;
    }
    loader.place = -1;
}

static bool openFile(const char* name) {
    char path[sizeof(PW_TABLE_DIR) + PW_FILE_NAME_SIZE + 5];
    strcpy(path, PW_TABLE_DIR "/");
    strcat(path, name);
    strcat(path, ".WAV");
    loader.opened = f_open(&wavFile, path, FA_READ) == FR_OK;
    return loader.opened && readHeader();
}

static bool isWanted(const char* name) {
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        for (int o = 0; o < 2; o++) {
            const char* wanted = PreenWaveEngine::wantedFile(t, o);
            if (wanted != nullptr && sameName(wanted, name)) {
                return true;
            }
        }
    }
    return false;
}

// A place that is empty, or with a file that nobody uses any more. -1 = none.
static int freePlace() {
    for (int p = 0; p < PW_USER_TABLES; p++) {
        if (places[p].name[0] == 0) {
            return p;
        }
    }
    for (int p = 0; p < PW_USER_TABLES; p++) {
        if (!isWanted(places[p].name)) {
            return p;
        }
    }
    return -1;
}

static void startLoading(const char* name) {
    const int free = freePlace();
    if (free == -1) {
        return;
    }
    places[free].ready = false;
    copyName(places[free].name, name);
    loader.place = free;
    loader.startMillis = HAL_GetTick();
    loader.opened = false;
    loader.frame = 0;
}

void preenWaveTablesTask() {
    full = freePlace() == -1;
    if (loader.place != -1) {
        if (HAL_GetTick() - loader.startMillis >= kReleaseMillis) {
            if (!isWanted(places[loader.place].name)) {
                // Another one was chosen meanwhile.
                if (loader.opened) {
                    f_close(&wavFile);
                }
                places[loader.place].name[0] = 0;
                loader.place = -1;
            } else if (loader.opened ? !loadFrame() : !openFile(places[loader.place].name)) {
                endLoading(false);
            } else if (loader.frame == PW_FRAMES) {
                endLoading(true);
            }
        }
        PreenWaveEngine::findTables();
        return;
    }

    // The first file that is wanted and unknown.
    const char* missing = nullptr;
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        for (int o = 0; o < 2; o++) {
            const char* wanted = PreenWaveEngine::wantedFile(t, o);
            const int16_t* table;
            if (wanted == nullptr) {
                continue;
            }
            if (missing == nullptr && preenWaveFindFile(wanted, &table) == PW_FILE_LOADING) {
                missing = wanted;
            }
        }
    }
    if (missing == nullptr) {
        wantedName[0] = 0;
    } else if (!sameName(missing, wantedName)) {
        copyName(wantedName, missing);
        wantedMillis = HAL_GetTick();
    } else if (HAL_GetTick() - wantedMillis >= kSettleMillis) {
        startLoading(missing);
    }
    PreenWaveEngine::findTables();
}
