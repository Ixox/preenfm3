/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

/*
 * Single translation unit for the vendored Felucca-Engines ANALOG engine.
 *
 * The upstream sources are plain C99 and static: they must be included, not
 * linked, with a host that provides NVOICE / NPART, the parameter indices,
 * `track_t` and a voice_t per voice. This file is that host, plus the small
 * ADSR and the vmod fill the engine expects. It is compiled as C (upstream
 * uses C99 designated initializers in an order C++ rejects).
 *
 * The generated table header (fe_tables.h) is produced at build time by
 * tools/gen_engine_tables.py with --fs 47916 (preenFM3's rate).
 */

#include "FminiDsp.h"

#include <math.h>
#include <string.h>

#define FMINI_TRACKS 6
#define NVOICE       FMINI_MAX_VOICES
#define NPART        1

#include "fe_tables.h"
#include "felucca_engine.h"

/* Indices the engine reads. Order is ours; eng_analog.c only uses the names. */
enum { P_ATK = 0, P_REL, P_FTYPE, P_E0, P_E1, P_E2, P_E3, P_E4, P_E5, P_E6, P_E7, P_COUNT };

struct track {
    int16_t p[P_COUNT];
    voice_t v[NVOICE];

    /* Envelope coefficients, recomputed on every parameter change. */
    int32_t atkInc;  /* Q24 per block */
    int32_t decCoef; /* Q16, one-pole towards the sustain level */
    int32_t relCoef; /* Q16, one-pole towards zero */
    int32_t sus;     /* Q24 */
    int16_t fenv;    /* filter envelope amount, -64..63 */
    uint32_t vage;   /* voice age seed for the engine's noise */
};

typedef struct track track_t;

#include "dsp.c"
#include "eng_analog.c"

static struct track tracks[FMINI_TRACKS] __attribute__((section(".ram_d1")));

/* 0..127 -> seconds, geometric between `lo` and `hi`. */
static float paramSeconds(int value, float lo, float hi) {
    if (value < 0) {
        value = 0;
    } else if (value > 127) {
        value = 127;
    }
    return lo * powf(hi / lo, (float)value * (1.0f / 127.0f));
}

struct track* fminiTrack(int timbre) {
    if (timbre < 0 || timbre >= FMINI_TRACKS) {
        return &tracks[0];
    }
    return &tracks[timbre];
}

void fminiSetParams(struct track* track, const int16_t params[FMINI_P_COUNT]) {
    track->p[P_E0] = params[FMINI_P_WAVE];
    track->p[P_E1] = params[FMINI_P_DTN];
    track->p[P_E2] = params[FMINI_P_MIX];
    track->p[P_E3] = params[FMINI_P_NOIS];
    track->p[P_E4] = params[FMINI_P_CUT];
    track->p[P_E5] = params[FMINI_P_RES];
    track->p[P_E6] = params[FMINI_P_DRV];
    track->p[P_E7] = params[FMINI_P_KTR];
    track->p[P_FTYPE] = params[FMINI_P_FTYPE];
    track->fenv = params[FMINI_P_FENV];

    const float blocksPerSecond = (float)FS / (float)CTL;

    float atk = paramSeconds(params[FMINI_P_ATK], 0.001f, 4.0f);
    float dec = paramSeconds(params[FMINI_P_DEC], 0.005f, 8.0f);
    float rel = paramSeconds(params[FMINI_P_REL], 0.005f, 8.0f);

    int32_t atkInc = (int32_t)((float)(1 << 24) / (atk * blocksPerSecond));
    track->atkInc = atkInc < 1 ? 1 : atkInc;

    int32_t decCoef = (int32_t)(65536.0f / (dec * blocksPerSecond));
    track->decCoef = decCoef < 1 ? 1 : (decCoef > 65535 ? 65535 : decCoef);

    int32_t relCoef = (int32_t)(65536.0f / (rel * blocksPerSecond));
    track->relCoef = relCoef < 1 ? 1 : (relCoef > 65535 ? 65535 : relCoef);

    int16_t sus = params[FMINI_P_SUS];
    if (sus < 0) {
        sus = 0;
    } else if (sus > 127) {
        sus = 127;
    }
    track->sus = (int32_t)(((int64_t)sus << 24) / 127);
}

