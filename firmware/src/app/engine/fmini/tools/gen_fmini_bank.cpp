/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

/*
 * Host generator for FMINI.BNK.
 *
 * Writes a preenFM3 patch bank (128 x 1024 bytes, no header) whose first 12
 * slots hold the ANALOG presets from Felucca-Engines' eng_analog.c, the rest
 * the FMini init patch.
 *
 * Usage: gen_fmini_bank [output.bnk]   (default /tmp/FMINI.BNK)
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "FminiStorage.h"
#include "Pfm3Preset.h"

static const int PATCH_SIZE = 1024;
static const int PATCH_COUNT = 128;
static const uint32_t FMINI_MAGIC = 0x464D4E31; // "FMN1"

struct Preset {
    const char* name;
    int16_t wave, dtn, mix, nois, cut, res, drv, ktr;
    int16_t atk, dec, sus, rel, fenv;
};

// From eng_analog.c ANALOG_PRESETS (wave, dtn, mix, nois, cut, res, drv, ktr;
// env atk/dec/sus/rel; fenv). ftype is LP for all of them.
static const Preset kPresets[] = {
    {"SAW LEAD", 0, 12, 64, 0, 90, 30, 10, 64, 4, 70, 100, 50, 20}, {"SOFT PAD", 0, 20, 64, 4, 60, 10, 0, 32, 80, 90, 110, 95, 10},
    {"SQR BASS", 1, 0, 0, 0, 50, 70, 40, 64, 0, 60, 40, 30, 30},    {"PWM STR", 4, 8, 40, 0, 75, 20, 0, 48, 60, 80, 110, 85, 8},
    {"ACID", 0, 0, 0, 0, 50, 100, 25, 64, 0, 55, 20, 30, 48},       {"SINE KEY", 3, 6, 50, 0, 127, 0, 0, 0, 2, 80, 30, 70, 0},
    {"RAVE", 4, 30, 64, 0, 85, 20, 30, 64, 20, 80, 110, 60, 10},    {"SUB BASS", 3, 0, 0, 0, 40, 0, 20, 0, 0, 60, 100, 20, 0},
    {"PLUCK", 0, 8, 50, 0, 30, 40, 0, 64, 0, 88, 0, 60, 55},        {"BRASS", 0, 10, 64, 0, 45, 20, 10, 64, 35, 70, 90, 45, 40},
    {"WIND", 0, 0, 0, 90, 30, 90, 0, 0, 60, 90, 60, 80, 50},        {"STRINGS", 0, 25, 64, 0, 70, 10, 0, 32, 70, 90, 115, 90, 5},
};

static const int kPresetCount = (int)(sizeof(kPresets) / sizeof(kPresets[0]));

// PFM3 defaults for the shared block, so loading an FMini patch does not
// clobber Arp/FX with garbage.
static void defaultShared(TimbreSharedParams& shared, const char* name) {
    memset(&shared, 0, sizeof(shared));
    shared.engineArp1.clock = 0.0f;
    shared.engineArp1.BPM = 90.0f;
    shared.engineArp1.direction = 0.0f;
    shared.engineArp1.octave = 1.0f;
    shared.engineArp2.pattern = 1.0f;
    shared.engineArp2.division = 12.0f;
    shared.engineArp2.duration = 14.0f;
    shared.engineArp2.latche = 0.0f;
    // Same defaults as preenMainPreset: type 0 (off), 0.5 / 0.5, and
    // param3 = 1.0 is the FX gain. Leaving it at 0 silences the timbre.
    shared.effect1.type = 0.0f;
    shared.effect1.param1 = 0.5f;
    shared.effect1.param2 = 0.5f;
    shared.effect1.param3 = 1.0f;
    shared.effect2.type = 0.0f;
    shared.effect2.param1 = 0.5f;
    shared.effect2.param2 = 0.5f;
    shared.effect2.param3 = 1.0f;
    arpAdvancedDefaults(shared.arpAdvanced);
    memset(shared.presetName, 0, sizeof(shared.presetName));
    for (int i = 0; i < 12 && name[i] != 0; i++) {
        shared.presetName[i] = name[i];
    }
}

static void writeSlot(uint8_t* slot, const FminiParams& params, const char* name) {
    memset(slot, 0, PATCH_SIZE);

    TimbreSharedParams shared;
    defaultShared(shared, name);
    fminiBuildStorageBlob(slot, PATCH_SIZE - 5, params, shared);

    memcpy(&slot[PATCH_SIZE - 5], &FMINI_MAGIC, 4);
}

int main(int argc, char** argv) {
    const char* path = argc > 1 ? argv[1] : "/tmp/FMINI.BNK";

    uint8_t* bank = (uint8_t*)malloc(PATCH_SIZE * PATCH_COUNT);
    if (bank == nullptr) {
        fprintf(stderr, "gen_fmini_bank: out of memory\n");
        return 1;
    }

    FminiParams init;
    fminiDefaultParams(init);

    for (int p = 0; p < PATCH_COUNT; p++) {
        uint8_t* slot = bank + p * PATCH_SIZE;
        if (p < kPresetCount) {
            const Preset& src = kPresets[p];
            FminiParams params = init;
            params.wave = src.wave;
            params.dtn = src.dtn;
            params.mix = src.mix;
            params.nois = src.nois;
            params.cut = src.cut;
            params.res = src.res;
            params.drv = src.drv;
            params.ktr = src.ktr;
            params.ftype = 0;
            params.fenv = src.fenv;
            params.atk = src.atk;
            params.dec = src.dec;
            params.sus = src.sus;
            params.rel = src.rel;
            writeSlot(slot, params, src.name);
        } else {
            writeSlot(slot, init, "FMini");
        }
    }

    FILE* f = fopen(path, "wb");
    if (f == nullptr) {
        fprintf(stderr, "gen_fmini_bank: cannot open %s\n", path);
        free(bank);
        return 1;
    }
    const size_t written = fwrite(bank, 1, (size_t)(PATCH_SIZE * PATCH_COUNT), f);
    fclose(f);
    free(bank);

    if (written != (size_t)(PATCH_SIZE * PATCH_COUNT)) {
        fprintf(stderr, "gen_fmini_bank: short write\n");
        return 1;
    }

    printf("gen_fmini_bank: %d patches (%d presets) -> %s\n", PATCH_COUNT, kPresetCount, path);
    return 0;
}
