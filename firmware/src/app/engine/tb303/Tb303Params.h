/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef TB303_PARAMS_H_
#define TB303_PARAMS_H_

// Flat parameter set for the TB-303 engine. All values are normalized 0..1
// except the enums (stored as 0/1 floats). The engine maps them to Open303
// ranges in Tb303Engine::applyParam().
enum Tb303ParamId {
    TB303_CUTOFF = 0,
    TB303_RESONANCE,
    TB303_ENV_MOD,
    TB303_DECAY,
    TB303_ACCENT,
    TB303_VOLUME,

    TB303_WAVEFORM,
    TB303_TUNING,

    TB303_DEVIL,
    TB303_NORMAL_DECAY,
    TB303_ACCENT_DECAY,
    TB303_FEEDBACK_HPF,
    TB303_SOFT_ATTACK,
    TB303_SLIDE_TIME,

    TB303_DRIVE_MODEL,
    TB303_DRIVE,
    TB303_DRIVE_MIX,

    TB303_OVERSAMPLING,

    TB303_PARAM_COUNT
};

struct Tb303Params {
    float cutoff;
    float resonance;
    float envMod;
    float decay;
    float accent;
    float volume;

    float waveform; // 0 = saw, 1 = square
    float tuning;

    float devil; // 0 = off, 1 = Devilfish on
    float normalDecay;
    float accentDecay;
    float feedbackHpf;
    float softAttack;
    float slideTime;

    float driveModel; // 0 = Soft, 1 = RAT
    float drive;
    float driveMix;

    float oversampling; // 0 = Off (1x), 1 = 2x, 2 = 4x
};

// Named accessor used by the engine and editor (keeps the param-id <-> field mapping in one place).
inline float tb303ParamValue(const Tb303Params* p, int id) {
    switch (id) {
    case TB303_CUTOFF:
        return p->cutoff;
    case TB303_RESONANCE:
        return p->resonance;
    case TB303_ENV_MOD:
        return p->envMod;
    case TB303_DECAY:
        return p->decay;
    case TB303_ACCENT:
        return p->accent;
    case TB303_VOLUME:
        return p->volume;
    case TB303_WAVEFORM:
        return p->waveform;
    case TB303_TUNING:
        return p->tuning;
    case TB303_DEVIL:
        return p->devil;
    case TB303_NORMAL_DECAY:
        return p->normalDecay;
    case TB303_ACCENT_DECAY:
        return p->accentDecay;
    case TB303_FEEDBACK_HPF:
        return p->feedbackHpf;
    case TB303_SOFT_ATTACK:
        return p->softAttack;
    case TB303_SLIDE_TIME:
        return p->slideTime;
    case TB303_DRIVE_MODEL:
        return p->driveModel;
    case TB303_DRIVE:
        return p->drive;
    case TB303_DRIVE_MIX:
        return p->driveMix;
    case TB303_OVERSAMPLING:
        return p->oversampling;
    default:
        return 0.0f;
    }
}

inline void tb303SetParamValue(Tb303Params* p, int id, float v) {
    switch (id) {
    case TB303_CUTOFF:
        p->cutoff = v;
        break;
    case TB303_RESONANCE:
        p->resonance = v;
        break;
    case TB303_ENV_MOD:
        p->envMod = v;
        break;
    case TB303_DECAY:
        p->decay = v;
        break;
    case TB303_ACCENT:
        p->accent = v;
        break;
    case TB303_VOLUME:
        p->volume = v;
        break;
    case TB303_WAVEFORM:
        p->waveform = v;
        break;
    case TB303_TUNING:
        p->tuning = v;
        break;
    case TB303_DEVIL:
        p->devil = v;
        break;
    case TB303_NORMAL_DECAY:
        p->normalDecay = v;
        break;
    case TB303_ACCENT_DECAY:
        p->accentDecay = v;
        break;
    case TB303_FEEDBACK_HPF:
        p->feedbackHpf = v;
        break;
    case TB303_SOFT_ATTACK:
        p->softAttack = v;
        break;
    case TB303_SLIDE_TIME:
        p->slideTime = v;
        break;
    case TB303_DRIVE_MODEL:
        p->driveModel = v;
        break;
    case TB303_DRIVE:
        p->drive = v;
        break;
    case TB303_DRIVE_MIX:
        p->driveMix = v;
        break;
    case TB303_OVERSAMPLING:
        p->oversampling = v;
        break;
    default:
        break;
    }
}

#endif