static int32_t envTick(struct track* track, voice_t* v) {
    switch (v->stage) {
    case 1:
        v->env += track->atkInc;
        if (v->env >= (1 << 24)) {
            v->env = 1 << 24;
            v->stage = 2;
        }
        break;
    case 2:
        v->env += mulq16(track->sus - v->env, (uint32_t)track->decCoef);
        break;
    case 3:
        v->env -= mulq16(v->env, (uint32_t)track->relCoef);
        if (v->env < (1 << 12)) {
            v->env = 0;
            v->stage = 0;
            v->active = 0;
        }
        break;
    default:
        v->env = 0;
        break;
    }
    return v->env >> 9;
}

void fminiNoteOn(struct track* track, int voice, int note, int velocity) {
    if (voice < 0 || voice >= NVOICE) {
        return;
    }
    voice_t* v = &track->v[voice];

    int sounding = v->active && v->stage != 0;
    uint32_t ph0 = v->ph[0], ph1 = v->ph[1], ph2 = v->ph[2];
    int32_t s[8];
    memcpy(s, v->s, sizeof(s));

    if (note < 0) {
        note = 0;
    } else if (note > 127) {
        note = 127;
    }
    if (velocity < 1) {
        velocity = 1;
    } else if (velocity > 127) {
        velocity = 127;
    }

    v->note = (uint8_t)note;
    v->vel = (uint8_t)velocity;
    v->gate = 1;
    v->active = 1;
    v->stage = 1;
    v->age = ++track->vage;
    v->pitch16 = v->pitch_cur = note * 16;
    v->fine = 0;
    if (!sounding) {
        v->env = v->env_out = 0;
    }

    ENG_ANALOG.note_on(track, v);

    if (sounding) {
        /* A retrigger keeps the phases and the engine's `keep` state slots. */
        v->ph[0] = ph0;
        v->ph[1] = ph1;
        v->ph[2] = ph2;
        for (int k = 0; k < 8; k++) {
            if (k != 2 && k != 3 && ((ENG_ANALOG.keep >> k) & 1u)) {
                v->s[k] = s[k];
            }
        }
    }
}

void fminiNoteOff(struct track* track, int voice) {
    if (voice < 0 || voice >= NVOICE) {
        return;
    }
    voice_t* v = &track->v[voice];
    v->gate = 0;
    if (v->active && v->stage != 0) {
        v->stage = 3;
    }
}

void fminiKillVoice(struct track* track, int voice) {
    if (voice < 0 || voice >= NVOICE) {
        return;
    }
    voice_t* v = &track->v[voice];
    v->active = 0;
    v->gate = 0;
    v->stage = 0;
    v->env = 0;
    v->env_out = 0;
    memset(v->ph, 0, sizeof(v->ph));
    memset(v->s, 0, sizeof(v->s));
}

int fminiRenderVoice(struct track* track, int voice, int32_t* out, int n) {
    int i;
    if (voice < 0 || voice >= NVOICE || n <= 0) {
        for (i = 0; i < n; i++) {
            out[i] = 0;
        }
        return 0;
    }
    voice_t* v = &track->v[voice];
    if (!v->active) {
        for (i = 0; i < n; i++) {
            out[i] = 0;
        }
        return 0;
    }
    if (n > CTL) {
        n = CTL;
    }

    int32_t env = envTick(track, v);

    vmod_t m;
    memset(&m, 0, sizeof(m));
    m.envq15 = env;
    m.amp1 = mulq15(env, v->vel * 258);
    m.amp0 = v->env_out;
    v->env_out = m.amp1;
    m.pitch16 = v->pitch_cur;
    m.inc = pitch_inc((uint32_t)m.pitch16);
    m.fine = 0;
    m.cutoff = (env * (int32_t)track->fenv) >> 7;
    m.shape = 64 << 8;

    for (i = 0; i < n; i++) {
        out[i] = 0;
    }
    ENG_ANALOG.render(track, v, out, n, &m);
    return v->active;
}
