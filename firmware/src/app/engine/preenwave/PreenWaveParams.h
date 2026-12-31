/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef PREENWAVE_PARAMS_H_
#define PREENWAVE_PARAMS_H_

#include <stdint.h>

// The order is the one of the presets: only add at the end.
enum PreenWaveParamId {
    // Oscillator A. The same ones follow for B: see oscParam().
    PW_TABLE = 0,
    PW_POSITION,
    PW_LEVEL,
    PW_WARP,
    PW_WARP_AMOUNT,
    PW_PAN,
    PW_UNISON,
    PW_DETUNE,
    PW_WIDTH,
    PW_OCTAVE,
    PW_SEMI,
    PW_FINE,
    PW_OSC_PARAM_COUNT,

    PW_FILTER_TYPE = 2 * PW_OSC_PARAM_COUNT,
    PW_CUTOFF,
    PW_RESO,
    PW_DRIVE,
    PW_KEY_TRACK,
    PW_FILTER_MIX,
    PW_SUB,
    PW_NOISE,
    PW_SUB_WAVE,
    PW_VOLUME,

    PW_ENVS, // see envParam()
};

// One envelope.
enum PreenWaveEnvParamId { PW_ATTACK = 0, PW_DECAY, PW_SUSTAIN, PW_RELEASE, PW_ENV_CURVE, PW_ENV_VELOCITY, PW_ENV_PARAM_COUNT };

#define PW_LFO_POINTS 8

// One LFO.
enum PreenWaveLfoParamId {
    PW_LFO_SHAPE = 0,
    PW_LFO_RATE,
    PW_LFO_MODE,
    PW_LFO_CURVE,
    PW_LFO_POINT, // the first of PW_LFO_POINTS
    PW_LFO_PARAM_COUNT = PW_LFO_POINT + PW_LFO_POINTS
};

// One connection of the matrix.
enum PreenWaveConnectionParamId { PW_SOURCE = 0, PW_TARGET, PW_AMOUNT, PW_SMOOTH, PW_CONNECTION_PARAM_COUNT };

#define PW_MACROS      6
#define PW_CONNECTIONS 16

enum {
    PW_LFOS = PW_ENVS + 3 * PW_ENV_PARAM_COUNT,
    PW_MACRO = PW_LFOS + 3 * PW_LFO_PARAM_COUNT, // the first of PW_MACROS
    PW_MATRIX = PW_MACRO + PW_MACROS,
    // After the shared parameters in the presets, where the older ones have 0.
    PW_VOICE = PW_MATRIX + PW_CONNECTIONS * PW_CONNECTION_PARAM_COUNT,
    PW_MODE = PW_VOICE,
    PW_GLIDE,
    PW_GLIDE_ON,
    PW_PARAM_COUNT
};

static inline int oscParam(int osc, int param) {
    return osc * PW_OSC_PARAM_COUNT + param;
}
static inline int envParam(int env, int param) {
    return PW_ENVS + env * PW_ENV_PARAM_COUNT + param;
}
static inline int lfoParam(int lfo, int param) {
    return PW_LFOS + lfo * PW_LFO_PARAM_COUNT + param;
}
static inline int connectionParam(int slot, int param) {
    return PW_MATRIX + slot * PW_CONNECTION_PARAM_COUNT + param;
}

enum PreenWaveSource {
    PW_SRC_NONE = 0,
    PW_SRC_ENV1,
    PW_SRC_LFO1 = PW_SRC_ENV1 + 3,
    PW_SRC_MACRO1 = PW_SRC_LFO1 + 3,
    PW_SRC_VELOCITY = PW_SRC_MACRO1 + PW_MACROS,
    PW_SRC_NOTE,
    PW_SRC_WHEEL,
    PW_SRC_PRESSURE,
    PW_SRC_BEND,
    PW_SRC_SLIDE,
    PW_SRC_COUNT
};

enum PreenWaveDest {
    PW_DST_NONE = 0,
    // Oscillator A. The same ones follow for B: see oscDest().
    PW_DST_POSITION,
    PW_DST_LEVEL,
    PW_DST_WARP,
    PW_DST_PAN,
    PW_DST_DETUNE,
    PW_DST_WIDTH,
    PW_DST_FINE,
    PW_DST_CUTOFF = PW_DST_POSITION + 2 * 7,
    PW_DST_RESO,
    PW_DST_DRIVE,
    PW_DST_MIX,
    PW_DST_SUB,
    PW_DST_NOISE,
    PW_DST_VOLUME,
    PW_DST_COUNT
};

static inline int oscDest(int osc, int dest) {
    return osc * 7 + dest;
}

enum PreenWaveLfoShape { PW_LFO_SINE = 0, PW_LFO_TRIANGLE, PW_LFO_RAMP, PW_LFO_STEPS, PW_LFO_PLUCK, PW_LFO_PULSE, PW_LFO_USER };
enum PreenWaveLfoMode { PW_LFO_FREE = 0, PW_LFO_RETRIG, PW_LFO_ONCE };

enum PreenWaveWarp { PW_WARP_OFF = 0, PW_WARP_SYNC, PW_WARP_BEND, PW_WARP_PWM, PW_WARP_MIRROR, PW_WARP_QUANT, PW_WARP_FM };
enum PreenWaveFilter { PW_LP12 = 0, PW_LP24, PW_BAND, PW_HIGH, PW_NOTCH };

enum PreenWaveMode { PW_POLY = 0, PW_MONO, PW_LEGATO };
enum PreenWaveGlideOn { PW_GLIDE_ALWAYS = 0, PW_GLIDE_TIED };

enum PreenWaveSubWave { PW_SUB_SINE = 0, PW_SUB_TRIANGLE, PW_SUB_SQUARE };

/*
 * Control changes, the first one of each group: 0 to 127 is the whole range of
 * the parameter. Published: do not change them. The NRPN of a parameter is its
 * PreenWaveParamId, see PreenWaveEngine::midiData().
 */
enum PreenWaveControlChange {
    PW_CC_GLIDE = 5, // the same ones as PFM3
    PW_CC_MODE = 43,
    PW_CC_MACRO = 16, // to 21
    PW_CC_OSC_A = 22, // to 27: position, level, warp amount, pan, detune, width
    PW_CC_OSC_B = 50, // to 55
    PW_CC_FILTER = 56, // to 60: cutoff, resonance, drive, key track, mix
    PW_CC_MIX = 61,    // to 63: sub, noise, volume
    PW_CC_ENV1 = 75,   // to 78: attack, decay, sustain, release
    PW_CC_ENV2 = 80,   // to 83
    PW_CC_ENV3 = 84,   // to 87
    PW_CC_LFO_RATE = 89 // to 91
};

// How a value is shown.
enum PreenWaveFormat { PW_NAME = 0, PW_NUMBER, PW_SIGNED, PW_PERCENT, PW_SIGNED_PERCENT, PW_BALANCE, PW_HERTZ, PW_TIME };

#define PW_FACTORY_TABLES 8

// Names on the SD card: 8 letters, without extension.
#define PW_FILE_NAME_LENGTH 8
#define PW_FILE_NAME_SIZE   12

enum PreenWaveFileState { PW_FILE_READY = 0, PW_FILE_LOADING, PW_FILE_MISSING, PW_FILE_NO_ROOM };

struct PreenWaveParams {
    float value[PW_PARAM_COUNT];
    // Used when PW_TABLE is PW_FACTORY_TABLES.
    char file[2][PW_FILE_NAME_SIZE];
};

struct PreenWaveParamInfo {
    const char* name;
    float min;
    float max;
    float step;
    float init;
    PreenWaveFormat format;
    const char* const* valueNames; // PW_NAME only
};

// Times of the envelopes: 0 to 8 seconds.
static inline float preenWaveSeconds(float value) {
    return 8.0f * value * value * value;
}

extern const PreenWaveParamInfo preenWaveParamInfo[PW_PARAM_COUNT];

#endif
